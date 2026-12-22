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

// Funnel between the SBA, a cluster's memory master ports and the test memory.
//
// The memory model answers one request at a time, so every port is serialized
// behind it. The SBA is served first because a polling debugger must not wait
// behind fetch traffic; the cluster ports then rotate so that no port can be
// starved by the ones ahead of it.
//
// A response is returned whole, tag included: the port that issued the request
// is the L1 that will route it on, so truncating the tag here would misroute it
// inside the socket rather than fail visibly.
//
// DATA_SIZE and TAG_WIDTH must match the interfaces connected to the ports;
// they only exist so the muxed request fields have widths.
module VX_t0_mem_funnel import VX_gpu_pkg::*; #(
    parameter NUM_PORTS = 1,
    parameter DATA_SIZE = 64,
    parameter TAG_WIDTH = UUID_WIDTH + 1
) (
    input wire clk,
    input wire reset,

    VX_mem_bus_if.slave  sba_if,
    VX_mem_bus_if.slave  cluster_if [NUM_PORTS],
    VX_mem_bus_if.master out_if
);
    localparam ADDR_W  = `VX_CFG_MEM_ADDR_WIDTH - `CLOG2(DATA_SIZE);
    localparam OWNER_W = `CLOG2(NUM_PORTS + 1);

    // Owner 0 is the SBA, 1..NUM_PORTS are the cluster ports.
    localparam [OWNER_W-1:0] OWNER_SBA  = '0;
    localparam [OWNER_W-1:0] FIRST_PORT = 'd1;

    localparam ST_IDLE = 1'b0;
    localparam ST_BUSY = 1'b1;

    reg state;
    reg [OWNER_W-1:0] owner;
    reg [OWNER_W-1:0] rr;

    wire [NUM_PORTS:0]        req_valid;
    wire [ADDR_W-1:0]         req_addr   [NUM_PORTS:0];
    wire                      req_rw     [NUM_PORTS:0];
    wire [DATA_SIZE*8-1:0]    req_data   [NUM_PORTS:0];
    wire [DATA_SIZE-1:0]      req_byteen [NUM_PORTS:0];
    wire [MEM_ATTR_WIDTH-1:0] req_attr   [NUM_PORTS:0];
    wire [TAG_WIDTH-1:0]      req_tag    [NUM_PORTS:0];
    wire                      rsp_ready  [NUM_PORTS:0];

    // Flat views: an interface array only accepts constant indices, and the
    // granted port is chosen at runtime.
    assign req_valid[0]   = sba_if.req_valid;
    assign req_addr[0]    = sba_if.req_data.addr;
    assign req_rw[0]      = sba_if.req_data.rw;
    assign req_data[0]    = sba_if.req_data.data;
    assign req_byteen[0]  = sba_if.req_data.byteen;
    assign req_attr[0]    = sba_if.req_data.attr;
    assign req_tag[0]     = sba_if.req_data.tag;
    assign rsp_ready[0]   = sba_if.rsp_ready;

    for (genvar i = 0; i < NUM_PORTS; ++i) begin : g_port_flat
        assign req_valid[i+1]  = cluster_if[i].req_valid;
        assign req_addr[i+1]   = cluster_if[i].req_data.addr;
        assign req_rw[i+1]     = cluster_if[i].req_data.rw;
        assign req_data[i+1]   = cluster_if[i].req_data.data;
        assign req_byteen[i+1] = cluster_if[i].req_data.byteen;
        assign req_attr[i+1]   = cluster_if[i].req_data.attr;
        assign req_tag[i+1]    = cluster_if[i].req_data.tag;
        assign rsp_ready[i+1]  = cluster_if[i].rsp_ready;
    end

    // Grant selection: SBA first, then the cluster ports from the last grant.
    reg found;
    reg [OWNER_W-1:0] sel;
    integer k;

    always @(*) begin
        found = 1'b0;
        sel = OWNER_SBA;
        if (req_valid[0]) begin
            found = 1'b1;
        end else begin
            for (k = 0; k < NUM_PORTS; k = k + 1) begin
                if (!found && (OWNER_W'(k) + FIRST_PORT >= rr) && req_valid[k+1]) begin
                    sel = OWNER_W'(k) + FIRST_PORT;
                    found = 1'b1;
                end
            end
            for (k = 0; k < NUM_PORTS; k = k + 1) begin
                if (!found && (OWNER_W'(k) + FIRST_PORT < rr) && req_valid[k+1]) begin
                    sel = OWNER_W'(k) + FIRST_PORT;
                    found = 1'b1;
                end
            end
        end
    end

    for (genvar i = 0; i < NUM_PORTS; ++i) begin : g_port_ctrl
        assign cluster_if[i].req_ready = !reset && (state == ST_IDLE) && found
                                      && (sel == OWNER_W'(i) + FIRST_PORT)
                                      && out_if.req_ready;
        assign cluster_if[i].rsp_valid = !reset && (state == ST_BUSY)
                                      && (owner == OWNER_W'(i) + FIRST_PORT)
                                      && out_if.rsp_valid;
        assign cluster_if[i].rsp_data  = out_if.rsp_data;
    end

    always @(*) begin
        out_if.req_valid = 1'b0;
        out_if.req_data  = '0;
        out_if.rsp_ready = 1'b0;

        sba_if.req_ready = 1'b0;
        sba_if.rsp_valid = 1'b0;
        sba_if.rsp_data  = '0;

        if (reset) begin
            // A reset can land mid-transaction; the memory model may still be
            // holding a response for the grant that was in flight. Drain it so
            // the model is not left with req_ready low forever.
            out_if.rsp_ready = out_if.rsp_valid;
        end else if (state == ST_IDLE) begin
            if (found) begin
                out_if.req_valid     = 1'b1;
                out_if.req_data.rw   = req_rw[sel];
                out_if.req_data.addr = req_addr[sel];
                out_if.req_data.data = req_data[sel];
                out_if.req_data.byteen = req_byteen[sel];
                out_if.req_data.attr = req_attr[sel];
                out_if.req_data.tag  = req_tag[sel];
                if (sel == OWNER_SBA) begin
                    sba_if.req_ready = out_if.req_ready;
                end
            end
        end else if (owner == OWNER_SBA) begin
            sba_if.rsp_valid = out_if.rsp_valid;
            sba_if.rsp_data  = out_if.rsp_data;
            out_if.rsp_ready = sba_if.rsp_ready;
        end else begin
            out_if.rsp_ready = rsp_ready[owner];
        end
    end

    always @(posedge clk) begin
        if (reset) begin
            state <= ST_IDLE;
            owner <= OWNER_SBA;
            rr <= FIRST_PORT;
        end else if (state == ST_IDLE) begin
            if (found && out_if.req_ready) begin
                owner <= sel;
                // The SBA does not move the rotation, so a debugger polling in
                // a loop cannot reorder the cluster's own traffic.
                if (sel != OWNER_SBA) begin
                    rr <= (sel == OWNER_W'(NUM_PORTS)) ? FIRST_PORT : (sel + OWNER_W'(1));
                end
                state <= ST_BUSY;
            end
        end else if (out_if.rsp_valid && out_if.rsp_ready) begin
            state <= ST_IDLE;
        end
    end

endmodule
