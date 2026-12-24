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
    r"density=(\d+)Mb tx=\d+B channels=(\d+)(?: interleave_bits=\d+)?$", re.M)
DRAM_PHY_RE = re.compile(r"^DRAM_PHY: (.+)$", re.M)
DRAM_BW_RE = re.compile(
    r"^DRAM_BW: source=rtlsim bytes=(\d+) data_blocks=(\d+) "
    r"check_blocks=(\d+) cycles=(\d+) bytes_per_cycle=([0-9.]+) "
    r"GBps=([0-9.]+) at (\d+) MHz run_cycles=(\d+) run_GBps=([0-9.]+) "
    r"\(behavioral PHY, active command window\)$", re.M)
DRAM_BW_CH_RE = re.compile(
    r"^DRAM_BW_CH: channel=(\d+) bytes=(\d+) data_blocks=(\d+) "
    r"check_blocks=(\d+) cycles=(\d+) GBps=([0-9.]+) "
    r"run_cycles=(\d+) run_GBps=([0-9.]+) phy_writes=(\d+) "
    r"phy_reads=(\d+) phy_refs=(\d+) timer_refs=(\d+) "
    r"refs_in_window=(\d+) enabled=(\d+) ecc_corrected=(\d+) "
    r"ecc_uncorrected=(\d+) ecc_sticky=(\d+) "
    r"ecc_uncorr_sticky=(\d+) ecc_syndrome=0x([0-9a-fA-F]+)$", re.M)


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
    parser.add_argument("--peak-gbps", type=float, default=None)
    parser.add_argument("--min-util-pct", type=float, default=0.0)
    parser.add_argument("--min-interleaved-refs", type=int, default=0)
    parser.add_argument("--min-channel-share-pct", type=float, default=0.0)
    parser.add_argument("--min-ecc-corrected", type=int, default=0)
    parser.add_argument("--min-ecc-uncorrected", type=int, default=0)
    parser.add_argument("--ecc-channel", type=int, default=-1)
    parser.add_argument("--require-ecc-all-channels", action="store_true")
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

    phy_lines = DRAM_PHY_RE.findall(out)
    if not phy_lines:
        return fail("no DRAM_PHY line in output")
    if len(phy_lines) != args.channels:
        return fail("expected {} DRAM_PHY lines, got {}".format(
            args.channels, len(phy_lines)))
    required_phy = ("channel", "enabled", "phy_writes", "phy_reads",
                    "phy_refs", "timer_refs", "refs_in_window",
                    "ecc_corrected", "ecc_uncorrected", "ecc_sticky",
                    "ecc_uncorr_sticky", "ecc_syndrome")
    phy_by_ch = {}
    for phy_line in phy_lines:
        phy_fields = {}
        for token in phy_line.split():
            if "=" in token:
                key, value = token.split("=", 1)
                phy_fields[key] = value
        missing = [key for key in required_phy if key not in phy_fields]
        if missing:
            return fail("DRAM_PHY line misses fields: " + ", ".join(missing))
        ch = int(phy_fields["channel"])
        if ch < 0 or ch >= args.channels or ch in phy_by_ch:
            return fail("invalid or duplicate DRAM_PHY channel {}".format(ch))
        if int(phy_fields["enabled"]) != 1:
            return fail("DRAM PHY channel {} was not enabled".format(ch))
        record = {
            "phy_writes": int(phy_fields["phy_writes"]),
            "phy_reads": int(phy_fields["phy_reads"]),
            "phy_refs": int(phy_fields["phy_refs"]),
            "timer_refs": int(phy_fields["timer_refs"]),
            "refs_in_window": int(phy_fields["refs_in_window"]),
            "ecc_corrected": int(phy_fields["ecc_corrected"]),
            "ecc_uncorrected": int(phy_fields["ecc_uncorrected"]),
            "ecc_sticky": int(phy_fields["ecc_sticky"]),
            "ecc_uncorr_sticky": int(phy_fields["ecc_uncorr_sticky"]),
            "ecc_syndrome": int(phy_fields["ecc_syndrome"], 16),
        }
        phy_by_ch[ch] = record
    if len(phy_by_ch) != args.channels:
        return fail("missing DRAM_PHY channel records")
    for ch, record in phy_by_ch.items():
        corr = record["ecc_corrected"]
        uncorr = record["ecc_uncorrected"]
        sticky = record["ecc_sticky"]
        uncorr_sticky = record["ecc_uncorr_sticky"]
        syndrome = record["ecc_syndrome"]
        if corr > 0 or uncorr > 0:
            if sticky != 1 or syndrome == 0:
                return fail("DRAM channel {} ECC fault status incomplete: "
                            "sticky={} syndrome=0x{:02x}".format(
                                ch, sticky, syndrome))
        elif sticky != 0 or uncorr_sticky != 0 or syndrome != 0:
            return fail("DRAM channel {} reported ECC fault with zero "
                        "error count".format(ch))
        if (uncorr > 0) != (uncorr_sticky != 0):
            return fail("DRAM channel {} uncorrected status does not match "
                        "uncorrected count {}".format(ch, uncorr))
    phy_writes = sum(r["phy_writes"] for r in phy_by_ch.values())
    phy_reads = sum(r["phy_reads"] for r in phy_by_ch.values())
    phy_refs = sum(r["phy_refs"] for r in phy_by_ch.values())
    timer_refs = sum(r["timer_refs"] for r in phy_by_ch.values())
    refs_in_window = sum(r["refs_in_window"] for r in phy_by_ch.values())
    ecc_corrected = sum(r["ecc_corrected"] for r in phy_by_ch.values())
    ecc_uncorrected = sum(r["ecc_uncorrected"] for r in phy_by_ch.values())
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
    if ecc_uncorrected < args.min_ecc_uncorrected:
        return fail("ECC uncorrected {} below minimum {}".format(
            ecc_uncorrected, args.min_ecc_uncorrected))
    if args.ecc_channel >= 0:
        if args.ecc_channel >= args.channels:
            return fail("invalid --ecc-channel {}".format(args.ecc_channel))
        target = phy_by_ch[args.ecc_channel]
        if target["ecc_corrected"] < args.min_ecc_corrected:
            return fail("ECC corrections on channel {} {} below minimum {}"
                        .format(args.ecc_channel, target["ecc_corrected"],
                                args.min_ecc_corrected))
        if target["ecc_uncorrected"] < args.min_ecc_uncorrected:
            return fail("ECC uncorrected on channel {} {} below minimum {}"
                        .format(args.ecc_channel,
                                target["ecc_uncorrected"],
                                args.min_ecc_uncorrected))
        if args.min_ecc_corrected > 0 and args.min_ecc_uncorrected == 0:
            if target["ecc_uncorrected"] != 0 or target["ecc_uncorr_sticky"] != 0:
                return fail("unexpected uncorrected ECC status on channel {}"
                            .format(args.ecc_channel))
        if args.min_ecc_uncorrected > 0 and args.min_ecc_corrected == 0:
            if target["ecc_corrected"] != 0:
                return fail("unexpected corrected ECC status on channel {}"
                            .format(args.ecc_channel))
        for ch, record in phy_by_ch.items():
            if ch == args.ecc_channel:
                continue
            if (record["ecc_corrected"] != 0
                    or record["ecc_uncorrected"] != 0
                    or record["ecc_sticky"] != 0
                    or record["ecc_uncorr_sticky"] != 0
                    or record["ecc_syndrome"] != 0):
                return fail("ECC status leaked into clean channel {}"
                            .format(ch))
    elif args.min_ecc_corrected > 0 and args.min_ecc_uncorrected == 0:
        if ecc_uncorrected != 0:
            return fail("unexpected ECC uncorrected status with single-bit "
                        "injection: {}".format(ecc_uncorrected))
    if args.require_ecc_all_channels:
        for ch, record in phy_by_ch.items():
            if record["ecc_corrected"] == 0 and record["ecc_uncorrected"] == 0:
                return fail("DRAM channel {} saw no ECC error".format(ch))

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

    peak_gbps = (args.peak_gbps if args.peak_gbps is not None
                 else 12.8 * args.channels)
    util_pct = gbps / peak_gbps * 100.0 if peak_gbps > 0 else 0.0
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
                        util_pct, args.min_util_pct, peak_gbps))

    channel_records = DRAM_BW_CH_RE.findall(out)
    if args.channels > 1:
        if len(channel_records) != args.channels:
            return fail("expected {} DRAM_BW_CH lines, got {}".format(
                args.channels, len(channel_records)))
        seen = set()
        sums = {"bytes": 0, "data": 0, "check": 0, "writes": 0,
                "reads": 0, "refs": 0, "refs_window": 0}
        for rec in channel_records:
            (ch, ch_bytes, ch_data, ch_check, ch_cycles, ch_gbps,
             ch_run_cycles, ch_run_gbps, ch_writes, ch_reads, ch_refs,
             ch_timer_refs, ch_refs_window, ch_enabled, ch_ecc_corr,
             ch_ecc_uncorr, ch_ecc_sticky, ch_ecc_uncorr_sticky,
             ch_ecc_syndrome) = rec
            ch = int(ch)
            ch_bytes = int(ch_bytes)
            ch_data = int(ch_data)
            ch_check = int(ch_check)
            ch_cycles = int(ch_cycles)
            ch_run_cycles = int(ch_run_cycles)
            ch_writes = int(ch_writes)
            ch_reads = int(ch_reads)
            ch_refs = int(ch_refs)
            ch_timer_refs = int(ch_timer_refs)
            ch_refs_window = int(ch_refs_window)
            ch_enabled = int(ch_enabled)
            ch_ecc_corr = int(ch_ecc_corr)
            ch_ecc_uncorr = int(ch_ecc_uncorr)
            ch_ecc_sticky = int(ch_ecc_sticky)
            ch_ecc_uncorr_sticky = int(ch_ecc_uncorr_sticky)
            ch_ecc_syndrome = int(ch_ecc_syndrome, 16)
            if ch >= args.channels or ch in seen:
                return fail("invalid or duplicate DRAM_BW_CH channel {}".format(ch))
            seen.add(ch)
            if ch_enabled != 1:
                return fail("DRAM channel {} was not enabled".format(ch))
            if ch_bytes <= 0 or ch_data <= 0 or ch_check <= 0:
                return fail("DRAM channel {} has empty data/check traffic"
                            .format(ch))
            if ch_writes <= 0 or ch_reads <= 0:
                return fail("DRAM channel {} expected writes and reads"
                            .format(ch))
            if ch_refs <= 0 or ch_timer_refs <= 0:
                return fail("DRAM channel {} expected timer refresh"
                            .format(ch))
            if ch_bytes != (ch_data + ch_check) * 64:
                return fail("DRAM channel {} byte count {} != blocks * 64"
                            .format(ch, ch_bytes))
            if ch_writes + ch_reads != ch_data + ch_check:
                return fail("DRAM channel {} writes+reads {} != blocks {}"
                            .format(ch, ch_writes + ch_reads,
                                    ch_data + ch_check))
            phy_ch = phy_by_ch[ch]
            if (ch_ecc_corr != phy_ch["ecc_corrected"]
                    or ch_ecc_uncorr != phy_ch["ecc_uncorrected"]
                    or ch_ecc_sticky != phy_ch["ecc_sticky"]
                    or ch_ecc_uncorr_sticky != phy_ch["ecc_uncorr_sticky"]
                    or ch_ecc_syndrome != phy_ch["ecc_syndrome"]):
                return fail("DRAM channel {} ECC status differs between "
                            "DRAM_PHY and DRAM_BW_CH".format(ch))
            if ch_cycles <= 0 or ch_cycles > run_cycles or ch_cycles > cycles:
                return fail("DRAM channel {} active cycles {} outside run {}"
                            .format(ch, ch_cycles, run_cycles))
            expected_ch_bpc = ch_bytes / float(ch_cycles)
            if abs(float(ch_gbps) - expected_ch_bpc * clock_mhz / 1000.0) > 0.002:
                return fail("DRAM channel {} GBps mismatch".format(ch))
            if ch_run_cycles != run_cycles:
                return fail("DRAM channel {} run_cycles {} != {}"
                            .format(ch, ch_run_cycles, run_cycles))
            share = ch_bytes * 100.0 / bytes_moved
            if share < args.min_channel_share_pct:
                return fail(
                    "DRAM channel {} carries {:.1f}% of bytes, below minimum "
                    "{:.1f}%".format(ch, share, args.min_channel_share_pct))
            sums["bytes"] += ch_bytes
            sums["data"] += ch_data
            sums["check"] += ch_check
            sums["writes"] += ch_writes
            sums["reads"] += ch_reads
            sums["refs"] += ch_refs
            sums["refs_window"] += ch_refs_window
        if len(seen) != args.channels:
            return fail("missing DRAM channel records")
        if sums["bytes"] != bytes_moved:
            return fail("per-channel bytes sum {} != aggregate {}"
                        .format(sums["bytes"], bytes_moved))
        if sums["data"] != data_blocks or sums["check"] != check_blocks:
            return fail("per-channel block sums do not match aggregate")
        if sums["writes"] != phy_writes or sums["reads"] != phy_reads:
            return fail("per-channel PHY write/read sums do not match aggregate")
        if sums["refs"] != phy_refs:
            return fail("per-channel PHY ref sum {} != aggregate {}"
                        .format(sums["refs"], phy_refs))
        if sums["refs_window"] != refs_in_window:
            return fail("per-channel refs_in_window sum {} != aggregate {}"
                        .format(sums["refs_window"], refs_in_window))

    print("DRAM-RTLSIM-BW-CASE: active_window_gbps={:.3f} min_gbps={:.3f} "
          "util_pct={:.1f} min_util_pct={:.1f} peak_gbps={:.1f} "
          "run_gbps={:.3f} min_run_gbps={:.3f} channels={} "
          "bytes={} data_blocks={} check_blocks={} cycles={} "
          "run_cycles={} bytes_per_cycle={:.3f} clock_mhz={} "
          "phy_writes={} phy_reads={} timer_refs={} refs_in_window={} "
          "ecc_corrected={} ecc_uncorrected={}".format(
              gbps, args.min_gbps, util_pct, args.min_util_pct,
              peak_gbps, run_gbps, args.min_run_gbps, args.channels,
              bytes_moved, data_blocks, check_blocks, cycles, run_cycles,
              bytes_per_cycle, clock_mhz, phy_writes, phy_reads, timer_refs,
              refs_in_window, ecc_corrected, ecc_uncorrected))
    return 0


if __name__ == "__main__":
    sys.exit(main())
