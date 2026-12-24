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

// Attaches the DRAM controller to the top-level memory port. Requests inside
// the DRAM window go to the single controller instance; requests outside the
// window pass through to the external memory port unchanged, so the test-SRAM
// path keeps its address, data, byte enables and tags. The controller bank
// count comes from the selected part's bank-group and per-group bank geometry.
module VX_dram_attach import VX_gpu_pkg::*; #(
    parameter NUM_PORTS      = 1,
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
    parameter ECC_INJECT_ENABLE = 0
) (
    input  wire                     clk,
    input  wire                     reset,

    VX_mem_bus_if.slave  mem_if [NUM_PORTS],
    VX_mem_bus_if.master ext_if [NUM_PORTS],

    input  wire                     refresh_req,
    output wire                     refresh_pending,
    output wire                     refresh_active,

    input  wire                     ecc_inject_valid,
    input  wire [2:0]               ecc_inject_word,
    input  wire [6:0]               ecc_inject_lane,
    input  wire                     ecc_inject_double,
    input  wire                     ecc_fault_clear,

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

    output wire                     enabled,
    output wire [31:0]              ecc_corrected_count,
    output wire [31:0]              ecc_uncorrected_count,
    output wire                     ecc_fault_sticky,
    output wire                     ecc_fault_uncorrected,
    output wire [7:0]               ecc_last_syndrome
);
    localparam BUS_ADDR_WIDTH = `VX_CFG_MEM_ADDR_WIDTH - `CLOG2(DATA_SIZE);
    localparam PORT_BITS      = (NUM_PORTS > 1) ? $clog2(NUM_PORTS) : 1;
    localparam CTRL_TAG_WIDTH = TAG_WIDTH + PORT_BITS;
    localparam DATA_COLS      = VX_DRAM_DATA_COLS;
    localparam DATA_COL_BITS  = VX_DRAM_DATA_COL_BITS;
    localparam PHYS_ADDR_WIDTH = COL_BITS + BANK_BITS + ROW_BITS;
    localparam WINDOW_BASE_BLK = VX_DRAM_WINDOW_BASE_ADDR >> `CLOG2(DATA_SIZE);
    localparam WINDOW_BLOCKS   = 1 << ADDR_WIDTH;

    `STATIC_ASSERT(DATA_SIZE == 64, ("DRAM attach requires the 64 B memory bus"))
    `STATIC_ASSERT((1 << BANK_BITS) == (VX_DRAM_BANK_GROUPS * VX_DRAM_BANKS_PER_GROUP),
                   ("DRAM bank geometry must match the part"))
    `STATIC_ASSERT((1 << DATA_COL_BITS) == DATA_COLS,
                   ("DRAM data column count must be a power of two"))
    `STATIC_ASSERT(COL_BITS > DATA_COL_BITS,
                   ("DRAM physical columns must hold the check column"))

    wire                    req_valid [NUM_PORTS];
    wire                    req_rw [NUM_PORTS];
    wire [BUS_ADDR_WIDTH-1:0] req_addr [NUM_PORTS];
    wire [DATA_WIDTH-1:0]   req_data [NUM_PORTS];
    wire [DATA_SIZE-1:0]    req_byteen [NUM_PORTS];
    wire [TAG_WIDTH-1:0]    req_tag [NUM_PORTS];
    wire [NUM_PORTS-1:0]    req_in_window;
    wire [NUM_PORTS-1:0]    req_dram;
    wire [NUM_PORTS-1:0]    dram_rsp_ready;

    for (genvar i = 0; i < NUM_PORTS; ++i) begin : g_port
        assign req_valid[i] = mem_if[i].req_valid;
        assign req_rw[i] = mem_if[i].req_data.rw;
        assign req_addr[i] = mem_if[i].req_data.addr;
        assign req_data[i] = mem_if[i].req_data.data;
        assign req_byteen[i] = mem_if[i].req_data.byteen;
        assign req_tag[i] = mem_if[i].req_data.tag;

        assign req_in_window[i] =
            (req_addr[i] >= BUS_ADDR_WIDTH'(WINDOW_BASE_BLK))
            && (req_addr[i] < BUS_ADDR_WIDTH'(WINDOW_BASE_BLK + WINDOW_BLOCKS));
        assign req_dram[i] = req_valid[i] && req_in_window[i];

        // Non-DRAM traffic uses the existing external memory port unchanged.
        assign ext_if[i].req_valid = req_valid[i] && !req_in_window[i];
        assign ext_if[i].req_data  = mem_if[i].req_data;

        assign mem_if[i].req_ready = req_in_window[i]
            ? (found && (sel == PORT_BITS'(i)) && ctrl_req_ready)
            : ext_if[i].req_ready;

        wire dram_rsp_i = ctrl_rsp_valid && (rsp_port == PORT_BITS'(i));
        assign mem_if[i].rsp_valid = dram_rsp_i || ext_if[i].rsp_valid;
        always @(*) begin
            if (dram_rsp_i) begin
                mem_if[i].rsp_data.data = ctrl_rsp_rdata;
                mem_if[i].rsp_data.tag  = rsp_tag_orig;
            end else begin
                mem_if[i].rsp_data = ext_if[i].rsp_data;
            end
        end
        assign ext_if[i].rsp_ready = mem_if[i].rsp_ready && !dram_rsp_i;
        assign dram_rsp_ready[i] = dram_rsp_i && mem_if[i].rsp_ready;
    end

    // One controller request per cycle, rotating across memory ports.
    reg found;
    reg [PORT_BITS-1:0] sel;
    reg [PORT_BITS-1:0] rr;
    integer k;

    always @(*) begin
        found = 1'b0;
        sel = '0;
        for (k = 0; k < NUM_PORTS; k = k + 1) begin
            if (!found && (PORT_BITS'(k) >= rr) && req_dram[k]) begin
                sel = PORT_BITS'(k);
                found = 1'b1;
            end
        end
        for (k = 0; k < NUM_PORTS; k = k + 1) begin
            if (!found && (PORT_BITS'(k) < rr) && req_dram[k]) begin
                sel = PORT_BITS'(k);
                found = 1'b1;
            end
        end
    end

    always @(posedge clk) begin
        if (reset) begin
            rr <= '0;
        end else if (ctrl_req_valid_r && ctrl_req_ready) begin
            rr <= (sel == PORT_BITS'(NUM_PORTS - 1)) ? '0 : (sel + PORT_BITS'(1));
        end
    end

    reg                    ctrl_req_valid_r;
    reg                    ctrl_req_write_r;
    reg [PHYS_ADDR_WIDTH-1:0] ctrl_req_addr_r;
    reg [DATA_WIDTH-1:0]   ctrl_req_wdata_r;
    reg [DATA_SIZE-1:0]    ctrl_req_byteen_r;
    reg [CTRL_TAG_WIDTH-1:0] ctrl_req_tag_r;

    always @(*) begin
        ctrl_req_valid_r  = 1'b0;
        ctrl_req_write_r  = 1'b0;
        ctrl_req_wdata_r  = '0;
        ctrl_req_byteen_r = '0;
        ctrl_req_tag_r    = '0;
        if (found) begin
            ctrl_req_valid_r  = 1'b1;
            ctrl_req_write_r  = req_rw[sel];
            ctrl_req_wdata_r  = req_data[sel];
            ctrl_req_byteen_r = req_byteen[sel];
            ctrl_req_tag_r    = CTRL_TAG_WIDTH'({PORT_BITS'(sel), req_tag[sel]});
        end
    end

    wire [ADDR_WIDTH-1:0] lin_req_addr = ADDR_WIDTH'(req_addr[sel]
                                         - BUS_ADDR_WIDTH'(WINDOW_BASE_BLK));

    always @(*) begin
        ctrl_req_addr_r = '0;
        if (found) begin
            ctrl_req_addr_r[COL_BITS-1:0] = COL_BITS'(lin_req_addr[DATA_COL_BITS-1:0]);
            ctrl_req_addr_r[COL_BITS +: BANK_BITS] =
                lin_req_addr[DATA_COL_BITS +: BANK_BITS];
            ctrl_req_addr_r[COL_BITS + BANK_BITS +: ROW_BITS] =
                lin_req_addr[DATA_COL_BITS + BANK_BITS +: ROW_BITS];
        end
    end

    wire                    ctrl_req_ready;
    wire                    ctrl_rsp_valid;
    wire                    ctrl_rsp_ready = |dram_rsp_ready;
    wire [DATA_WIDTH-1:0]   ctrl_rsp_rdata;
    wire [CTRL_TAG_WIDTH-1:0] ctrl_rsp_tag;
    wire [PORT_BITS-1:0]    rsp_port = ctrl_rsp_tag[TAG_WIDTH +: PORT_BITS];
    wire [TAG_WIDTH-1:0]    rsp_tag_orig = ctrl_rsp_tag[TAG_WIDTH-1:0];

    wire                    ctrl_rsp_ecc_corrected;
    wire                    ctrl_rsp_ecc_uncorrected;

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
        .req_valid             (ctrl_req_valid_r),
        .req_ready             (ctrl_req_ready),
        .req_write             (ctrl_req_write_r),
        .req_addr              (ctrl_req_addr_r),
        .req_wdata             (ctrl_req_wdata_r),
        .req_byteen            (ctrl_req_byteen_r),
        .req_tag               (ctrl_req_tag_r),
        .rsp_valid             (ctrl_rsp_valid),
        .rsp_ready             (ctrl_rsp_ready),
        .rsp_rdata             (ctrl_rsp_rdata),
        .rsp_tag               (ctrl_rsp_tag),
        .rsp_ecc_corrected     (ctrl_rsp_ecc_corrected),
        .rsp_ecc_uncorrected   (ctrl_rsp_ecc_uncorrected),
        .refresh_req           (refresh_req),
        .refresh_pending       (refresh_pending),
        .refresh_active        (refresh_active),
        .ecc_inject_valid      (ecc_inject_valid),
        .ecc_inject_word       (ecc_inject_word),
        .ecc_inject_lane       (ecc_inject_lane),
        .ecc_inject_double     (ecc_inject_double),
        .ecc_fault_clear       (ecc_fault_clear),
        .train_req             (train_req),
        .train_done            (train_done),
        .cmd_valid             (cmd_valid),
        .cmd_ready             (cmd_ready),
        .cmd_type              (cmd_type),
        .cmd_bank              (cmd_bank),
        .cmd_row               (cmd_row),
        .cmd_col               (cmd_col),
        .wr_valid              (wr_valid),
        .wr_ready              (wr_ready),
        .wr_data               (wr_data),
        .wr_be                 (wr_be),
        .rd_valid              (rd_valid),
        .rd_ready              (rd_ready),
        .rd_data               (rd_data),
        .enabled               (enabled),
        .ecc_corrected_count   (ecc_corrected_count),
        .ecc_uncorrected_count (ecc_uncorrected_count),
        .ecc_fault_sticky      (ecc_fault_sticky),
        .ecc_fault_uncorrected (ecc_fault_uncorrected),
        .ecc_last_syndrome     (ecc_last_syndrome)
    );

    `UNUSED_VAR (ctrl_rsp_ecc_corrected)
    `UNUSED_VAR (ctrl_rsp_ecc_uncorrected)
endmodule
