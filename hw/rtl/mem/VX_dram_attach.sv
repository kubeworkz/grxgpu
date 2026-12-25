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

// Attaches one or more DRAM controllers to the top-level memory port. Requests
// inside the selected DRAM window are interleaved by low block address bits
// across NUM_CHANNELS controllers; requests outside the window pass through to
// the external memory port unchanged. Each channel keeps independent timing,
// refresh and ECC state. The per-channel PHY boundary is flattened into packed
// vectors so NUM_CHANNELS==1 keeps the original scalar port widths.
module VX_dram_attach import VX_gpu_pkg::*; #(
    parameter NUM_PORTS      = 1,
    parameter NUM_CHANNELS   = VX_DRAM_CHANNELS,
    parameter DATA_SIZE      = 64,
    parameter TAG_WIDTH      = VX_MEM_TAG_WIDTH,
    parameter COL_BITS       = VX_DRAM_COL_BITS,
    parameter BANK_BITS      = VX_DRAM_BANK_BITS,
    parameter BANKS_PER_GROUP_BITS = $clog2(VX_DRAM_BANKS_PER_GROUP),
    parameter ROW_BITS       = VX_DRAM_ROW_BITS,
    parameter ADDR_WIDTH     = VX_DRAM_ADDR_WIDTH,
    parameter DATA_WIDTH     = DATA_SIZE * 8,
    parameter ECC_WIDTH      = 64,
    parameter REQ_DEPTH      = 8,
    parameter WRITE_DRAIN_THRESHOLD = 4,
    parameter [31:0] T_RCD   = VX_DRAM_T_RCD,
    parameter [31:0] T_RAS   = VX_DRAM_T_RAS,
    parameter [31:0] T_RP    = VX_DRAM_T_RP,
    parameter [31:0] T_RPAB  = VX_DRAM_T_RPAB,
    parameter [31:0] T_RC    = VX_DRAM_T_RC,
    parameter [31:0] T_RFC   = VX_DRAM_T_RFC,
    parameter [31:0] T_WR    = VX_DRAM_T_WR,
    parameter [31:0] T_RTP   = VX_DRAM_T_RTP,
    parameter [31:0] T_CCD_S = VX_DRAM_T_CCD_S,
    parameter [31:0] T_CCD_L = VX_DRAM_T_CCD_L,
    parameter [31:0] T_WTR_S = VX_DRAM_T_WTR_S,
    parameter [31:0] T_WTR_L = VX_DRAM_T_WTR_L,
    parameter [31:0] T_RTW_S = VX_DRAM_T_RTW_S,
    parameter [31:0] T_RTW_L = VX_DRAM_T_RTW_L,
    parameter [31:0] T_RRD_S = VX_DRAM_T_RRD_S,
    parameter [31:0] T_RRD_L = VX_DRAM_T_RRD_L,
    parameter [31:0] T_FAW   = VX_DRAM_T_FAW,
    parameter ECC_ENABLE     = VX_DRAM_ECC_ENABLE,
    parameter ECC_INJECT_ENABLE = 0,
    parameter SIM_CHANNEL_TAG_FAULT_ENABLE = 0
) (
    input  wire                     clk,
    input  wire                     reset,

    VX_mem_bus_if.slave  mem_if [NUM_PORTS],
    VX_mem_bus_if.master ext_if [NUM_PORTS],

    input  wire [NUM_CHANNELS-1:0]              refresh_req,
    output wire [NUM_CHANNELS-1:0]              refresh_pending,
    output wire [NUM_CHANNELS-1:0]              refresh_active,

    input  wire [NUM_CHANNELS-1:0]              ecc_inject_valid,
    input  wire [NUM_CHANNELS*3-1:0]            ecc_inject_word,
    input  wire [NUM_CHANNELS*7-1:0]            ecc_inject_lane,
    input  wire [NUM_CHANNELS-1:0]              ecc_inject_double,
    input  wire [NUM_CHANNELS-1:0]              ecc_fault_clear,
    input  wire                                 fault_corrupt_channel_tag,

    output wire [NUM_CHANNELS-1:0]              train_req,
    input  wire [NUM_CHANNELS-1:0]              train_done,

    output wire [NUM_CHANNELS-1:0]              cmd_valid,
    input  wire [NUM_CHANNELS-1:0]              cmd_ready,
    output wire [NUM_CHANNELS*3-1:0]            cmd_type,
    output wire [NUM_CHANNELS*BANK_BITS-1:0]    cmd_bank,
    output wire [NUM_CHANNELS*ROW_BITS-1:0]     cmd_row,
    output wire [NUM_CHANNELS*COL_BITS-1:0]     cmd_col,

    output wire [NUM_CHANNELS-1:0]              wr_valid,
    input  wire [NUM_CHANNELS-1:0]              wr_ready,
    output wire [NUM_CHANNELS*DATA_WIDTH-1:0]   wr_data,
    output wire [NUM_CHANNELS*(DATA_WIDTH/8)-1:0] wr_be,

    input  wire [NUM_CHANNELS-1:0]              rd_valid,
    output wire [NUM_CHANNELS-1:0]              rd_ready,
    input  wire [NUM_CHANNELS*DATA_WIDTH-1:0]   rd_data,

    output wire [NUM_CHANNELS-1:0]              enabled,
    output wire [NUM_CHANNELS*32-1:0]           ecc_corrected_count,
    output wire [NUM_CHANNELS*32-1:0]           ecc_uncorrected_count,
    output wire [NUM_CHANNELS-1:0]              ecc_fault_sticky,
    output wire [NUM_CHANNELS-1:0]              ecc_fault_uncorrected,
    output wire [NUM_CHANNELS*8-1:0]            ecc_last_syndrome
);
    localparam BUS_ADDR_WIDTH = `VX_CFG_MEM_ADDR_WIDTH - `CLOG2(DATA_SIZE);
    localparam PORT_BITS      = (NUM_PORTS > 1) ? $clog2(NUM_PORTS) : 1;
    localparam DATA_COLS      = VX_DRAM_DATA_COLS;
    localparam DATA_COL_BITS  = VX_DRAM_DATA_COL_BITS;
    localparam PHYS_ADDR_WIDTH = COL_BITS + BANK_BITS + ROW_BITS;
    localparam CHANNEL_SHIFT  = (NUM_CHANNELS > 1) ? $clog2(NUM_CHANNELS) : 0;
    localparam CHANNEL_BITS   = (NUM_CHANNELS > 1) ? $clog2(NUM_CHANNELS) : 1;
    localparam CHANNEL_ADDR_WIDTH = ADDR_WIDTH;
    localparam CTRL_TAG_WIDTH = TAG_WIDTH + PORT_BITS + CHANNEL_BITS;
    localparam WINDOW_ADDR_WIDTH = CHANNEL_ADDR_WIDTH + CHANNEL_SHIFT;
    localparam WINDOW_BASE_BLK = VX_DRAM_WINDOW_BASE_ADDR >> `CLOG2(DATA_SIZE);
    localparam WINDOW_BLOCKS   = 1 << WINDOW_ADDR_WIDTH;

    `STATIC_ASSERT(DATA_SIZE == 64, ("DRAM attach requires the 64 B memory bus"))
    `STATIC_ASSERT((1 << BANK_BITS) == (VX_DRAM_BANK_GROUPS * VX_DRAM_BANKS_PER_GROUP),
                   ("DRAM bank geometry must match the part"))
    `STATIC_ASSERT((1 << DATA_COL_BITS) == DATA_COLS,
                   ("DRAM data column count must be a power of two"))
    `STATIC_ASSERT(COL_BITS > DATA_COL_BITS,
                   ("DRAM physical columns must hold the check column"))
    `STATIC_ASSERT((NUM_CHANNELS == 1) || (NUM_CHANNELS == 2) || (NUM_CHANNELS == 4),
                   ("DRAM channel count must be 1, 2 or 4"))
    `STATIC_ASSERT((1 << CHANNEL_SHIFT) == NUM_CHANNELS,
                   ("DRAM channel count must be a power of two"))
    `STATIC_ASSERT(WINDOW_ADDR_WIDTH == CHANNEL_ADDR_WIDTH + CHANNEL_SHIFT,
                   ("DRAM window width must equal channel address width plus channel bits"))
    `STATIC_ASSERT(CHANNEL_ADDR_WIDTH == (DATA_COL_BITS + BANK_BITS + ROW_BITS),
                   ("DRAM channel address must match the dense data geometry"))
    `STATIC_ASSERT(COL_BITS >= DATA_COL_BITS,
                   ("DRAM physical columns must hold the data columns"))

    function automatic [CHANNEL_BITS-1:0] channel_of(
        input [BUS_ADDR_WIDTH-1:0] block_idx
    );
        channel_of = CHANNEL_BITS'(block_idx & (NUM_CHANNELS - 1));
    endfunction

    wire                    req_valid [NUM_PORTS];
    wire                    req_rw [NUM_PORTS];
    wire [BUS_ADDR_WIDTH-1:0] req_addr [NUM_PORTS];
    wire [DATA_WIDTH-1:0]   req_data [NUM_PORTS];
    wire [DATA_SIZE-1:0]    req_byteen [NUM_PORTS];
    wire [TAG_WIDTH-1:0]    req_tag [NUM_PORTS];
    wire [NUM_PORTS-1:0]    req_in_window;
    wire [NUM_PORTS-1:0]    req_dram;
    wire [BUS_ADDR_WIDTH-1:0] req_offset_blocks [NUM_PORTS];

    for (genvar i = 0; i < NUM_PORTS; ++i) begin : g_port_input
        assign req_valid[i] = mem_if[i].req_valid;
        assign req_rw[i] = mem_if[i].req_data.rw;
        assign req_addr[i] = mem_if[i].req_data.addr;
        assign req_data[i] = mem_if[i].req_data.data;
        assign req_byteen[i] = mem_if[i].req_data.byteen;
        assign req_tag[i] = mem_if[i].req_data.tag;

        assign req_offset_blocks[i] = req_addr[i] - BUS_ADDR_WIDTH'(WINDOW_BASE_BLK);
        assign req_in_window[i] =
            (req_addr[i] >= BUS_ADDR_WIDTH'(WINDOW_BASE_BLK))
            && (req_addr[i] < BUS_ADDR_WIDTH'(WINDOW_BASE_BLK + WINDOW_BLOCKS));
        assign req_dram[i] = req_valid[i] && req_in_window[i];

        // Non-DRAM traffic uses the existing external memory port unchanged.
        assign ext_if[i].req_valid = req_valid[i] && !req_in_window[i];
        assign ext_if[i].req_data  = mem_if[i].req_data;
    end

    // Per-channel request arbitration. Each channel independently removes one
    // matching port request per cycle, so separate channels can issue together.
    reg ch_found [NUM_CHANNELS];
    reg [PORT_BITS-1:0] ch_sel [NUM_CHANNELS];
    reg [PORT_BITS-1:0] rr_req [NUM_CHANNELS];
    wire [NUM_CHANNELS-1:0] ctrl_req_ready;
    wire [NUM_CHANNELS-1:0] ctrl_req_valid;

    always @(*) begin
        for (int cc = 0; cc < NUM_CHANNELS; cc = cc + 1) begin
            ch_found[cc] = 1'b0;
            ch_sel[cc] = '0;
            for (int kk = 0; kk < NUM_PORTS; kk = kk + 1) begin
                if (!ch_found[cc] && (PORT_BITS'(kk) >= rr_req[cc]) && req_dram[kk]
                    && (channel_of(req_offset_blocks[kk]) == CHANNEL_BITS'(cc))) begin
                    ch_found[cc] = 1'b1;
                    ch_sel[cc] = PORT_BITS'(kk);
                end
            end
            for (int kk = 0; kk < NUM_PORTS; kk = kk + 1) begin
                if (!ch_found[cc] && (PORT_BITS'(kk) < rr_req[cc]) && req_dram[kk]
                    && (channel_of(req_offset_blocks[kk]) == CHANNEL_BITS'(cc))) begin
                    ch_found[cc] = 1'b1;
                    ch_sel[cc] = PORT_BITS'(kk);
                end
            end
        end
    end

    for (genvar cc = 0; cc < NUM_CHANNELS; ++cc) begin : g_req_valid
        assign ctrl_req_valid[cc] = ch_found[cc];
    end

    always @(posedge clk) begin
        if (reset) begin
            for (int cc = 0; cc < NUM_CHANNELS; cc = cc + 1) begin
                rr_req[cc] <= '0;
            end
        end else begin
            for (int cc = 0; cc < NUM_CHANNELS; cc = cc + 1) begin
                if (ctrl_req_valid[cc] && ctrl_req_ready[cc]) begin
                    rr_req[cc] <= (ch_sel[cc] == PORT_BITS'(NUM_PORTS - 1))
                        ? '0 : (ch_sel[cc] + PORT_BITS'(1));
                end
            end
        end
    end

    wire [DATA_WIDTH-1:0]     c_rsp_rdata [NUM_CHANNELS];
    wire [CTRL_TAG_WIDTH-1:0] c_rsp_tag_raw [NUM_CHANNELS];
    wire [CTRL_TAG_WIDTH-1:0] c_rsp_tag [NUM_CHANNELS];
    wire [NUM_CHANNELS-1:0]   c_rsp_valid;
    wire [PORT_BITS-1:0]      c_rsp_port [NUM_CHANNELS];
    wire [CHANNEL_BITS-1:0]   c_rsp_chan [NUM_CHANNELS];
    wire [TAG_WIDTH-1:0]      c_rsp_tag_orig [NUM_CHANNELS];

    for (genvar cc = 0; cc < NUM_CHANNELS; ++cc) begin : g_rsp_tag_fault
        assign c_rsp_tag[cc] =
            ((SIM_CHANNEL_TAG_FAULT_ENABLE != 0) && fault_corrupt_channel_tag)
                ? (c_rsp_tag_raw[cc] ^ (CTRL_TAG_WIDTH'(1) << (TAG_WIDTH + PORT_BITS)))
                : c_rsp_tag_raw[cc];
    end

    for (genvar cc = 0; cc < NUM_CHANNELS; ++cc) begin : g_response_fields
        assign c_rsp_port[cc] = c_rsp_tag[cc][TAG_WIDTH +: PORT_BITS];
        assign c_rsp_chan[cc] = c_rsp_tag[cc][TAG_WIDTH + PORT_BITS +: CHANNEL_BITS];
        assign c_rsp_tag_orig[cc] = c_rsp_tag[cc][TAG_WIDTH-1:0];
    end

    for (genvar cc = 0; cc < NUM_CHANNELS; ++cc) begin : g_rsp_tag_check
        `RUNTIME_ASSERT(!(c_rsp_valid[cc] && (c_rsp_chan[cc] != CHANNEL_BITS'(cc))),
                       ("DRAM channel %0d response tag channel mismatch", cc))
    end

    // Per-port response arbitration across channels. A channel holds its
    // response until its selected port accepts it.
    wire [NUM_PORTS-1:0] mem_rsp_ready_vec;
    reg rsp_found [NUM_PORTS];
    reg [CHANNEL_BITS-1:0] rsp_sel [NUM_PORTS];
    reg [CHANNEL_BITS-1:0] rr_rsp [NUM_PORTS];

    always @(*) begin
        for (int pp = 0; pp < NUM_PORTS; pp = pp + 1) begin
            rsp_found[pp] = 1'b0;
            rsp_sel[pp] = '0;
            for (int cc = 0; cc < NUM_CHANNELS; cc = cc + 1) begin
                if (!rsp_found[pp] && (CHANNEL_BITS'(cc) >= rr_rsp[pp])
                    && c_rsp_valid[cc] && (c_rsp_chan[cc] == CHANNEL_BITS'(cc))
                    && (c_rsp_port[cc] == PORT_BITS'(pp))) begin
                    rsp_found[pp] = 1'b1;
                    rsp_sel[pp] = CHANNEL_BITS'(cc);
                end
            end
            for (int cc = 0; cc < NUM_CHANNELS; cc = cc + 1) begin
                if (!rsp_found[pp] && (CHANNEL_BITS'(cc) < rr_rsp[pp])
                    && c_rsp_valid[cc] && (c_rsp_chan[cc] == CHANNEL_BITS'(cc))
                    && (c_rsp_port[cc] == PORT_BITS'(pp))) begin
                    rsp_found[pp] = 1'b1;
                    rsp_sel[pp] = CHANNEL_BITS'(cc);
                end
            end
        end
    end

    reg [NUM_CHANNELS-1:0] ctrl_rsp_ready_r;
    always @(*) begin
        ctrl_rsp_ready_r = '0;
        for (int pp = 0; pp < NUM_PORTS; pp = pp + 1) begin
            if (rsp_found[pp] && mem_rsp_ready_vec[pp]) begin
                ctrl_rsp_ready_r[rsp_sel[pp]] = 1'b1;
            end
        end
    end

    always @(posedge clk) begin
        if (reset) begin
            for (int pp = 0; pp < NUM_PORTS; pp = pp + 1) begin
                rr_rsp[pp] <= '0;
            end
        end else begin
            for (int pp = 0; pp < NUM_PORTS; pp = pp + 1) begin
                if (rsp_found[pp] && mem_rsp_ready_vec[pp]) begin
                    rr_rsp[pp] <= (rsp_sel[pp] == CHANNEL_BITS'(NUM_CHANNELS - 1))
                        ? '0 : (rsp_sel[pp] + CHANNEL_BITS'(1));
                end
            end
        end
    end

    for (genvar pp = 0; pp < NUM_PORTS; ++pp) begin : g_port_output
        wire dram_rsp_i = rsp_found[pp];
        assign mem_rsp_ready_vec[pp] = mem_if[pp].rsp_ready;
        assign mem_if[pp].rsp_valid = dram_rsp_i || ext_if[pp].rsp_valid;
        always @(*) begin
            if (dram_rsp_i) begin
                mem_if[pp].rsp_data.data = c_rsp_rdata[rsp_sel[pp]];
                mem_if[pp].rsp_data.tag  = c_rsp_tag_orig[rsp_sel[pp]];
            end else begin
                mem_if[pp].rsp_data = ext_if[pp].rsp_data;
            end
        end
        assign ext_if[pp].rsp_ready = mem_if[pp].rsp_ready && !dram_rsp_i;
        assign mem_if[pp].req_ready = req_in_window[pp]
            ? (ch_found[channel_of(req_offset_blocks[pp])]
               && (ch_sel[channel_of(req_offset_blocks[pp])] == PORT_BITS'(pp))
               && ctrl_req_ready[channel_of(req_offset_blocks[pp])])
            : ext_if[pp].req_ready;
    end

    for (genvar cc = 0; cc < NUM_CHANNELS; ++cc) begin : g_dram_ch
        wire [BUS_ADDR_WIDTH-1:0] sel_offset = req_offset_blocks[ch_sel[cc]];
        wire [ADDR_WIDTH-1:0] lin_req_addr = ADDR_WIDTH'(sel_offset >> CHANNEL_SHIFT);
        reg [PHYS_ADDR_WIDTH-1:0] ctrl_req_addr_r;

        always @(*) begin
            ctrl_req_addr_r = '0;
            if (ch_found[cc]) begin
                ctrl_req_addr_r[COL_BITS-1:0] = COL_BITS'(lin_req_addr[DATA_COL_BITS-1:0]);
                ctrl_req_addr_r[COL_BITS +: BANK_BITS] =
                    lin_req_addr[DATA_COL_BITS +: BANK_BITS];
                ctrl_req_addr_r[COL_BITS + BANK_BITS +: ROW_BITS] =
                    lin_req_addr[DATA_COL_BITS + BANK_BITS +: ROW_BITS];
            end
        end

        wire                    c_ctrl_req_ready;
        wire                    c_ctrl_rsp_valid;
        wire [2:0]              c_cmd_type;
        wire [BANK_BITS-1:0]    c_cmd_bank;
        wire [ROW_BITS-1:0]     c_cmd_row;
        wire [COL_BITS-1:0]     c_cmd_col;
        wire [DATA_WIDTH-1:0]   c_wr_data;
        wire [DATA_WIDTH/8-1:0] c_wr_be;
        wire                    c_rd_ready;
        wire [31:0]             c_ecc_corrected_count;
        wire [31:0]             c_ecc_uncorrected_count;
        wire                    c_ecc_fault_sticky;
        wire                    c_ecc_fault_uncorrected;
        wire [7:0]              c_ecc_last_syndrome;

        assign ctrl_req_ready[cc] = c_ctrl_req_ready;
        assign c_rsp_valid[cc] = c_ctrl_rsp_valid;

        VX_dram_ctrl #(
            .COL_BITS              (COL_BITS),
            .BANK_BITS             (BANK_BITS),
            .BANKS_PER_GROUP_BITS  (BANKS_PER_GROUP_BITS),
            .ROW_BITS              (ROW_BITS),
            .ADDR_WIDTH            (PHYS_ADDR_WIDTH),
            .DATA_WIDTH            (DATA_WIDTH),
            .ECC_WIDTH             (ECC_WIDTH),
            .TAG_WIDTH             (CTRL_TAG_WIDTH),
            .REQ_DEPTH             (REQ_DEPTH),
            .WRITE_DRAIN_THRESHOLD (WRITE_DRAIN_THRESHOLD),
            .T_RCD                 (T_RCD),
            .T_RAS                 (T_RAS),
            .T_RP                  (T_RP),
            .T_RPAB                (T_RPAB),
            .T_RC                  (T_RC),
            .T_RFC                 (T_RFC),
            .T_WR                  (T_WR),
            .T_RTP                 (T_RTP),
            .T_CCD_S               (T_CCD_S),
            .T_CCD_L               (T_CCD_L),
            .T_WTR_S               (T_WTR_S),
            .T_WTR_L               (T_WTR_L),
            .T_RTW_S               (T_RTW_S),
            .T_RTW_L               (T_RTW_L),
            .T_RRD_S               (T_RRD_S),
            .T_RRD_L               (T_RRD_L),
            .T_FAW                 (T_FAW),
            .ECC_ENABLE            (ECC_ENABLE),
            .ECC_INJECT_ENABLE     (ECC_INJECT_ENABLE)
        ) dram_ctrl (
            .clk                   (clk),
            .reset                 (reset),
            .req_valid             (ch_found[cc]),
            .req_ready             (c_ctrl_req_ready),
            .req_write             (req_rw[ch_sel[cc]]),
            .req_addr              (ctrl_req_addr_r),
            .req_wdata             (req_data[ch_sel[cc]]),
            .req_byteen            (req_byteen[ch_sel[cc]]),
            .req_tag               (CTRL_TAG_WIDTH'({CHANNEL_BITS'(cc), PORT_BITS'(ch_sel[cc]), req_tag[ch_sel[cc]]})),
            .rsp_valid             (c_ctrl_rsp_valid),
            .rsp_ready             (ctrl_rsp_ready_r[cc]),
            .rsp_rdata             (c_rsp_rdata[cc]),
            .rsp_tag               (c_rsp_tag_raw[cc]),
            `UNUSED_PIN(rsp_ecc_corrected),
            `UNUSED_PIN(rsp_ecc_uncorrected),
            .refresh_req           (refresh_req[cc]),
            .refresh_pending       (refresh_pending[cc]),
            .refresh_active        (refresh_active[cc]),
            .ecc_inject_valid      (ecc_inject_valid[cc]),
            .ecc_inject_word       (ecc_inject_word[cc*3 +: 3]),
            .ecc_inject_lane       (ecc_inject_lane[cc*7 +: 7]),
            .ecc_inject_double     (ecc_inject_double[cc]),
            .ecc_fault_clear       (ecc_fault_clear[cc]),
            .train_req             (train_req[cc]),
            .train_done            (train_done[cc]),
            .cmd_valid             (cmd_valid[cc]),
            .cmd_ready             (cmd_ready[cc]),
            .cmd_type              (c_cmd_type),
            .cmd_bank              (c_cmd_bank),
            .cmd_row               (c_cmd_row),
            .cmd_col               (c_cmd_col),
            .wr_valid              (wr_valid[cc]),
            .wr_ready              (wr_ready[cc]),
            .wr_data               (c_wr_data),
            .wr_be                 (c_wr_be),
            .rd_valid              (rd_valid[cc]),
            .rd_ready              (c_rd_ready),
            .rd_data               (rd_data[cc*DATA_WIDTH +: DATA_WIDTH]),
            .enabled               (enabled[cc]),
            .ecc_corrected_count   (c_ecc_corrected_count),
            .ecc_uncorrected_count (c_ecc_uncorrected_count),
            .ecc_fault_sticky      (c_ecc_fault_sticky),
            .ecc_fault_uncorrected (c_ecc_fault_uncorrected),
            .ecc_last_syndrome     (c_ecc_last_syndrome)
        );

        assign cmd_type[cc*3 +: 3] = c_cmd_type;
        assign cmd_bank[cc*BANK_BITS +: BANK_BITS] = c_cmd_bank;
        assign cmd_row[cc*ROW_BITS +: ROW_BITS] = c_cmd_row;
        assign cmd_col[cc*COL_BITS +: COL_BITS] = c_cmd_col;
        assign wr_data[cc*DATA_WIDTH +: DATA_WIDTH] = c_wr_data;
        assign wr_be[cc*(DATA_WIDTH/8) +: (DATA_WIDTH/8)] = c_wr_be;
        assign rd_ready[cc] = c_rd_ready;
        assign ecc_corrected_count[cc*32 +: 32] = c_ecc_corrected_count;
        assign ecc_uncorrected_count[cc*32 +: 32] = c_ecc_uncorrected_count;
        assign ecc_fault_sticky[cc] = c_ecc_fault_sticky;
        assign ecc_fault_uncorrected[cc] = c_ecc_fault_uncorrected;
        assign ecc_last_syndrome[cc*8 +: 8] = c_ecc_last_syndrome;
    end
endmodule
