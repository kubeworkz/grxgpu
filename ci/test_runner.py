"""The Vortex test case.

Every catalog entry becomes one `test_case` item (parametrization, markers and
the sim_build fixture live in ci/conftest.py). The body shells out to the
existing executor (blackbox.sh / make) and asserts a clean exit, so those stay
the execution primitives. See docs/designs/continuous_integration.md.

Every failure (and every warning the build escalates to an error) is a real, red
failure — the one exception is a case carrying a `known_issue:` reason in the
catalog, which conftest turns into a tracked xfail: it still builds and runs, but
its failure is expected and does not fail CI (and an unexpected pass shows as
XPASS). Use it only for triaged, documented breakage.

A `check: model_parity` case runs the same app/args/configs on simx and rtlsim
and compares the runtime's final `PERF: instrs=…, cycles=…` summary: retired
instructions must match exactly (both are deterministic ISA-level executions,
so any delta is functional divergence) and cycles must agree within the case's
`tolerance` (SimX is the timing model of the RTL, not just a functional oracle).
"""

import os
import re
import sys
import time

import pytest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import testcase as tc  # noqa: E402
import perf_baseline as pb  # noqa: E402

# The device-level summary vx_device_dump_perf always prints (per-core lines
# have a `coreN:` prefix and don't match). cycles is max across cores.
_PERF_RE = re.compile(r"^PERF: instrs=(\d+), cycles=(\d+), IPC=", re.M)


def _run_one(case, xlen, driver, command_timeout=None):
    """One parity leg: run under `driver`, return (instrs, cycles)."""
    argv, env = case.run_command(xlen, driver=driver)
    try:
        rc, out = tc.execute_capture(argv, env, timeout=command_timeout)
    except tc.CommandTimeout:
        pytest.fail("{} [{}] timed out after {}s: {}".format(
            case.id, driver, command_timeout, " ".join(argv)))
    assert rc == 0, "{} [{}] failed (exit {}): {}".format(
        case.id, driver, rc, " ".join(argv))
    perf = _PERF_RE.findall(out)
    assert perf, "{} [{}]: no 'PERF: instrs=…, cycles=…' summary in output " \
                 "(app must call vx_device_dump_perf)".format(case.id, driver)
    instrs, cycles = perf[-1]
    return int(instrs), int(cycles)


def _gap_pct(simx_cycles, rtl_cycles):
    return abs(rtl_cycles - simx_cycles) / float(rtl_cycles)


def _model_parity(case, xlen, command_timeout=None):
    simx_instrs, simx_cycles = _run_one(case, xlen, "simx", command_timeout)
    rtl_instrs, rtl_cycles = _run_one(case, xlen, "rtlsim", command_timeout)
    gap = _gap_pct(simx_cycles, rtl_cycles)
    # The gap the pins imply, so a run that moves a pin reports the divergence
    # trend (pinned vs resulting) instead of only the new count.
    pinned_gap = (_gap_pct(int(case.expected_cycles), int(case.expected_rtl_cycles))
                  if case.expected_cycles is not None
                  and case.expected_rtl_cycles is not None else None)
    trend = "" if pinned_gap is None else ", pinned gap={:.2%}".format(pinned_gap)
    # A `cycles:` / `rtl_cycles:` pin is an exact identity and therefore stricter
    # than any gap tolerance; a pinned case asserts its pins and skips the gap
    # check, because the two would otherwise disagree (an unrelated residual can
    # sit far outside the default 5% while the counters themselves are exactly
    # right).
    pins = ["simx={}".format(case.expected_cycles)] if case.expected_cycles is not None else []
    if case.expected_rtl_cycles is not None:
        pins.append("rtlsim={}".format(case.expected_rtl_cycles))
    print("PARITY: {}: instrs simx={} rtlsim={}, cycles simx={} rtlsim={}, "
          "gap={:.2%} ({}{})".format(
              case.id, simx_instrs, rtl_instrs, simx_cycles, rtl_cycles, gap,
              "pinned " + ", ".join(pins) if pins
              else "tolerance {:.0%}".format(case.tolerance), trend))
    assert simx_instrs == rtl_instrs, \
        "{}: retired-instruction mismatch (simx={}, rtlsim={}) — functional " \
        "divergence, not a timing gap".format(case.id, simx_instrs, rtl_instrs)
    if case.expected_instrs is not None:
        assert int(case.expected_instrs) == rtl_instrs, (
            "{}: retired-instruction count changed (expected {}, simx={}, "
            "rtlsim={})".format(case.id, case.expected_instrs, simx_instrs, rtl_instrs))
    # Optional exact pin on the SimX leg (deterministic): a case that gates a
    # timing-model behaviour asserts the count it produces instead of the gap,
    # so removing that behaviour fails here rather than moving a ratio.
    if case.expected_cycles is not None:
        assert int(case.expected_cycles) == simx_cycles, (
            "{}: SimX cycle count moved (pinned {}, now {}) — gap becomes "
            "{:.2%}{}; if the timing model changed on purpose, update the pin "
            "with the model change (rtlsim={})".format(
                case.id, case.expected_cycles, simx_cycles, gap,
                " (pinned {:.2%})".format(pinned_gap)
                if pinned_gap is not None else "", rtl_cycles))
    if case.expected_rtl_cycles is not None:
        assert int(case.expected_rtl_cycles) == rtl_cycles, (
            "{}: rtlsim cycle count moved (pinned {}, now {}) — gap becomes "
            "{:.2%}{}; an RTL cycle change must land with the matching SimX "
            "timing-model update and with this pin (simx={})".format(
                case.id, case.expected_rtl_cycles, rtl_cycles, gap,
                " (pinned {:.2%})".format(pinned_gap)
                if pinned_gap is not None else "", simx_cycles))
    if not pins:
        assert gap <= case.tolerance, \
            "{}: cycle gap {:.2%} exceeds tolerance {:.0%} (simx={}, rtlsim={})".format(
                case.id, gap, case.tolerance, simx_cycles, rtl_cycles)


def _perf_gate(case, xlen, update, command_timeout=None):
    """Run the benchmark on rtlsim; record or compare its cycles vs baseline."""
    instrs, cycles = _run_one(case, xlen, "rtlsim", command_timeout)
    if update:
        pb.record(case, xlen, cycles, instrs)
        print("PERF-BASELINE: {} xlen={} record cycles={} instrs={}".format(
            case.id, xlen, cycles, instrs))
        return
    base, ref = pb.golden(case, xlen)
    assert base.get("config_hash") == pb.config_hash(case), \
        "{}: baseline stale (run config changed) — regenerate with " \
        "--update-baselines".format(case.id)
    assert instrs == ref["instrs"], \
        "{}: workload changed (instrs {} != baseline {}) — regenerate " \
        "baseline".format(case.id, instrs, ref["instrs"])
    ratio = cycles / float(ref["cycles"])
    print("PERF: {}: cycles={} baseline={} ratio={:.3f} (tolerance +/-{:.0%})".format(
        case.id, cycles, ref["cycles"], ratio, pb.TOLERANCE))
    assert ratio <= 1 + pb.TOLERANCE, \
        "{}: perf REGRESSION — cycles {} exceed baseline {} by {:.1%} " \
        "(> {:.0%})".format(case.id, cycles, ref["cycles"], ratio - 1, pb.TOLERANCE)
    assert ratio >= 1 - pb.TOLERANCE, \
        "{}: perf IMPROVEMENT of {:.1%} beyond ratchet — rerun " \
        "--update-baselines to lock the gain in (baseline={}, now={})".format(
            case.id, 1 - ratio, ref["cycles"], cycles)


def _utc(stamp):
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(stamp))


def _elapsed(seconds):
    minutes, secs = divmod(int(round(seconds)), 60)
    hours, minutes = divmod(minutes, 60)
    return "{}h{:02d}m{:02d}s".format(hours, minutes, secs) if hours \
        else "{}m{:02d}s".format(minutes, secs)


# Capture is disabled for these lines: a perf_gate case can run for hours, and
# its start must be visible in the log while it waits, not only if it fails.
def _stamp(capsys, message):
    with capsys.disabled():
        print(message, flush=True)


def test_case(case, sim_build, request, capsys):
    xlen = int(os.environ.get("VX_XLEN", "32"))
    command_timeout = request.config.getoption("--command-timeout")
    if command_timeout <= 0:
        command_timeout = None
    if case.check == "model_parity":
        _model_parity(case, xlen, command_timeout)
        return
    if case.check == "perf_gate":
        started = time.time()
        _stamp(capsys, "PERF-GATE: {} start {}".format(case.id, _utc(started)))
        try:
            _perf_gate(case, xlen, request.config.getoption("--update-baselines"),
                       command_timeout)
        finally:
            ended = time.time()
            _stamp(capsys, "PERF-GATE: {} end {} elapsed {}".format(
                case.id, _utc(ended), _elapsed(ended - started)))
        return
    argv, env = case.run_command(xlen)
    try:
        rc = tc.execute(argv, env, timeout=command_timeout)
    except tc.CommandTimeout:
        pytest.fail("{} timed out after {}s: {}".format(
            case.id, command_timeout, " ".join(argv)))
    assert rc == 0, "{} failed (exit {}): {}".format(case.id, rc, " ".join(argv))
