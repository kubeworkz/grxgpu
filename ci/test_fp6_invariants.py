"""Invariant guards for the FP6 MX lanes.

Three properties of the FP6 datapath are easy to break in a way that no
functional test notices until much later:

  * the storage shape -- six bits are padded to a byte so that four elements
    share a 32-bit word, which is what lets VX_tcu_tfr_mul_f6 reuse the FP8 lane
    geometry and the runtime's byte-addressed vector loads;
  * the bias constants, which encode the datapath's value convention
    ``value = P * 2**-21 * 2**(Eout - BIAS_BASE)``. A typo in either constant
    keeps the RTL self-consistent -- it still adds the exponents the same way --
    and only shows up as a uniform power-of-two error in results, which a
    tolerance-based check can absorb;
  * the 2**-21 scale itself, which is not a constant anywhere: it is the product
    of the term placement and the sig slice the lane feeds the FEDP.

So the geometry and the constants are re-derived here from the invariant, the
constants are pinned to their values, and the lane's integer path is replayed
against the exact real products of every non-zero code pair. The test reads the
shifts out of the RTL rather than assuming them, so a lane that moves an element
one bit in the product field fails the same way a wrong constant does.

Run directly:  python3 -m pytest ci/test_fp6_invariants.py -q
"""

import re
from fractions import Fraction
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent

TENSOR_CFG = ROOT / "sw" / "common" / "tensor_cfg.h"
TCU_PKG = ROOT / "hw" / "rtl" / "tcu" / "VX_tcu_pkg.sv"
MUL_F6 = ROOT / "hw" / "rtl" / "tcu" / "tfr" / "VX_tcu_tfr_mul_f6.sv"
MUL_F8 = ROOT / "hw" / "rtl" / "tcu" / "tfr" / "VX_tcu_tfr_mul_f8.sv"

# OCP MX: E3M2 carries three exponent and two mantissa bits, E2M3 the reverse.
# This is the format definition the constants are derived from, not a reading of
# the RTL, so a change on either side has to be reconciled here.
FORMATS = {
    "mxfp6": {"exp_bits": 3, "man_bits": 2, "exp_bias": 3, "id": 12, "ele_block": 32},
    "nvfp6": {"exp_bits": 2, "man_bits": 3, "exp_bias": 1, "id": 13, "ele_block": 16},
}

# Pinned by the invariant below; see the module docstring.
BIAS_BASE = 259
BIAS_CONST = {"mxfp6": 253, "nvfp6": 245}
SIG_BIAS = 21

# Unit block scales: an e8m0 127 is 2**0, an e4m3 exponent field 7 with a zero
# mantissa is 1.0.
UNIT_SCALE = {"mxfp6": 0x7F, "nvfp6": 0x38}


def _text(path):
    return path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


def _int_after(text, pattern, what):
    match = re.search(pattern, text, re.MULTILINE)
    assert match is not None, "could not find {} (pattern {!r})".format(what, pattern)
    return int(match.group(1))


def _struct_field(header, name):
    body = re.search(r"struct\s+" + header + r"\s*\{(.*?)\n\};", _text(TENSOR_CFG),
                     re.DOTALL)
    assert body is not None, "no struct {} in {}".format(header, TENSOR_CFG.name)
    return _int_after(body.group(1),
                      r"static\s+constexpr\s+uint32_t\s+" + name + r"\s*=\s*(\d+)\s*;",
                      "{}::{}".format(header, name))


def _pkg_function_arm(function, id_name):
    body = re.search(r"function\s+automatic\s+int\s+" + function + r"\s*\(.*?\n\s*endfunction",
                     _text(TCU_PKG), re.DOTALL)
    assert body is not None, "no function {} in {}".format(function, TCU_PKG.name)
    return _int_after(body.group(0), id_name + r":\s*return\s+(\d+)\s*;",
                      "{} arm {}".format(function, id_name))


def _localparam_expr(text, name):
    match = re.search(r"localparam\s+(?:\[[^\]]*\]\s*)?" + name + r"\s*=\s*([^;]+);",
                      text, re.MULTILINE)
    assert match is not None, "no localparam {} in the lane".format(name)
    return match.group(1).strip()


def _evaluate(expr, symbols):
    """Evaluate a width-cast integer expression, e.g. ``8'(BIAS_BASE - 2*B_E3M2)``."""
    bare = re.sub(r"(?:\d+|[A-Za-z_][A-Za-z0-9_]*)'\(([^()]*)\)", r"(\1)", expr)
    assert re.fullmatch(r"[A-Za-z0-9_ +\-*()]+", bare), \
        "unexpected characters in {!r}".format(expr)
    names = set(re.findall(r"[A-Za-z_][A-Za-z0-9_]*", bare))
    missing = sorted(names - set(symbols))
    assert not missing, "unknown symbols {} in {!r}".format(missing, expr)
    return eval(bare, {"__builtins__": {}}, symbols)  # noqa: S307 - arithmetic on ints


def _concat_value(items, raw, norm, sf=0):
    """Evaluate a SystemVerilog concatenation of literals and raw_a/sf_a slices."""
    value, width = 0, 0
    for item in items:
        item = item.strip()
        match = re.fullmatch(r"(\d+)'b([01]+)", item)
        if match:
            n, v = int(match.group(1)), int(match.group(2), 2)
        else:
            match = re.fullmatch(r"(raw|sf)_[ab]\[(\d+):(\d+)\]", item)
            if match:
                source = raw if match.group(1) == "raw" else sf
                msb, lsb = int(match.group(2)), int(match.group(3))
                n = msb - lsb + 1
                v = (source >> lsb) & ((1 << n) - 1)
            elif item in ("norm_a", "norm_b"):
                n, v = 1, (1 if norm else 0)
            else:
                raise AssertionError(
                    "unknown concatenation item {!r}".format(item))
        value = (value << n) | v
        width += n
    return width, value


def _lane_templates():
    """Parse how the lane builds its four-bit mantissa and exponent per encoding."""
    text = _text(MUL_F6)
    branches = re.search(
        r"if\s*\(is_nv\)\s*begin(.*?)\bend\s*else\s+begin(.*?)\n\s*end",
        text, re.DOTALL)
    assert branches is not None, "the FP6 lane no longer selects its encoding by is_nv"

    templates = {}
    for fmt, body in (("nvfp6", branches.group(1)), ("mxfp6", branches.group(2))):
        man = re.search(r"man_a\s*=\s*\{([^}]*)\}\s*;", body)
        exp = re.search(r"exp_a\s*=\s*norm_a\s*\?\s*\{([^}]*)\}\s*:\s*5'd(\d+)\s*;",
                        body)
        assert man is not None and exp is not None, \
            "{} mantissa/exponent construction moved".format(fmt)
        templates[fmt] = {
            "man": man.group(1).split(","),
            "exp_true": exp.group(1).split(","),
            "exp_false": int(exp.group(2)),
        }
    return templates


def _sf_templates():
    """Parse how the lane builds the e4m3 scale mantissa and its exponent."""
    text = _text(MUL_F6)
    man = re.search(r"sf_man_a\s*=\s*\{([^}]*)\}\s*;", text)
    exp = re.search(r"sf_exp_a\s*=\s*([^;]*);", text)
    assert man is not None and exp is not None, \
        "the FP6 lane no longer reads an e4m3 scale"
    return {"man": man.group(1).split(","), "exp": [exp.group(1).strip()]}


def _scale_constant(branch, sf_exp_bias):
    """The constant operand of an sf_comp branch, e.g. -EXP_W'(2 * SF_EXP_BIAS)."""
    operands = branch.split(",")
    assert len(operands) == 3, "unexpected sf_comp branch {!r}".format(branch)
    return _evaluate(operands[-1].strip(), {"SF_EXP_BIAS": sf_exp_bias})


def _lane_params():
    """Parse the lane's geometry, bias base, constants and product/sig shifts."""
    text = _text(MUL_F6)
    f32_bias = _int_after(text, r"localparam\s+F32_BIAS\s*=\s*(\d+)\s*;", "F32_BIAS")
    s_fp32 = _int_after(text, r"localparam\s+S_FP32\s*=\s*(\d+)\s*;", "S_FP32")
    s_super = _int_after(text, r"localparam\s+S_SUPER\s*=\s*(\d+)\s*;", "S_SUPER")
    width = _int_after(text, r"parameter\s+W\s*=\s*(\d+)", "W")
    width_a = _int_after(text, r"parameter\s+WA\s*=\s*(\d+)", "WA")
    sf_exp_bias = _int_after(text, r"localparam\s+SF_EXP_BIAS\s*=\s*(\d+)\s*;",
                             "SF_EXP_BIAS")
    sf_man_bits = _int_after(text, r"localparam\s+SF_MAN_BITS\s*=\s*(\d+)\s*;",
                             "SF_MAN_BITS")

    params = {
        "f32_bias": f32_bias,
        "s_fp32": s_fp32,
        "s_super": s_super,
        "w": width,
        "wa": width_a,
        "sf_exp_bias": sf_exp_bias,
        "sf_man_bits": sf_man_bits,
    }
    params["base"] = _evaluate(_localparam_expr(text, "BIAS_BASE"),
                               {"F32_BIAS": f32_bias, "S_FP32": s_fp32,
                                "S_SUPER": s_super, "W": width, "WA": width_a})

    symbols = {
        "BIAS_BASE": BIAS_BASE,
        "SF_EXP_BIAS": sf_exp_bias,
        "SF_MAN_BITS": sf_man_bits,
    }
    for spec in FORMATS.values():
        symbols["B_E{}M{}".format(spec["exp_bits"], spec["man_bits"])] = \
            (1 << (spec["exp_bits"] - 1)) - 1
    params["const"] = {
        "mxfp6": _evaluate(_localparam_expr(text, "BIAS_CONST_MXFP6"), symbols),
        "nvfp6": _evaluate(_localparam_expr(text, "BIAS_CONST_NVFP6"), symbols),
    }

    term = re.search(
        r"assign\s+term_mag\[j\]\s*=\s*is_nv\s*\?\s*"
        r"\{nv_term_prod\[j\],\s*(\d+)'b0\}\s*:\s*\{man_prod\[j\],\s*(\d+)'b0\};",
        text)
    assert term is not None, "the FP6 lane no longer places its terms in one shape"
    params["nv_term_shift"] = int(term.group(1))
    params["mx_term_shift"] = int(term.group(2))

    sig = re.search(r"wire\s*\[23:0\]\s+sig_add\s*=\s*"
                    r"sig_add_raw\[24:(\d+)\];", text)
    assert sig is not None, "the FP6 lane no longer slices sig_add_raw"
    params["sig_shift"] = int(sig.group(1))

    sf_comp = re.search(r"wire\s*\[3\*EXP_W-1:0\]\s+sf_comp\s*=\s*is_nv\s*\?\s*"
                        r"\{([^}]*)\}\s*:\s*\{([^}]*)\};", text)
    assert sf_comp is not None, "the FP6 lane no longer folds scales through sf_comp"
    params["nv_scale_bias"] = _scale_constant(sf_comp.group(1), sf_exp_bias)
    params["mx_scale_bias"] = _scale_constant(sf_comp.group(2), sf_exp_bias)
    params["templates"] = _lane_templates()
    params["sf"] = _sf_templates()
    return params


def _decode_magnitude(code, fmt):
    """Exact magnitude of one FP6 code, from the format definition."""
    spec = FORMATS[fmt]
    mant = code & ((1 << spec["man_bits"]) - 1)
    field = (code >> spec["man_bits"]) & ((1 << spec["exp_bits"]) - 1)
    significand = Fraction(mant, 1 << spec["man_bits"])
    if field == 0:
        return significand * Fraction(2) ** (1 - spec["exp_bias"])
    return (1 + significand) * Fraction(2) ** (field - spec["exp_bias"])


def _e4m3_scale(byte):
    """Value of an e4m3 block scale; subnormal scales are not modelled by the lane."""
    field = (byte >> 3) & 0xF
    assert field != 0, "the lane reads the scale implicit bit unconditionally"
    return (1 + Fraction(byte & 7, 8)) * Fraction(2) ** (field - 7)


def _lane_magnitude(code_a, code_b, fmt, params, sf_a, sf_b):
    """Replay the lane's integer path for one element pair with one live term."""
    spec = FORMATS[fmt]
    nv = fmt == "nvfp6"
    exp_mask = (1 << spec["exp_bits"]) - 1

    field_a = (code_a >> spec["man_bits"]) & exp_mask
    field_b = (code_b >> spec["man_bits"]) & exp_mask

    def build(code, norm):
        template = params["templates"][fmt]
        man_width, man4 = _concat_value(template["man"], code, norm)
        assert man_width == 4, "{} builds a {}-bit mantissa".format(fmt, man_width)
        exp = _concat_value(template["exp_true"], code, norm)[1] \
            if norm else template["exp_false"]
        return man4, exp

    man4_a, exp_a = build(code_a, field_a != 0)
    man4_b, exp_b = build(code_b, field_b != 0)

    product = man4_a * man4_b
    if nv:
        scale = params["sf"]
        _, scale_man_a = _concat_value(scale["man"], 0, 0, sf_a)
        _, scale_man_b = _concat_value(scale["man"], 0, 0, sf_b)
        _, scale_exp_a = _concat_value(scale["exp"], 0, 0, sf_a)
        _, scale_exp_b = _concat_value(scale["exp"], 0, 0, sf_b)
        term = (product * scale_man_a * scale_man_b) << params["nv_term_shift"]
        eout = (exp_a + exp_b + params["const"]["nvfp6"] + params["nv_scale_bias"]
                + scale_exp_a + scale_exp_b)
    else:
        term = product << params["mx_term_shift"]
        eout = (exp_a + exp_b + params["const"]["mxfp6"] + params["mx_scale_bias"]
                + sf_a + sf_b)

    p = (term & 0xFFFFFF) >> params["sig_shift"]
    return Fraction(p, 1 << SIG_BIAS) * Fraction(2) ** (eout - BIAS_BASE)


def _exact_product(code_a, code_b, fmt, sf_a, sf_b):
    value = _decode_magnitude(code_a, fmt) * _decode_magnitude(code_b, fmt)
    if fmt == "nvfp6":
        return value * _e4m3_scale(sf_a) * _e4m3_scale(sf_b)
    return value * Fraction(2) ** (sf_a - 127) * Fraction(2) ** (sf_b - 127)


def test_fp6_storage_is_one_padded_element_per_byte():
    """Six bits per element, padded to a byte, four elements per 32-bit word."""
    for name, spec in FORMATS.items():
        bits = _struct_field(name, "bits")
        elem_bits = _struct_field(name, "elem_bits")
        assert bits == 8, "{} stores {} bits per element; the lane geometry and the " \
                          "runtime's byte-addressed loads assume a padded byte".format(name, bits)
        assert elem_bits == 6, "{} declares {} significant bits, not six".format(name, elem_bits)
        assert elem_bits < bits, "{} is packed, not padded to a byte".format(name)
        assert 32 % bits == 0 and 32 // bits == 4, \
            "{} must place four elements in a 32-bit word, found {}".format(name, 32 // bits)
        assert _struct_field(name, "id") == spec["id"], \
            "{} decode id moved; the RTL ids and the catalog cases follow it".format(name)
        assert _struct_field(name, "ele_block") == spec["ele_block"], \
            "{} scale block size moved".format(name)


def test_fp6_decode_geometry_matches_the_format_definition():
    """The datapath derives its constants from these exponent/mantissa widths."""
    for name, spec in FORMATS.items():
        id_name = "TCU_{}_ID".format(name.upper())
        assert _pkg_function_arm("exp_bits", id_name) == spec["exp_bits"], \
            "{} exponent width disagrees with E{}M{}".format(
                name, spec["exp_bits"], spec["man_bits"])
        assert _pkg_function_arm("sig_bits", id_name) == spec["man_bits"], \
            "{} explicit mantissa width disagrees with E{}M{}".format(
                name, spec["exp_bits"], spec["man_bits"])


def test_fp6_lane_slices_one_element_per_byte_and_four_per_word():
    """Pin the extraction so the storage shape cannot drift away from the doc."""
    text = _text(MUL_F6)

    def compact(pattern):
        match = re.search(pattern, text, re.DOTALL)
        assert match is not None, "FP6 lane no longer matches {!r}".format(pattern)
        return re.sub(r"\s+", "", match.group(1))

    assert compact(r"localparam\s+K_WORD\s*=\s*([^;]+);") == "i/2", \
        "the FP6 lane must consume half a word per element pair"
    assert compact(r"localparam\s+OFF\s*=\s*([^;]+);") == "(i%2)*16+j*8", \
        "each element must sit in its own byte, two per 16-bit half"
    assert compact(r"wire\s*\[5:0\]\s*raw_a\s*=\s*a_row\[K_WORD\]\[([^\]]+)\];") == "OFF+:6", \
        "the lane must extract six bits from the byte, not the whole byte"
    assert compact(r"wire\s*\[1:0\]\s+lane_valid\s*=\s*(\{[^;]+);") == \
        "{vld_mask[i*4+2],vld_mask[i*4+0]}", \
        "lanes are numbered four elements per word"


def test_fp6_bias_constants_follow_the_datapath_invariant():
    """Re-derive both constants from BIAS_BASE and the format geometry."""
    params = _lane_params()

    derived_base = (params["f32_bias"] + 2 * (params["s_fp32"] - params["s_super"])
                    - params["w"] + params["wa"] - 1 + 128)
    assert derived_base == BIAS_BASE, \
        "the lane's bias base derives to {} from its datapath geometry; the value " \
        "convention pins it at {}".format(derived_base, BIAS_BASE)
    assert params["base"] == BIAS_BASE, \
        "BIAS_BASE reads as {}, not the invariant's base".format(params["base"])

    for name in FORMATS:
        assert params["const"][name] == BIAS_CONST[name], \
            "BIAS_CONST_{} evaluates to {}; the invariant pins it at {}".format(
                name.upper(), params["const"][name], BIAS_CONST[name])

    assert params["mx_scale_bias"] == -254, \
        "an e8m0 scale is 2**(byte - 127), and the MX constant carries no scale bias"
    assert params["nv_scale_bias"] == 0, \
        "BIAS_CONST_NVFP6 already carries both e4m3 scale biases, so subtracting " \
        "2*SF_EXP_BIAS again on the scale path double counts them"

    b_e3m2 = (1 << (FORMATS["mxfp6"]["exp_bits"] - 1)) - 1
    b_e2m3 = (1 << (FORMATS["nvfp6"]["exp_bits"] - 1)) - 1
    assert BIAS_CONST["mxfp6"] == BIAS_BASE - 2 * b_e3m2
    assert BIAS_CONST["nvfp6"] == (BIAS_BASE - 2 * b_e2m3
                                   - 2 * params["sf_exp_bias"]
                                   - 2 * params["sf_man_bits"] + 8)


def test_bias_base_reproduces_the_fp8_and_bf8_lanes():
    """The same base must give the already-shipping FP8/BF8 constants."""
    text = _text(MUL_F8)
    symbols = {"BIAS_BASE": BIAS_BASE}
    for name, exp_bits in (("FP8", 4), ("BF8", 5)):
        symbols["B_" + name] = (1 << (exp_bits - 1)) - 1
    expected = {"FP8": BIAS_BASE - 2 * symbols["B_FP8"],
                "BF8": BIAS_BASE - 2 * symbols["B_BF8"]}
    assert (expected["FP8"], expected["BF8"]) == (245, 229)
    for name in ("FP8", "BF8"):
        got = _evaluate(_localparam_expr(text, "BIAS_CONST_" + name), symbols)
        assert got == expected[name], \
            "BIAS_CONST_{} gives {} against a base of {}, so the shared invariant " \
            "no longer holds across formats".format(name, got, BIAS_BASE)


def test_fp6_lane_products_match_the_exact_product():
    """Every non-zero code pair must land on the real product at the pinned scale."""
    params = _lane_params()
    assert params["sig_shift"] == 1, \
        "the lane halves its 25-bit sum into the sig field; a different slice " \
        "moves the 2**-{} scale".format(SIG_BIAS)
    for fmt in FORMATS:
        scale = UNIT_SCALE[fmt]
        pairs = 0
        for code_a in range(64):
            for code_b in range(64):
                if (code_a & 0x1F) == 0 or (code_b & 0x1F) == 0:
                    continue
                got = _lane_magnitude(code_a, code_b, fmt, params, scale, scale)
                want = _exact_product(code_a, code_b, fmt, scale, scale)
                assert got == want, \
                    "{} a=0x{:02x} b=0x{:02x}: lane gives {} for an exact product " \
                    "of {}".format(fmt, code_a, code_b, float(got), float(want))
                pairs += 1
        assert pairs == 62 * 62, "{} codes covered: {}".format(fmt, pairs)


def test_fp6_lane_products_match_with_block_scales():
    """The scan exponents and the e4m3 scale mantissas fold in exactly too."""
    params = _lane_params()
    scales = {
        "mxfp6": (0x7F, 0x81, 0x7C),
        "nvfp6": (0x38, 0x41, 0x39),
    }
    codes = list(range(0x01, 0x40, 7))
    for fmt, scale_bytes in scales.items():
        for sf_a in scale_bytes:
            for sf_b in scale_bytes:
                for code_a in codes:
                    for code_b in codes:
                        if (code_a & 0x1F) == 0 or (code_b & 0x1F) == 0:
                            continue
                        got = _lane_magnitude(code_a, code_b, fmt, params, sf_a, sf_b)
                        want = _exact_product(code_a, code_b, fmt, sf_a, sf_b)
                        assert got == want, \
                            "{} a=0x{:02x}/{:02x} b=0x{:02x}/{:02x}: lane gives {} " \
                            "for an exact product of {}".format(
                                fmt, code_a, sf_a, code_b, sf_b,
                                float(got), float(want))


if __name__ == "__main__":
    raise SystemExit(pytest.main([__file__, "-q"]))
