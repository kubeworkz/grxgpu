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

// Four-channel bench wrapper for VX_dram_attach. It keeps the flattened memory
// ports used by the C++ harness and exposes packed per-channel PHY and ECC
// status vectors so per-channel isolation can be checked directly.
module VX_dram_attach_4ch_top import VX_gpu_pkg::*; #(
    parameter DATA_SIZE  = 64,
    parameter TAG_WIDTH  = 8,
    parameter ADDR_WIDTH = `VX_CFG_MEM_ADDR_WIDTH - `CLOG2(DATA_SIZE),
    parameter DATA_WIDTH = DATA_SIZE * 8,
    parameter ATTR_WIDTH = MEM_ATTR_WIDTH,
    parameter ECC_INJECT_ENABLE = 1
) (
    input  wire                     clk,
    input  wire                     reset,

    input  wire                     p0_req_valid,
    input  wire                     p0_req_rw,
    input  wire [ADDR_WIDTH-1:0]    p0_req_addr,
    input  wire [DATA_WIDTH-1:0]    p0_req_data,
    input  wire [DATA_SIZE-1:0]     p0_req_byteen,
    input  wire [TAG_WIDTH-1:0]     p0_req_tag,
    input  wire [ATTR_WIDTH-1:0]    p0_req_attr,
    output wire                     p0_req_ready,
    output wire                     p0_rsp_valid,
    input  wire                     p0_rsp_ready,
    output wire [DATA_WIDTH-1:0]    p0_rsp_data,
    output wire [TAG_WIDTH-1:0]     p0_rsp_tag,

    input  wire                     p1_req_valid,
    input  wire                     p1_req_rw,
    input  wire [ADDR_WIDTH-1:0]    p1_req_addr,
    input  wire [DATA_WIDTH-1:0]    p1_req_data,
    input  wire [DATA_SIZE-1:0]     p1_req_byteen,
    input  wire [TAG_WIDTH-1:0]     p1_req_tag,
    input  wire [ATTR_WIDTH-1:0]    p1_req_attr,
    output wire                     p1_req_ready,
    output wire                     p1_rsp_valid,
    input  wire                     p1_rsp_ready,
    output wire [DATA_WIDTH-1:0]    p1_rsp_data,
    output wire [TAG_WIDTH-1:0]     p1_rsp_tag,

    output wire                     e0_req_valid,
    output wire                     e0_req_rw,
    output wire [ADDR_WIDTH-1:0]    e0_req_addr,
    output wire [DATA_WIDTH-1:0]    e0_req_data,
    output wire [DATA_SIZE-1:0]     e0_req_byteen,
    output wire [TAG_WIDTH-1:0]     e0_req_tag,
    output wire [ATTR_WIDTH-1:0]    e0_req_attr,
    input  wire                     e0_req_ready,
    input  wire                     e0_rsp_valid,
    output wire                     e0_rsp_ready,
    input  wire [DATA_WIDTH-1:0]    e0_rsp_data,
    input  wire [TAG_WIDTH-1:0]     e0_rsp_tag,

    input  wire [VX_DRAM_CHANNELS-1:0]              ecc_inject_valid,
    input  wire [VX_DRAM_CHANNELS*3-1:0]            ecc_inject_word,
    input  wire [VX_DRAM_CHANNELS*7-1:0]            ecc_inject_lane,
    input  wire [VX_DRAM_CHANNELS-1:0]              ecc_inject_double,
    input  wire                                     fault_channel_tag_mismatch,

    input  wire                                     dcr_req_valid,
    input  wire                                     dcr_req_rw,
    input  wire [VX_DCR_ADDR_WIDTH-1:0]             dcr_req_addr,
    input  wire [VX_DCR_DATA_WIDTH-1:0]             dcr_req_data,
    output wire                                     dcr_rsp_valid,
    output wire [VX_DCR_DATA_WIDTH-1:0]             dcr_rsp_data,

    output wire [VX_DRAM_CHANNELS-1:0]              phy_train_req,
    input  wire [VX_DRAM_CHANNELS-1:0]              phy_train_done,
    output wire [VX_DRAM_CHANNELS-1:0]              phy_cmd_valid,
    input  wire [VX_DRAM_CHANNELS-1:0]              phy_cmd_ready,
    output wire [VX_DRAM_CHANNELS*3-1:0]            phy_cmd_type,
    output wire [VX_DRAM_CHANNELS*VX_DRAM_BANK_BITS-1:0] phy_cmd_bank,
    output wire [VX_DRAM_CHANNELS*VX_DRAM_ROW_BITS-1:0]  phy_cmd_row,
    output wire [VX_DRAM_CHANNELS*VX_DRAM_COL_BITS-1:0]  phy_cmd_col,
    output wire [VX_DRAM_CHANNELS-1:0]              phy_wr_valid,
    input  wire [VX_DRAM_CHANNELS-1:0]              phy_wr_ready,
    output wire [VX_DRAM_CHANNELS*DATA_WIDTH-1:0]   phy_wr_data,
    output wire [VX_DRAM_CHANNELS*DATA_SIZE-1:0]    phy_wr_be,
    input  wire [VX_DRAM_CHANNELS-1:0]              phy_rd_valid,
    output wire [VX_DRAM_CHANNELS-1:0]              phy_rd_ready,
    input  wire [VX_DRAM_CHANNELS*DATA_WIDTH-1:0]   phy_rd_data,

    output wire [VX_DRAM_CHANNELS-1:0]              dut_enabled,
    output wire [VX_DRAM_CHANNELS-1:0]              refresh_pending,
    output wire [VX_DRAM_CHANNELS-1:0]              refresh_active,
    output wire [VX_DRAM_CHANNELS*32-1:0]           ecc_corrected_count,
    output wire [VX_DRAM_CHANNELS*32-1:0]           ecc_uncorrected_count,
    output wire [VX_DRAM_CHANNELS-1:0]              ecc_fault_sticky,
    output wire [VX_DRAM_CHANNELS-1:0]              ecc_fault_uncorrected,
    output wire [VX_DRAM_CHANNELS*8-1:0]            ecc_last_syndrome,
    output wire [31:0]                              geom_window_base,
    output wire [31:0]                              geom_window_size
);
    `STATIC_ASSERT(VX_DRAM_CHANNELS == 4,
                   ("four-channel bench requires DRAM_CHANNELS=4"))

    VX_mem_bus_if #(
        .DATA_SIZE  (DATA_SIZE),
        .ATTR_WIDTH (ATTR_WIDTH),
        .TAG_WIDTH  (TAG_WIDTH),
        .ADDR_WIDTH (ADDR_WIDTH)
    ) mem_if[2]();

    VX_mem_bus_if #(
        .DATA_SIZE  (DATA_SIZE),
        .ATTR_WIDTH (ATTR_WIDTH),
        .TAG_WIDTH  (TAG_WIDTH),
        .ADDR_WIDTH (ADDR_WIDTH)
    ) ext_if[2]();

    assign mem_if[0].req_valid      = p0_req_valid;
    assign mem_if[0].req_data.rw    = p0_req_rw;
    assign mem_if[0].req_data.addr  = p0_req_addr;
    assign mem_if[0].req_data.data  = p0_req_data;
    assign mem_if[0].req_data.byteen = p0_req_byteen;
    assign mem_if[0].req_data.tag   = p0_req_tag;
    assign mem_if[0].req_data.attr  = p0_req_attr;
    assign p0_req_ready             = mem_if[0].req_ready;
    assign p0_rsp_valid             = mem_if[0].rsp_valid;
    assign p0_rsp_data              = mem_if[0].rsp_data.data;
    assign p0_rsp_tag               = mem_if[0].rsp_data.tag;
    assign mem_if[0].rsp_ready      = p0_rsp_ready;

    assign mem_if[1].req_valid      = p1_req_valid;
    assign mem_if[1].req_data.rw    = p1_req_rw;
    assign mem_if[1].req_data.addr  = p1_req_addr;
    assign mem_if[1].req_data.data  = p1_req_data;
    assign mem_if[1].req_data.byteen = p1_req_byteen;
    assign mem_if[1].req_data.tag   = p1_req_tag;
    assign mem_if[1].req_data.attr  = p1_req_attr;
    assign p1_req_ready             = mem_if[1].req_ready;
    assign p1_rsp_valid             = mem_if[1].rsp_valid;
    assign p1_rsp_data              = mem_if[1].rsp_data.data;
    assign p1_rsp_tag               = mem_if[1].rsp_data.tag;
    assign mem_if[1].rsp_ready      = p1_rsp_ready;

    assign e0_req_valid             = ext_if[0].req_valid;
    assign e0_req_rw                = ext_if[0].req_data.rw;
    assign e0_req_addr              = ext_if[0].req_data.addr;
    assign e0_req_data              = ext_if[0].req_data.data;
    assign e0_req_byteen            = ext_if[0].req_data.byteen;
    assign e0_req_tag               = ext_if[0].req_data.tag;
    assign e0_req_attr              = ext_if[0].req_data.attr;
    assign ext_if[0].req_ready      = e0_req_ready;
    assign ext_if[0].rsp_valid      = e0_rsp_valid;
    assign ext_if[0].rsp_data.data  = e0_rsp_data;
    assign ext_if[0].rsp_data.tag   = e0_rsp_tag;
    assign e0_rsp_ready             = ext_if[0].rsp_ready;

    assign ext_if[1].req_ready = 1'b0;
    assign ext_if[1].rsp_valid = 1'b0;
    assign ext_if[1].rsp_data.data = '0;
    assign ext_if[1].rsp_data.tag = '0;

    wire [VX_DRAM_CHANNELS-1:0] ecc_fault_clear;

    VX_dram_attach #(
        .NUM_PORTS (2),
        .NUM_CHANNELS (4),
        .DATA_SIZE (DATA_SIZE),
        .TAG_WIDTH (TAG_WIDTH),
        .ECC_INJECT_ENABLE (ECC_INJECT_ENABLE),
        .SIM_CHANNEL_TAG_FAULT_ENABLE (1)
    ) dut (
        .clk        (clk),
        .reset      (reset),
        .mem_if     (mem_if),
        .ext_if     (ext_if),
        .refresh_req('0),
        .refresh_pending(refresh_pending),
        .refresh_active(refresh_active),
        .ecc_inject_valid(ecc_inject_valid),
        .ecc_inject_word(ecc_inject_word),
        .ecc_inject_lane(ecc_inject_lane),
        .ecc_inject_double(ecc_inject_double),
        .ecc_fault_clear(ecc_fault_clear),
        .fault_corrupt_channel_tag(fault_channel_tag_mismatch),
        .train_req  (phy_train_req),
        .train_done (phy_train_done),
        .cmd_valid  (phy_cmd_valid),
        .cmd_ready  (phy_cmd_ready),
        .cmd_type   (phy_cmd_type),
        .cmd_bank   (phy_cmd_bank),
        .cmd_row    (phy_cmd_row),
        .cmd_col    (phy_cmd_col),
        .wr_valid   (phy_wr_valid),
        .wr_ready   (phy_wr_ready),
        .wr_data    (phy_wr_data),
        .wr_be      (phy_wr_be),
        .rd_valid   (phy_rd_valid),
        .rd_ready   (phy_rd_ready),
        .rd_data    (phy_rd_data),
        .enabled    (dut_enabled),
        .ecc_corrected_count   (ecc_corrected_count),
        .ecc_uncorrected_count (ecc_uncorrected_count),
        .ecc_fault_sticky      (ecc_fault_sticky),
        .ecc_fault_uncorrected (ecc_fault_uncorrected),
        .ecc_last_syndrome     (ecc_last_syndrome)
    );

    VX_dram_status #(
        .NUM_CHANNELS (VX_DRAM_CHANNELS)
    ) status (
        .clk                   (clk),
        .reset                 (reset),
        .req_valid             (dcr_req_valid),
        .req_rw                (dcr_req_rw),
        .req_addr              (dcr_req_addr),
        .req_data              (dcr_req_data),
        .rsp_valid             (dcr_rsp_valid),
        .rsp_data              (dcr_rsp_data),
        .ecc_corrected_count   (ecc_corrected_count),
        .ecc_uncorrected_count (ecc_uncorrected_count),
        .ecc_fault_sticky      (ecc_fault_sticky),
        .ecc_fault_uncorrected (ecc_fault_uncorrected),
        .ecc_last_syndrome     (ecc_last_syndrome),
        .ecc_fault_clear       (ecc_fault_clear)
    );

    assign geom_window_base = VX_DRAM_WINDOW_BASE_ADDR;
    assign geom_window_size = VX_DRAM_WINDOW_SIZE;
endmodule
