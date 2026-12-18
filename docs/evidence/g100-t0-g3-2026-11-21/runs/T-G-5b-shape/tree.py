#!/usr/bin/env python3
"""Read the frozen T0 shape out of an elaboration instead of the toml.

Derives the rtlsim driver's own verilator argument vector from `make -n
verilate`, then re-runs it with the AST dumping enabled. Verilator's tree dump
is per module definition and per stage, and `--debug` writes one for every
stage, which is far more than the disk can take at sixteen sockets, so a
watcher keeps the parameter stage (the first stage whose generate loops are
expanded) and deletes the rest as they appear.
"""

import glob
import os
import re
import shlex
import subprocess
import sys
import threading
import time

BUILD = os.path.expanduser(os.environ.get("BUILD_DIR", "/home/ubuntu/vx/head-t0/build"))
RTLSIM = os.path.join(BUILD, "sim", "rtlsim")
TOP = os.environ.get("TOP", "VX_cluster")
OUT = os.path.expanduser(os.environ.get("OUT_DIR", "/tmp/shape-obj"))
KEEP_STAGE = os.environ.get("KEEP_STAGE", "_param.")
KEEP = os.path.expanduser(os.environ.get("KEEP_PATH", "/tmp/shape-param.tree"))


def verilator_argv():
    env = dict(os.environ)
    dry = subprocess.run(["make", "-n", "verilate"], cwd=RTLSIM, env=env,
                         capture_output=True, text=True)
    if dry.returncode != 0:
        sys.stderr.write(dry.stdout + dry.stderr)
        raise SystemExit(1)
    line = None
    for candidate in dry.stdout.splitlines():
        if re.search(r"/bin/verilator ", candidate):
            line = candidate.strip()
            break
    if line is None:
        raise SystemExit("no verilator command in `make -n verilate` output")

    argv = shlex.split(line)
    drop_with_value = {"-o", "-CFLAGS", "-LDFLAGS", "--Mdir"}
    drop_alone = {"--exe", "--cc", "--MMD"}
    out = [argv[0], "--lint-only", "--debug", "--dump-tree", "--Mdir", OUT]
    i = 1
    while i < len(argv):
        tok = argv[i]
        if tok in drop_with_value:
            i += 2
            continue
        if tok in drop_alone:
            i += 1
            continue
        out.append(tok)
        i += 1
    return out


def watcher(stop):
    while not stop.is_set():
        for path in glob.glob(os.path.join(OUT, "*.tree")):
            if KEEP_STAGE in os.path.basename(path):
                if not os.path.exists(KEEP):
                    os.replace(path, KEEP)
            else:
                try:
                    os.unlink(path)
                except OSError:
                    pass
        time.sleep(0.5)


def main():
    argv = verilator_argv()
    os.makedirs(OUT, exist_ok=True)
    if os.path.exists(KEEP):
        os.unlink(KEEP)

    stop = threading.Event()
    thread = threading.Thread(target=watcher, args=(stop,), daemon=True)
    thread.start()

    started = time.time()
    proc = subprocess.run(argv, cwd=RTLSIM, capture_output=True, text=True)
    stop.set()
    thread.join(timeout=5)

    sys.stdout.write(proc.stdout)
    sys.stderr.write(proc.stderr)
    print("elapsed_s=%.1f exit=%d kept=%s" %
          (time.time() - started, proc.returncode, os.path.exists(KEEP)))
    if proc.returncode != 0:
        return proc.returncode

    text = open(KEEP, encoding="utf-8", errors="replace").read()
    # Parameterised instances are copied per distinct parameter set and carry a
    # __pi<hex> suffix, so a plain module-name count would miss them.
    for name in ("VX_cluster", "VX_socket__pi", "VX_core__pi",
                 "VX_cache_cluster__pi", "VX_cache_wrap__pi"):
        print("cell %-22s %d" % (name, len(re.findall(
            r"-> MODULE .*  " + name + r"[0-9a-f]*  ", text))))
    for bus in ("l2_mem_bus_if", "per_cluster_mem_bus_if"):
        splits = sorted(set(re.findall(bus + r"__BRA__(\d+)__KET__", text)))
        print("iface %-21s %d %s" % (bus, len(splits), splits))
    print("tree_bytes=%d" % os.path.getsize(KEEP))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
