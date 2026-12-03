# G100 8×16 re-run package

Runbook to rebuild the 8×16 hierarchical rtlsim model on the aarch64 build host
and re-run the traced `demo` that produced the observation in
`docs/evidence/g100-8x16-facade-2026-11-25/record.md`, so that observation can be
filed as evidence.

This file sits in `.buildonly/`, so it travels inside the tarball it describes:
the host needs nothing but the tarball and the stage commands below.

**Nothing in this package has been executed.** It is the command sequence, the
one pairing rule that can destroy a multi-hour build, and the copy/hash step
that turns a run into a filed row.

**Target shape** (`g100-8x16`, asserted by the script against the staged TOML):
8 clusters × 16 cores = 128, `SOCKET_SIZE=1`, 4 warps, 4 threads per warp,
`L2_ENABLE=false`, `XLEN=32`.

**Source of truth:** `rebuild-8x16.sh` beside this file (999 lines) plus
`sim/rtlsim/Makefile` (the stamp) — every command below is quoted from those, not
reconstructed. Stages are run from the directory that holds `.buildonly/`; on the
host that is `$DATA/repo` once the tarball is extracted, and `SELF` in the script
resolves to its own real path, so it can be invoked from anywhere.

---

## 1. Tarball, from the repo root

The staged tree has no git metadata, which is what made the earlier record
unfilable ("the host had no git metadata, so there is no base commit for the
run"). Close that first:

```bash
cd /path/to/grxgpu
git rev-parse HEAD > vortex-repo.tar.gz.REV          # base commit for the record
git status --porcelain > vortex-repo.tar.gz.STATUS   # must be empty for a citable run

tar -czf vortex-repo.tar.gz \
    --exclude=./.git --exclude='*/.git' \
    --exclude=./build --exclude=./build32 --exclude=./build64 \
    -C . .

sha256sum vortex-repo.tar.gz > vortex-repo.tar.gz.sha256
```

- `.buildonly/` **must** travel: it holds this runbook, `rebuild-8x16.sh`, the
  `VX_cluster.sv` facade, `VX_cluster_flat.sv` and the `VX_cluster_impl` overlay.
  `tar` does not honour `.gitignore`, so it is included as long as it is not
  excluded — do not add `--exclude=.buildonly`.
- Create the incoming directory on the host and copy the revision files
alongside, so the record can name the base commit (preflight dies if the
`.sha256` is missing):
  `ssh -i ~/Downloads/<build-key>.pem ubuntu@<build-host> 'mkdir -p /home/ubuntu/vx/incoming'`
  then
  `scp vortex-repo.tar.gz vortex-repo.tar.gz.sha256 vortex-repo.tar.gz.REV vortex-repo.tar.gz.STATUS ubuntu@<build-host>:/home/ubuntu/vx/incoming/`.
- **Line endings:** the tree stores RTL as LF, but a Windows working copy can
  hold CRLF (`git ls-files --eol` shows `w/crlf`). Run
  `git ls-files --eol | grep -v 'i/lf *w/lf'` before tarring, or tar from the
  WSL/ext4 checkout. The script's checksum check strips CR only from the
  `.sha256` file, not from the tree.
- The tarball must contain the commits the run is meant to validate. A run tarred
  from an older tree describes older RTL.

---

## 2. Stage order

`CONFIG_PROFILE=g100-8x16` (default; `default` is an alias), `XLEN=32`,
`JOBS=16`, `VERILATOR_JOBS=4`, `ARCHIVE_SKIP=1`. Nothing may be inherited: the
script runs `unset CONFIGS` at startup on purpose, and `TRACE_CONFIGS` is the
only variable it applies after that clear (§3, Variant B).

The size floors are variables, not literals: `DISK_MIN_GB` (default 400),
`GEN_MIN_AVAIL_MB` (default 100000), `GIANT_MIN_AVAIL_MB` (default 80000) and
`DATA_PLAIN_DIR=1` to accept a plain directory where the data mount is
required. The defaults describe the recorded host; a smaller host sets them and
records the values it used, because the log's `preflight OK` line quotes both
the measured free space and the floor it was checked against. Lowering
`GEN_MIN_AVAIL_MB` only changes how long the run waits, not how much Verilator
needs — see the measurement below.

| # | Stage | What it does | Log |
|---|---|---|---|
| 1 | `preflight` | aarch64 check; `/home/ubuntu/vx` must be a mountpoint with ≥`DISK_MIN_GB` G free (`die` below that; `DATA_PLAIN_DIR=1` accepts a plain directory instead); fewer than 16 CPUs or less than 120 GiB RAM only warn; required tools; tarball SHA-256 check | `$DATA/logs/rebuild.log` |
| 2 | `toolchain` | micromamba + GCC 16.2 (conda-forge aarch64) into `$DATA/tools`; `env.sh` exposes `gcc`/`g++` privately | `rebuild.log` |
| 3 | `verilator` | Verilator **5.054** built from the pinned tarball (SHA-256 pinned in the script); symlinked as `$DATA/tools/verilator` | `rebuild.log` |
| 4 | `stage` | extract tarball to `$DATA/repo`; rename `VX_cluster` → `VX_cluster_impl`, install the facade + flat block from `.buildonly/`; assert the 8×16 TOML; rebuild `third_party` softfloat + ramulator | `$DATA/logs/third_party.log` |
| 5 | `configure` | `configure --xlen=32 --tooldir=$TOOLS --osversion=ubuntu/focal`; re-resolve config through `ci/gen_config.py` and assert clusters/cores/warps/threads/socket/L2; write `Makefile.hier` (`--hierarchical --hierarchical-threads 1 --output-split 10000`); add `hier_block -module "VX_cluster_flat"` to `verilator.vlt`; patch the runtime driver rule to `-f Makefile.hier THREADS=$(RT_THREADS)` | `$DATA/logs/configure.log`, `$DATA/build/config-used.txt` |
| 6 | `generate` | Verilator **generation only** (no C++ compile), `wait_mem $GEN_MIN_AVAIL_MB` gate (default 100000); must produce exactly 8 child model dirs | `$DATA/logs/generate.log`, `generation-counts.txt` |
| 7 | `launch` | starts `orchestrate` detached (`setsid nohup`), pid in `$DATA/logs/orchestrator.pid` | `$DATA/logs/orchestrator.log` |
| 7a | `orchestrate` (run by 7) | compiles each giant translation unit **one at a time** under `flock` + `GIANT_MIN_AVAIL_MB` gate (default 80000) + a 100 GB address-space cap (`GIANT_ULIMIT_KB=100000000`), then the rest at `-j$JOBS` (16) | `$DATA/logs/hier-build.log`, `giant-memory.tsv` |
| 7b | `runtime` (run by 7) | `make -C $BUILD/sw/runtime/rtlsim -j16 DESTDIR=$MODEL RT_THREADS=$VERILATOR_JOBS CONFIGS=$TRACE_CONFIGS` → `libvortex-rtlsim.so` (+ `librtlsim.so` beside it) | `$DATA/logs/runtime.log` |
| 7c | `manifest` (run by 7) | toolchain, resolved config, hashes, child models, giant RSS | `$DATA/model/manifest.txt`, `$DATA/model/SHA256SUMS` |

`all` = `preflight → toolchain → verilator → stage → configure → generate →
launch`, and `launch` fans out to `orchestrate → runtime → manifest`:

```bash
./.buildonly/rebuild-8x16.sh preflight     # first, on its own: the fastest failure
./.buildonly/rebuild-8x16.sh all
tail -f /home/ubuntu/vx/logs/orchestrator.log
```

Stages are individually resumable and each non-preflight stage re-checks the
data mount. The privileged step is not in the script: the data partition must
already be mounted at `/home/ubuntu/vx` (`rebuild-8x16.sh` prints the exact
`parted`/`mkfs`/`mount` sequence if it is not).

Paths: `DATA=/home/ubuntu/vx`, `REPO=$DATA/repo`, `BUILD=$DATA/build`,
`MODEL=$DATA/model`, `LOGS=$DATA/logs`, `TOOLS=$DATA/tools`,
`INCOMING=$DATA/incoming`; convenience symlinks `/home/ubuntu/vx-hier8x16-554e`
and `/home/ubuntu/vx-build-47822b9e`. `MODEL` and `LOGS` are overridable, which
is how a traced build gets its own tree: one model directory holds exactly one
`(THREADS, CONFIGS)` pair.

### Measured sizing — the generation gate is not headroom

A run attempted on 2026-11-29 on a smaller host with everything else in order —
aarch64 (Neoverse-N1), 16 CPUs, 30.5 GiB `MemTotal`, no swap, 42 G free against
a 35 G floor — cleared `preflight`, `toolchain` (conda-forge GCC 16.2.0-7),
`verilator` (the pinned 5.054 reused, so nothing was built), `stage` and
`configure`, then died in `generate`:

```
%Error: Verilator threw signal 9
make: *** [Makefile.hier:218: .../Vrtlsim_shim.mk] Error 137
```

`verilator_bin` reached **28.78 GB RSS of 30.5 GiB** and the kernel killed it
2 m 03 s in, before it had written a single file into `obj_dir`:

| time (UTC) | `MemAvailable` |
|---|---|
| 23:29:24 | 19.0 GB |
| 23:29:44 | 12.1 GB |
| 23:30:04 | 7.4 GB |
| 23:30:24 | 0.76 GB |

Hierarchical generation builds the whole 128-core design before it splits, so
the 100 GB `GEN_MIN_AVAIL_MB` default is an empirical floor rather than padding:
**do not attempt the run below roughly 112 GiB RAM.** A swapfile does not rescue
it — the last minute alone consumed ~19 GB while still climbing.

Two host details from that attempt are not obvious from the stage list:

- `git archive` cannot carry a submodule, and stage 4 builds
  `third_party/softfloat` and `third_party/ramulator`. The tarball has to be a
  `tar` of a checkout with all five submodules initialized, not `git archive`.
- `REPO_LINK` and `BUILD_LINK` must be free: `ensure_link` refuses to replace an
  existing real directory, so a host that already has a
  `/home/ubuntu/vx-build-47822b9e` directory needs both pointed elsewhere.

---

## 3. The `RT_THREADS` / `CONFIGS` pairing — the one rule that matters

`sim/rtlsim/Makefile:5` defines `CONFIG_FILE = $(DESTDIR)/rtlsim_config.stamp`,
and the rule at `:226` has a `force` prerequisite, so the stamp is **rewritten
on every make invocation** with the contents:

```
$(VL_FLAGS)
$(CXXFLAGS)
```

`VL_FLAGS` includes `$(CONFIGS)` (`:143`), `-j $(THREADS)` (`:160`) and
`-DVX_CFG_XLEN=$(XLEN)` (`:142`); `sw/runtime/rtlsim/Makefile:16` puts
`$(CONFIGS)` into `CXXFLAGS` as well. The stamp is compared after it is written
(`:228-230`) and, when the text differs, the rule deletes both model directories
(`:231`) — so a changed `-j` or `CONFIGS` discards the hierarchical `obj_dir` the
orchestrator just spent hours populating.

**So the invariant is: `THREADS` at generation == `RT_THREADS` at every later
runtime invocation == `VERILATOR_JOBS`, and `CONFIGS` byte-identical at both.**
The script enforces it three ways: the runtime rule is patched to pass
`THREADS=$(RT_THREADS)` to the same `Makefile.hier` (`:595-628`); `generate`
refuses to reuse an existing model whose stamp lacks `-j ${VERILATOR_JOBS}` — it
dies rather than wiping (`:667-671`); and with `TRACE_CONFIGS` set it also
refuses a model whose stamp lacks any of those defines (`:673-680`).

Defaults: `VERILATOR_JOBS=4` → the stamp carries `-j 4`.

```bash
# verify before and after the run
grep -Eo -- '-j [0-9]+' /home/ubuntu/vx/model/rtlsim_config.stamp
grep -Eo -- '-D(VX_DBG_DEBUG_LEVEL|DBG_TRACE_[A-Z]+)=?[0-9]*' /home/ubuntu/vx/model/rtlsim_config.stamp
```

### Variant A — plain model (script only)

`CONFIGS` empty on both sides, exactly as `run_runtime` does it
(`RT_THREADS="$VERILATOR_JOBS"`, `:897`). This validates elaboration and the
demo, but produces **no fill counters** — it cannot reproduce the recorded
516/512/4 reconciliation.

### Variant B — traced model (what the record needs)

The recorded run passed
`CONFIGS="-DVX_DBG_DEBUG_LEVEL=3 -DDBG_TRACE_CACHE -DDBG_TRACE_MEM"`. Because
`CONFIGS` lands in both `VL_FLAGS` and `CXXFLAGS`, that value must be present for
**generation and runtime alike**, which is what `TRACE_CONFIGS` is for: the
script still clears an inherited `CONFIGS`, then applies `TRACE_CONFIGS` after
that clear and exports it, so `generate`, the detached `orchestrate` and
`runtime` all make with the identical value.

- Do **not** use `DEBUG=1`. That is a different knob: it adds
  `--trace --trace-structs` and `-g -O0` (`sim/rtlsim/Makefile:164-166`), i.e. a
  VCD build with a different stamp. The recorded run had no VCD; its trace was
  RTL text output through the `DBG_TRACE_*` defines.
- A traced model needs its own tree, because one model directory can only hold
  one `(THREADS, CONFIGS)` pair: set `MODEL` and leave the plain model intact.

Every stage, including `generate`, `orchestrate` and `runtime`, runs from the
script — nothing is driven by hand:

```bash
export DATA=/home/ubuntu/vx MODEL=$DATA/model-trace
export TRACE_CONFIGS="-DVX_DBG_DEBUG_LEVEL=3 -DDBG_TRACE_CACHE -DDBG_TRACE_MEM"
export VERILATOR_JOBS=4 JOBS=16
./.buildonly/rebuild-8x16.sh all
```

`TRACE_CONFIGS` is exported into the detached orchestrator and passed to both
makes that rewrite the stamp, so the defines are in `$MODEL/rtlsim_config.stamp`
at generation and identical at the runtime link. `generate` refuses to reuse a
model whose stamp lacks one of them — it dies naming the missing flag — instead
of letting the runtime make find the difference and wipe `obj_dir`. The manifest
records the value as `trace_configs=`.

**Destructive-flag checklist before you start:**

- `ARCHIVE_SKIP=1` (default) **skips** the orchestrate build if
  `$MODEL/librtlsim.so` already exists — a re-run for evidence needs
  `ARCHIVE_SKIP=0`, otherwise it re-files old artifacts.
- `FORCE=1` deletes the generated model directory before generation.
- Any later make invocation against the same `MODEL` with a different `CONFIGS`
  or `-j` regenerates and wipes it.

---

## 4. Run the demo

From the generated build tree, not the source tree:

```bash
cd /home/ubuntu/vx/build
source /home/ubuntu/vx/tools/env.sh
make -C tests/regression/demo -j16        # all: demo kernel.vxbin kernel.dump (common.mk:136)

LD_LIBRARY_PATH=/home/ubuntu/vx/model:/home/ubuntu/vx/build/sw/runtime:$LD_LIBRARY_PATH \
VORTEX_DRIVER=rtlsim \
  ./tests/regression/demo/demo -n1 \
  > /home/ubuntu/vx/logs/run.log 2>&1
echo "demo rc=$?" | tee -a /home/ubuntu/vx/logs/run.log
```

- Three separate lookups happen, and only the first is a plain link dependency:
  1. The app carries `DT_NEEDED libvortex.so` (the stub is built with
     `-Wl,-soname,libvortex.so`, `sw/runtime/stub/Makefile:17`) and has **no
     rpath of its own** — the link line is only `-L$(RT_LIB_DIR) -lvortex`
     (`tests/regression/common.mk:109`) — so `$BUILD/sw/runtime` has to be on
     `LD_LIBRARY_PATH`.
  2. `libvortex.so` `dlopen`s `libvortex-rtlsim.so` by name
     (`sw/runtime/stub/vortex.cpp:57-61`, default driver `simx`). The stub's own
     `-Wl,-rpath,'$ORIGIN'` (`stub/Makefile:20`) points at `$BUILD/sw/runtime`,
     where this layout has no driver, so `$DATA/model` is what makes that dlopen
     resolve.
  3. `libvortex-rtlsim.so` needs no path entry at all for its model: it is linked
     with `-L$(DESTDIR) -lrtlsim` and `-Wl,-rpath,'$ORIGIN'`
     (`sw/runtime/rtlsim/Makefile:19-21`), so it loads `librtlsim.so` from its own
     directory. Both live in `$DATA/model` because the `runtime` stage builds them
     with `DESTDIR=$MODEL`.
- `make -C tests/regression/demo` does produce the stub on its first run: the app
  target depends on `$(RT_LIB_DIR)/libvortex.so` (`tests/regression/common.mk:179`),
  whose rule at `:162` builds `sw/runtime/stub` into `$(VORTEX_RT_LIB)`, and that
  defaults to `$(ROOT_DIR)/sw/runtime` = `$BUILD/sw/runtime` (`:8-9`). Nothing
  else has to be built first.
- The two failure messages name the missing piece: a loader error for
  `libvortex.so` means `$BUILD/sw/runtime` is not on the path;
  `vortex: cannot open backend library 'libvortex-rtlsim.so'`
  (`stub/vortex.cpp:62-65`) means `$DATA/model` is not.
- `-n` is a word count, not a grid size: `count = atoi(optarg)`
  (`tests/regression/demo/main.cpp:95-96`). The launch dims come from the
  device's reported cores/warps/threads (`:144-147`, `total_threads` at `:149`,
  `dim_x` at `:157`), so `-n1` still covers the whole 8×16 grid with one word per
  thread. That matches the recorded run; the app default is `-n64`
  (`tests/regression/demo/Makefile`).
- Expected shape of a good run, from the record: exit 0, `PASSED!`, 21504 retired
  = 128 × 168, all clusters 0–7 × sockets 0–15 present in the trace, ~717 s wall,
  several hundred thousand trace lines.
- Provenance, the derived counts and the hashes the filing block needs are all
  produced in *Derive the filing artifacts* below, from `run.log` itself.

### Derive the filing artifacts

The record's filing block expects the raw log, `rtl-compile.log`,
`trace-summary.txt`, `trace.sha256` and `host.txt` beside it. Two are host logs:
the demo run above, which the host always writes as `$DATA/logs/run.log`, and
`hier-build.log`, which becomes `rtl-compile.log`. The raw log is filed under
`run.log`, or under `run.log.gz` when stage 5 compresses it — the filing rule
compresses a large log. The rest are derived here so a reviewer can re-derive
every count in the record instead of trusting one.

The RTL trace goes into the demo's stdout — `TRACE` is `$write`
([`hw/rtl/VX_platform.vh:123-127`](../hw/rtl/VX_platform.vh)) — so the trace is
inside `run.log`, not a second file. Trace lines are the ones that begin with a
cycle number — behind the padding Verilator's `%t` adds, so the patterns below
allow leading spaces (`^ *[0-9]+: `). An anchored `^[0-9]+: ` matches nothing and
reports `trace lines: 0` on a log that is, in fact, almost entirely trace.

```bash
cd /home/ubuntu/vx/logs
R=run.log
n() { grep -cE "$1" "$R" || true; }   # ERE; grep -c exits 1 on zero matches
```

**host.txt** — one item per line, so the record's `Host`, `Compiler`,
`Verilator` and `Model` rows can be filled without guessing. It reads the model
from `$MODEL`, which a traced run exports as `$DATA/model-trace`; the default
keeps the plain tree a non-traced run leaves the artifacts in.

```bash
M=${MODEL:-/home/ubuntu/vx/model}
{
  uname -a
  echo "cores: $(nproc)"
  awk '/MemTotal/{printf "ram: %.1f GiB\n", $2/1048576}' /proc/meminfo
  echo "gcc: $(gcc --version | head -1)"
  echo "verilator: $(/home/ubuntu/vx/tools/verilator/bin/verilator --version)"
  echo "model: $(sha256sum "$M/librtlsim.so")"
  echo "driver: $(sha256sum "$M/libvortex-rtlsim.so")"
  echo "stamp: $(sha256sum "$M/rtlsim_config.stamp")"
} > host.txt
```

**trace-summary.txt** — every count the record's counter table needs, each
labelled with the command that produced it:

```bash
{
  echo "# derived from $R by .buildonly/RERUN-8x16.md stage 4"
  echo "log:        $(sha256sum "$R")"
  echo "log bytes:  $(stat -c%s "$R")"
  echo "log lines:  $(wc -l < "$R")"
  echo "demo rc:    $(grep -o 'demo rc=[0-9]*' "$R" | tail -1 | cut -d= -f2)"
  echo "PASSED! lines: $(n '^PASSED!$')"
  echo "trace lines: $(n '^ *[0-9]+: ')"
  echo "last cycle: $(awk -F: '/^ *[0-9]+: /{if ($1+0>m) m=$1+0} END{print m+0}' "$R")"
  echo "icache fill-req: $(n 'icache.* fill-req: ')"
  echo "icache fill-rsp: $(n 'icache.* fill-rsp: ')"
  echo "dcache fill-req: $(n 'dcache.* fill-req: ')"
  echo "dcache fill-rsp: $(n 'dcache.* fill-rsp: ')"
  echo "invalid fill:    $(n ' invalid fill: ')"
  echo "verilator errors: $(n '%Error')"
  echo "clusters present: $(grep -oE 'cluster[0-9]+' "$R" | sort -u | wc -l)"
  echo "sockets present:  $(grep -oE 'socket[0-9]+' "$R" | sort -u | wc -l)"
  echo "cluster-socket pairs: $(grep -oE 'cluster[0-9]+-socket[0-9]+' "$R" | sort -u | wc -l)"
  echo "# pairing of fill-req to fill-rsp, per bank and MSHR slot, in file order"
  awk '
    / fill-req: / || / fill-rsp: / {
      t = $0
      ev = (index(t, " fill-rsp: ") > 0) ? "rsp" : "req"
      b = t; sub(/^ *[0-9]+: /, "", b); sub(/ fill-r..: .*/, "", b)
      match(t, /mshr_id=[0-9]+/);      id = substr(t, RSTART+8, RLENGTH-8)
      match(t, /addr=0x[0-9a-fA-F]+/); a  = substr(t, RSTART+5, RLENGTH-5)
      k = b "|" id
      if (ev == "req") { if (k in req) ndup++; req[k] = a; nreq++; next }
      nrsp++
      if (k in req) { nmatch++; if (req[k] != a) nmis++; delete req[k] } else nfree++
    }
    END {
      printf "req=%d rsp=%d matched=%d rsp_without_req=%d addr_mismatch=%d dup_req=%d req_unanswered=%d\n",
             nreq, nrsp, nmatch, nfree, nmis, ndup, nreq-nmatch
    }
  ' "$R"
} > trace-summary.txt
```

The pairing keys on bank instance plus MSHR slot id, because a slot id names the
outstanding fill that must answer it; the address is compared only as a
diagnostic. **A `matched=0` means the key is wrong, not that the run failed** —
check that `bank` extracted empty (`cluster0-socket0-dcache-bank0` is the shape)
before reading anything into it.

**trace.sha256** — the trace-only extraction, hashed without being filed, so a
reviewer who extracts the same lines from `run.log` can prove they match:

```bash
grep -E '^ *[0-9]+: ' "$R" > trace.tmp
printf '%s  trace-lines-from-run.log  %s bytes  %s lines\n' \
  "$(sha256sum trace.tmp | cut -d' ' -f1)" \
  "$(stat -c%s trace.tmp)" "$(wc -l < trace.tmp)" > trace.sha256
rm -f trace.tmp
```

Sanity gate before copying anything off the host: `trace-summary.txt` should
report exit 0 in `run.log`, `invalid fill: 0`, `verilator errors: 0`,
`clusters present: 8`, `sockets present: 16`, `cluster-socket pairs: 128`, and a
`icache fill-req` figure within a few of 516. Values that differ are a finding to
report as one — not something to re-run until the numbers match.

---

## 5. Copy, hash, file

Copy these off the host; the filed names are the ones the record's filing block
links, so the copy is also the rename:

| Host | Filed as |
|---|---|
| `$DATA/logs/run.log` | `run.log` — demo stdout, RTL trace included; the branch below files `run.log.gz` instead when the log is large |
| `$DATA/logs/hier-build.log` | `rtl-compile.log` — model compile |
| `$DATA/logs/trace-summary.txt` | `trace-summary.txt` — derived in stage 4 |
| `$DATA/logs/trace.sha256` | `trace.sha256` — derived in stage 4 |
| `$DATA/logs/host.txt` | `host.txt` — derived in stage 4 |
| `$DATA/logs/generate.log` | `generate.log` |
| `$DATA/logs/runtime.log` | `runtime.log` |
| `$DATA/logs/orchestrator.log` | `orchestrator.log` |
| `$DATA/logs/giant-memory.tsv` | `giant-memory.tsv` — only if a giant TU was compiled |
| `$DATA/model/manifest.txt` | `manifest.txt` |
| `$DATA/model/rtlsim_config.stamp` | `rtlsim_config.stamp.txt` — the `.txt` keeps it out of the `*.stamp` ignore rule |
| `$DATA/logs/repo-rev.txt` | `repo-rev.txt` — `vortex-repo.tar.gz.REV` plus the tarball's sha256 |

No stage writes `repo-rev.txt`: the base commit and the tarball hash stay in
`$DATA/incoming`, where stage 1 put them. Assemble the file before copying, or
the copy below has nothing to take:

```bash
I=/home/ubuntu/vx/incoming
{ cat "$I/vortex-repo.tar.gz.REV"
  sha256sum "$I/vortex-repo.tar.gz"; } > /home/ubuntu/vx/logs/repo-rev.txt
```

`giant-memory.tsv` is the other name that may not exist: the append sits inside
the one-at-a-time giant compile (`rebuild-8x16.sh:803`), so a host whose model
has no giant translation units — any `-j16` build, including the 16-core one —
never creates it. Copy it when it is there and leave no entry for it otherwise;
an empty file would be a claim that the phased build ran and recorded nothing.

```bash
D=/home/ubuntu/vx/logs
E=docs/evidence/g100-8x16-facade-2026-11-25
cp "$D/trace-summary.txt" "$D/trace.sha256" "$D/host.txt" \
   "$D/generate.log" "$D/runtime.log" "$D/orchestrator.log" \
   "$D/repo-rev.txt" "$E/"
if [ -f "$D/giant-memory.tsv" ]; then cp "$D/giant-memory.tsv" "$E/"; fi
cp "$D/hier-build.log" "$E/rtl-compile.log"
M=${MODEL:-/home/ubuntu/vx/model}
cp "$M/manifest.txt" "$M/rtlsim_config.stamp" "$E/"
mv "$E/rtlsim_config.stamp" "$E/rtlsim_config.stamp.txt"

# The raw log is the one filed name that depends on the run: the filing rule
# compresses it above ~50 MB. Decide before hashing, so SHA256SUMS lists the
# name that is actually in the directory. Check the host log first, then drop
# both filed names: a re-run into a directory that still holds the other one
# would file both, and without the check a missing host log would delete the
# copy already filed there.
[ -f "$D/run.log" ] || { echo "stage 5: $D/run.log is missing" >&2; exit 1; }
rm -f "$E/run.log" "$E/run.log.gz"
if [ "$(stat -c%s "$D/run.log")" -gt 50000000 ]; then
  gzip -9 -c "$D/run.log" > "$E/run.log.gz"
else
  cp "$D/run.log" "$E/run.log"
fi
```

Hash and check — the G3 filing rules add the directory's `SHA256SUMS` with the
first filed log and update it with each new one. `record.md` is hashed after its
rows are final, so fill them before this step and re-run it if you touch them
afterwards:

```bash
cd docs/evidence/g100-8x16-facade-2026-11-25
rm -f SHA256SUMS                  # otherwise the previous run's copy hashes itself
sha256sum -- * > SHA256SUMS
sha256sum -c SHA256SUMS           # every line must report OK
! grep -qE '@(SHA256|RUNLOG)@' SHA256SUMS record.md   # left-behind placeholders fail here
```

Nothing with a `@SHA256@` still in it is committable: those entries fail
`sha256sum -c` for the next reader.

The size branch leaves exactly one raw-log file, so `SHA256SUMS` has the same
entries either way and `sha256sum -c` proves whichever one is there — 12 of
them, or 13 when `giant-memory.tsv` exists. The
host-side name never changes: the demo always writes `$DATA/logs/run.log`, and
`trace-summary.txt` and `trace.sha256` name it because they were derived from it
before the copy — `gzip -c` leaves the host copy in place. When the log is filed
as `run.log.gz`, the gz is what gets hashed and what `@BYTES@` measures in the
record's `Raw log` row, `trace.sha256` still records the SHA-256, byte count and
line count of the trace extracted from the uncompressed log, so the gz can be
checked after `gunzip`, and the `Trace` row points at `run.log.gz`.

Then update the record's rows that block it: `Status:` (unfiled → filed, with log
paths and hashes), `Overlay identity` (from "inferred, not verified" to observed,
using the base commit in `repo-rev.txt`), `Raw log` (path and hash of the filed name, `run.log` or `run.log.gz`), and
`Source base` (the commit recorded at tar time). The `@RUNLOG@` token in the
record block is that filed name, so the link, the byte count, the hash and the
`Trace` row all agree with the directory.

The plan row still has to be named by the evidence owner: the record claims no
row, and the G3 index (`docs/evidence/g100-t0-g3-2026-11-21/README.md` §3) only
moves on an approver's decision. Resolve the shape mismatch when naming it — the
8×16 production model is 128 cores, while `T-G-5a`/`T-G-5b` are written for
1 cluster × 16 cores (the T0 die). Tier stays L0/L2: this is `rtlsim`, not `xrt`,
and not a device result.

**Still open after a clean re-run** — carry them into the record, and do not let a
green demo imply more: `model_parity` not run; L2/L3 disabled, so the L2 arbiter
and L2 facade are unexercised; one `demo -n1` only, no OpenCL or `sgemm`; the 4
unresponded requests at trace end remain a trace-derived classification.
