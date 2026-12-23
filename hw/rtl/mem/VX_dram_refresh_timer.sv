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

module VX_dram_refresh_timer #(
    parameter ENABLE = 0,
    parameter [31:0] T_REFI = 32'd3124
) (
    input  wire clk,
    input  wire reset,
    input  wire ready,
    output wire refresh_req
);
    localparam [31:0] INTERVAL = (T_REFI > 32'd1) ? T_REFI : 32'd2;

    reg [31:0] count;
    reg req_r;

    always_ff @(posedge clk) begin
        if (reset) begin
            count <= 32'd0;
            req_r <= 1'b0;
        end else if (!ENABLE || !ready) begin
            count <= 32'd0;
            req_r <= 1'b0;
        end else if (count >= INTERVAL - 32'd1) begin
            count <= 32'd0;
            req_r <= 1'b1;
        end else begin
            count <= count + 32'd1;
            req_r <= 1'b0;
        end
    end

    assign refresh_req = req_r;
endmodule
