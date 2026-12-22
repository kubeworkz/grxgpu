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

// The T0 debug island with a cluster where the single core used to be. The
// SBA now reads memory on the far side of sixteen L1s, so what it observes is
// what a core let leave it, not what a private port held; the cluster's
// memory master ports and the SBA share the one test-memory port through the
// funnel. The device barrier unit is instantiated rather than tied off,
// because an image that uses a barrier would otherwise hang on this top.
//
// Cluster DCRs are tied idle: nothing on the boot path writes one, and a later
// row that needs a flush has to add a DCR source instead of driving the bus
// from here.
module VX_t0_cluster_top import VX_gpu_pkg::*; #(
    parameter IDCODE              = 32'h00100001,
    parameter [63:0] BOOT_ENTRY   = 64'h0000_0000_8000_0000,
    // Dispatch of one CTA per core through a single-outstanding memory port is
    // far slower than a single launch, so the sequencer's own bound is raised.
    parameter BOOT_TIMEOUT_CYCLES = 65536,
    parameter [31:0] GRID_X       = `VX_CFG_NUM_CORES,
    parameter [31:0] BLOCK_X      = `VX_CFG_NUM_THREADS
) (
    input  wire        jtag_tck,
    input  wire        jtag_tms,
    input  wire        jtag_tdi,
    input  wire        jtag_trst_n,
    output wire        jtag_tdo,

    input  wire        clk,
    input  wire        reset,

    input  wire        boot_en,
    // Holds the KMU handshake low, which is how the sequencer's timeout is
    // exercised without stalling the whole cluster.
    input  wire        kmu_stall,

    VX_mem_bus_if.master mem_bus_if,

    output wire        ndmreset,
    output wire        cluster_reset,
    output wire        boot_busy,
    output wire        boot_done,
    output wire        boot_error,
    output wire        cluster_busy
);
    wire [4:0]  ir;
    wire [40:0] dr_out;
    wire        dr_update;
    wire [40:0] dmi_capture;
    wire [31:0] dtmcs_capture;

    wire [1:0]  dm_req_op;
    wire [6:0]  dm_req_addr;
    wire [31:0] dm_req_data;
    wire        dm_req_valid;
    wire        dm_req_ready;
    wire [1:0]  dm_rsp_op;
    wire [6:0]  dm_rsp_addr;
    wire [31:0] dm_rsp_data;
    wire        dm_rsp_valid;

    wire        sba_start;
    wire        sba_rw;
    wire [31:0] sba_addr;
    wire [31:0] sba_wdata;
    wire [2:0]  sba_access;
    wire        sba_done;
    wire [31:0] sba_rdata;
    wire [2:0]  sba_error;
    wire        sba_busy;

    wire        boot_dcr_valid;
    wire [11:0] boot_dcr_addr;
    wire [31:0] boot_dcr_data;
    wire        boot_start;
    wire        kmu_busy;

    // The SBA is word-granular; the cluster ports carry the L2 sector width and
    // the bypassed L2's tag, both taken from the package so the funnel widens
    // and preserves exactly what the cluster drives.
    VX_mem_bus_if #(
        .DATA_SIZE (64),
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) sba_bus_if();

    VX_mem_bus_if #(
        .DATA_SIZE (L2_SECTOR_SIZE),
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) cluster_mem_if[L2_MEM_PORTS]();

    VX_kmu_bus_if kmu_out_if[1]();
    VX_kmu_bus_if cluster_kmu_if[1]();

    VX_dcr_bus_if  cluster_dcr_if();
    VX_gbar_bus_if cluster_gbar_if();

`ifdef VX_CFG_EXT_RASTER_ENABLE
    VX_raster_launch_if cluster_raster_launch_if[1]();
`endif

`ifdef PERF_ENABLE
    sysmem_perf_t sysmem_perf;
    assign sysmem_perf = '0;
`endif

    VX_jtag_tap #(
        .IDCODE (IDCODE)
    ) tap (
        .tck          (jtag_tck),
        .trst_n       (jtag_trst_n),
        .tms          (jtag_tms),
        .tdi          (jtag_tdi),
        .tdo          (jtag_tdo),
        .ir           (ir),
        .dr_out       (dr_out),
        .dr_update    (dr_update),
        .dmi_capture  (dmi_capture),
        .dtmcs_capture(dtmcs_capture)
    );

    VX_jtag_dtm dtm (
        .tck          (jtag_tck),
        .trst_n       (jtag_trst_n),
        .ir           (ir),
        .dr_out       (dr_out),
        .dr_update    (dr_update),
        .dmi_capture  (dmi_capture),
        .dtmcs_capture(dtmcs_capture),
        .clk          (clk),
        .reset        (reset),
        .dm_req_op    (dm_req_op),
        .dm_req_addr  (dm_req_addr),
        .dm_req_data  (dm_req_data),
        .dm_req_valid (dm_req_valid),
        .dm_req_ready (dm_req_ready),
        .dm_rsp_op    (dm_rsp_op),
        .dm_rsp_addr  (dm_rsp_addr),
        .dm_rsp_data  (dm_rsp_data),
        .dm_rsp_valid (dm_rsp_valid)
    );

    VX_dm dm (
        .clk          (clk),
        .reset        (reset),
        .dm_req_op    (dm_req_op),
        .dm_req_addr  (dm_req_addr),
        .dm_req_data  (dm_req_data),
        .dm_req_valid (dm_req_valid),
        .dm_req_ready (dm_req_ready),
        .dm_rsp_op    (dm_rsp_op),
        .dm_rsp_addr  (dm_rsp_addr),
        .dm_rsp_data  (dm_rsp_data),
        .dm_rsp_valid (dm_rsp_valid),
        .ndmreset     (ndmreset),
        .sba_start    (sba_start),
        .sba_rw       (sba_rw),
        .sba_addr     (sba_addr),
        .sba_wdata    (sba_wdata),
        .sba_access   (sba_access),
        .sba_done     (sba_done),
        .sba_rdata    (sba_rdata),
        .sba_error    (sba_error),
        .sba_busy     (sba_busy)
    );

    VX_dm_sba sba (
        .clk     (clk),
        .reset   (reset),
        .start   (sba_start),
        .rw      (sba_rw),
        .addr    (sba_addr),
        .wdata   (sba_wdata),
        .access  (sba_access),
        .rdata   (sba_rdata),
        .done    (sba_done),
        .error   (sba_error),
        .busy    (sba_busy),
        .bus_if  (sba_bus_if)
    );

    VX_t0_boot #(
        .ENTRY         (BOOT_ENTRY),
        .GRID_X        (GRID_X),
        .BLOCK_X       (BLOCK_X),
        .TIMEOUT_CYCLES(BOOT_TIMEOUT_CYCLES)
    ) boot (
        .clk        (clk),
        .reset      (reset),
        .ndmreset   (ndmreset),
        .boot_en    (boot_en),
        .kmu_busy   (kmu_busy),
        .dcr_valid  (boot_dcr_valid),
        .dcr_addr   (boot_dcr_addr),
        .dcr_data   (boot_dcr_data),
        .kmu_start  (boot_start),
        .boot_busy  (boot_busy),
        .boot_done  (boot_done),
        .boot_error (boot_error)
    );

    VX_kmu kmu (
        .clk           (clk),
        .reset         (reset | ndmreset),
        .dcr_req_valid (boot_dcr_valid),
        .dcr_req_rw    (boot_dcr_valid),
        .dcr_req_addr  (boot_dcr_addr),
        .dcr_req_data  (boot_dcr_data),
        .start         (boot_start),
        .busy          (kmu_busy),
    `ifdef VX_CFG_EXT_RASTER_ENABLE
        .raster_launch_if (cluster_raster_launch_if),
    `endif
        .kmu_bus_if    (kmu_out_if[0])
    );

`ifdef VX_CFG_EXT_RASTER_ENABLE
    // No raster engine on T0, so a grid-less launch retires immediately.
    assign cluster_raster_launch_if[0].ready = 1'b1;
`endif

    // The island's KMU is one broadcast master; the cluster fans it out to its
    // sixteen sockets. The bench can hold the handshake low to reach the
    // sequencer's timeout.
    assign cluster_kmu_if[0].valid = kmu_out_if[0].valid;
    assign cluster_kmu_if[0].data  = kmu_out_if[0].data;
    assign kmu_out_if[0].ready     = cluster_kmu_if[0].ready && !kmu_stall;

    // Nothing writes cluster DCRs on the boot path; an idle request is legal
    // and leaves the L1s configured from the toml-derived constants.
    assign cluster_dcr_if.req_valid = 1'b0;
    assign cluster_dcr_if.req_data  = '0;

    VX_gbar_unit #(
        .INSTANCE_ID ("t0-gbar")
    ) gbar_unit (
        .clk         (clk),
        .reset       (reset),
        .gbar_bus_if (cluster_gbar_if)
    );

    VX_cluster #(
        .CLUSTER_ID  (0),
        .INSTANCE_ID ("t0-cluster")
    ) cluster (
        `SCOPE_IO_BIND (0)

        .clk                (clk),
        .reset              (cluster_reset),

    `ifdef PERF_ENABLE
        .sysmem_perf        (sysmem_perf),
    `endif

        .dcr_bus_if         (cluster_dcr_if),
        .mem_bus_if         (cluster_mem_if),
        .kmu_bus_if         (cluster_kmu_if),
        .gbar_bus_if        (cluster_gbar_if),

    `ifdef VX_CFG_EXT_RASTER_ENABLE
        .raster_launch_if   (cluster_raster_launch_if),
    `endif

        .busy               (cluster_busy)
    );

    VX_t0_mem_funnel #(
        .NUM_PORTS (L2_MEM_PORTS),
        .DATA_SIZE (L2_SECTOR_SIZE),
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) funnel (
        .clk        (clk),
        .reset      (reset),
        .sba_if     (sba_bus_if),
        .cluster_if (cluster_mem_if),
        .out_if     (mem_bus_if)
    );

    // A cluster reset also invalidates its L1s, which is the property a re-boot
    // readout depends on: stale cached code would otherwise still execute.
    assign cluster_reset = reset | ndmreset | ~boot_en;

endmodule
