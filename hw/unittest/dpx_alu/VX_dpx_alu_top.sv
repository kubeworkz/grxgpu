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

// Bench wrapper around the integer ALU's fused (DPX) path. One VX_alu_int
// instance per sub-op, all fed the same operands on every cycle, so the driver
// checks the whole op set per input triple instead of paying a cycle each.
// Operands are broadcast to all lanes: every lane runs the same comparison
// chain, and result_lanes_equal reports whether they agreed, which is what a
// lane-dependent decode bug would break.

module VX_dpx_alu_top import VX_gpu_pkg::*; #(
    parameter `STRING INSTANCE_ID = "",
    parameter NUM_LANES = `VX_CFG_NUM_ALU_LANES,
    parameter NUM_OPS   = 8,
    parameter HI_BITS   = (`VX_CFG_XLEN > 32) ? (`VX_CFG_XLEN - 32) : 1
) (
    input wire                              clk,
    input wire                              reset,

    input wire                              execute_valid,
    input wire [31:0]                       execute_a_lo,
    input wire [31:0]                       execute_b_lo,
    input wire [31:0]                       execute_c_lo,
    input wire [HI_BITS-1:0]                execute_a_hi,
    input wire [HI_BITS-1:0]                execute_b_hi,
    input wire [HI_BITS-1:0]                execute_c_hi,

    output wire                             result_valid [NUM_OPS],
    output wire [31:0]                      result_lo [NUM_OPS],
    output wire [HI_BITS-1:0]               result_hi [NUM_OPS],
    output wire                             result_lanes_equal [NUM_OPS]
);

    // Operands split into 32-bit halves at the ports so the driver never has to
    // build a wide Verilator signal.
    wire [`VX_CFG_XLEN-1:0] opnd_a;
    wire [`VX_CFG_XLEN-1:0] opnd_b;
    wire [`VX_CFG_XLEN-1:0] opnd_c;

    if (`VX_CFG_XLEN > 32) begin : g_wide_opnd
        assign opnd_a = {execute_a_hi, execute_a_lo};
        assign opnd_b = {execute_b_hi, execute_b_lo};
        assign opnd_c = {execute_c_hi, execute_c_lo};
    end else begin : g_narrow_opnd
        assign opnd_a = execute_a_lo;
        assign opnd_b = execute_b_lo;
        assign opnd_c = execute_c_lo;
        // Present for the driver's uniform interface; the narrow operand is
        // entirely in the low half.
        `UNUSED_VAR ({execute_a_hi, execute_b_hi, execute_c_hi})
    end

    // The ALU drives a branch request and an execute-ready per instance; this
    // bench is not a branch test and always leaves room, so the two are folded
    // into one sink instead of being read.
    wire [NUM_OPS-1:0] alu_unused;

    for (genvar op = 0; op < NUM_OPS; ++op) begin : g_op

        localparam [INST_DPX_BITS-1:0] DPX_OP = INST_DPX_BITS'(op);

        VX_execute_if #(
            .data_t (alu_execute_t)
        ) execute_if ();

        VX_result_if #(
            .data_t (alu_result_t)
        ) result_if ();

        VX_branch_ctl_if branch_ctl_if ();

        // Only the DPX fields matter; everything else is tied at zero so a
        // stray field cannot quietly change the result.
        alu_execute_t exec;
        wire [`VX_CFG_XLEN-1:0] res0;
        wire [NUM_LANES-1:0] lane_equal;

        always @(*) begin
            exec = '0;
            exec.header.tmask = '1;
            exec.op_type = INST_OP_BITS'(INST_ALU_DPX);
            exec.op_args.alu.xtype = ALU_TYPE_OTHER;
            exec.op_args.alu.imm20 = {{(20 - INST_DPX_BITS){1'b0}}, DPX_OP};
            exec.rs1_data = {NUM_LANES{opnd_a}};
            exec.rs2_data = {NUM_LANES{opnd_b}};
            exec.rs3_data = {NUM_LANES{opnd_c}};
        end

        assign execute_if.valid = execute_valid;
        assign execute_if.data  = exec;
        assign result_if.ready  = 1'b1;

        VX_alu_int #(
            .INSTANCE_ID (`SFORMATF(("%s-dpx%0d", INSTANCE_ID, op))),
            .BLOCK_IDX   (0),
            .NUM_LANES   (NUM_LANES)
        ) alu_int (
            .clk           (clk),
            .reset         (reset),
            .execute_if    (execute_if),
            .result_if     (result_if),
            .branch_ctl_if (branch_ctl_if)
        );

        assign res0 = result_if.data.data[0];

        assign result_valid[op] = result_if.valid;
        assign result_lo[op] = res0[31:0];

        if (`VX_CFG_XLEN > 32) begin : g_wide_result
            assign result_hi[op] = res0[`VX_CFG_XLEN-1:32];
        end else begin : g_narrow_result
            assign result_hi[op] = 1'b0;
        end

        for (genvar l = 0; l < NUM_LANES; ++l) begin : g_lane
            assign lane_equal[l] = (result_if.data.data[l] == res0);
        end
        assign result_lanes_equal[op] = &lane_equal;

        assign alu_unused[op] = ^{
            execute_if.ready,
            branch_ctl_if.valid,
            branch_ctl_if.wid,
            branch_ctl_if.taken,
            branch_ctl_if.dest,
            branch_ctl_if.is_trap,
            branch_ctl_if.is_mret,
            branch_ctl_if.trap_cause
        };
    end

    `UNUSED_VAR (alu_unused)

endmodule
