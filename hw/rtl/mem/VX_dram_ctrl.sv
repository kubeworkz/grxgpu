// Copyright © 2019-2023
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

`include "VX_define.vh"

// Single-channel DRAM controller: request queue, per-bank open-row state,
// FR-FCFS read scheduling, write buffer with a drain threshold, all-bank
// refresh, training/init sequence and SECDED over a 64 B block. Each 64-bit
// word uses 64+8 Hsiao check bits. The eight check bytes of a block are stored
// inline in a reserved check-byte column (one 64 B block per row, shared by
// the eight data blocks of that row). Partial writes use a read-modify-write
// sequence.
module VX_dram_ctrl #(
    parameter COL_BITS             = 4,
    parameter BANK_BITS            = 2,
    parameter ROW_BITS             = 8,
    parameter ADDR_WIDTH           = COL_BITS + BANK_BITS + ROW_BITS,
    parameter DATA_WIDTH           = 512,
    parameter ECC_WIDTH            = 64,
    parameter TAG_WIDTH            = 4,
    parameter REQ_DEPTH            = 8,
    parameter WRITE_DRAIN_THRESHOLD = 4,
    parameter [31:0] T_RCD         = 32'd3,
    parameter [31:0] T_RAS         = 32'd6,
    parameter [31:0] T_RP          = 32'd2,
    parameter [31:0] T_RFC         = 32'd6,
    parameter [31:0] T_WR          = 32'd4,
    parameter [31:0] T_WTR         = 32'd2,
    parameter [31:0] T_RTW         = 32'd2
) (
    input  wire                     clk,
    input  wire                     reset,

    // upstream request/response
    input  wire                     req_valid,
    output wire                     req_ready,
    input  wire                     req_write,
    input  wire [ADDR_WIDTH-1:0]    req_addr,
    input  wire [DATA_WIDTH-1:0]    req_wdata,
    input  wire [DATA_WIDTH/8-1:0]  req_byteen,
    input  wire [TAG_WIDTH-1:0]     req_tag,

    output wire                     rsp_valid,
    input  wire                     rsp_ready,
    output wire [DATA_WIDTH-1:0]    rsp_rdata,
    output wire [TAG_WIDTH-1:0]     rsp_tag,
    output wire                     rsp_ecc_corrected,
    output wire                     rsp_ecc_uncorrected,

    // refresh request
    input  wire                     refresh_req,

    // PHY boundary
    output wire                     train_req,
    input  wire                     train_done,

    output wire                     cmd_valid,
    input  wire                     cmd_ready,
    output wire [2:0]               cmd_type,
    output wire [BANK_BITS-1:0]     cmd_bank,
    output wire [ROW_BITS-1:0]      cmd_row,
    output wire [COL_BITS-1:0]      cmd_col,

    output wire                     wr_valid,
    input  wire                     wr_ready,
    output wire [DATA_WIDTH-1:0]    wr_data,
    output wire [DATA_WIDTH/8-1:0]  wr_be,

    input  wire                     rd_valid,
    output wire                     rd_ready,
    input  wire [DATA_WIDTH-1:0]    rd_data,

    // status
    output wire                     enabled,
    output wire [31:0]              ecc_corrected_count,
    output wire [31:0]              ecc_uncorrected_count
);
    localparam NUM_BANKS  = 1 << BANK_BITS;
    localparam NUM_COLS   = 1 << COL_BITS;
    localparam IDX_W      = (REQ_DEPTH > 1) ? $clog2(REQ_DEPTH) : 1;
    localparam BLOCK_BYTES = DATA_WIDTH / 8;
    localparam WORD_WIDTH = 64;
    localparam WORD_ECC   = 8;
    localparam NUM_WORDS  = DATA_WIDTH / WORD_WIDTH;
    localparam DATA_COLS  = 8;
    localparam CHECK_COL  = 8;

    localparam [2:0] CMD_NOP = 3'd0;
    localparam [2:0] CMD_ACT = 3'd1;
    localparam [2:0] CMD_PRE = 3'd2;
    localparam [2:0] CMD_RD  = 3'd3;
    localparam [2:0] CMD_WR  = 3'd4;
    localparam [2:0] CMD_REF = 3'd5;

    localparam [1:0] ST_TRAIN = 2'd0;
    localparam [1:0] ST_INIT  = 2'd1;
    localparam [1:0] ST_RUN   = 2'd2;

    localparam [1:0] AK_QUEUE        = 2'd0;
    localparam [1:0] AK_RD_CHECK     = 2'd1;
    localparam [1:0] AK_TXN_DATA_WR  = 2'd2;
    localparam [1:0] AK_WR_CHECK     = 2'd3;

    `STATIC_ASSERT(DATA_WIDTH == 512 && ECC_WIDTH == 64,
                   ("unsupported ECC geometry"))
    `STATIC_ASSERT(NUM_WORDS == 8 && WORD_ECC * NUM_WORDS == ECC_WIDTH,
                   ("unsupported ECC word geometry"))
    `STATIC_ASSERT(DATA_COLS == CHECK_COL && NUM_COLS > CHECK_COL,
                   ("unsupported check-byte column map"))

    reg [1:0]  state;
    reg [31:0] cyc;

    // request queue
    reg [REQ_DEPTH-1:0] q_valid;
    reg [REQ_DEPTH-1:0] q_write;
    reg [BANK_BITS-1:0] q_bank   [0:REQ_DEPTH-1];
    reg [ROW_BITS-1:0]  q_row    [0:REQ_DEPTH-1];
    reg [COL_BITS-1:0]  q_col    [0:REQ_DEPTH-1];
    reg [DATA_WIDTH-1:0] q_wdata [0:REQ_DEPTH-1];
    reg [BLOCK_BYTES-1:0] q_byteen [0:REQ_DEPTH-1];
    reg [TAG_WIDTH-1:0] q_tag    [0:REQ_DEPTH-1];
    reg [31:0]          q_seq    [0:REQ_DEPTH-1];
    reg [31:0]          seq_next;

    // per-bank and global timing state
    reg [NUM_BANKS-1:0] bank_open;
    reg [ROW_BITS-1:0]  bank_row   [0:NUM_BANKS-1];
    reg [NUM_BANKS-1:0] act_valid;
    reg [31:0]          act_time   [0:NUM_BANKS-1];
    reg [NUM_BANKS-1:0] pre_valid;
    reg [31:0]          pre_time   [0:NUM_BANKS-1];
    reg [NUM_BANKS-1:0] wr_bank_valid;
    reg [31:0]          wr_bank_time [0:NUM_BANKS-1];
    reg                 last_rd_valid;
    reg [31:0]          last_rd_time;
    reg                 last_wr_valid;
    reg [31:0]          last_wr_time;
    reg                 last_ref_valid;
    reg [31:0]          last_ref_time;

    reg                 refresh_pending;

    // registered command and write data
    reg                 cmd_valid_r;
    reg [2:0]           cmd_type_r;
    reg [BANK_BITS-1:0] cmd_bank_r;
    reg [ROW_BITS-1:0]  cmd_row_r;
    reg [COL_BITS-1:0]  cmd_col_r;
    reg [IDX_W-1:0]     cmd_req_idx;
    reg [1:0]           cmd_aux_r;
    reg                 wr_valid_r;
    reg [DATA_WIDTH-1:0] wr_data_r;
    reg [BLOCK_BYTES-1:0] wr_be_r;
    reg [ECC_WIDTH-1:0] wr_check_r;

    // active read/RMW sequence: 1 wait data RD, 2 wait check RD,
    // 3 issue check RD, 4 decode/merge.
    reg [2:0]           rd_stage;
    reg [BANK_BITS-1:0] rd_bank_r;
    reg [ROW_BITS-1:0]  rd_row_r;
    reg [COL_BITS-1:0]  rd_col_r;
    reg [TAG_WIDTH-1:0] rd_tag_r;
    reg                 rd_is_rmw_r;
    reg [DATA_WIDTH-1:0] rd_wdata_r;
    reg [BLOCK_BYTES-1:0] rd_byteen_r;
    reg [DATA_WIDTH-1:0] rd_block_r;
    reg [DATA_WIDTH-1:0] rd_check_block_r;

    // active write sequence: 1 issue merged data WR, 2 issue check WR.
    reg [1:0]           wr_stage;
    reg [BANK_BITS-1:0] txn_bank_r;
    reg [ROW_BITS-1:0]  txn_row_r;
    reg [COL_BITS-1:0]  txn_col_r;
    reg [DATA_WIDTH-1:0] txn_data_r;
    reg [ECC_WIDTH-1:0] txn_check_r;

    // response register
    reg                 rsp_valid_r;
    reg [DATA_WIDTH-1:0] rsp_data_r;
    reg [TAG_WIDTH-1:0] rsp_tag_r;
    reg                 rsp_corr_r;
    reg                 rsp_uncorr_r;

    reg [31:0] corr_count_r;
    reg [31:0] uncorr_count_r;

    // scheduler output
    reg                 sched_valid;
    reg [2:0]           sched_type;
    reg [BANK_BITS-1:0] sched_bank;
    reg [ROW_BITS-1:0]  sched_row;
    reg [COL_BITS-1:0]  sched_col;
    reg [IDX_W-1:0]     sched_req_idx;
    reg [1:0]           sched_aux;
    reg [DATA_WIDTH-1:0] sched_wdata;
    reg                 free_found;
    reg [IDX_W-1:0]     free_idx;

    always_comb begin : g_sched
        integer i;
        integer j;
        integer b;
        integer write_count;
        reg blocked;
        reg drain_mode;
        reg read_hit_valid;
        reg read_miss_valid;
        reg write_hit_valid;
        reg write_miss_valid;
        reg [IDX_W-1:0] read_hit_idx;
        reg [IDX_W-1:0] read_miss_idx;
        reg [IDX_W-1:0] write_hit_idx;
        reg [IDX_W-1:0] write_miss_idx;
        reg [31:0] read_hit_seq;
        reg [31:0] read_miss_seq;
        reg [31:0] write_hit_seq;
        reg [31:0] write_miss_seq;
        reg sel_read_valid;
        reg sel_write_valid;
        reg [IDX_W-1:0] sel_read_idx;
        reg [IDX_W-1:0] sel_write_idx;
        reg pick_valid;
        reg pick_write;
        reg pick_partial;
        reg [IDX_W-1:0] pick_idx;
        reg [BANK_BITS-1:0] pick_bank;
        reg [ROW_BITS-1:0]  pick_row;
        reg [COL_BITS-1:0]  pick_col;
        reg ref_bank_found;
        reg [BANK_BITS-1:0] ref_bank;
        reg pre_ok;
        reg ref_ok;
        reg [DATA_WIDTH-1:0] check_wr_data;

        blocked = 1'b0;
        drain_mode = 1'b0;
        read_hit_valid = 1'b0;
        read_miss_valid = 1'b0;
        write_hit_valid = 1'b0;
        write_miss_valid = 1'b0;
        read_hit_idx = '0;
        read_miss_idx = '0;
        write_hit_idx = '0;
        write_miss_idx = '0;
        read_hit_seq = 32'hffffffff;
        read_miss_seq = 32'hffffffff;
        write_hit_seq = 32'hffffffff;
        write_miss_seq = 32'hffffffff;
        sel_read_valid = 1'b0;
        sel_write_valid = 1'b0;
        sel_read_idx = '0;
        sel_write_idx = '0;
        pick_valid = 1'b0;
        pick_write = 1'b0;
        pick_partial = 1'b0;
        pick_idx = '0;
        pick_bank = '0;
        pick_row = '0;
        pick_col = '0;
        ref_bank_found = 1'b0;
        ref_bank = '0;
        pre_ok = 1'b0;
        ref_ok = 1'b0;
        sched_valid = 1'b0;
        sched_type = CMD_NOP;
        sched_bank = '0;
        sched_row = '0;
        sched_col = '0;
        sched_req_idx = '0;
        sched_aux = AK_QUEUE;
        sched_wdata = '0;

        free_found = 1'b0;
        free_idx = '0;
        write_count = 0;
        for (i = 0; i < REQ_DEPTH; i = i + 1) begin
            if (!q_valid[i] && !free_found) begin
                free_found = 1'b1;
                free_idx = IDX_W'(i);
            end
            if (q_valid[i] && q_write[i]) begin
                write_count = write_count + 1;
            end
        end

        for (i = 0; i < REQ_DEPTH; i = i + 1) begin
            if (q_valid[i]) begin
                blocked = 1'b0;
                for (j = 0; j < REQ_DEPTH; j = j + 1) begin
                    if (q_valid[j] && (q_seq[j] < q_seq[i])
                        && (q_bank[j] == q_bank[i])
                        && (q_row[j] == q_row[i])
                        && (q_col[j] == q_col[i])) begin
                        blocked = 1'b1;
                    end
                end
                if (!blocked) begin
                    if (q_write[i]) begin
                        if (bank_open[q_bank[i]] && (bank_row[q_bank[i]] == q_row[i])) begin
                            if (!write_hit_valid || (q_seq[i] < write_hit_seq)) begin
                                write_hit_valid = 1'b1;
                                write_hit_idx = IDX_W'(i);
                                write_hit_seq = q_seq[i];
                            end
                        end else if (!write_miss_valid || (q_seq[i] < write_miss_seq)) begin
                            write_miss_valid = 1'b1;
                            write_miss_idx = IDX_W'(i);
                            write_miss_seq = q_seq[i];
                        end
                    end else begin
                        if (bank_open[q_bank[i]] && (bank_row[q_bank[i]] == q_row[i])) begin
                            if (!read_hit_valid || (q_seq[i] < read_hit_seq)) begin
                                read_hit_valid = 1'b1;
                                read_hit_idx = IDX_W'(i);
                                read_hit_seq = q_seq[i];
                            end
                        end else if (!read_miss_valid || (q_seq[i] < read_miss_seq)) begin
                            read_miss_valid = 1'b1;
                            read_miss_idx = IDX_W'(i);
                            read_miss_seq = q_seq[i];
                        end
                    end
                end
            end
        end

        sel_read_valid = read_hit_valid || read_miss_valid;
        sel_read_idx = read_hit_valid ? read_hit_idx : read_miss_idx;
        sel_write_valid = write_hit_valid || write_miss_valid;
        sel_write_idx = write_hit_valid ? write_hit_idx : write_miss_idx;

        drain_mode = (write_count >= WRITE_DRAIN_THRESHOLD) || !sel_read_valid;

        if (drain_mode && sel_write_valid) begin
            pick_valid = 1'b1;
            pick_write = 1'b1;
            pick_idx = sel_write_idx;
        end else if (sel_read_valid) begin
            pick_valid = 1'b1;
            pick_write = 1'b0;
            pick_idx = sel_read_idx;
        end else if (sel_write_valid) begin
            pick_valid = 1'b1;
            pick_write = 1'b1;
            pick_idx = sel_write_idx;
        end

        pick_bank = q_bank[pick_idx];
        pick_row = q_row[pick_idx];
        pick_col = q_col[pick_idx];
        pick_partial = (q_byteen[pick_idx] != {BLOCK_BYTES{1'b1}});

        check_wr_data = {{(DATA_WIDTH-ECC_WIDTH){1'b0}}, txn_check_r}
                        << (txn_col_r * WORD_WIDTH);

        if (state == ST_INIT && !cmd_valid_r) begin
            sched_valid = 1'b1;
            sched_type = CMD_REF;
        end else if (state == ST_RUN && !cmd_valid_r) begin
            if (rd_stage == 3'd3) begin
                // Issue the check-block read for a data block read or RMW read.
                if (bank_open[rd_bank_r] && (bank_row[rd_bank_r] == rd_row_r)
                    && act_valid[rd_bank_r]
                    && (cyc - act_time[rd_bank_r] >= T_RCD)
                    && (!last_wr_valid || (cyc - last_wr_time >= T_WTR))
                    && (rd_is_rmw_r || !rsp_valid_r)) begin
                    sched_valid = 1'b1;
                    sched_type = CMD_RD;
                    sched_bank = rd_bank_r;
                    sched_row = rd_row_r;
                    sched_col = COL_BITS'(CHECK_COL);
                    sched_aux = AK_RD_CHECK;
                end
            end else if (wr_stage == 2'd1) begin
                // RMW merged data block write.
                if (bank_open[txn_bank_r] && (bank_row[txn_bank_r] == txn_row_r)
                    && act_valid[txn_bank_r]
                    && (cyc - act_time[txn_bank_r] >= T_RCD)
                    && (!last_rd_valid || (cyc - last_rd_time >= T_RTW))) begin
                    sched_valid = 1'b1;
                    sched_type = CMD_WR;
                    sched_bank = txn_bank_r;
                    sched_row = txn_row_r;
                    sched_col = txn_col_r;
                    sched_aux = AK_TXN_DATA_WR;
                    sched_wdata = txn_data_r;
                end
            end else if (wr_stage == 2'd2) begin
                // Update the check-byte entry in the reserved check column.
                if (bank_open[txn_bank_r] && (bank_row[txn_bank_r] == txn_row_r)
                    && act_valid[txn_bank_r]
                    && (cyc - act_time[txn_bank_r] >= T_RCD)
                    && (!last_rd_valid || (cyc - last_rd_time >= T_RTW))) begin
                    sched_valid = 1'b1;
                    sched_type = CMD_WR;
                    sched_bank = txn_bank_r;
                    sched_row = txn_row_r;
                    sched_col = COL_BITS'(CHECK_COL);
                    sched_aux = AK_WR_CHECK;
                    sched_wdata = check_wr_data;
                end
            end else if ((rd_stage == 3'd0) && (wr_stage == 2'd0)) begin
                if (refresh_pending) begin
                    ref_bank_found = 1'b0;
                    ref_bank = '0;
                    for (b = 0; b < NUM_BANKS; b = b + 1) begin
                        if (bank_open[b] && !ref_bank_found) begin
                            ref_bank_found = 1'b1;
                            ref_bank = BANK_BITS'(b);
                        end
                    end
                    if (ref_bank_found) begin
                        if (act_valid[ref_bank] && (cyc - act_time[ref_bank] >= T_RAS)
                            && (!wr_bank_valid[ref_bank] || (cyc - wr_bank_time[ref_bank] >= T_WR))) begin
                            sched_valid = 1'b1;
                            sched_type = CMD_PRE;
                            sched_bank = ref_bank;
                        end
                    end else begin
                        pre_ok = 1'b1;
                        for (b = 0; b < NUM_BANKS; b = b + 1) begin
                            if (pre_valid[b] && (cyc - pre_time[b] < T_RP)) begin
                                pre_ok = 1'b0;
                            end
                        end
                        ref_ok = !last_ref_valid || (cyc - last_ref_time >= T_RFC);
                        if (pre_ok && ref_ok) begin
                            sched_valid = 1'b1;
                            sched_type = CMD_REF;
                        end
                    end
                end else if (pick_valid) begin
                    if (bank_open[pick_bank]) begin
                        if (bank_row[pick_bank] == pick_row) begin
                            if (pick_write) begin
                                if (pick_partial) begin
                                    if (!rsp_valid_r && act_valid[pick_bank]
                                        && (cyc - act_time[pick_bank] >= T_RCD)
                                        && (!last_wr_valid || (cyc - last_wr_time >= T_WTR))) begin
                                        sched_valid = 1'b1;
                                        sched_type = CMD_RD;
                                        sched_bank = pick_bank;
                                        sched_row = pick_row;
                                        sched_col = pick_col;
                                        sched_req_idx = pick_idx;
                                        sched_aux = AK_QUEUE;
                                    end
                                end else begin
                                    if (act_valid[pick_bank] && (cyc - act_time[pick_bank] >= T_RCD)
                                        && (!last_rd_valid || (cyc - last_rd_time >= T_RTW))) begin
                                        sched_valid = 1'b1;
                                        sched_type = CMD_WR;
                                        sched_bank = pick_bank;
                                        sched_row = pick_row;
                                        sched_col = pick_col;
                                        sched_req_idx = pick_idx;
                                        sched_aux = AK_QUEUE;
                                        sched_wdata = q_wdata[pick_idx];
                                    end
                                end
                            end else begin
                                if (!rsp_valid_r && act_valid[pick_bank]
                                    && (cyc - act_time[pick_bank] >= T_RCD)
                                    && (!last_wr_valid || (cyc - last_wr_time >= T_WTR))) begin
                                    sched_valid = 1'b1;
                                    sched_type = CMD_RD;
                                    sched_bank = pick_bank;
                                    sched_row = pick_row;
                                    sched_col = pick_col;
                                    sched_req_idx = pick_idx;
                                    sched_aux = AK_QUEUE;
                                end
                            end
                        end else begin
                            if (act_valid[pick_bank] && (cyc - act_time[pick_bank] >= T_RAS)
                                && (!wr_bank_valid[pick_bank] || (cyc - wr_bank_time[pick_bank] >= T_WR))) begin
                                sched_valid = 1'b1;
                                sched_type = CMD_PRE;
                                sched_bank = pick_bank;
                            end
                        end
                    end else begin
                        if ((!pre_valid[pick_bank] || (cyc - pre_time[pick_bank] >= T_RP))
                            && (!last_ref_valid || (cyc - last_ref_time >= T_RFC))) begin
                            sched_valid = 1'b1;
                            sched_type = CMD_ACT;
                            sched_bank = pick_bank;
                            sched_row = pick_row;
                        end
                    end
                end
            end
        end
    end

    // Check bytes are selected from the reserved check-block entry for the
    // active data column.
    wire [ECC_WIDTH-1:0] rd_check_entry =
        rd_check_block_r[rd_col_r * WORD_WIDTH +: ECC_WIDTH];
    wire [DATA_WIDTH-1:0] dec_cor_data;

    reg [DATA_WIDTH-1:0] merged_data;
    always_comb begin : g_merge
        integer bi;
        for (bi = 0; bi < BLOCK_BYTES; bi = bi + 1) begin
            if (rd_byteen_r[bi]) begin
                merged_data[bi*8 +: 8] = rd_wdata_r[bi*8 +: 8];
            end else begin
                merged_data[bi*8 +: 8] = dec_cor_data[bi*8 +: 8];
            end
        end
    end

    wire [DATA_WIDTH-1:0] enc_data = ((rd_stage == 3'd4) && rd_is_rmw_r)
                                     ? merged_data : sched_wdata;
    wire [ECC_WIDTH-1:0]  enc_check;
    wire [ECC_WIDTH-1:0]  dec_syndrome;
    wire [NUM_WORDS-1:0]  dec_corr_vec;
    wire [NUM_WORDS-1:0]  dec_uncorr_vec;

    genvar gw;
    generate
        for (gw = 0; gw < NUM_WORDS; gw = gw + 1) begin : g_ecc_word
            VX_ecc_secded #(
                .DATAW (WORD_WIDTH)
            ) ecc_secded (
                .data_in       (enc_data[gw*WORD_WIDTH +: WORD_WIDTH]),
                .check_out     (enc_check[gw*WORD_ECC +: WORD_ECC]),
                .dec_data      (rd_block_r[gw*WORD_WIDTH +: WORD_WIDTH]),
                .dec_check     (rd_check_entry[gw*WORD_ECC +: WORD_ECC]),
                .cor_data      (dec_cor_data[gw*WORD_WIDTH +: WORD_WIDTH]),
                .syndrome      (dec_syndrome[gw*WORD_ECC +: WORD_ECC]),
                .correctable   (dec_corr_vec[gw]),
                .uncorrectable (dec_uncorr_vec[gw])
            );
        end
    endgenerate
    `UNUSED_VAR (dec_syndrome)

    wire dec_any_corr = |dec_corr_vec;
    wire dec_any_uncorr = |dec_uncorr_vec;

    assign train_req = (state == ST_TRAIN);
    assign enabled = (state == ST_RUN);

    assign req_ready = (state == ST_RUN) && free_found;
    assign rsp_valid = rsp_valid_r;
    assign rsp_rdata = rsp_data_r;
    assign rsp_tag = rsp_tag_r;
    assign rsp_ecc_corrected = rsp_corr_r;
    assign rsp_ecc_uncorrected = rsp_uncorr_r;

    assign cmd_valid = cmd_valid_r;
    assign cmd_type = cmd_type_r;
    assign cmd_bank = cmd_bank_r;
    assign cmd_row = cmd_row_r;
    assign cmd_col = cmd_col_r;

    assign wr_valid = wr_valid_r;
    assign wr_data = wr_data_r;
    assign wr_be = wr_be_r;

    assign rd_ready = (rd_stage == 3'd1) || (rd_stage == 3'd2);

    assign ecc_corrected_count = corr_count_r;
    assign ecc_uncorrected_count = uncorr_count_r;

    wire cmd_fire = cmd_valid_r && cmd_ready
        && ((cmd_type_r != CMD_WR) || (wr_valid_r && wr_ready));

    wire [BLOCK_BYTES-1:0] check_wr_be =
        ({{(BLOCK_BYTES-8){1'b0}}, 8'hff} << (txn_col_r * 8));

    always_ff @(posedge clk) begin : g_seq
        if (reset) begin
            state <= ST_TRAIN;
            cyc <= 32'd0;
            q_valid <= '0;
            q_write <= '0;
            seq_next <= 32'd0;
            bank_open <= '0;
            act_valid <= '0;
            pre_valid <= '0;
            wr_bank_valid <= '0;
            last_rd_valid <= 1'b0;
            last_rd_time <= 32'd0;
            last_wr_valid <= 1'b0;
            last_wr_time <= 32'd0;
            last_ref_valid <= 1'b0;
            last_ref_time <= 32'd0;
            refresh_pending <= 1'b0;
            cmd_valid_r <= 1'b0;
            cmd_type_r <= CMD_NOP;
            cmd_bank_r <= '0;
            cmd_row_r <= '0;
            cmd_col_r <= '0;
            cmd_req_idx <= '0;
            cmd_aux_r <= AK_QUEUE;
            wr_valid_r <= 1'b0;
            wr_data_r <= '0;
            wr_be_r <= '0;
            wr_check_r <= '0;
            rd_stage <= 3'd0;
            rd_bank_r <= '0;
            rd_row_r <= '0;
            rd_col_r <= '0;
            rd_tag_r <= '0;
            rd_is_rmw_r <= 1'b0;
            rd_wdata_r <= '0;
            rd_byteen_r <= '0;
            rd_block_r <= '0;
            rd_check_block_r <= '0;
            wr_stage <= 2'd0;
            txn_bank_r <= '0;
            txn_row_r <= '0;
            txn_col_r <= '0;
            txn_data_r <= '0;
            txn_check_r <= '0;
            rsp_valid_r <= 1'b0;
            rsp_data_r <= '0;
            rsp_tag_r <= '0;
            rsp_corr_r <= 1'b0;
            rsp_uncorr_r <= 1'b0;
            corr_count_r <= 32'd0;
            uncorr_count_r <= 32'd0;
            for (integer i = 0; i < REQ_DEPTH; i = i + 1) begin
                q_bank[i] <= '0;
                q_row[i] <= '0;
                q_col[i] <= '0;
                q_wdata[i] <= '0;
                q_byteen[i] <= '0;
                q_tag[i] <= '0;
                q_seq[i] <= 32'd0;
            end
            for (integer b = 0; b < NUM_BANKS; b = b + 1) begin
                bank_row[b] <= '0;
                act_time[b] <= 32'd0;
                pre_time[b] <= 32'd0;
                wr_bank_time[b] <= 32'd0;
            end
        end else begin
            cyc <= cyc + 32'd1;

            if (refresh_req && (state == ST_RUN)) begin
                refresh_pending <= 1'b1;
            end

            if (rsp_valid_r && rsp_ready) begin
                rsp_valid_r <= 1'b0;
            end

            // Read response pipeline: first data block, then check block,
            // then decode/merge.
            if (rd_stage == 3'd4) begin
                if (dec_any_corr) begin
                    corr_count_r <= corr_count_r + 32'd1;
                end
                if (dec_any_uncorr) begin
                    uncorr_count_r <= uncorr_count_r + 32'd1;
                end
                if (rd_is_rmw_r) begin
                    txn_bank_r <= rd_bank_r;
                    txn_row_r <= rd_row_r;
                    txn_col_r <= rd_col_r;
                    txn_data_r <= merged_data;
                    txn_check_r <= enc_check;
                    wr_stage <= 2'd1;
                end else begin
                    rsp_valid_r <= 1'b1;
                    rsp_data_r <= dec_cor_data;
                    rsp_tag_r <= rd_tag_r;
                    rsp_corr_r <= dec_any_corr;
                    rsp_uncorr_r <= dec_any_uncorr;
                end
                rd_stage <= 3'd0;
            end else if (rd_ready && rd_valid) begin
                if (rd_stage == 3'd1) begin
                    rd_block_r <= rd_data;
                    rd_stage <= 3'd3;
                end else if (rd_stage == 3'd2) begin
                    rd_check_block_r <= rd_data;
                    rd_stage <= 3'd4;
                end
            end

            if (cmd_fire) begin
                cmd_valid_r <= 1'b0;
                wr_valid_r <= 1'b0;
                case (cmd_type_r)
                    CMD_ACT: begin
                        bank_open[cmd_bank_r] <= 1'b1;
                        bank_row[cmd_bank_r] <= cmd_row_r;
                        act_valid[cmd_bank_r] <= 1'b1;
                        act_time[cmd_bank_r] <= cyc;
                    end
                    CMD_PRE: begin
                        bank_open[cmd_bank_r] <= 1'b0;
                        pre_valid[cmd_bank_r] <= 1'b1;
                        pre_time[cmd_bank_r] <= cyc;
                    end
                    CMD_RD: begin
                        last_rd_valid <= 1'b1;
                        last_rd_time <= cyc;
                        if (cmd_aux_r == AK_RD_CHECK) begin
                            rd_stage <= 3'd2;
                        end else begin
                            q_valid[cmd_req_idx] <= 1'b0;
                            rd_is_rmw_r <= q_write[cmd_req_idx];
                            rd_bank_r <= cmd_bank_r;
                            rd_row_r <= cmd_row_r;
                            rd_col_r <= cmd_col_r;
                            rd_tag_r <= q_tag[cmd_req_idx];
                            rd_wdata_r <= q_wdata[cmd_req_idx];
                            rd_byteen_r <= q_byteen[cmd_req_idx];
                            rd_stage <= 3'd1;
                        end
                    end
                    CMD_WR: begin
                        last_wr_valid <= 1'b1;
                        last_wr_time <= cyc;
                        wr_bank_valid[cmd_bank_r] <= 1'b1;
                        wr_bank_time[cmd_bank_r] <= cyc;
                        if (cmd_aux_r == AK_WR_CHECK) begin
                            wr_stage <= 2'd0;
                        end else if (cmd_aux_r == AK_TXN_DATA_WR) begin
                            wr_stage <= 2'd2;
                        end else begin
                            q_valid[cmd_req_idx] <= 1'b0;
                            txn_bank_r <= cmd_bank_r;
                            txn_row_r <= cmd_row_r;
                            txn_col_r <= cmd_col_r;
                            txn_check_r <= wr_check_r;
                            wr_stage <= 2'd2;
                        end
                    end
                    CMD_REF: begin
                        last_ref_valid <= 1'b1;
                        last_ref_time <= cyc;
                        if (state == ST_INIT) begin
                            state <= ST_RUN;
                        end else begin
                            refresh_pending <= 1'b0;
                        end
                    end
                    default: begin
                    end
                endcase
            end

            if (state == ST_TRAIN && train_done) begin
                state <= ST_INIT;
            end

            if (req_valid && req_ready) begin
                q_valid[free_idx] <= 1'b1;
                q_write[free_idx] <= req_write;
                q_bank[free_idx] <= req_addr[COL_BITS +: BANK_BITS];
                q_col[free_idx] <= req_addr[COL_BITS-1:0];
                q_row[free_idx] <= req_addr[COL_BITS+BANK_BITS +: ROW_BITS];
                q_wdata[free_idx] <= req_wdata;
                q_byteen[free_idx] <= req_byteen;
                q_tag[free_idx] <= req_tag;
                q_seq[free_idx] <= seq_next;
                seq_next <= seq_next + 32'd1;
            end

            if (!cmd_valid_r && sched_valid) begin
                cmd_valid_r <= 1'b1;
                cmd_type_r <= sched_type;
                cmd_bank_r <= sched_bank;
                cmd_row_r <= sched_row;
                cmd_col_r <= sched_col;
                cmd_req_idx <= sched_req_idx;
                cmd_aux_r <= sched_aux;
                wr_valid_r <= (sched_type == CMD_WR);
                wr_data_r <= sched_wdata;
                if (sched_type == CMD_WR) begin
                    if (sched_aux == AK_WR_CHECK) begin
                        wr_be_r <= check_wr_be;
                    end else begin
                        wr_be_r <= {BLOCK_BYTES{1'b1}};
                    end
                end else begin
                    wr_be_r <= '0;
                end
                wr_check_r <= enc_check;
            end
        end
    end
endmodule
