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

// Hsiao SECDED codec. Data columns have odd weight three or more; check
// columns are the unit vectors. A single-bit error produces an odd-weight
// syndrome that matches one column; a double-bit error produces a nonzero
// even-weight syndrome that matches none.
module VX_ecc_secded #(
    parameter DATAW = 64,
    parameter CODEW = (DATAW == 64) ? 8 : 7
) (
    input  wire [DATAW-1:0] data_in,
    output wire [CODEW-1:0] check_out,

    input  wire [DATAW-1:0] dec_data,
    input  wire [CODEW-1:0] dec_check,
    output reg  [DATAW-1:0] cor_data,
    output wire [CODEW-1:0] syndrome,
    output reg              correctable,
    output reg              uncorrectable
);
    function automatic [7:0] enc64(input [63:0] d);
        begin
            enc64[0] = ^(d & 64'hff000000001fffff);
            enc64[1] = ^(d & 64'hff00000fffe0003f);
            enc64[2] = ^(d & 64'hff003ff003e007c1);
            enc64[3] = ^(d & 64'h0f0fc0f03c207842);
            enc64[4] = ^(d & 64'h7171c711c4438884);
            enc64[5] = ^(d & 64'h92b65926488c9108);
            enc64[6] = ^(d & 64'ha4daaa4a91152210);
            enc64[7] = ^(d & 64'h48ed348d221a4420);
        end
    endfunction

    function automatic [7:0] col64(input integer idx);
        begin
            case (idx)
                0: col64 = 8'h07;  1: col64 = 8'h0b;  2: col64 = 8'h13;  3: col64 = 8'h23;
                4: col64 = 8'h43;  5: col64 = 8'h83;  6: col64 = 8'h0d;  7: col64 = 8'h15;
                8: col64 = 8'h25;  9: col64 = 8'h45; 10: col64 = 8'h85; 11: col64 = 8'h19;
                12: col64 = 8'h29; 13: col64 = 8'h49; 14: col64 = 8'h89; 15: col64 = 8'h31;
                16: col64 = 8'h51; 17: col64 = 8'h91; 18: col64 = 8'h61; 19: col64 = 8'ha1;
                20: col64 = 8'hc1; 21: col64 = 8'h0e; 22: col64 = 8'h16; 23: col64 = 8'h26;
                24: col64 = 8'h46; 25: col64 = 8'h86; 26: col64 = 8'h1a; 27: col64 = 8'h2a;
                28: col64 = 8'h4a; 29: col64 = 8'h8a; 30: col64 = 8'h32; 31: col64 = 8'h52;
                32: col64 = 8'h92; 33: col64 = 8'h62; 34: col64 = 8'ha2; 35: col64 = 8'hc2;
                36: col64 = 8'h1c; 37: col64 = 8'h2c; 38: col64 = 8'h4c; 39: col64 = 8'h8c;
                40: col64 = 8'h34; 41: col64 = 8'h54; 42: col64 = 8'h94; 43: col64 = 8'h64;
                44: col64 = 8'ha4; 45: col64 = 8'hc4; 46: col64 = 8'h38; 47: col64 = 8'h58;
                48: col64 = 8'h98; 49: col64 = 8'h68; 50: col64 = 8'ha8; 51: col64 = 8'hc8;
                52: col64 = 8'h70; 53: col64 = 8'hb0; 54: col64 = 8'hd0; 55: col64 = 8'he0;
                56: col64 = 8'h1f; 57: col64 = 8'h2f; 58: col64 = 8'h4f; 59: col64 = 8'h8f;
                60: col64 = 8'h37; 61: col64 = 8'h57; 62: col64 = 8'h97; 63: col64 = 8'h67;
                default: col64 = 8'h00;
            endcase
        end
    endfunction

    function automatic [6:0] enc32(input [31:0] d);
        begin
            enc32[0] = ^(d & 32'h00007fff);
            enc32[1] = ^(d & 32'h01ff801f);
            enc32[2] = ^(d & 32'h7e0781e1);
            enc32[3] = ^(d & 32'h8e388e22);
            enc32[4] = ^(d & 32'hb2c93244);
            enc32[5] = ^(d & 32'hd5525488);
            enc32[6] = ^(d & 32'h69a46910);
        end
    endfunction

    function automatic [6:0] col32(input integer idx);
        begin
            case (idx)
                0: col32 = 7'h07;  1: col32 = 7'h0b;  2: col32 = 7'h13;  3: col32 = 7'h23;
                4: col32 = 7'h43;  5: col32 = 7'h0d;  6: col32 = 7'h15;  7: col32 = 7'h25;
                8: col32 = 7'h45;  9: col32 = 7'h19; 10: col32 = 7'h29; 11: col32 = 7'h49;
                12: col32 = 7'h31; 13: col32 = 7'h51; 14: col32 = 7'h61; 15: col32 = 7'h0e;
                16: col32 = 7'h16; 17: col32 = 7'h26; 18: col32 = 7'h46; 19: col32 = 7'h1a;
                20: col32 = 7'h2a; 21: col32 = 7'h4a; 22: col32 = 7'h32; 23: col32 = 7'h52;
                24: col32 = 7'h62; 25: col32 = 7'h1c; 26: col32 = 7'h2c; 27: col32 = 7'h4c;
                28: col32 = 7'h34; 29: col32 = 7'h54; 30: col32 = 7'h64; 31: col32 = 7'h38;
                default: col32 = 7'h00;
            endcase
        end
    endfunction

    generate
        if (DATAW == 64) begin : g_64
            wire [7:0] dec_enc = enc64(dec_data);
            wire [7:0] syndrome_64 = dec_check ^ dec_enc;
            wire [63:0] match;

            assign check_out = enc64(data_in);
            assign syndrome = syndrome_64;

            for (genvar i = 0; i < 64; ++i) begin : g_match
                assign match[i] = (syndrome_64 == col64(i));
            end

            always_comb begin
                cor_data = dec_data;
                correctable = 1'b0;
                uncorrectable = 1'b0;
                if (syndrome_64 != 8'h00) begin
                    if (|match) begin
                        for (integer i = 0; i < 64; ++i) begin
                            if (match[i]) begin
                                cor_data[i] = ~dec_data[i];
                            end
                        end
                        correctable = 1'b1;
                    end else if ((syndrome_64 & (syndrome_64 - 8'd1)) == 8'd0) begin
                        correctable = 1'b1;
                    end else begin
                        uncorrectable = 1'b1;
                    end
                end
            end
        end else begin : g_32
            wire [6:0] dec_enc = enc32(dec_data);
            wire [6:0] syndrome_32 = dec_check ^ dec_enc;
            wire [31:0] match;

            assign check_out = enc32(data_in);
            assign syndrome = syndrome_32;

            for (genvar i = 0; i < 32; ++i) begin : g_match
                assign match[i] = (syndrome_32 == col32(i));
            end

            always_comb begin
                cor_data = dec_data;
                correctable = 1'b0;
                uncorrectable = 1'b0;
                if (syndrome_32 != 7'h00) begin
                    if (|match) begin
                        for (integer i = 0; i < 32; ++i) begin
                            if (match[i]) begin
                                cor_data[i] = ~dec_data[i];
                            end
                        end
                        correctable = 1'b1;
                    end else if ((syndrome_32 & (syndrome_32 - 7'd1)) == 7'd0) begin
                        correctable = 1'b1;
                    end else begin
                        uncorrectable = 1'b1;
                    end
                end
            end
        end
    endgenerate
endmodule
