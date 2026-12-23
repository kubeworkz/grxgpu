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

    input  wire                     refresh_req,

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
    output wire [ECC_WIDTH-1:0]     phy_wr_ecc,

    input  wire                     phy_rd_valid,
    output wire                     phy_rd_ready,
    input  wire [DATA_WIDTH-1:0]    phy_rd_data,
    input  wire [ECC_WIDTH-1:0]     phy_rd_ecc,

    output wire                     dut_ready,
    output wire [31:0]              ecc_corrected_count,
    output wire [31:0]              ecc_uncorrected_count
);
    wire                    ctrl_train_req;
    wire                    ctrl_train_done;

    wire                    ctrl_cmd_valid;
    wire                    ctrl_cmd_ready;
    wire [2:0]              ctrl_cmd_type;
    wire [BANK_BITS-1:0]    ctrl_cmd_bank;
    wire [ROW_BITS-1:0]     ctrl_cmd_row;
    wire [COL_BITS-1:0]     ctrl_cmd_col;

    wire                    ctrl_wr_valid;
    wire                    ctrl_wr_ready;
    wire [DATA_WIDTH-1:0]   ctrl_wr_data;
    wire [ECC_WIDTH-1:0]    ctrl_wr_ecc;

    wire                    ctrl_cmd_ready_eff = fault_ignore_wr_ready
        ? phy_cmd_ready : ctrl_cmd_ready;
    wire                    ctrl_wr_ready_eff = fault_ignore_wr_ready
        ? 1'b1 : ctrl_wr_ready;

    wire                    ctrl_rd_valid;
    wire                    ctrl_rd_ready;
    wire [DATA_WIDTH-1:0]   ctrl_rd_data;
    wire [ECC_WIDTH-1:0]    ctrl_rd_ecc;

    VX_dram_ctrl #(
        .COL_BITS              (COL_BITS),
        .BANK_BITS             (BANK_BITS),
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
        .T_RFC                 (T_RFC),
        .T_WR                  (T_WR),
        .T_WTR                 (T_WTR),
        .T_RTW                 (T_RTW)
    ) dram_ctrl (
        .clk                   (clk),
        .reset                 (reset),
        .req_valid             (req_valid),
        .req_ready             (req_ready),
        .req_write             (req_write),
        .req_addr              (req_addr),
        .req_wdata             (req_wdata),
        .req_tag               (req_tag),
        .rsp_valid             (rsp_valid),
        .rsp_ready             (rsp_ready),
        .rsp_rdata             (rsp_rdata),
        .rsp_tag               (rsp_tag),
        .rsp_ecc_corrected     (rsp_ecc_corrected),
        .rsp_ecc_uncorrected   (rsp_ecc_uncorrected),
        .refresh_req           (refresh_req),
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
        .wr_ecc                (ctrl_wr_ecc),
        .rd_valid              (ctrl_rd_valid),
        .rd_ready              (ctrl_rd_ready),
        .rd_data               (ctrl_rd_data),
        .rd_ecc                (ctrl_rd_ecc),
        .enabled               (dut_ready),
        .ecc_corrected_count   (ecc_corrected_count),
        .ecc_uncorrected_count (ecc_uncorrected_count)
    );

    VX_dram_phy_wrapper #(
        .COL_BITS   (COL_BITS),
        .BANK_BITS  (BANK_BITS),
        .ROW_BITS   (ROW_BITS),
        .DATA_WIDTH (DATA_WIDTH),
        .ECC_WIDTH  (ECC_WIDTH)
    ) phy_wrapper (
        .clk              (clk),
        .reset            (reset),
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
        .ctrl_wr_ecc      (ctrl_wr_ecc),
        .ctrl_rd_valid    (ctrl_rd_valid),
        .ctrl_rd_ready    (ctrl_rd_ready),
        .ctrl_rd_data     (ctrl_rd_data),
        .ctrl_rd_ecc      (ctrl_rd_ecc),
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
        .phy_wr_ecc       (phy_wr_ecc),
        .phy_rd_valid     (phy_rd_valid),
        .phy_rd_ready     (phy_rd_ready),
        .phy_rd_data      (phy_rd_data),
        .phy_rd_ecc       (phy_rd_ecc)
    );
endmodule
