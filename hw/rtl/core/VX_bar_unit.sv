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

module VX_bar_unit import VX_gpu_pkg::*; #(
    parameter `STRING INSTANCE_ID = "",
    parameter CORE_ID = 0
) (
    input wire                clk,
    input wire                reset,

    // local barrier interface
    input wire                req_valid,
    input wire [NW_WIDTH-1:0] req_wid,
    input barrier_t           req_data,
    input wire [BAR_ADDR_W-1:0] read_addr, // valid one cycle before req_valid
    output wire               read_phase,  // asynchronous phase bit return at read_addr

    // global barrier interface
    VX_gbar_bus_if.master gbar_bus_if,

    // scheduler interface
    input wire [`VX_CFG_NUM_WARPS-1:0] active_warps,
    output wire               unlock_valid, // unlock stalled warps
    output wire [`VX_CFG_NUM_WARPS-1:0] unlock_mask // warps to unlock
);
    `UNUSED_SPARAM (INSTANCE_ID)
    `UNUSED_PARAM (CORE_ID)

    //                    warp mask + warp count + event count
    localparam EVENT_WIDTH = `CLOG2(`VX_CFG_MAX_BAR_EVENTS + 1);
    // The count field holds arrived warps for a local barrier and, for a
    // global one, the participating core count saved at arrive (device-wide).
    localparam CNT_WIDTH = `MAX(NW_WIDTH, NGC_WIDTH);
    // The transaction accumulator counts transfer events or bytes depending on
    // the mode bit, so it spans whichever domain is wider.
    localparam ACC_WIDTH = `MAX(EVENT_WIDTH, BAR_TX_BYTES_W + 1);
    localparam BAR_STATEW = `VX_CFG_NUM_WARPS + CNT_WIDTH + ACC_WIDTH + 1;
    localparam USE_GBAR = ((`VX_CFG_NUM_CLUSTERS * `VX_CFG_NUM_CORES) > 1);

    logic [`VX_CFG_NUM_WARPS-1:0] mask_r, mask_n;
    logic [CNT_WIDTH-1:0]  count_r, count_n;
    logic [ACC_WIDTH-1:0]  acc_r, acc_n;
    logic                  tx_mode_r, tx_mode_n;
    logic                  phase_r, phase_n;

    logic                  unlock_valid_n;
    logic [`VX_CFG_NUM_WARPS-1:0] unlock_mask_n;

    logic gbar_req_valid_r, gbar_req_valid_n;
    logic [NB_WIDTH-1:0] gbar_req_id_r, gbar_req_id_n;
    logic [NGC_WIDTH-1:0] gbar_req_size_m1_r, gbar_req_size_m1_n;
    wire gbar_rsp_ready = ~req_valid;
    // A release must update the barrier that was armed, not whatever address
    // the core presents when the response lands: the response is accepted
    // only while no request is in flight, so store_waddr is stale by then.
    wire gbar_rsp_accept = USE_GBAR && gbar_bus_if.rsp_valid && gbar_rsp_ready
                        && (gbar_bus_if.rsp_data.id == gbar_req_id_r);
    wire gbar_arm = USE_GBAR && gbar_req_valid_n && ~gbar_req_valid_r;
    logic [BAR_ADDR_W-1:0] gbar_addr_r;
    logic                  gbar_phase_r;

    wire [`VX_CFG_NUM_WARPS-1:0] wait_mask = ((`VX_CFG_NUM_WARPS)'(1) << req_wid) | mask_r;
    wire [CNT_WIDTH-1:0] next_count = count_r + CNT_WIDTH'(1);
    wire next_phase  = ~phase_r;
    // An attach adds either the declared transfer count or the declared byte
    // count; a release credits one transfer or the tile's bytes, matching how
    // the barrier was armed.
    wire [ACC_WIDTH-1:0] attach_amt = req_data.is_tx_bytes ? ACC_WIDTH'(req_data.tx)
                                                          : (ACC_WIDTH'(req_data.size_m1) + ACC_WIDTH'(1));
    wire [ACC_WIDTH-1:0] credit_amt = tx_mode_r ? ACC_WIDTH'(req_data.tx) : ACC_WIDTH'(1);

    always @(*) begin
        mask_n  = mask_r;
        count_n = count_r;
        acc_n   = acc_r;
        tx_mode_n = tx_mode_r;
        phase_n = phase_r;
        unlock_valid_n = 0;
        unlock_mask_n = 'x;
        gbar_req_valid_n = gbar_req_valid_r;
        gbar_req_id_n = gbar_req_id_r;
        gbar_req_size_m1_n = gbar_req_size_m1_r;

        // local barrier scheduling
        if (req_valid && ~req_data.is_global) begin
            if (req_data.is_event) begin
                // event tracking
                if (req_data.phase) begin
                    // attach/expect_tx: increment by (size_m1 + 1) so that
                    // a software expect_tx(N) adds N events, while legacy
                    // single-event paths (size_m1=0) add 1. The byte form adds
                    // its declared count instead.
                    acc_n = acc_r + attach_amt;
                    tx_mode_n = req_data.is_tx_bytes;
                end else begin
                    // A credit larger than what is pending is a producer bug;
                    // the assert below reports it rather than wrapping.
                    acc_n = (credit_amt > acc_r) ? '0 : (acc_r - credit_amt);
                end
                // unlock warps when the last credit lands and all warps have arrived
                if ((req_data.phase == 0) && (acc_r == credit_amt) && (count_r == 0)) begin
                    mask_n = '0;
                    unlock_valid_n = 1; // release waiting warps
                    unlock_mask_n = mask_r;
                    phase_n = next_phase; // advance phase
                    tx_mode_n = 1'b0;
                end
            end else if (req_data.is_arrive) begin
                // barrier arrival
                if (count_r == CNT_WIDTH'(req_data.size_m1)) begin
                    count_n = '0;
                    if (acc_r == 0) begin
                        mask_n = '0;
                        unlock_valid_n = 1; // release waiting warps
                        unlock_mask_n = req_data.is_sync ? wait_mask : mask_r;
                        phase_n = next_phase; // advance phase
                        tx_mode_n = 1'b0;
                    end else if (req_data.is_sync) begin
                        // Add arriving warp to wait mask
                        mask_n = wait_mask;
                    end
                end else begin
                    count_n = next_count;
                    if (req_data.is_sync) begin
                        mask_n = wait_mask;
                    end
                end
            end else begin
                // barrier waiting
                if (req_data.phase != phase_r) begin
                    unlock_valid_n = 1; // release warp
                    unlock_mask_n = (`VX_CFG_NUM_WARPS)'(1) << req_wid;
                end else begin
                    // add warp to wait list
                    mask_n = wait_mask;
                end
            end
        end
        if (USE_GBAR) begin
            // global barrier scheduling
            if (req_valid && req_data.is_global) begin
                if (req_data.is_event) begin
                    // event tracking
                    if (req_data.phase) begin
                        // expect_tx(N): add (size_m1 + 1), or the byte count
                        acc_n = acc_r + attach_amt;
                        tx_mode_n = req_data.is_tx_bytes;
                    end else begin
                        acc_n = (credit_amt > acc_r) ? '0 : (acc_r - credit_amt);
                    end
                    // unlock warps when the last credit lands and all warps have arrived
                    if ((req_data.phase == 0) && (acc_r == credit_amt) && (wait_mask == active_warps)) begin
                        mask_n = '0;
                        gbar_req_valid_n = 1; // notify global barrier
                        gbar_req_id_n = req_data.id;
                        gbar_req_size_m1_n = NGC_WIDTH'(count_r); // was saved in barrier_arrive
                        tx_mode_n = 1'b0;
                    end
                end else if (req_data.is_arrive) begin
                    // barrier arrival
                    count_n = CNT_WIDTH'(req_data.size_m1); // store participating number of cores
                    if (wait_mask == active_warps && acc_r == 0) begin
                        mask_n = '0;
                        gbar_req_valid_n = 1; // notify global barrier
                        gbar_req_id_n = req_data.id;
                        gbar_req_size_m1_n = NGC_WIDTH'(req_data.size_m1);
                        tx_mode_n = 1'b0;
                    end else begin
                        // Add arriving warp to wait mask
                        mask_n = wait_mask;
                    end
                end else begin
                    // barrier waiting
                    if (req_data.phase != phase_r) begin
                        unlock_valid_n = 1; // release warp
                        unlock_mask_n = (`VX_CFG_NUM_WARPS)'(1) << req_wid;
                    end else begin
                        // add warp to wait list
                        mask_n = wait_mask;
                    end
                end
            end

            // global barrier response handling
            if (gbar_rsp_accept) begin
                unlock_valid_n = 1; // release stalled warps
                unlock_mask_n = active_warps; // release all active warps
            end

            // global barrier request handshake
            if (gbar_req_valid_r && gbar_bus_if.req_ready) begin
                gbar_req_valid_n = 0;
            end
        end
    end

    // Barriers store
    wire [BAR_STATEW-1:0] store_state_rdata;
    wire                  store_phase_rdata;
    wire [BAR_ADDR_W-1:0] store_raddr = read_addr;
    reg [BAR_ADDR_W-1:0]  store_waddr;
    reg [(1 << BAR_ADDR_BITS)-1:0] store_valids;
    // The phase store is read asynchronously at read_addr, so this data is the
    // phase of the address the core presents in the current cycle.
    wire store_phase_rdata_v = store_valids[store_raddr] ? store_phase_rdata : '0;

    // A release writes the armed barrier's entry and toggles its phase; a
    // response broadcast for another barrier must not touch the stores.
    wire [BAR_ADDR_W-1:0] store_waddr_mux = gbar_rsp_accept ? gbar_addr_r : store_waddr;
    wire [BAR_STATEW-1:0] store_state_wdata = gbar_rsp_accept ? '0 : {mask_n, count_n, acc_n, tx_mode_n};
    wire                  store_phase_wdata = gbar_rsp_accept ? ~gbar_phase_r : phase_n;
    wire                  store_write = req_valid || gbar_rsp_accept;

    VX_dp_ram #(
        .DATAW    (BAR_STATEW),
        .SIZE     (1 << BAR_ADDR_BITS),
        .RDW_MODE ("W"),
        .OUT_REG  (1)
    ) barrier_state_store (
        .clk   (clk),
        .reset (reset),
        .read  (1'b1),
        .write (store_write),
        .wren  (1'b1),
        .raddr (store_raddr),
        .waddr (store_waddr_mux),
        .wdata (store_state_wdata),
        .rdata (store_state_rdata)
    );

    VX_dp_ram #(
        .DATAW    (1),
        .SIZE     (1 << BAR_ADDR_BITS),
        .RDW_MODE ("W"),
        .RADDR_REG(1)
    ) barrier_phase_store (
        .clk   (clk),
        .reset (reset),
        .read  (1'b1),
        .write (store_write),
        .wren  (1'b1),
        .raddr (store_raddr),
        .waddr (store_waddr_mux),
        .wdata (store_phase_wdata),
        .rdata (store_phase_rdata)
    );

    // Store reset handling
    wire is_rdw_hazard = store_write && (store_waddr_mux == store_raddr);

    always @(posedge clk) begin
        if (reset) begin
            store_valids <= '0;
            phase_r <= '0;
        end else begin
            if (store_write) begin
                store_valids[store_waddr_mux] <= 1'b1;
            end
            phase_r <= is_rdw_hazard ? store_phase_wdata : store_phase_rdata_v;
        end
        store_waddr <= store_raddr;
    end

    // Capture the armed barrier's address and stored phase: the release lands
    // after the warps stall, when no barrier address is presented. phase_r is
    // the registered read at read_addr, which is the entry the write targets.
    always @(posedge clk) begin
        if (reset) begin
            gbar_addr_r <= '0;
            gbar_phase_r <= 1'b0;
        end else if (gbar_arm) begin
            gbar_addr_r <= store_waddr;
            gbar_phase_r <= phase_r;
        end
    end

    assign {mask_r, count_r, acc_r, tx_mode_r} = store_valids[store_waddr] ? store_state_rdata : '0;

    // Under-credit must raise, not wrap: a byte-mode release can never credit
    // more than the producer declared.
    `RUNTIME_ASSERT(!(req_valid && req_data.is_event && !req_data.phase && (credit_amt > acc_r)),
        ("%t: %s barrier release credits %0d, more than the %0d pending on bar id %0d",
         $time, INSTANCE_ID, credit_amt, acc_r, req_data.id))

    wire phase_async = is_rdw_hazard ? store_phase_wdata : store_phase_rdata_v;

    reg unlock_valid_r;
    reg [`VX_CFG_NUM_WARPS-1:0] unlock_mask_r;

    always @(posedge clk) begin
        if (reset) begin
            unlock_valid_r <= 0;
        end else begin
            unlock_valid_r <= unlock_valid_n;
        end
        unlock_mask_r <= unlock_mask_n;
    end

    assign read_phase   = phase_async;
    assign unlock_valid = unlock_valid_r;
    assign unlock_mask  = unlock_mask_r;

    if (USE_GBAR) begin : g_gbar

        always @(posedge clk) begin
            if (reset) begin
                gbar_req_valid_r <= 0;
            end else begin
                gbar_req_valid_r <= gbar_req_valid_n;
            end
            gbar_req_size_m1_r <= gbar_req_size_m1_n;
            gbar_req_id_r <= gbar_req_id_n;
        end

        assign gbar_bus_if.req_valid        = gbar_req_valid_r;
        assign gbar_bus_if.req_data.id      = gbar_req_id_r;
        assign gbar_bus_if.req_data.size_m1 = gbar_req_size_m1_r;
        assign gbar_bus_if.req_data.core_id = NGC_WIDTH'(CORE_ID); // device-wide
        assign gbar_bus_if.rsp_ready        = gbar_rsp_ready;

    end else begin : g_nogbar

        assign gbar_req_valid_r = 0;
        assign gbar_req_size_m1_r = 'x;
        assign gbar_req_id_r    = 'x;

        assign gbar_bus_if.req_valid = 0;
        assign gbar_bus_if.req_data  = 'x;
        assign gbar_bus_if.rsp_ready = 0;

        `UNUSED_VAR ({gbar_req_valid_n, gbar_req_size_m1_n, gbar_req_id_n})

    end

`ifdef DBG_TRACE_PIPELINE
    always @(posedge clk) begin
        if (req_valid) begin
            `TRACE(2, ("%t: %s req: wid=%0d, bar_id=%0d, is_global=%b, is_event=%b, is_arrive=%b, is_sync=%b, phase=%b, size_m1=%0d\n",
                $time, INSTANCE_ID, req_wid, req_data.id, req_data.is_global, req_data.is_event, req_data.is_arrive, req_data.is_sync, req_data.phase, req_data.size_m1))
        end
        if (USE_GBAR && gbar_req_valid_n && ~gbar_req_valid_r) begin
            `TRACE(2, ("%t: %s global-req: bar_id=%0d, size_m1=%0d\n",
                $time, INSTANCE_ID, gbar_req_id_n, gbar_req_size_m1_n))
        end
        if (USE_GBAR && gbar_bus_if.rsp_valid && gbar_rsp_ready) begin
            `TRACE(2, ("%t: %s global-rsp: bar_id=%0d\n",
                $time, INSTANCE_ID, gbar_bus_if.rsp_data.id))
        end
        if (unlock_valid_n) begin
            `TRACE(2, ("%t: %s unlock: mask=%b\n",
                $time, INSTANCE_ID, unlock_mask_n))
        end
    end
`endif

endmodule
