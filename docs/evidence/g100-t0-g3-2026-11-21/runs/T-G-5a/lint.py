#!/usr/bin/env python3
"""Derive the rtlsim Verilation flags from the makefile and run them as a lint.

The makefile's verilator rule is the only place the RTL file list, include
paths, package order and config flags live; rebuilding that list by hand would
drift from the driver the run actually uses. So print the rule with `make -n`,
strip the switches that only make sense when generating a model, and re-run the
same argument vector with --lint-only.
"""

import os
import re
import shlex
import subprocess
import sys
import time

BUILD = os.path.expanduser(os.environ.get("BUILD_DIR", "~/vx/build-t0"))
RTLSIM = os.path.join(BUILD, "sim", "rtlsim")
LOG = os.path.expanduser(os.environ.get("LOG_PATH", "~/vx/logs/t-g-5a-lint.log"))


def main():
    configs = os.environ["CONFIGS"]
    env = dict(os.environ)
    env["CONFIGS"] = configs

    dry = subprocess.run(
        ["make", "-n", "verilate"],
        cwd=RTLSIM, env=env, capture_output=True, text=True,
    )
    if dry.returncode != 0:
        sys.stderr.write(dry.stdout + dry.stderr)
        return 1

    verilator_line = None
    for line in dry.stdout.splitlines():
        if re.search(r"/bin/verilator ", line):
            verilator_line = line.strip()
            break
    if verilator_line is None:
        sys.stderr.write("no verilator command in `make -n verilate` output\n")
        return 1

    argv = shlex.split(verilator_line)
    out = [argv[0], "--lint-only"]
    drop_with_value = {"-o", "-CFLAGS", "-LDFLAGS", "--Mdir"}
    drop_alone = {"--exe", "--cc", "--MMD"}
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

    os.makedirs(os.path.dirname(LOG), exist_ok=True)
    started = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    t0 = time.time()
    with open(LOG, "w") as log:
        log.write(f"# T-G-5a lint, started {started}\n")
        log.write("# CONFIGS=" + configs + "\n")
        log.write("# command: " + " ".join(shlex.quote(a) for a in out) + "\n\n")
        log.flush()
        proc = subprocess.run(out, cwd=RTLSIM, stdout=log, stderr=subprocess.STDOUT)
        elapsed = time.time() - t0
        log.write(f"\n# exit={proc.returncode} wall={elapsed:.1f}s\n")

    print(f"exit={proc.returncode} wall={elapsed:.1f}s log={LOG}")
    return proc.returncode


if __name__ == "__main__":
    sys.exit(main())
