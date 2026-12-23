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

// Our side of the PHY boundary. The supplier PHY owns training and the DRAM
// pin timing; this wrapper carries the command and data streams and the
// training handshake across the boundary.
module VX_dram_phy_wrapper #(
    parameter COL_BITS   = 4,
    parameter BANK_BITS  = 2,
    parameter ROW_BITS   = 8,
    parameter DATA_WIDTH = 64,
    parameter ECC_WIDTH  = 8
) (
    input  wire                    clk,
    input  wire                    reset,

    // controller side
    input  wire                    ctrl_train_req,
    output wire                    ctrl_train_done,

    input  wire                    ctrl_cmd_valid,
    output wire                    ctrl_cmd_ready,
    input  wire [2:0]              ctrl_cmd_type,
    input  wire [BANK_BITS-1:0]    ctrl_cmd_bank,
    input  wire [ROW_BITS-1:0]     ctrl_cmd_row,
    input  wire [COL_BITS-1:0]     ctrl_cmd_col,

    input  wire                    ctrl_wr_valid,
    output wire                    ctrl_wr_ready,
    input  wire [DATA_WIDTH-1:0]   ctrl_wr_data,
    input  wire [ECC_WIDTH-1:0]    ctrl_wr_ecc,

    output wire                    ctrl_rd_valid,
    input  wire                    ctrl_rd_ready,
    output wire [DATA_WIDTH-1:0]   ctrl_rd_data,
    output wire [ECC_WIDTH-1:0]    ctrl_rd_ecc,

    // PHY side (DRAM behavioural model)
    output wire                    phy_train_req,
    input  wire                    phy_train_done,

    output wire                    phy_cmd_valid,
    input  wire                    phy_cmd_ready,
    output wire [2:0]              phy_cmd_type,
    output wire [BANK_BITS-1:0]    phy_cmd_bank,
    output wire [ROW_BITS-1:0]     phy_cmd_row,
    output wire [COL_BITS-1:0]     phy_cmd_col,

    output wire                    phy_wr_valid,
    input  wire                    phy_wr_ready,
    output wire [DATA_WIDTH-1:0]   phy_wr_data,
    output wire [ECC_WIDTH-1:0]    phy_wr_ecc,

    input  wire                    phy_rd_valid,
    output wire                    phy_rd_ready,
    input  wire [DATA_WIDTH-1:0]   phy_rd_data,
    input  wire [ECC_WIDTH-1:0]    phy_rd_ecc
);
    `UNUSED_VAR ({clk, reset})

    assign phy_train_req    = ctrl_train_req;
    assign ctrl_train_done  = phy_train_done;

    localparam [2:0] CMD_WR = 3'd4;

    assign phy_cmd_valid    = ctrl_cmd_valid;
    assign ctrl_cmd_ready   = phy_cmd_ready
        && ((ctrl_cmd_type != CMD_WR) || phy_wr_ready);
    assign phy_cmd_type     = ctrl_cmd_type;
    assign phy_cmd_bank     = ctrl_cmd_bank;
    assign phy_cmd_row      = ctrl_cmd_row;
    assign phy_cmd_col      = ctrl_cmd_col;

    assign phy_wr_valid     = ctrl_wr_valid;
    assign ctrl_wr_ready    = phy_wr_ready;
    assign phy_wr_data      = ctrl_wr_data;
    assign phy_wr_ecc       = ctrl_wr_ecc;

    assign ctrl_rd_valid    = phy_rd_valid;
    assign phy_rd_ready     = ctrl_rd_ready;
    assign ctrl_rd_data     = phy_rd_data;
    assign ctrl_rd_ecc      = phy_rd_ecc;
endmodule
