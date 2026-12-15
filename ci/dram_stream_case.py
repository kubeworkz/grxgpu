#!/usr/bin/env python3
"""LPDDR5 x16 stream model case.

Runs copybuf on SimX with a named DRAM part and reports the modelled stream
rate: moved bytes divided by SimX cycles, scaled by the platform clock.
The result is a simulation-model figure, not a silicon measurement.
"""

import argparse
import os
import re
import subprocess
import sys

DRAM_RE = re.compile(
    r"^DRAM: std=(\S+) org=(\S+) timing=(\S+) channel_width=(\d+) "
    r"density=(\d+)Mb tx=(\d+)B channels=(\d+)$", re.M)
MOVED_RE = re.compile(r"moved=(\d+)B")
PERF_RE = re.compile(r"^PERF: instrs=(\d+), cycles=(\d+), IPC=", re.M)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--std", default="LPDDR5")
    parser.add_argument("--org", default="LPDDR5_16Gb_x16")
    parser.add_argument("--timing", default="LPDDR5_6400")
    parser.add_argument("--channel-width", default="16")
    parser.add_argument("--clock-mhz", type=float, default=400.0)
    parser.add_argument("--args", default="-n65536")
    parser.add_argument("--blackbox-args",
                        default="--clusters=1 --cores=4 --warps=8 --threads=32")
    args = parser.parse_args()

    env = dict(os.environ)
    env["VX_DRAM_STD"] = args.std
    env["VX_DRAM_ORG"] = args.org
    env["VX_DRAM_TIMING"] = args.timing
    env["VX_DRAM_CHANNEL_WIDTH"] = str(args.channel_width)

    cmd = ["./ci/blackbox.sh", "--driver=simx", "--app=copybuf",
           "--args=" + args.args]
    cmd += args.blackbox_args.split()

    sys.stdout.write("DRAM-STREAM-CASE: " + " ".join(cmd) + "\n")
    sys.stdout.flush()

    proc = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    lines = []
    for line in proc.stdout:
        sys.stdout.write(line)
        sys.stdout.flush()
        lines.append(line)
    rc = proc.wait()
    out = "".join(lines)

    if rc != 0:
        sys.stderr.write("DRAM-STREAM-CASE: run failed (exit {})\n".format(rc))
        return rc
    if "PASSED!" not in out:
        sys.stderr.write("DRAM-STREAM-CASE: copybuf did not print PASSED!\n")
        return 1

    dram = DRAM_RE.search(out)
    if not dram:
        sys.stderr.write("DRAM-STREAM-CASE: no DRAM part line in output\n")
        return 1
    std, org, timing, width, density, tx, channels = dram.groups()
    requested = (args.std, args.org, args.timing, int(args.channel_width))
    selected = (std, org, timing, int(width))
    if selected != requested:
        sys.stderr.write(
            "DRAM-STREAM-CASE: selected part {} {} {} width {} != requested "
            "{} {} {} width {}\n".format(*(selected + requested)))
        return 1

    moved = MOVED_RE.search(out)
    perf = PERF_RE.findall(out)
    if not moved:
        sys.stderr.write("DRAM-STREAM-CASE: copybuf did not print moved bytes\n")
        return 1
    if not perf:
        sys.stderr.write("DRAM-STREAM-CASE: no 'PERF: instrs=..., cycles=...' summary\n")
        return 1
    moved_bytes = int(moved.group(1))
    instrs, cycles = perf[-1]
    cycles = int(cycles)
    if moved_bytes <= 0 or cycles <= 0:
        sys.stderr.write("DRAM-STREAM-CASE: empty measurement (moved={}, cycles={})\n"
                         .format(moved_bytes, cycles))
        return 1

    bytes_per_cycle = moved_bytes / float(cycles)
    gbps = bytes_per_cycle * args.clock_mhz / 1000.0
    print("DRAM-STREAM: std={} org={} timing={} width={} channels={} "
          "moved={}B cycles={} bytes_per_cycle={:.3f} GBps={:.3f} "
          "at {:.0f} MHz (SimX model, whole-run rate)".format(
              std, org, timing, width, channels, moved_bytes, cycles,
              bytes_per_cycle, gbps, args.clock_mhz))
    return 0


if __name__ == "__main__":
    sys.exit(main())
