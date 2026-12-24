#!/usr/bin/env python3
"""Bounded RTLSim DRAM bandwidth case.

Runs copybuf on the 1-cluster x 4-core RTLSim DRAM smoke with the selected
LPDDR5 x16 part, parses the DRAM_BW line from the behavioral PHY, checks the
reported arithmetic, and enforces minimum active-window and whole-run
bandwidths.
"""

import argparse
import os
import re
import subprocess
import sys

DRAM_RE = re.compile(
    r"^DRAM: std=(\S+) org=(\S+) timing=(\S+) channel_width=(\d+) "
    r"density=(\d+)Mb tx=\d+B channels=(\d+)$", re.M)
DRAM_PHY_RE = re.compile(r"^DRAM_PHY: (.+)$", re.M)
DRAM_BW_RE = re.compile(
    r"^DRAM_BW: source=rtlsim bytes=(\d+) data_blocks=(\d+) "
    r"check_blocks=(\d+) cycles=(\d+) bytes_per_cycle=([0-9.]+) "
    r"GBps=([0-9.]+) at (\d+) MHz run_cycles=(\d+) run_GBps=([0-9.]+) "
    r"\(behavioral PHY, active command window\)$", re.M)


def fail(message):
    sys.stderr.write("DRAM-RTLSIM-BW-CASE: " + message + "\n")
    return 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--std", default="LPDDR5")
    parser.add_argument("--org", default="LPDDR5_16Gb_x16")
    parser.add_argument("--timing", default="LPDDR5_6400")
    parser.add_argument("--channel-width", type=int, default=16)
    parser.add_argument("--density", type=int, default=16384)
    parser.add_argument("--channels", type=int, default=1)
    parser.add_argument("--clock-mhz", type=int, default=400)
    parser.add_argument("--min-gbps", type=float, default=1.9)
    parser.add_argument("--min-run-gbps", type=float, default=0.9)
    parser.add_argument("--peak-gbps", type=float, default=12.8)
    parser.add_argument("--min-util-pct", type=float, default=0.0)
    parser.add_argument("--min-interleaved-refs", type=int, default=0)
    parser.add_argument("--min-ecc-corrected", type=int, default=0)
    parser.add_argument("--args", default="-n64")
    parser.add_argument("--blackbox-args",
                        default="--clusters=1 --cores=4")
    args = parser.parse_args()

    blackbox_args = args.blackbox_args.split()
    for required in ("--clusters=1", "--cores=4"):
        if required not in blackbox_args:
            return fail("bounded 1x4 run requires " + required)

    cmd = ["./ci/blackbox.sh", "--driver=rtlsim", "--app=copybuf",
           "--args=" + args.args]
    cmd += blackbox_args

    sys.stdout.write("DRAM-RTLSIM-BW-CASE: " + " ".join(cmd) + "\n")
    sys.stdout.flush()

    proc = subprocess.Popen(cmd, env=dict(os.environ),
                            stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    lines = []
    for line in proc.stdout:
        sys.stdout.write(line)
        sys.stdout.flush()
        lines.append(line)
    rc = proc.wait()
    out = "".join(lines)

    if rc != 0:
        return fail("run failed (exit {})".format(rc))
    if "PASSED!" not in out:
        return fail("copybuf did not print PASSED!")

    dram = DRAM_RE.search(out)
    if not dram:
        return fail("no DRAM part line in output")
    std, org, timing, width, density, channels = dram.groups()
    requested = (args.std, args.org, args.timing, args.channel_width,
                 args.density, args.channels)
    selected = (std, org, timing, int(width), int(density), int(channels))
    if selected != requested:
        return fail(
            "selected part {} {} {} width {} density {} channels {} "
            "!= requested {} {} {} width {} density {} channels {}".format(
                *(selected + requested)))

    phy = DRAM_PHY_RE.search(out)
    if not phy:
        return fail("no DRAM_PHY line in output")
    phy_fields = {}
    for token in phy.group(1).split():
        if "=" in token:
            key, value = token.split("=", 1)
            phy_fields[key] = value
    required_phy = ("enabled", "phy_writes", "phy_reads", "phy_refs",
                    "timer_refs", "refs_in_window", "ecc_corrected",
                    "ecc_uncorrected", "ecc_sticky")
    missing = [key for key in required_phy if key not in phy_fields]
    if missing:
        return fail("DRAM_PHY line misses fields: " + ", ".join(missing))
    phy_enabled = int(phy_fields["enabled"])
    phy_writes = int(phy_fields["phy_writes"])
    phy_reads = int(phy_fields["phy_reads"])
    phy_refs = int(phy_fields["phy_refs"])
    timer_refs = int(phy_fields["timer_refs"])
    refs_in_window = int(phy_fields["refs_in_window"])
    ecc_corrected = int(phy_fields["ecc_corrected"])
    ecc_uncorrected = int(phy_fields["ecc_uncorrected"])
    ecc_sticky = int(phy_fields["ecc_sticky"])
    if phy_enabled != 1:
        return fail("DRAM PHY was not enabled")
    if phy_writes <= 0 or phy_reads <= 0:
        return fail("expected both writes and reads, got writes={} reads={}"
                    .format(phy_writes, phy_reads))
    if phy_refs <= 0 or timer_refs <= 0:
        return fail("expected timer-driven refresh, got phy_refs={} "
                    "timer_refs={}".format(phy_refs, timer_refs))
    if refs_in_window < args.min_interleaved_refs:
        return fail("refresh commands inside the active command window {} "
                    "below minimum {}".format(refs_in_window,
                                              args.min_interleaved_refs))
    if ecc_corrected < args.min_ecc_corrected:
        return fail("ECC corrections {} below minimum {}".format(
            ecc_corrected, args.min_ecc_corrected))
    if args.min_ecc_corrected > 0 and (ecc_uncorrected != 0 or ecc_sticky != 1):
        return fail("unexpected ECC status with single-bit injection: "
                    "uncorrected={} sticky={}".format(ecc_uncorrected,
                                                      ecc_sticky))

    bw = DRAM_BW_RE.search(out)
    if not bw:
        return fail("no DRAM_BW line in output")
    (bytes_moved, data_blocks, check_blocks, cycles, bytes_per_cycle,
     gbps, clock_mhz, run_cycles, run_gbps) = bw.groups()
    bytes_moved = int(bytes_moved)
    data_blocks = int(data_blocks)
    check_blocks = int(check_blocks)
    cycles = int(cycles)
    bytes_per_cycle = float(bytes_per_cycle)
    gbps = float(gbps)
    clock_mhz = int(clock_mhz)
    run_cycles = int(run_cycles)
    run_gbps = float(run_gbps)

    if cycles <= 0 or run_cycles <= 0 or bytes_moved <= 0:
        return fail("empty measurement (bytes={}, cycles={}, run_cycles={})"
                    .format(bytes_moved, cycles, run_cycles))
    if cycles > run_cycles:
        return fail("active window {} cycles exceeds whole run {} cycles"
                    .format(cycles, run_cycles))
    if data_blocks <= 0 or check_blocks <= 0:
        return fail("expected data and inline ECC check blocks, got {} data "
                    "and {} check".format(data_blocks, check_blocks))
    if phy_writes + phy_reads != data_blocks + check_blocks:
        return fail("DRAM_PHY writes+reads {} != DRAM_BW blocks {}"
                    .format(phy_writes + phy_reads,
                            data_blocks + check_blocks))
    expected_bytes = (data_blocks + check_blocks) * 64
    if bytes_moved != expected_bytes:
        return fail("byte count {} != ({} data + {} check blocks) * 64 = {}"
                    .format(bytes_moved, data_blocks, check_blocks,
                            expected_bytes))
    if clock_mhz != args.clock_mhz:
        return fail("reported clock {} MHz != expected {} MHz"
                    .format(clock_mhz, args.clock_mhz))

    expected_bpc = bytes_moved / float(cycles)
    if abs(bytes_per_cycle - expected_bpc) > 0.002:
        return fail("bytes_per_cycle {} != bytes/cycles {:.3f}".format(
            bytes_per_cycle, expected_bpc))
    expected_gbps = expected_bpc * clock_mhz / 1000.0
    if abs(gbps - expected_gbps) > 0.002:
        return fail("GBps {} != bytes/cycles * clock {:.3f}".format(
            gbps, expected_gbps))
    expected_run_gbps = (bytes_moved / float(run_cycles)
                         * clock_mhz / 1000.0)
    if abs(run_gbps - expected_run_gbps) > 0.002:
        return fail("run_GBps {} != bytes/run_cycles * clock {:.3f}".format(
            run_gbps, expected_run_gbps))

    util_pct = gbps / args.peak_gbps * 100.0 if args.peak_gbps > 0 else 0.0
    if gbps < args.min_gbps:
        return fail("active-window bandwidth {:.3f} GB/s is below minimum "
                    "{:.3f} GB/s (bytes={}, cycles={})".format(
                        gbps, args.min_gbps, bytes_moved, cycles))
    if run_gbps < args.min_run_gbps:
        return fail("whole-run bandwidth {:.3f} GB/s is below minimum "
                    "{:.3f} GB/s (bytes={}, run_cycles={})".format(
                        run_gbps, args.min_run_gbps, bytes_moved, run_cycles))
    if util_pct < args.min_util_pct:
        return fail("active-window utilization {:.1f}% is below minimum "
                    "{:.1f}% of {:.1f} GB/s peak".format(
                        util_pct, args.min_util_pct, args.peak_gbps))

    print("DRAM-RTLSIM-BW-CASE: active_window_gbps={:.3f} min_gbps={:.3f} "
          "util_pct={:.1f} min_util_pct={:.1f} peak_gbps={:.1f} "
          "run_gbps={:.3f} min_run_gbps={:.3f} "
          "bytes={} data_blocks={} check_blocks={} cycles={} "
          "run_cycles={} bytes_per_cycle={:.3f} clock_mhz={} "
          "phy_writes={} phy_reads={} timer_refs={} refs_in_window={} "
          "ecc_corrected={} ecc_uncorrected={}".format(
              gbps, args.min_gbps, util_pct, args.min_util_pct,
              args.peak_gbps, run_gbps, args.min_run_gbps, bytes_moved,
              data_blocks, check_blocks, cycles, run_cycles, bytes_per_cycle,
              clock_mhz, phy_writes, phy_reads, timer_refs, refs_in_window,
              ecc_corrected, ecc_uncorrected))
    return 0


if __name__ == "__main__":
    sys.exit(main())
