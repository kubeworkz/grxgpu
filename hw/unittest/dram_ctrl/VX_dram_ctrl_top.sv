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

module VX_dram_ctrl_top #(
`ifdef VX_CFG_PLATFORM_MEMORY_DRAM_TIMING_LPDDR5_6400
    parameter COL_BITS             = 4,
    parameter BANK_BITS            = 4,
    parameter BANKS_PER_GROUP_BITS = 2,
    parameter ROW_BITS             = 16,
`else
    parameter COL_BITS             = 4,
    parameter BANK_BITS            = 2,
    parameter BANKS_PER_GROUP_BITS = 2,
    parameter ROW_BITS             = 8,
`endif
    parameter ADDR_WIDTH           = COL_BITS + BANK_BITS + ROW_BITS,
    parameter DATA_WIDTH           = 512,
    parameter ECC_WIDTH            = 64,
    parameter BYTE_EN_WIDTH        = DATA_WIDTH / 8,
    parameter TAG_WIDTH            = 4,
    parameter REQ_DEPTH            = 8,
    parameter WRITE_DRAIN_THRESHOLD = 4,
    parameter [31:0] T_RCD         = `VX_DRAM_T_RCD,
    parameter [31:0] T_RAS         = `VX_DRAM_T_RAS,
    parameter [31:0] T_RP          = `VX_DRAM_T_RP,
    parameter [31:0] T_RPAB        = `VX_DRAM_T_RPAB,
    parameter [31:0] T_RC          = `VX_DRAM_T_RC,
    parameter [31:0] T_RFC         = `VX_DRAM_T_RFC,
    parameter [31:0] T_WR          = `VX_DRAM_T_WR,
    parameter [31:0] T_RTP         = `VX_DRAM_T_RTP,
    parameter [31:0] T_CCD_S       = `VX_DRAM_T_CCD_S,
    parameter [31:0] T_CCD_L       = `VX_DRAM_T_CCD_L,
    parameter [31:0] T_WTR_S       = `VX_DRAM_T_WTR_S,
    parameter [31:0] T_WTR_L       = `VX_DRAM_T_WTR_L,
    parameter [31:0] T_RTW_S       = `VX_DRAM_T_RTW_S,
    parameter [31:0] T_RTW_L       = `VX_DRAM_T_RTW_L,
    parameter [31:0] T_RRD_S       = `VX_DRAM_T_RRD_S,
    parameter [31:0] T_RRD_L       = `VX_DRAM_T_RRD_L,
    parameter [31:0] T_FAW         = `VX_DRAM_T_FAW,
    parameter REFRESH_ENABLE       = `VX_DRAM_REFRESH_TIMER_ENABLE,
    parameter [31:0] T_REFI        = `VX_DRAM_T_REFI,
    parameter ECC_ENABLE           = `VX_DRAM_ECC_ENABLE,
    parameter ECC_INJECT_ENABLE    = 1
) (
    input  wire                     clk,
    input  wire                     reset,

    input  wire                     req_valid,
    output wire                     req_ready,
    input  wire                     req_write,
    input  wire [ADDR_WIDTH-1:0]    req_addr,
    input  wire [DATA_WIDTH-1:0]    req_wdata,
    input  wire [BYTE_EN_WIDTH-1:0] req_byteen,
    input  wire [TAG_WIDTH-1:0]     req_tag,

    output wire                     rsp_valid,
    input  wire                     rsp_ready,
    output wire [DATA_WIDTH-1:0]    rsp_rdata,
    output wire [TAG_WIDTH-1:0]     rsp_tag,
    output wire                     rsp_ecc_corrected,
    output wire                     rsp_ecc_uncorrected,

    input  wire                     refresh_req,
    output wire                     refresh_pending,
    output wire                     refresh_active,

    input  wire                     ecc_inject_valid,
    input  wire [2:0]               ecc_inject_word,
    input  wire [6:0]               ecc_inject_lane,
    input  wire                     ecc_inject_double,
    input  wire                     ecc_fault_clear,

    input  wire                     fault_ignore_wr_ready,

    output wire                     phy_train_req,
    input  wire                     phy_train_done,

    output wire                     phy_cmd_valid,
    input  wire                     phy_cmd_ready,
    output wire [2:0]               phy_cmd_type,
    output wire [BANK_BITS-1:0]     phy_cmd_bank,
    output wire [ROW_BITS-1:0]      phy_cmd_row,
    output wire [COL_BITS-1:0]      phy_cmd_col,

    output wire                     phy_wr_valid,
    input  wire                     phy_wr_ready,
    output wire [DATA_WIDTH-1:0]    phy_wr_data,
    output wire [BYTE_EN_WIDTH-1:0] phy_wr_be,

    input  wire                     phy_rd_valid,
    output wire                     phy_rd_ready,
    input  wire [DATA_WIDTH-1:0]    phy_rd_data,

    output wire                     dut_ready,
    output wire [31:0]              ecc_corrected_count,
    output wire [31:0]              ecc_uncorrected_count,
    output wire                     ecc_fault_sticky,
    output wire                     ecc_fault_uncorrected,
    output wire [7:0]               ecc_last_syndrome
);
    wire                    ctrl_train_req;
    wire                    ctrl_train_done;
    wire                    timer_refresh_req;
    wire                    ctrl_refresh_req = refresh_req | timer_refresh_req;

    wire                    ctrl_cmd_valid;
    wire                    ctrl_cmd_ready;
    wire [2:0]              ctrl_cmd_type;
    wire [BANK_BITS-1:0]    ctrl_cmd_bank;
    wire [ROW_BITS-1:0]     ctrl_cmd_row;
    wire [COL_BITS-1:0]     ctrl_cmd_col;

    wire                    ctrl_wr_valid;
    wire                    ctrl_wr_ready;
    wire [DATA_WIDTH-1:0]   ctrl_wr_data;
    wire [BYTE_EN_WIDTH-1:0] ctrl_wr_be;

    wire                    ctrl_cmd_ready_eff = fault_ignore_wr_ready
        ? phy_cmd_ready : ctrl_cmd_ready;
    wire                    ctrl_wr_ready_eff = fault_ignore_wr_ready
        ? 1'b1 : ctrl_wr_ready;

    wire                    ctrl_rd_valid;
    wire                    ctrl_rd_ready;
    wire [DATA_WIDTH-1:0]   ctrl_rd_data;

    VX_dram_refresh_timer #(
        .ENABLE (REFRESH_ENABLE),
        .T_REFI (T_REFI)
    ) refresh_timer (
        .clk         (clk),
        .reset       (reset),
        .ready       (dut_ready),
        .refresh_req (timer_refresh_req)
    );

    VX_dram_ctrl #(
        .COL_BITS              (COL_BITS),
        .BANK_BITS             (BANK_BITS),
        .BANKS_PER_GROUP_BITS  (BANKS_PER_GROUP_BITS),
        .ROW_BITS              (ROW_BITS),
        .ADDR_WIDTH            (ADDR_WIDTH),
        .DATA_WIDTH            (DATA_WIDTH),
        .ECC_WIDTH             (ECC_WIDTH),
        .TAG_WIDTH             (TAG_WIDTH),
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
        .req_valid             (req_valid),
        .req_ready             (req_ready),
        .req_write             (req_write),
        .req_addr              (req_addr),
        .req_wdata             (req_wdata),
        .req_byteen            (req_byteen),
        .req_tag               (req_tag),
        .rsp_valid             (rsp_valid),
        .rsp_ready             (rsp_ready),
        .rsp_rdata             (rsp_rdata),
        .rsp_tag               (rsp_tag),
        .rsp_ecc_corrected     (rsp_ecc_corrected),
        .rsp_ecc_uncorrected   (rsp_ecc_uncorrected),
        .refresh_req           (ctrl_refresh_req),
        .refresh_pending       (refresh_pending),
        .refresh_active        (refresh_active),
        .ecc_inject_valid      (ecc_inject_valid),
        .ecc_inject_word       (ecc_inject_word),
        .ecc_inject_lane       (ecc_inject_lane),
        .ecc_inject_double     (ecc_inject_double),
        .ecc_fault_clear       (ecc_fault_clear),
        .train_req             (ctrl_train_req),
        .train_done            (ctrl_train_done),
        .cmd_valid             (ctrl_cmd_valid),
        .cmd_ready             (ctrl_cmd_ready_eff),
        .cmd_type              (ctrl_cmd_type),
        .cmd_bank              (ctrl_cmd_bank),
        .cmd_row               (ctrl_cmd_row),
        .cmd_col               (ctrl_cmd_col),
        .wr_valid              (ctrl_wr_valid),
        .wr_ready              (ctrl_wr_ready_eff),
        .wr_data               (ctrl_wr_data),
        .wr_be                 (ctrl_wr_be),
        .rd_valid              (ctrl_rd_valid),
        .rd_ready              (ctrl_rd_ready),
        .rd_data               (ctrl_rd_data),
        .enabled               (dut_ready),
        .ecc_corrected_count   (ecc_corrected_count),
        .ecc_uncorrected_count (ecc_uncorrected_count),
        .ecc_fault_sticky      (ecc_fault_sticky),
        .ecc_fault_uncorrected (ecc_fault_uncorrected),
        .ecc_last_syndrome     (ecc_last_syndrome)
    );

    VX_dram_phy_wrapper #(
        .COL_BITS      (COL_BITS),
        .BANK_BITS     (BANK_BITS),
        .ROW_BITS      (ROW_BITS),
        .DATA_WIDTH    (DATA_WIDTH),
        .BYTE_EN_WIDTH (BYTE_EN_WIDTH)
    ) phy_wrapper (
        .ctrl_train_req   (ctrl_train_req),
        .ctrl_train_done  (ctrl_train_done),
        .ctrl_cmd_valid   (ctrl_cmd_valid),
        .ctrl_cmd_ready   (ctrl_cmd_ready),
        .ctrl_cmd_type    (ctrl_cmd_type),
        .ctrl_cmd_bank    (ctrl_cmd_bank),
        .ctrl_cmd_row     (ctrl_cmd_row),
        .ctrl_cmd_col     (ctrl_cmd_col),
        .ctrl_wr_valid    (ctrl_wr_valid),
        .ctrl_wr_ready    (ctrl_wr_ready),
        .ctrl_wr_data     (ctrl_wr_data),
        .ctrl_wr_be       (ctrl_wr_be),
        .ctrl_rd_valid    (ctrl_rd_valid),
        .ctrl_rd_ready    (ctrl_rd_ready),
        .ctrl_rd_data     (ctrl_rd_data),
        .phy_train_req    (phy_train_req),
        .phy_train_done   (phy_train_done),
        .phy_cmd_valid    (phy_cmd_valid),
        .phy_cmd_ready    (phy_cmd_ready),
        .phy_cmd_type     (phy_cmd_type),
        .phy_cmd_bank     (phy_cmd_bank),
        .phy_cmd_row      (phy_cmd_row),
        .phy_cmd_col      (phy_cmd_col),
        .phy_wr_valid     (phy_wr_valid),
        .phy_wr_ready     (phy_wr_ready),
        .phy_wr_data      (phy_wr_data),
        .phy_wr_be        (phy_wr_be),
        .phy_rd_valid     (phy_rd_valid),
        .phy_rd_ready     (phy_rd_ready),
        .phy_rd_data      (phy_rd_data)
    );
endmodule
