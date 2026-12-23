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
// refresh, training/init sequence and inline SECDED check bits.
module VX_dram_ctrl #(
    parameter COL_BITS             = 4,
    parameter BANK_BITS            = 2,
    parameter ROW_BITS             = 8,
    parameter ADDR_WIDTH           = COL_BITS + BANK_BITS + ROW_BITS,
    parameter DATA_WIDTH           = 64,
    parameter ECC_WIDTH            = 8,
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
    output wire [ECC_WIDTH-1:0]     wr_ecc,

    input  wire                     rd_valid,
    output wire                     rd_ready,
    input  wire [DATA_WIDTH-1:0]    rd_data,
    input  wire [ECC_WIDTH-1:0]     rd_ecc,

    // status
    output wire                     enabled,
    output wire [31:0]              ecc_corrected_count,
    output wire [31:0]              ecc_uncorrected_count
);
    localparam NUM_BANKS = 1 << BANK_BITS;
    localparam IDX_W     = (REQ_DEPTH > 1) ? $clog2(REQ_DEPTH) : 1;

    localparam [2:0] CMD_NOP = 3'd0;
    localparam [2:0] CMD_ACT = 3'd1;
    localparam [2:0] CMD_PRE = 3'd2;
    localparam [2:0] CMD_RD  = 3'd3;
    localparam [2:0] CMD_WR  = 3'd4;
    localparam [2:0] CMD_REF = 3'd5;

    localparam [1:0] ST_TRAIN = 2'd0;
    localparam [1:0] ST_INIT  = 2'd1;
    localparam [1:0] ST_RUN   = 2'd2;

    `STATIC_ASSERT((DATA_WIDTH == 64 && ECC_WIDTH == 8) ||
                   (DATA_WIDTH == 32 && ECC_WIDTH == 7),
                   ("unsupported ECC geometry"))

    reg [1:0]  state;
    reg [31:0] cyc;

    // request queue
    reg [REQ_DEPTH-1:0] q_valid;
    reg [REQ_DEPTH-1:0] q_write;
    reg [BANK_BITS-1:0] q_bank  [0:REQ_DEPTH-1];
    reg [ROW_BITS-1:0]  q_row   [0:REQ_DEPTH-1];
    reg [COL_BITS-1:0]  q_col   [0:REQ_DEPTH-1];
    reg [DATA_WIDTH-1:0] q_wdata [0:REQ_DEPTH-1];
    reg [TAG_WIDTH-1:0] q_tag   [0:REQ_DEPTH-1];
    reg [31:0]          q_seq   [0:REQ_DEPTH-1];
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
    reg                 wr_valid_r;
    reg [DATA_WIDTH-1:0] wr_data_r;
    reg [ECC_WIDTH-1:0] wr_ecc_r;

    // read wait and response register
    reg                 waiting_read;
    reg [TAG_WIDTH-1:0] read_tag;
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
        reg [IDX_W-1:0] pick_idx;
        reg [BANK_BITS-1:0] pick_bank;
        reg [ROW_BITS-1:0]  pick_row;
        reg [COL_BITS-1:0]  pick_col;
        reg ref_bank_found;
        reg [BANK_BITS-1:0] ref_bank;
        reg pre_ok;
        reg ref_ok;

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

        if (state == ST_INIT && !cmd_valid_r) begin
            sched_valid = 1'b1;
            sched_type = CMD_REF;
        end else if (state == ST_RUN && !cmd_valid_r && !waiting_read) begin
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
                            if (act_valid[pick_bank] && (cyc - act_time[pick_bank] >= T_RCD)
                                && (!last_rd_valid || (cyc - last_rd_time >= T_RTW))) begin
                                sched_valid = 1'b1;
                                sched_type = CMD_WR;
                                sched_bank = pick_bank;
                                sched_row = pick_row;
                                sched_col = pick_col;
                                sched_req_idx = pick_idx;
                                sched_wdata = q_wdata[pick_idx];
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

    wire [DATA_WIDTH-1:0] enc_data = sched_wdata;
    wire [ECC_WIDTH-1:0]  enc_check;
    wire [DATA_WIDTH-1:0] dec_cor_data;
    wire [ECC_WIDTH-1:0]  dec_syndrome;
    wire                  dec_correctable;
    wire                  dec_uncorrectable;

    VX_ecc_secded #(
        .DATAW (DATA_WIDTH)
    ) ecc_secded (
        .data_in       (enc_data),
        .check_out     (enc_check),
        .dec_data      (rd_data),
        .dec_check     (rd_ecc),
        .cor_data      (dec_cor_data),
        .syndrome      (dec_syndrome),
        .correctable   (dec_correctable),
        .uncorrectable (dec_uncorrectable)
    );
    `UNUSED_VAR (dec_syndrome)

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
    assign wr_ecc = wr_ecc_r;

    assign rd_ready = waiting_read;

    assign ecc_corrected_count = corr_count_r;
    assign ecc_uncorrected_count = uncorr_count_r;

    wire cmd_fire = cmd_valid_r && cmd_ready
        && ((cmd_type_r != CMD_WR) || (wr_valid_r && wr_ready));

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
            wr_valid_r <= 1'b0;
            wr_data_r <= '0;
            wr_ecc_r <= '0;
            waiting_read <= 1'b0;
            read_tag <= '0;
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

            if (waiting_read && rd_valid) begin
                rsp_valid_r <= 1'b1;
                rsp_data_r <= dec_cor_data;
                rsp_tag_r <= read_tag;
                rsp_corr_r <= dec_correctable;
                rsp_uncorr_r <= dec_uncorrectable;
                waiting_read <= 1'b0;
                if (dec_correctable) begin
                    corr_count_r <= corr_count_r + 32'd1;
                end
                if (dec_uncorrectable) begin
                    uncorr_count_r <= uncorr_count_r + 32'd1;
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
                        q_valid[cmd_req_idx] <= 1'b0;
                        waiting_read <= 1'b1;
                        read_tag <= q_tag[cmd_req_idx];
                        last_rd_valid <= 1'b1;
                        last_rd_time <= cyc;
                    end
                    CMD_WR: begin
                        q_valid[cmd_req_idx] <= 1'b0;
                        last_wr_valid <= 1'b1;
                        last_wr_time <= cyc;
                        wr_bank_valid[cmd_bank_r] <= 1'b1;
                        wr_bank_time[cmd_bank_r] <= cyc;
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
                wr_valid_r <= (sched_type == CMD_WR);
                wr_data_r <= sched_wdata;
                wr_ecc_r <= enc_check;
            end
        end
    end
endmodule
