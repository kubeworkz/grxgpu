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

// Bench wrapper around VX_bar_unit. The packed barrier_t request is split into
// individual ports so the driver presents one field at a time; the global
// barrier bus is tied idle because the bench only exercises local barriers.

module VX_bar_tx_top import VX_gpu_pkg::*; #(
    parameter `STRING INSTANCE_ID = "",
    parameter CORE_ID = 0
) (
    input wire                          clk,
    input wire                          reset,

    input wire                          req_valid,
    input wire [NW_WIDTH-1:0]           req_wid,
    input wire [NB_WIDTH-1:0]           req_id,
    input wire                          req_is_event,
    input wire                          req_is_arrive,
    input wire                          req_is_sync,
    input wire                          req_phase,
    input wire                          req_is_global,
    input wire                          req_is_tx_bytes,
    input wire [BAR_TX_BYTES_W-1:0]     req_tx,
    input wire [BAR_SIZE_W-1:0]         req_size_m1,

    input wire [BAR_ADDR_W-1:0]         read_addr,
    output wire                         read_phase,

    input wire [`VX_CFG_NUM_WARPS-1:0]  active_warps,
    output wire                         unlock_valid,
    output wire [`VX_CFG_NUM_WARPS-1:0] unlock_mask
);
    `UNUSED_SPARAM (INSTANCE_ID)
    `UNUSED_PARAM (CORE_ID)

    VX_gbar_bus_if gbar_bus_if();

    barrier_t req_data;

    always @(*) begin
        req_data = '0;
        req_data.id          = req_id;
        req_data.is_event    = req_is_event;
        req_data.is_global   = req_is_global;
        req_data.is_arrive   = req_is_arrive;
        req_data.is_sync     = req_is_sync;
        req_data.phase       = req_phase;
        req_data.is_tx_bytes = req_is_tx_bytes;
        req_data.tx          = req_tx;
        req_data.size_m1     = req_size_m1;
    end

    VX_bar_unit #(
        .INSTANCE_ID (`SFORMATF(("%s-bar_tx", INSTANCE_ID))),
        .CORE_ID     (CORE_ID)
    ) bar_unit (
        .clk          (clk),
        .reset        (reset),
        .req_valid    (req_valid),
        .req_wid      (req_wid),
        .req_data     (req_data),
        .read_addr    (read_addr),
        .read_phase   (read_phase),
        .gbar_bus_if  (gbar_bus_if),
        .active_warps (active_warps),
        .unlock_valid (unlock_valid),
        .unlock_mask  (unlock_mask)
    );

    // No global barrier is driven in this bench: always accept the request and
    // never answer it.
    assign gbar_bus_if.req_ready = 1'b1;
    assign gbar_bus_if.rsp_valid = 1'b0;
    assign gbar_bus_if.rsp_data  = '0;

    // The unit still drives its global-barrier master port; sink it so the
    // interface signals are not reported as unused.
    wire gbar_unused = ^{gbar_bus_if.req_valid, gbar_bus_if.req_data, gbar_bus_if.rsp_ready};
    `UNUSED_VAR (gbar_unused)

endmodule
