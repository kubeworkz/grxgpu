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

// FP6 shares the FP8 lane shape: one element per byte (six bits are padded to
// eight so a 32-bit word holds four elements), so a lane reduces two elements
// out of a 16-bit half exactly like VX_tcu_tfr_mul_f8.
//
// Subnormals are handled by rewriting them as exponent field 1 with the
// implicit bit cleared, which keeps man/2^m * 2^(field - bias) exact for any
// number of subnormal steps. The FP4 datapath instead folds the single e2m1
// subnormal step into the mantissa, which does not generalise: E3M2 has three
// subnormal steps and E2M3 has seven.
//
// OCP MX v1.1 5.3.2 defines no Inf/NaN encodings here, so all 64 codes are
// finite and the exceptions stay clear.
module VX_tcu_tfr_mul_f6 import VX_tcu_pkg::*;
#(
    parameter `STRING INSTANCE_ID = "",
    parameter N     = 2,
    parameter TCK   = 2 * N,
    parameter W     = 25,
    parameter WA    = 28,
    parameter EXP_W = 10,
    parameter USE_DSP = 0   // map mantissa multipliers onto DSP48 slices
) (
    input wire                      clk,
    input wire                      valid_in,
    input wire [31:0]               req_id,

    input wire [TCU_MAX_INPUTS-1:0] vld_mask,
    input wire [3:0]                fmt_f,

    input wire [N-1:0][31:0]        a_row,
    input wire [N-1:0][31:0]        b_col,
`ifdef VX_CFG_TCU_MX_ENABLE
    input wire [7:0]                sf_a,
    input wire [7:0]                sf_b,
`endif

    output logic [TCK-1:0][24:0]      result_sig,
    output logic [TCK-1:0][EXP_W-1:0] result_exp,
    output fedp_excep_t [TCK-1:0]     exceptions
);
    `UNUSED_SPARAM (INSTANCE_ID)
    `UNUSED_VAR ({clk, req_id, valid_in})
    `UNUSED_VAR (vld_mask)

    localparam F32_BIAS  = 127;
    localparam S_FP32    = 23;
    localparam S_SUPER   = 22;
    localparam BIAS_BASE = F32_BIAS + 2*(S_FP32 - S_SUPER) - W + WA - 1 + 128;

    // E3M2: bias 3, two explicit mantissa bits. The mantissa is left aligned
    // into four bits so both encodings share one multiplier and one datapath;
    // the extra factor of two per operand is taken off the bias constant.
    localparam E_E3M2   = VX_tcu_pkg::exp_bits(TCU_MXFP6_ID);
    localparam B_E3M2   = (1 << (E_E3M2 - 1)) - 1;
    localparam [7:0] BIAS_CONST_MXFP6 = 8'(BIAS_BASE - 2*B_E3M2);

    // E2M3: bias 1, three explicit mantissa bits, four-bit mantissa as-is.
    localparam E_E2M3   = VX_tcu_pkg::exp_bits(TCU_NVFP6_ID);
    localparam B_E2M3   = (1 << (E_E2M3 - 1)) - 1;
    // The scale factor is e4m3: its mantissa multiplies into the term and its
    // exponent is added. Each scale mantissa is a four-bit field, so the 8x8
    // product carries another 2^6, and the two scale exponents carry the usual
    // -2*7. The term is shifted by 8 rather than 16 only because the 16-bit
    // scale product already sits above the element product, which hands 2^8
    // back to the constant.
    localparam SF_EXP_BIAS = 7;
    localparam SF_MAN_BITS = 3;
    localparam [7:0] BIAS_CONST_NVFP6 =
        8'(BIAS_BASE - 2*B_E2M3 - 2*SF_EXP_BIAS - 2*SF_MAN_BITS + 8);

    for (genvar i = 0; i < TCK; ++i) begin : g_lane

        localparam K_WORD = i / 2;

        wire is_nv = (4'(fmt_f) == 4'(TCU_NVFP6_ID));

        wire [1:0] lane_valid = {vld_mask[i * 4 + 2], vld_mask[i * 4 + 0]};

        wire [1:0][4:0] ea_sel, eb_sel;
        wire [1:0][3:0] ma_sel, mb_sel;
        wire [1:0]      zero_sel, sign_sel;

        for (genvar j = 0; j < 2; ++j) begin : g_extract
            localparam OFF = (i % 2) * 16 + j * 8;

            // Six significant bits, padded to a byte by the storage format.
            wire [5:0] raw_a = a_row[K_WORD][OFF +: 6];
            wire [5:0] raw_b = b_col[K_WORD][OFF +: 6];

            logic [3:0] man_a, man_b;
            logic [4:0] exp_a, exp_b;
            logic       zero_a, zero_b, norm_a, norm_b;

            // A subnormal is rewritten as exponent field 1 with the implicit
            // bit cleared, which keeps man/2^m * 2^(field - bias) exact for any
            // number of subnormal steps. The implicit bit comes from the
            // exponent field alone: a subnormal has a clear exponent but a
            // live mantissa, so the whole code being nonzero does not make it
            // normal.
            always_comb begin
                if (is_nv) begin // E2M3: s[5] e[4:3] m[2:0]
                    zero_a = ~|raw_a[4:0];
                    zero_b = ~|raw_b[4:0];
                    norm_a = |raw_a[4:3];
                    norm_b = |raw_b[4:3];
                    man_a  = {norm_a, raw_a[2:0]};
                    man_b  = {norm_b, raw_b[2:0]};
                    exp_a  = norm_a ? {1'b0, raw_a[4:3]} : 5'd1;
                    exp_b  = norm_b ? {1'b0, raw_b[4:3]} : 5'd1;
                end else begin   // E3M2: s[5] e[4:2] m[1:0]
                    zero_a = ~|raw_a[4:0];
                    zero_b = ~|raw_b[4:0];
                    norm_a = |raw_a[4:2];
                    norm_b = |raw_b[4:2];
                    man_a  = {norm_a, raw_a[1:0], 1'b0};
                    man_b  = {norm_b, raw_b[1:0], 1'b0};
                    exp_a  = norm_a ? {1'b0, raw_a[4:2]} : 5'd1;
                    exp_b  = norm_b ? {1'b0, raw_b[4:2]} : 5'd1;
                end
            end

            assign ea_sel[j]   = exp_a;
            assign eb_sel[j]   = exp_b;
            assign ma_sel[j]   = man_a;
            assign mb_sel[j]   = man_b;
            assign sign_sel[j] = raw_a[5] ^ raw_b[5];
            assign zero_sel[j] = zero_a | zero_b;
        end

        wire [5:0] pre_sum_0, pre_sum_1;

        VX_ks_adder #(
            .N(6),
            .BYPASS(`FORCE_BUILTIN_ADDER(6))
        ) exp_add1_0 (
            .dataa(6'(ea_sel[0])),
            .datab(6'(eb_sel[0])),
            .cin(1'b0),
            .sum(pre_sum_0),
            `UNUSED_PIN(cout)
        );

        VX_ks_adder #(
            .N(6),
            .BYPASS(`FORCE_BUILTIN_ADDER(6))
        ) exp_add1_1 (
            .dataa(6'(ea_sel[1])),
            .datab(6'(eb_sel[1])),
            .cin(1'b0),
            .sum(pre_sum_1),
            `UNUSED_PIN(cout)
        );

        wire v0 = ~zero_sel[0] && lane_valid[0];
        wire v1 = ~zero_sel[1] && lane_valid[1];

        wire [6:0] diff_0_minus_1 = {1'b0, pre_sum_0} - {1'b0, pre_sum_1};
        wire [6:0] diff_1_minus_0 = {1'b0, pre_sum_1} - {1'b0, pre_sum_0};
        `UNUSED_VAR (diff_1_minus_0[6])

        wire term0_ge_term1 = ~diff_0_minus_1[6];
        wire term0_is_max = (v0 & ~v1) || (v1 & term0_ge_term1);
        wire diff_sign = term0_is_max;

        wire [5:0] diff_abs = term0_is_max ? diff_0_minus_1[5:0] : diff_1_minus_0[5:0];
        wire [5:0] max_pre_sum = term0_is_max ? pre_sum_0 : pre_sum_1;

        wire [7:0] bias_sel = is_nv ? BIAS_CONST_NVFP6 : BIAS_CONST_MXFP6;

        // Element mantissa products: four-bit operands in both encodings.
        wire [1:0][7:0] man_prod;
        VX_tcu_tfr_wmul #(
            .N       (4),
            .LANES   (2),
            .USE_DSP (USE_DSP)
        ) wtmul (
            .a (ma_sel),
            .b (mb_sel),
            .p (man_prod)
        );

    `ifdef VX_CFG_TCU_MX_ENABLE
        // e4m3 scale factor: mantissa multiplies into the term product.
        wire [3:0] sf_man_a = {1'b1, sf_a[2:0]};
        wire [3:0] sf_man_b = {1'b1, sf_b[2:0]};
        wire [3:0] sf_exp_a = sf_a[6:3];
        wire [3:0] sf_exp_b = sf_b[6:3];
        `UNUSED_VAR ({sf_a[7], sf_b[7]})

        wire [7:0] sf_man_prod;
        VX_tcu_tfr_wmul #(
            .N       (4),
            .USE_DSP (USE_DSP)
        ) sf_wtmul (
            .a (sf_man_a),
            .b (sf_man_b),
            .p (sf_man_prod)
        );

        wire [1:0][15:0] nv_term_prod;
        VX_tcu_tfr_wmul #(
            .N        (8),
            .M        (8),
            .LANES    (2),
            .SHARED_B (1),
            .USE_DSP  (USE_DSP)
        ) nv_tmul (
            .a (man_prod),
            .b ({8'b0, sf_man_prod}),
            .p (nv_term_prod)
        );

        wire [EXP_W-1:0] bias_cpa_sum, bias_cpa_carry;
        // BIAS_CONST_NVFP6 already carries both scale biases and the 2^-3 each
        // scale mantissa contributes, so only the scale exponents are summed
        // here. e8m0 scales carry no mantissa, so their 2*127 is taken out here
        // instead.
        wire [3*EXP_W-1:0] sf_comp = is_nv
            ? {EXP_W'(sf_exp_a), EXP_W'(sf_exp_b), EXP_W'(0)}
            : {EXP_W'(sf_a),     EXP_W'(sf_b),     -EXP_W'(254)};
        VX_csa_tree #(
            .N(4),
            .W(EXP_W),
            .S(EXP_W)
        ) exp_sf_csa (
            .operands ({EXP_W'(bias_sel), sf_comp}),
            .sum      (bias_cpa_sum),
            .carry    (bias_cpa_carry)
        );
        wire [EXP_W-1:0] bias_sel_cpa;
        VX_ks_adder #(
            .N(EXP_W),
            .BYPASS(`FORCE_BUILTIN_ADDER(EXP_W))
        ) exp_bias_add (
            .dataa (bias_cpa_sum),
            .datab (bias_cpa_carry),
            .cin   (1'b0),
            .sum   (bias_sel_cpa),
            `UNUSED_PIN(cout)
        );
    `else
        wire [EXP_W-1:0] bias_sel_cpa = EXP_W'(bias_sel);
    `endif

        wire [EXP_W-1:0] final_exp;
        VX_ks_adder #(
            .N(EXP_W),
            .BYPASS(`FORCE_BUILTIN_ADDER(EXP_W))
        ) exp_final_add (
            .dataa (EXP_W'(max_pre_sum)),
            .datab (EXP_W'(bias_sel_cpa)),
            .cin   (1'b0),
            .sum   (final_exp),
            `UNUSED_PIN(cout)
        );

        // A 16-bit scale-factor product needs eight bits of headroom, the
        // plain element product sixteen; both land in the same 24-bit field.
        wire [1:0][23:0] term_mag;
    `ifdef VX_CFG_TCU_MX_ENABLE
        for (genvar j = 0; j < 2; ++j) begin : g_mag
            assign term_mag[j] = is_nv ? {nv_term_prod[j], 8'b0} : {man_prod[j], 16'b0};
        end
    `else
        for (genvar j = 0; j < 2; ++j) begin : g_mag
            assign term_mag[j] = {man_prod[j], 16'b0};
        end
    `endif

        wire [23:0] term_mag_v0 = term_mag[0] & {24{lane_valid[0]}};
        wire [23:0] term_mag_v1 = term_mag[1] & {24{lane_valid[1]}};

        wire [23:0] prod_max = diff_sign ? term_mag_v0 : term_mag_v1;
        wire [23:0] prod_min = diff_sign ? term_mag_v1 : term_mag_v0;
        wire        sign_max = diff_sign ? sign_sel[0] : sign_sel[1];
        wire        sign_min = diff_sign ? sign_sel[1] : sign_sel[0];

        // Alignment
        wire diff_ge_32 = diff_abs[5];
        wire [4:0] shamt = diff_abs[4:0];
        wire [23:0] sig_min_shifted = diff_ge_32 ? 24'b0 : (prod_min >> shamt);

        // Add/sub reduction
        wire [24:0] sig_max_ext = {1'b0, prod_max};
        wire [24:0] sig_min_ext = {1'b0, sig_min_shifted};

        wire do_sub = sign_sel[0] ^ sign_sel[1];

        wire [24:0] add_raw;
        VX_ks_adder #(
            .N(25),
            .BYPASS(`FORCE_BUILTIN_ADDER(25))
        ) add_adder (
            .dataa (sig_max_ext),
            .datab (sig_min_ext),
            .cin   (1'b0),
            .sum   (add_raw),
            `UNUSED_PIN(cout)
        );

        wire [24:0] sub_raw;
        VX_ks_adder #(
            .N(25),
            .BYPASS(`FORCE_BUILTIN_ADDER(25))
        ) sub_adder (
            .dataa (sig_max_ext),
            .datab (~sig_min_ext),
            .cin   (1'b1),
            .sum   (sub_raw),
            `UNUSED_PIN(cout)
        );

        wire sub_neg = sub_raw[24];
        wire [24:0] sub_abs = sub_neg ? -sub_raw : sub_raw;
        wire [24:0] sig_add_raw = do_sub ? sub_abs : add_raw;

        // Scaling by 1 avoids renormalization.
        wire [23:0] sig_add = sig_add_raw[24:1];
        `UNUSED_VAR (sig_add_raw[0])

        wire pre_sum_eq = (pre_sum_0 == pre_sum_1);
        wire mag_is_equal = pre_sum_eq && (prod_max == prod_min);
        wire is_zero_out = do_sub && mag_is_equal;

        wire sig_sign_raw = sub_neg ? sign_min : sign_max;
        wire sig_sign = is_zero_out ? 1'b0 : sig_sign_raw;

        assign result_sig[i] = {sig_sign, sig_add};
        assign result_exp[i] = ((v0 || v1) && !is_zero_out) ? final_exp : '0;

        assign exceptions[i].is_nan = 1'b0;
        assign exceptions[i].is_inf = 1'b0;
        assign exceptions[i].sign   = sig_sign;

    end

endmodule
