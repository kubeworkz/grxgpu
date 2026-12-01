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

// Bench wrapper for the T0 cluster top: the top's single memory port lands on
// the test SRAM, with the stall hook the SBA timeout check needs.
module VX_t0_cluster_tb_top import VX_gpu_pkg::*;
(
    input  wire clk,
    input  wire reset,

    input  wire jtag_tck,
    input  wire jtag_tms,
    input  wire jtag_tdi,
    input  wire jtag_trst_n,
    output wire jtag_tdo,

    input  wire boot_en,
    input  wire kmu_stall,
    output wire cluster_reset,
    output wire boot_busy,
    output wire boot_done,
    output wire boot_error,
    output wire ndmreset,
    output wire cluster_busy,

    input  wire sram_stall,
    output wire sram_oob
);
    // Both sides of the test memory carry the cluster's tag width: a response
    // that comes back with the tag truncated cannot be routed by the L1 that
    // issued the request, and the failure shows up as a hung core.
    VX_mem_bus_if #(
        .DATA_SIZE (L2_SECTOR_SIZE),
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) mem_bus_if();

    VX_mem_bus_if #(
        .DATA_SIZE (L2_SECTOR_SIZE),
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) sram_bus_if();

    VX_t0_cluster_top #(
        .BOOT_ENTRY (64'h0000_0000_8000_0000)
    ) dut (
        .jtag_tck      (jtag_tck),
        .jtag_tms      (jtag_tms),
        .jtag_tdi      (jtag_tdi),
        .jtag_trst_n   (jtag_trst_n),
        .jtag_tdo      (jtag_tdo),
        .clk           (clk),
        .reset         (reset),
        .boot_en       (boot_en),
        .kmu_stall     (kmu_stall),
        .mem_bus_if    (mem_bus_if),
        .ndmreset      (ndmreset),
        .cluster_reset (cluster_reset),
        .boot_busy     (boot_busy),
        .boot_done     (boot_done),
        .boot_error    (boot_error),
        .cluster_busy  (cluster_busy)
    );

    assign sram_bus_if.req_valid = mem_bus_if.req_valid;
    assign sram_bus_if.req_data  = mem_bus_if.req_data;
    assign mem_bus_if.req_ready  = sram_bus_if.req_ready;

    assign mem_bus_if.rsp_valid  = sram_bus_if.rsp_valid && !sram_stall;
    assign mem_bus_if.rsp_data   = sram_bus_if.rsp_data;
    assign sram_bus_if.rsp_ready = mem_bus_if.rsp_ready && !sram_stall;

    VX_t0_test_sram #(
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) sram (
        .clk    (clk),
        .reset  (reset),
        .bus_if (sram_bus_if),
        .oob    (sram_oob)
    );

endmodule
