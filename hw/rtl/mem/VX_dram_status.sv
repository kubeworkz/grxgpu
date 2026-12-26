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

// DCR readout for per-channel DRAM ECC state. Register map is defined in
// VX_types.toml [dcr_dram]; each channel owns four consecutive addresses.
module VX_dram_status import VX_gpu_pkg::*; #(
    parameter NUM_CHANNELS = VX_DRAM_CHANNELS
) (
    input  wire                         clk,
    input  wire                         reset,

    input  wire                         req_valid,
    input  wire                         req_rw,
    input  wire [VX_DCR_ADDR_WIDTH-1:0] req_addr,
    input  wire [VX_DCR_DATA_WIDTH-1:0] req_data,

    output wire                         rsp_valid,
    output wire [VX_DCR_DATA_WIDTH-1:0] rsp_data,

    input  wire [NUM_CHANNELS*32-1:0]   ecc_corrected_count,
    input  wire [NUM_CHANNELS*32-1:0]   ecc_uncorrected_count,
    input  wire [NUM_CHANNELS-1:0]      ecc_fault_sticky,
    input  wire [NUM_CHANNELS-1:0]      ecc_fault_uncorrected,
    input  wire [NUM_CHANNELS*8-1:0]    ecc_last_syndrome,
    output wire [NUM_CHANNELS-1:0]      ecc_fault_clear
);
    localparam [VX_DCR_ADDR_WIDTH-1:0] BASE = `VX_DCR_DRAM_STATE_BEGIN;
    localparam [VX_DCR_ADDR_WIDTH-1:0] END  = `VX_DCR_DRAM_STATE_END;
    localparam integer STRIDE = `VX_DCR_DRAM_CH_STRIDE;
    localparam [1:0] CORRECTED_OFF = `VX_DCR_DRAM_CORRECTED_OFF;
    localparam [1:0] UNCORRECTED_OFF = `VX_DCR_DRAM_UNCORRECTED_OFF;
    localparam [1:0] FAULT_OFF = `VX_DCR_DRAM_FAULT_OFF;
    localparam [1:0] CLEAR_OFF = `VX_DCR_DRAM_CLEAR_OFF;

    `STATIC_ASSERT(STRIDE == 4, ("DRAM status channel stride must be four"))
    `STATIC_ASSERT(NUM_CHANNELS <= 4, ("DRAM status register map supports up to four channels"))
    `UNUSED_VAR (req_data[VX_DCR_DATA_WIDTH-1:1])

    wire in_range = req_valid && (req_addr >= BASE) && (req_addr < END);
    wire [VX_DCR_ADDR_WIDTH-1:0] rel_addr = req_addr - BASE;
    wire [VX_DCR_ADDR_WIDTH-1:0] ch_index = rel_addr >> 2;
    wire [1:0] reg_index = rel_addr[1:0];

    reg                         rsp_valid_r;
    reg [VX_DCR_DATA_WIDTH-1:0] rsp_data_r;
    reg [NUM_CHANNELS-1:0]      ecc_fault_clear_r;

    always @(posedge clk) begin
        if (reset) begin
            rsp_valid_r <= 1'b0;
            rsp_data_r <= '0;
            ecc_fault_clear_r <= '0;
        end else begin
            rsp_valid_r <= 1'b0;
            ecc_fault_clear_r <= '0;
            if (in_range) begin
                if (req_rw) begin
                    if ((reg_index == CLEAR_OFF) && req_data[0]) begin
                        for (int c = 0; c < NUM_CHANNELS; ++c) begin
                            if (ch_index == c[VX_DCR_ADDR_WIDTH-1:0]) begin
                                ecc_fault_clear_r[c] <= 1'b1;
                            end
                        end
                    end
                end else begin
                    rsp_valid_r <= 1'b1;
                    rsp_data_r <= '0;
                    for (int c = 0; c < NUM_CHANNELS; ++c) begin
                        if (ch_index == c[VX_DCR_ADDR_WIDTH-1:0]) begin
                            case (reg_index)
                                CORRECTED_OFF: begin
                                    rsp_data_r <= ecc_corrected_count[c*32 +: 32];
                                end
                                UNCORRECTED_OFF: begin
                                    rsp_data_r <= ecc_uncorrected_count[c*32 +: 32];
                                end
                                FAULT_OFF: begin
                                    rsp_data_r <= {
                                        16'd0,
                                        ecc_last_syndrome[c*8 +: 8],
                                        6'd0,
                                        ecc_fault_uncorrected[c],
                                        ecc_fault_sticky[c]
                                    };
                                end
                                default: begin
                                    rsp_data_r <= '0;
                                end
                            endcase
                        end
                    end
                end
            end
        end
    end

    assign rsp_valid = rsp_valid_r;
    assign rsp_data = rsp_data_r;
    assign ecc_fault_clear = ecc_fault_clear_r;
endmodule
