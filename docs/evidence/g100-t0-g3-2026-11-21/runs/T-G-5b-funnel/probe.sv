`include "VX_define.vh"

// Elaborates the funnel and the test memory at the shape a cluster will use:
// two memory ports and a wider tag than the single-core bench carries. There is
// no stimulus; this exists to prove the parameters and widths compile at that
// shape, so the tag path is not silently fixed at the bench's width.
module funnel_probe import VX_gpu_pkg::*; (
    input wire clk,
    input wire reset
);
    localparam NUM_PORTS = 2;
    localparam TAG_WIDTH = 64;

    VX_mem_bus_if #(.DATA_SIZE(64), .TAG_WIDTH(TAG_WIDTH)) sba_if();
    VX_mem_bus_if #(.DATA_SIZE(64), .TAG_WIDTH(TAG_WIDTH)) port_if[NUM_PORTS]();
    VX_mem_bus_if #(.DATA_SIZE(64), .TAG_WIDTH(TAG_WIDTH)) mem_if();

    assign sba_if.req_valid = 1'b0;
    assign sba_if.req_data  = '0;
    assign sba_if.rsp_ready = 1'b1;

    for (genvar i = 0; i < NUM_PORTS; ++i) begin : g_idle
        assign port_if[i].req_valid = 1'b0;
        assign port_if[i].req_data  = '0;
        assign port_if[i].rsp_ready = 1'b1;
    end

    VX_t0_mem_funnel #(
        .NUM_PORTS (NUM_PORTS),
        .DATA_SIZE (64),
        .TAG_WIDTH (TAG_WIDTH)
    ) funnel (
        .clk        (clk),
        .reset      (reset),
        .sba_if     (sba_if),
        .cluster_if (port_if),
        .out_if     (mem_if)
    );

    VX_t0_test_sram #(
        .TAG_WIDTH (TAG_WIDTH)
    ) sram (
        .clk    (clk),
        .reset  (reset),
        .bus_if (mem_if),
        .oob    ()
    );

    `UNUSED_VAR (mem_if.rsp_valid)
endmodule
