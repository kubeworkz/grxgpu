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

// Flattened Vortex top for the DRAM smoke test bench.

module VX_dram_top_tb_top import VX_gpu_pkg::*; (
    input  wire                             clk,
    input  wire                             reset,

    output wire                             p0_req_valid,
    output wire                             p0_req_rw,
    output wire [VX_MEM_BYTEEN_WIDTH-1:0]  p0_req_byteen,
    output wire [VX_MEM_ADDR_WIDTH-1:0]    p0_req_addr,
    output wire [VX_MEM_DATA_WIDTH-1:0]    p0_req_data,
    output wire [VX_MEM_TAG_WIDTH-1:0]     p0_req_tag,
    input  wire                             p0_req_ready,
    input  wire                             p0_rsp_valid,
    input  wire [VX_MEM_DATA_WIDTH-1:0]    p0_rsp_data,
    input  wire [VX_MEM_TAG_WIDTH-1:0]     p0_rsp_tag,
    output wire                             p0_rsp_ready,

    output wire                             p1_req_valid,
    output wire                             p1_req_rw,
    output wire [VX_MEM_BYTEEN_WIDTH-1:0]  p1_req_byteen,
    output wire [VX_MEM_ADDR_WIDTH-1:0]    p1_req_addr,
    output wire [VX_MEM_DATA_WIDTH-1:0]    p1_req_data,
    output wire [VX_MEM_TAG_WIDTH-1:0]     p1_req_tag,
    input  wire                             p1_req_ready,
    input  wire                             p1_rsp_valid,
    input  wire [VX_MEM_DATA_WIDTH-1:0]    p1_rsp_data,
    input  wire [VX_MEM_TAG_WIDTH-1:0]     p1_rsp_tag,
    output wire                             p1_rsp_ready,

    input  wire                             dcr_req_valid,
    input  wire                             dcr_req_rw,
    input  wire [VX_DCR_ADDR_WIDTH-1:0]    dcr_req_addr,
    input  wire [VX_DCR_DATA_WIDTH-1:0]    dcr_req_data,
    output wire                             dcr_rsp_valid,
    output wire [VX_DCR_DATA_WIDTH-1:0]    dcr_rsp_data,

    input  wire                             start,
    output wire                             busy,

    output wire                             dram_phy_train_req,
    input  wire                             dram_phy_train_done,
    output wire                             dram_phy_cmd_valid,
    input  wire                             dram_phy_cmd_ready,
    output wire [2:0]                       dram_phy_cmd_type,
    output wire [VX_DRAM_BANK_BITS-1:0]     dram_phy_cmd_bank,
    output wire [VX_DRAM_ROW_BITS-1:0]      dram_phy_cmd_row,
    output wire [VX_DRAM_COL_BITS-1:0]      dram_phy_cmd_col,
    output wire                             dram_phy_wr_valid,
    input  wire                             dram_phy_wr_ready,
    output wire [VX_MEM_DATA_WIDTH-1:0]     dram_phy_wr_data,
    output wire [VX_MEM_BYTEEN_WIDTH-1:0]   dram_phy_wr_be,
    input  wire                             dram_phy_rd_valid,
    output wire                             dram_phy_rd_ready,
    input  wire [VX_MEM_DATA_WIDTH-1:0]     dram_phy_rd_data,
    output wire                             dram_enabled,
    output wire [31:0]                      dram_ecc_corrected_count,
    output wire [31:0]                      dram_ecc_uncorrected_count,
    output wire                             dram_ecc_fault_sticky,
    output wire                             dram_ecc_fault_uncorrected,
    output wire [7:0]                       dram_ecc_last_syndrome
);

    `STATIC_ASSERT(VX_MEM_PORTS == 2, ("dram_top smoke bench expects two memory ports"))
    `STATIC_ASSERT(VX_MEM_TAG_WIDTH <= 32, ("dram_top tag flattening is 32 bits"))

    wire                            vx_mem_req_valid [VX_MEM_PORTS];
    wire                            vx_mem_req_rw [VX_MEM_PORTS];
    wire [VX_MEM_BYTEEN_WIDTH-1:0] vx_mem_req_byteen [VX_MEM_PORTS];
    wire [VX_MEM_ADDR_WIDTH-1:0]   vx_mem_req_addr [VX_MEM_PORTS];
    wire [VX_MEM_DATA_WIDTH-1:0]   vx_mem_req_data [VX_MEM_PORTS];
    wire [VX_MEM_TAG_WIDTH-1:0]    vx_mem_req_tag [VX_MEM_PORTS];
    wire                            vx_mem_req_ready [VX_MEM_PORTS];

    wire                            vx_mem_rsp_valid [VX_MEM_PORTS];
    wire [VX_MEM_DATA_WIDTH-1:0]   vx_mem_rsp_data [VX_MEM_PORTS];
    wire [VX_MEM_TAG_WIDTH-1:0]    vx_mem_rsp_tag [VX_MEM_PORTS];
    wire                            vx_mem_rsp_ready [VX_MEM_PORTS];

    assign p0_req_valid  = vx_mem_req_valid[0];
    assign p0_req_rw     = vx_mem_req_rw[0];
    assign p0_req_byteen = vx_mem_req_byteen[0];
    assign p0_req_addr   = vx_mem_req_addr[0];
    assign p0_req_data   = vx_mem_req_data[0];
    assign p0_req_tag    = vx_mem_req_tag[0];
    assign vx_mem_req_ready[0] = p0_req_ready;

    assign vx_mem_rsp_valid[0] = p0_rsp_valid;
    assign vx_mem_rsp_data[0]  = p0_rsp_data;
    assign vx_mem_rsp_tag[0]   = p0_rsp_tag;
    assign p0_rsp_ready        = vx_mem_rsp_ready[0];

    assign p1_req_valid  = vx_mem_req_valid[1];
    assign p1_req_rw     = vx_mem_req_rw[1];
    assign p1_req_byteen = vx_mem_req_byteen[1];
    assign p1_req_addr   = vx_mem_req_addr[1];
    assign p1_req_data   = vx_mem_req_data[1];
    assign p1_req_tag    = vx_mem_req_tag[1];
    assign vx_mem_req_ready[1] = p1_req_ready;

    assign vx_mem_rsp_valid[1] = p1_rsp_valid;
    assign vx_mem_rsp_data[1]  = p1_rsp_data;
    assign vx_mem_rsp_tag[1]   = p1_rsp_tag;
    assign p1_rsp_ready        = vx_mem_rsp_ready[1];

    Vortex dut (
        .clk          (clk),
        .reset        (reset),

        .mem_req_valid  (vx_mem_req_valid),
        .mem_req_rw     (vx_mem_req_rw),
        .mem_req_byteen (vx_mem_req_byteen),
        .mem_req_addr   (vx_mem_req_addr),
        .mem_req_data   (vx_mem_req_data),
        .mem_req_tag    (vx_mem_req_tag),
        .mem_req_ready  (vx_mem_req_ready),

        .mem_rsp_valid  (vx_mem_rsp_valid),
        .mem_rsp_data   (vx_mem_rsp_data),
        .mem_rsp_tag    (vx_mem_rsp_tag),
        .mem_rsp_ready  (vx_mem_rsp_ready),

        .dcr_req_valid  (dcr_req_valid),
        .dcr_req_rw     (dcr_req_rw),
        .dcr_req_addr   (dcr_req_addr),
        .dcr_req_data   (dcr_req_data),
        .dcr_rsp_valid  (dcr_rsp_valid),
        .dcr_rsp_data   (dcr_rsp_data),

        .start          (start),
        .busy           (busy),

        .dram_phy_train_req (dram_phy_train_req),
        .dram_phy_train_done(dram_phy_train_done),
        .dram_phy_cmd_valid (dram_phy_cmd_valid),
        .dram_phy_cmd_ready (dram_phy_cmd_ready),
        .dram_phy_cmd_type  (dram_phy_cmd_type),
        .dram_phy_cmd_bank  (dram_phy_cmd_bank),
        .dram_phy_cmd_row   (dram_phy_cmd_row),
        .dram_phy_cmd_col   (dram_phy_cmd_col),
        .dram_phy_wr_valid  (dram_phy_wr_valid),
        .dram_phy_wr_ready  (dram_phy_wr_ready),
        .dram_phy_wr_data   (dram_phy_wr_data),
        .dram_phy_wr_be     (dram_phy_wr_be),
        .dram_phy_rd_valid  (dram_phy_rd_valid),
        .dram_phy_rd_ready  (dram_phy_rd_ready),
        .dram_phy_rd_data   (dram_phy_rd_data),
        .dram_enabled       (dram_enabled),
        .dram_ecc_corrected_count   (dram_ecc_corrected_count),
        .dram_ecc_uncorrected_count (dram_ecc_uncorrected_count),
        .dram_ecc_fault_sticky      (dram_ecc_fault_sticky),
        .dram_ecc_fault_uncorrected (dram_ecc_fault_uncorrected),
        .dram_ecc_last_syndrome     (dram_ecc_last_syndrome)
    );

endmodule
