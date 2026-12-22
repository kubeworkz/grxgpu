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

module VX_kmu_arb import VX_gpu_pkg::*; #(
    parameter NUM_INPUTS     = 1,
    parameter NUM_OUTPUTS    = 1,
    parameter NUM_LANES      = 1,
    parameter OUT_BUF        = 0,
    parameter `STRING ARBITER = "R",
    // Grouped fan-out (1 -> N): hold the output that took a cluster's first CTA
    // for every remaining member of that cluster. Cluster members must land in
    // consecutive CTA slots of one core (multicast resolution is core-local and
    // the cluster window is reserved per core), so a per-CTA round-robin would
    // split the cluster across cores.
    parameter GROUPED        = 0
) (
    input wire              clk,
    input wire              reset,

    // input request
    VX_kmu_bus_if.slave  bus_in_if [NUM_INPUTS],

    // output requests
    VX_kmu_bus_if.master bus_out_if [NUM_OUTPUTS]
);
    localparam DATAW = NUM_LANES * $bits(kmu_req_t);

if (GROUPED && (NUM_INPUTS == 1) && (NUM_OUTPUTS > 1)) begin : g_grouped

    `STATIC_ASSERT(NUM_INPUTS == 1, ("GROUPED KMU routing requires a single input"))

    localparam SELW = `LOG2UP(NUM_OUTPUTS);

    wire              in_valid = bus_in_if[0].valid;
    // Only the first CTA of a cluster picks a destination; the members follow.
    wire              new_group = bus_in_if[0].data.is_first_of_cluster;

    reg  [SELW-1:0]   sel_r;

    wire [NUM_OUTPUTS-1:0]            out_ready;
    wire [NUM_OUTPUTS-1:0]            out_valid;
    wire [NUM_OUTPUTS-1:0][DATAW-1:0] out_data;

    // Round-robin pick of an output that can take a CTA, starting after the
    // previous selection so consecutive clusters spread over the outputs.
    wire [SELW:0]            base      = {1'b0, sel_r} + 1'b1;
    wire [2*NUM_OUTPUTS+1:0] ready_dbl = {2'b00, out_ready, out_ready};
    wire [NUM_OUTPUTS-1:0]   cand      = ready_dbl[base +: NUM_OUTPUTS];

    wire [SELW-1:0] cand_idx;
    wire            cand_valid;
    VX_priority_encoder #(
        .N (NUM_OUTPUTS)
    ) pick_pe (
        .data_in    (cand),
        `UNUSED_PIN (onehot_out),
        .index_out  (cand_idx),
        .valid_out  (cand_valid)
    );

    wire [SELW:0] cand_abs  = base + {1'b0, cand_idx};
    wire [SELW:0] cand_mod  = (cand_abs >= (SELW+1)'(NUM_OUTPUTS))
                            ? (cand_abs - (SELW+1)'(NUM_OUTPUTS)) : cand_abs;
    wire [SELW:0] target_ext = (new_group && cand_valid) ? cand_mod : {1'b0, sel_r};
    wire [SELW-1:0] target = target_ext[SELW-1:0];

    wire accept = in_valid && out_ready[target];

    assign bus_in_if[0].ready = out_ready[target];

    always @(posedge clk) begin
        if (reset) begin
            sel_r <= '0;
        end else if (accept && new_group) begin
            sel_r <= target;
        end
    end

    for (genvar i = 0; i < NUM_OUTPUTS; ++i) begin : g_out
        VX_elastic_buffer #(
            .DATAW   (DATAW),
            .SIZE    (`TO_OUT_BUF_SIZE(OUT_BUF)),
            .OUT_REG (`TO_OUT_BUF_REG(OUT_BUF)),
            .LUTRAM  (`TO_OUT_BUF_LUTRAM(OUT_BUF))
        ) out_buf (
            .clk       (clk),
            .reset     (reset),
            .valid_in  (accept && (target == SELW'(i))),
            .ready_in  (out_ready[i]),
            .data_in   (bus_in_if[0].data),
            .data_out  (out_data[i]),
            .valid_out (out_valid[i]),
            .ready_out (bus_out_if[i].ready)
        );
    end

    for (genvar i = 0; i < NUM_OUTPUTS; ++i) begin : g_out_bind
        assign bus_out_if[i].valid = out_valid[i];
        assign bus_out_if[i].data  = out_data[i];
    end

end else begin : g_arb

    wire [NUM_INPUTS-1:0]             valid_in;
    wire [NUM_INPUTS-1:0][DATAW-1:0]  data_in;
    wire [NUM_INPUTS-1:0]             ready_in;

    wire [NUM_OUTPUTS-1:0]            valid_out;
    wire [NUM_OUTPUTS-1:0][DATAW-1:0] data_out;
    wire [NUM_OUTPUTS-1:0]            ready_out;

    for (genvar i = 0; i < NUM_INPUTS; ++i) begin : g_raster_valid
        assign valid_in[i] = bus_in_if[i].valid;
        assign data_in[i]  = bus_in_if[i].data;
        assign bus_in_if[i].ready = ready_in[i];
    end

    VX_stream_arb #(
        .NUM_INPUTS (NUM_INPUTS),
        .NUM_OUTPUTS(NUM_OUTPUTS),
        .DATAW      (DATAW),
        .ARBITER    (ARBITER),
        .OUT_BUF    (OUT_BUF)
    ) arb (
        .clk        (clk),
        .reset      (reset),
        .valid_in   (valid_in),
        .ready_in   (ready_in),
        .data_in    (data_in),
        .data_out   (data_out),
        .valid_out  (valid_out),
        .ready_out  (ready_out),
        `UNUSED_PIN (sel_out)
    );

    for (genvar i = 0; i < NUM_OUTPUTS; ++i) begin : g_raster_bus_out
        assign bus_out_if[i].valid = valid_out[i];
        assign bus_out_if[i].data  = data_out[i];
        assign ready_out[i] = bus_out_if[i].ready;
    end

end

endmodule
