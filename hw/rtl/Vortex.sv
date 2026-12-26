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

module Vortex import VX_gpu_pkg::*, VX_trace_pkg::*; (
    `SCOPE_IO_DECL

    // Clock
    input  wire                             clk,
    input  wire                             reset,

    // Memory request
    output wire                             mem_req_valid [VX_MEM_PORTS],
    output wire                             mem_req_rw [VX_MEM_PORTS],
    output wire [VX_MEM_BYTEEN_WIDTH-1:0]   mem_req_byteen [VX_MEM_PORTS],
    output wire [VX_MEM_ADDR_WIDTH-1:0]     mem_req_addr [VX_MEM_PORTS],
    output wire [VX_MEM_DATA_WIDTH-1:0]     mem_req_data [VX_MEM_PORTS],
    output wire [VX_MEM_TAG_WIDTH-1:0]      mem_req_tag [VX_MEM_PORTS],
    input  wire                             mem_req_ready [VX_MEM_PORTS],

    // Memory response
    input wire                              mem_rsp_valid [VX_MEM_PORTS],
    input wire [VX_MEM_DATA_WIDTH-1:0]      mem_rsp_data [VX_MEM_PORTS],
    input wire [VX_MEM_TAG_WIDTH-1:0]       mem_rsp_tag [VX_MEM_PORTS],
    output wire                             mem_rsp_ready [VX_MEM_PORTS],

    // DCR write request
    input  wire                             dcr_req_valid,
    input  wire                             dcr_req_rw,
    input  wire [VX_DCR_ADDR_WIDTH-1:0]     dcr_req_addr,
    input  wire [VX_DCR_DATA_WIDTH-1:0]     dcr_req_data,

    // DCR read response
    output wire                             dcr_rsp_valid,
    output wire [VX_DCR_DATA_WIDTH-1:0]     dcr_rsp_data,

    // ctrl/status
    input  wire                             start,
    output wire                             busy
`ifdef VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE
        ,
    // DRAM PHY boundary
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_train_req,
    input  wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_train_done,
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_cmd_valid,
    input  wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_cmd_ready,
    output wire [VX_DRAM_CHANNELS*3-1:0]                  dram_phy_cmd_type,
    output wire [VX_DRAM_CHANNELS*VX_DRAM_BANK_BITS-1:0]  dram_phy_cmd_bank,
    output wire [VX_DRAM_CHANNELS*VX_DRAM_ROW_BITS-1:0]   dram_phy_cmd_row,
    output wire [VX_DRAM_CHANNELS*VX_DRAM_COL_BITS-1:0]   dram_phy_cmd_col,
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_wr_valid,
    input  wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_wr_ready,
    output wire [VX_DRAM_CHANNELS*VX_MEM_DATA_WIDTH-1:0]  dram_phy_wr_data,
    output wire [VX_DRAM_CHANNELS*VX_MEM_BYTEEN_WIDTH-1:0] dram_phy_wr_be,
    input  wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_rd_valid,
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_phy_rd_ready,
    input  wire [VX_DRAM_CHANNELS*VX_MEM_DATA_WIDTH-1:0]  dram_phy_rd_data,
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_enabled,
    output wire [VX_DRAM_CHANNELS*32-1:0]                 dram_ecc_corrected_count,
    output wire [VX_DRAM_CHANNELS*32-1:0]                 dram_ecc_uncorrected_count,
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_ecc_fault_sticky,
    output wire [VX_DRAM_CHANNELS-1:0]                    dram_ecc_fault_uncorrected,
    output wire [VX_DRAM_CHANNELS*8-1:0]                  dram_ecc_last_syndrome
`endif
);
    // Check clustering configuration
    `STATIC_ASSERT(`IS_POW2(`VX_CFG_NUM_CLUSTERS), ("NUM_CLUSTERS must be a power of 2"));
    `STATIC_ASSERT(`IS_POW2(`VX_CFG_NUM_CORES), ("NUM_CORES must be a power of 2"));
    `STATIC_ASSERT(`IS_POW2(`VX_CFG_SOCKET_SIZE), ("SOCKET_SIZE must be a power of 2"));

    // Every cache strictly above the LLC must be write-through.
    // A WB intermediate could absorb a hart-B store without the LLC
    // seeing it; a later SC from hart-A on the same line would
    // spuriously succeed. RVA permits spurious failure, not spurious success.
`ifdef VX_CFG_EXT_A_ENABLE
  `ifdef VX_CFG_L3_ENABLE
    `STATIC_ASSERT(`VX_CFG_DCACHE_WRITEBACK == 0, ("AMO requires write-through L1 (DCACHE_WRITEBACK=0) when L3 is the LLC"));
    `STATIC_ASSERT(`VX_CFG_L2_WRITEBACK == 0,     ("AMO requires write-through L2 (L2_WRITEBACK=0) when L3 is the LLC"));
  `elsif VX_CFG_L2_ENABLE
    `STATIC_ASSERT(`VX_CFG_DCACHE_WRITEBACK == 0, ("AMO requires write-through L1 (DCACHE_WRITEBACK=0) when L2 is the LLC"));
  `endif
`endif

    VX_dcr_bus_if dcr_bus_if();
    assign dcr_bus_if.req_valid = dcr_req_valid;
    assign dcr_bus_if.req_data.rw = dcr_req_rw;
    assign dcr_bus_if.req_data.addr = dcr_req_addr;
    assign dcr_bus_if.req_data.data = dcr_req_data;
    assign dcr_rsp_valid = dcr_bus_if.rsp_valid;
    assign dcr_rsp_data = dcr_bus_if.rsp_data;

    // Kernel Management Unit
    VX_kmu_bus_if kmu_bus_in[1]();
    wire kmu_busy;
`ifdef VX_CFG_EXT_RASTER_ENABLE
    VX_raster_launch_if raster_launch_if();
`endif
    VX_kmu #(
        .INSTANCE_ID ("kmu")
    ) kmu (
        .clk        (clk),
        .reset      (reset),
        .start      (start),
        .busy       (kmu_busy),
        .dcr_req_valid (dcr_req_valid),
        .dcr_req_rw (dcr_req_rw),
        .dcr_req_addr(dcr_req_addr),
        .dcr_req_data(dcr_req_data),
    `ifdef VX_CFG_EXT_RASTER_ENABLE
        .raster_launch_if (raster_launch_if),
    `endif
        .kmu_bus_if (kmu_bus_in[0])
    );

`ifdef SCOPE
    localparam scope_cluster = 0;
    `SCOPE_IO_SWITCH (`VX_CFG_NUM_CLUSTERS);
`endif

`ifdef PERF_ENABLE
    cache_perf_t l3_perf;
    mem_perf_t mem_perf;
    sysmem_perf_t sysmem_perf;
    always @(*) begin
        sysmem_perf = '0;
        sysmem_perf.l3cache = l3_perf;
        sysmem_perf.mem = mem_perf;
    end
`endif

    VX_mem_bus_if #(
        .DATA_SIZE (L2_SECTOR_SIZE),
        .TAG_WIDTH (L3_TAG_WIDTH)
    ) per_cluster_mem_bus_if[`VX_CFG_NUM_CLUSTERS * L2_MEM_PORTS]();

    VX_mem_bus_if #(
        .DATA_SIZE (L3_SECTOR_SIZE),
        .TAG_WIDTH (L3_MEM_TAG_WIDTH)
    ) mem_bus_if[L3_MEM_PORTS]();

    VX_cache_wrap #(
        .INSTANCE_ID    ("l3cache"),
        .CACHE_SIZE     (`VX_CFG_L3_SIZE),
        .LINE_SIZE      (`VX_CFG_L3_LINE_SIZE),
        .SECTOR_SIZE    (L3_SECTOR_SIZE),
        .NUM_BANKS      (L3_NUM_BANKS),
        .NUM_WAYS       (`VX_CFG_L3_NUM_WAYS),
        .WORD_SIZE      (L3_WORD_SIZE),
        .NUM_REQS       (L3_NUM_REQS),
        .MEM_PORTS      (L3_MEM_PORTS),
        .CRSQ_SIZE      (`VX_CFG_L3_CRSQ_SIZE),
        .MSHR_SIZE      (`VX_CFG_L3_MSHR_SIZE),
        .MRSQ_SIZE      (`VX_CFG_L3_MRSQ_SIZE),
        .MREQ_SIZE      (`VX_CFG_L3_MREQ_SIZE),
        .LATENCY        (`VX_CFG_L3_LATENCY),
        .TAG_WIDTH      (L3_TAG_WIDTH),
        .WRITE_ENABLE   (1),
        .WRITEBACK      (`VX_CFG_L3_WRITEBACK),
        .DIRTY_BYTES    (`VX_CFG_L3_DIRTYBYTES),
        .REPL_POLICY    (`VX_CFG_L3_REPL_POLICY),
        .CORE_OUT_BUF   (3),
        .MEM_OUT_BUF    (3),
        .NC_ENABLE      (1),
        .PASSTHRU       (!`VX_CFG_L3_ENABLED),
        .IS_LLC         (L3_IS_LLC),
        .AMO_ENABLE     (`VX_CFG_EXT_A_ENABLED)
    ) l3cache (
        .clk            (clk),
        .reset          (reset),

    `ifdef PERF_ENABLE
        .cache_perf     (l3_perf),
    `endif

        .core_bus_if    (per_cluster_mem_bus_if),
        .mem_bus_if     (mem_bus_if)
    );

`ifdef VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE
    VX_mem_bus_if #(
        .DATA_SIZE (L3_SECTOR_SIZE),
        .TAG_WIDTH (L3_MEM_TAG_WIDTH)
    ) ext_mem_bus_if[L3_MEM_PORTS]();

    wire [VX_DRAM_CHANNELS-1:0] dram_timer_refresh_req;
    wire [VX_DRAM_CHANNELS-1:0] dram_ecc_fault_clear;
    wire                         dram_status_rsp_valid;
    wire [VX_DCR_DATA_WIDTH-1:0] dram_status_rsp_data;

    for (genvar ch = 0; ch < VX_DRAM_CHANNELS; ++ch) begin : g_dram_timer
        VX_dram_refresh_timer #(
            .ENABLE (VX_DRAM_REFRESH_TIMER_ENABLE),
            .T_REFI (VX_DRAM_T_REFI)
        ) dram_refresh_timer (
            .clk         (clk),
            .reset       (reset),
            .ready       (dram_enabled[ch]),
            .refresh_req (dram_timer_refresh_req[ch])
        );
    end

    VX_dram_attach #(
        .NUM_PORTS (VX_MEM_PORTS),
        .NUM_CHANNELS (VX_DRAM_CHANNELS),
        .DATA_SIZE (L3_SECTOR_SIZE),
        .TAG_WIDTH (VX_MEM_TAG_WIDTH),
        .ECC_WIDTH (64),
        .ECC_INJECT_ENABLE (0)
    ) dram_attach (
        .clk        (clk),
        .reset      (reset),
        .mem_if     (mem_bus_if),
        .ext_if     (ext_mem_bus_if),
        .refresh_req(dram_timer_refresh_req),
        .refresh_pending(),
        .refresh_active(),
        .ecc_inject_valid('0),
        .ecc_inject_word('0),
        .ecc_inject_lane('0),
        .ecc_inject_double('0),
        .ecc_fault_clear(dram_ecc_fault_clear),
        .fault_corrupt_channel_tag(1'b0),
        .train_req  (dram_phy_train_req),
        .train_done (dram_phy_train_done),
        .cmd_valid  (dram_phy_cmd_valid),
        .cmd_ready  (dram_phy_cmd_ready),
        .cmd_type   (dram_phy_cmd_type),
        .cmd_bank   (dram_phy_cmd_bank),
        .cmd_row    (dram_phy_cmd_row),
        .cmd_col    (dram_phy_cmd_col),
        .wr_valid   (dram_phy_wr_valid),
        .wr_ready   (dram_phy_wr_ready),
        .wr_data    (dram_phy_wr_data),
        .wr_be      (dram_phy_wr_be),
        .rd_valid   (dram_phy_rd_valid),
        .rd_ready   (dram_phy_rd_ready),
        .rd_data    (dram_phy_rd_data),
        .enabled    (dram_enabled),
        .ecc_corrected_count   (dram_ecc_corrected_count),
        .ecc_uncorrected_count (dram_ecc_uncorrected_count),
        .ecc_fault_sticky      (dram_ecc_fault_sticky),
        .ecc_fault_uncorrected (dram_ecc_fault_uncorrected),
        .ecc_last_syndrome     (dram_ecc_last_syndrome)
    );

    VX_dram_status #(
        .NUM_CHANNELS (VX_DRAM_CHANNELS)
    ) dram_status (
        .clk                   (clk),
        .reset                 (reset),
        .req_valid             (dcr_req_valid),
        .req_rw                (dcr_req_rw),
        .req_addr              (dcr_req_addr),
        .req_data              (dcr_req_data),
        .rsp_valid             (dram_status_rsp_valid),
        .rsp_data              (dram_status_rsp_data),
        .ecc_corrected_count   (dram_ecc_corrected_count),
        .ecc_uncorrected_count (dram_ecc_uncorrected_count),
        .ecc_fault_sticky      (dram_ecc_fault_sticky),
        .ecc_fault_uncorrected (dram_ecc_fault_uncorrected),
        .ecc_last_syndrome     (dram_ecc_last_syndrome),
        .ecc_fault_clear       (dram_ecc_fault_clear)
    );
`endif

    for (genvar i = 0; i < L3_MEM_PORTS; ++i) begin : g_mem_bus_if
`ifdef VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE
        wire port_valid = ext_mem_bus_if[i].req_valid;
        wire port_rw = ext_mem_bus_if[i].req_data.rw;
        wire [VX_MEM_BYTEEN_WIDTH-1:0] port_byteen = ext_mem_bus_if[i].req_data.byteen;
        wire [VX_MEM_ADDR_WIDTH-1:0] port_addr = ext_mem_bus_if[i].req_data.addr;
        wire [VX_MEM_DATA_WIDTH-1:0] port_data = ext_mem_bus_if[i].req_data.data;
        wire [VX_MEM_TAG_WIDTH-1:0] port_tag = ext_mem_bus_if[i].req_data.tag;
        assign mem_req_valid[i]  = port_valid;
        assign mem_req_rw[i]     = port_rw;
        assign mem_req_byteen[i] = port_byteen;
        assign mem_req_addr[i]   = port_addr;
        assign mem_req_data[i]   = port_data;
        assign mem_req_tag[i]    = port_tag;
        `UNUSED_VAR (ext_mem_bus_if[i].req_data.attr)
        assign ext_mem_bus_if[i].req_ready = mem_req_ready[i];

        assign ext_mem_bus_if[i].rsp_valid     = mem_rsp_valid[i];
        assign ext_mem_bus_if[i].rsp_data.data = mem_rsp_data[i];
        assign ext_mem_bus_if[i].rsp_data.tag  = mem_rsp_tag[i];
        assign mem_rsp_ready[i] = ext_mem_bus_if[i].rsp_ready;
`else
        assign mem_req_valid[i]  = mem_bus_if[i].req_valid;
        assign mem_req_rw[i]     = mem_bus_if[i].req_data.rw;
        assign mem_req_byteen[i] = mem_bus_if[i].req_data.byteen;
        assign mem_req_addr[i]   = mem_bus_if[i].req_data.addr;
        assign mem_req_data[i]   = mem_bus_if[i].req_data.data;
        assign mem_req_tag[i]    = mem_bus_if[i].req_data.tag;
        `UNUSED_VAR (mem_bus_if[i].req_data.attr)
        assign mem_bus_if[i].req_ready = mem_req_ready[i];

        assign mem_bus_if[i].rsp_valid     = mem_rsp_valid[i];
        assign mem_bus_if[i].rsp_data.data = mem_rsp_data[i];
        assign mem_bus_if[i].rsp_data.tag  = mem_rsp_tag[i];
        assign mem_rsp_ready[i] = mem_bus_if[i].rsp_ready;
`endif
    end

    wire [`VX_CFG_NUM_CLUSTERS-1:0] per_cluster_busy;

    VX_kmu_bus_if per_cluster_kmu_bus_if[`VX_CFG_NUM_CLUSTERS]();
    VX_kmu_arb #(
        .NUM_INPUTS (1),
        .NUM_OUTPUTS (`VX_CFG_NUM_CLUSTERS),
        .OUT_BUF    ((`VX_CFG_NUM_CLUSTERS > 1) ? 3 : 0), // register per-cluster kmu fan-out (SLR-crossing skid)
        .GROUPED    (1)
    ) kmu_arb (
        .clk        (clk),
        .reset      (reset),
        .bus_in_if  (kmu_bus_in),
        .bus_out_if (per_cluster_kmu_bus_if)
    );

`ifdef VX_CFG_EXT_RASTER_ENABLE
    VX_raster_launch_if per_cluster_raster_launch_if[`VX_CFG_NUM_CLUSTERS]();
    VX_raster_launch_fork #(
        .NUM_OUTPUTS (`VX_CFG_NUM_CLUSTERS)
    ) raster_launch_fork (
        .clk        (clk),
        .reset      (reset),
        .bus_in_if  (raster_launch_if),
        .bus_out_if (per_cluster_raster_launch_if)
    );
`endif

    VX_dcr_bus_if dcr_cluster_bus_if();
`ifdef VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE
    assign dcr_cluster_bus_if.req_valid = dcr_bus_if.req_valid;
    assign dcr_cluster_bus_if.req_data  = dcr_bus_if.req_data;
    assign dcr_bus_if.rsp_valid = dcr_cluster_bus_if.rsp_valid || dram_status_rsp_valid;
    assign dcr_bus_if.rsp_data.data = dcr_cluster_bus_if.rsp_valid
        ? dcr_cluster_bus_if.rsp_data.data : dram_status_rsp_data;
`else
    assign dcr_cluster_bus_if.req_valid = dcr_bus_if.req_valid;
    assign dcr_cluster_bus_if.req_data  = dcr_bus_if.req_data;
    assign dcr_bus_if.rsp_valid = dcr_cluster_bus_if.rsp_valid;
    assign dcr_bus_if.rsp_data  = dcr_cluster_bus_if.rsp_data;
`endif

    VX_dcr_bus_if per_cluster_dcr_bus_if[`VX_CFG_NUM_CLUSTERS]();
    VX_dcr_arb #(
        .NUM_REQS    (`VX_CFG_NUM_CLUSTERS),
        .REQ_OUT_BUF ((`VX_CFG_NUM_CLUSTERS > 1) ? 1 : 0)
    ) dcr_cluster_arb (
        .clk        (clk),
        .reset      (reset),
        .bus_in_if  (dcr_cluster_bus_if),
        .bus_out_if (per_cluster_dcr_bus_if)
    );

    // Global barriers span the device: every cluster's arrivals meet in one unit.
    VX_gbar_bus_if per_cluster_gbar_bus_if[`VX_CFG_NUM_CLUSTERS]();
    VX_gbar_bus_if gbar_bus_if();

    VX_gbar_arb #(
        .NUM_REQS    (`VX_CFG_NUM_CLUSTERS),
        .REQ_OUT_BUF ((`VX_CFG_NUM_CLUSTERS > 1) ? 3 : 0),
        .RSP_OUT_BUF ((`VX_CFG_NUM_CLUSTERS > 1) ? 3 : 0)
    ) gbar_arb (
        .clk        (clk),
        .reset      (reset),
        .bus_in_if  (per_cluster_gbar_bus_if),
        .bus_out_if (gbar_bus_if)
    );

    VX_gbar_unit #(
        .INSTANCE_ID ("gbar")
    ) gbar_unit (
        .clk         (clk),
        .reset       (reset),
        .gbar_bus_if (gbar_bus_if)
    );

    // Generate all clusters
    for (genvar cluster_id = 0; cluster_id < `VX_CFG_NUM_CLUSTERS; ++cluster_id) begin : g_clusters

        VX_cluster #(
            .CLUSTER_ID (cluster_id),
            .INSTANCE_ID (`SFORMATF(("cluster%0d", cluster_id)))
        ) cluster (
            `SCOPE_IO_BIND (scope_cluster + cluster_id)

            .clk                (clk),
            .reset              (reset),

        `ifdef PERF_ENABLE
            .sysmem_perf        (sysmem_perf),
        `endif

            .dcr_bus_if         (per_cluster_dcr_bus_if[cluster_id]),

            .mem_bus_if         (per_cluster_mem_bus_if[cluster_id * L2_MEM_PORTS +: L2_MEM_PORTS]),

            .kmu_bus_if         (per_cluster_kmu_bus_if[cluster_id +: 1]),

            .gbar_bus_if        (per_cluster_gbar_bus_if[cluster_id]),

        `ifdef VX_CFG_EXT_RASTER_ENABLE
            .raster_launch_if   (per_cluster_raster_launch_if[cluster_id +: 1]),
        `endif

            .busy               (per_cluster_busy[cluster_id])
        );
    end
    wire busy_now = kmu_busy | dcr_bus_if.req_valid | (|per_cluster_busy);
    wire busy_r;
    `BUFFER_EX(busy_r, busy_now, 1'b1, 1, (`VX_CFG_NUM_CLUSTERS > 1));
    // The register only widens the pulse for edge-sensitive hosts; OR-ing the
    // live level back in keeps the rise combinational. Delaying the rise
    // glitches busy low for a cycle while work is already in flight, which a
    // level-sensitive idle wait reads as completion.
    assign busy = busy_r | busy_now;

`ifdef PERF_ENABLE

    localparam MEM_PORTS_CTR_W = `CLOG2(VX_MEM_PORTS+1);

    wire [VX_MEM_PORTS-1:0] mem_req_fire, mem_rsp_fire;
    wire [VX_MEM_PORTS-1:0] mem_rd_req_fire, mem_wr_req_fire;

    for (genvar i = 0; i < VX_MEM_PORTS; ++i) begin : g_perf_ctrs
        assign mem_req_fire[i] = mem_req_valid[i] & mem_req_ready[i];
        assign mem_rsp_fire[i] = mem_rsp_valid[i] & mem_rsp_ready[i];
        assign mem_rd_req_fire[i] = mem_req_fire[i] & ~mem_req_rw[i];
        assign mem_wr_req_fire[i] = mem_req_fire[i] & mem_req_rw[i];
    end

    wire [MEM_PORTS_CTR_W-1:0] perf_mem_reads_per_cycle;
    wire [MEM_PORTS_CTR_W-1:0] perf_mem_writes_per_cycle;
    wire [MEM_PORTS_CTR_W-1:0] perf_mem_rsps_per_cycle;

    `POP_COUNT(perf_mem_reads_per_cycle, mem_rd_req_fire);
    `POP_COUNT(perf_mem_writes_per_cycle, mem_wr_req_fire);
    `POP_COUNT(perf_mem_rsps_per_cycle, mem_rsp_fire);

    reg [PERF_CTR_BITS-1:0] perf_mem_pending_reads;

    always @(posedge clk) begin
        if (reset) begin
            perf_mem_pending_reads <= '0;
        end else begin
            perf_mem_pending_reads <= $signed(perf_mem_pending_reads) +
                PERF_CTR_BITS'($signed((MEM_PORTS_CTR_W+1)'(perf_mem_reads_per_cycle) - (MEM_PORTS_CTR_W+1)'(perf_mem_rsps_per_cycle)));
        end
    end

    always @(posedge clk) begin
        if (reset) begin
            mem_perf <= '0;
        end else begin
            mem_perf.reads <= mem_perf.reads + PERF_CTR_BITS'(perf_mem_reads_per_cycle);
            mem_perf.writes <= mem_perf.writes + PERF_CTR_BITS'(perf_mem_writes_per_cycle);
            mem_perf.latency <= mem_perf.latency + perf_mem_pending_reads;
        end
    end

`endif

    // dump device configuration
    initial begin
        `TRACE(0, ("CONFIGS: num_threads=%0d, num_warps=%0d, num_cores=%0d, num_clusters=%0d, socket_size=%0d, local_mem_base=0x%0h, num_barriers=%0d\n",
                    `VX_CFG_NUM_THREADS, `VX_CFG_NUM_WARPS, `VX_CFG_NUM_CORES, `VX_CFG_NUM_CLUSTERS, `VX_CFG_SOCKET_SIZE, `VX_MEM_LMEM_BASE_ADDR, `VX_CFG_NUM_BARRIERS))
    end

`ifdef DBG_TRACE_MEM
    for (genvar i = 0; i < VX_MEM_PORTS; ++i) begin : g_trace
        always @(posedge clk) begin
            if (mem_bus_if[i].req_valid && mem_bus_if[i].req_ready) begin
                if (mem_bus_if[i].req_data.rw) begin
                    `TRACE(2, ("%t: MEM Wr Req[%0d]: addr=0x%0h, byteen=0x%h, data=0x%h, tag=0x%0h (#%0d)\n", $time, i, `TO_FULL_ADDR(mem_bus_if[i].req_data.addr), mem_bus_if[i].req_data.byteen, mem_bus_if[i].req_data.data, mem_bus_if[i].req_data.tag.value, mem_bus_if[i].req_data.tag.uuid))
                end else begin
                    `TRACE(2, ("%t: MEM Rd Req[%0d]: addr=0x%0h, byteen=0x%h, tag=0x%0h (#%0d)\n", $time, i, `TO_FULL_ADDR(mem_bus_if[i].req_data.addr), mem_bus_if[i].req_data.byteen, mem_bus_if[i].req_data.tag.value, mem_bus_if[i].req_data.tag.uuid))
                end
            end
            if (mem_bus_if[i].rsp_valid && mem_bus_if[i].rsp_ready) begin
                `TRACE(2, ("%t: MEM Rd Rsp[%0d]: data=0x%h, tag=0x%0h (#%0d)\n", $time, i, mem_bus_if[i].rsp_data.data, mem_bus_if[i].rsp_data.tag.value, mem_bus_if[i].rsp_data.tag.uuid))
            end
        end
    end
`endif

`ifdef SIMULATION
    always @(posedge clk) begin
        $fflush(); // flush stdout buffer
    end
`endif

endmodule
