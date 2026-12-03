# t0_cluster — boot sixteen cores and read them back over the SBA

One cluster, sixteen cores, socket size 1, 4 warps × 4 threads. The boot
sequencer releases all sixteen cores from one image, each core's lane-0 thread
waits on its lane flags, publishes a tagged word into its own 64 B line, and the
driver reads all sixteen words back over the SBA — then does it again after
`ndmreset`, then checks a KMU-stalled timeout and recovery from it. `main.cpp`
asserts the shape at compile time, so a build at another shape fails instead of
passing while measuring a smaller machine.

## Running it

From a configured build tree:

```
make -C hw/unittest run-t0-cluster CONFIGS="-DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=16 -DVX_CFG_SOCKET_SIZE=1 -DVX_CFG_NUM_WARPS=4 -DVX_CFG_NUM_THREADS=4 -DVX_CFG_EXT_TCU_ENABLE -DVX_CFG_EXT_DXA_ENABLE"
```

That string is the one the catalog lane passes (`ci/testcases/t0_cluster.yaml`,
`hw-t0-cluster`). A block test has no flag stamp, so `make -C hw/unittest/t0_cluster clean`
before changing `CONFIGS`.

Two knobs are read once at startup and echoed in the `[cfg]` line:

- `T0_CLUSTER_CYCLE_BUDGET` (default `20000000`) — total cycles, asserted at the end.
- `T0_CLUSTER_STAGE_BUDGET` (default `5000000`) — cycles one flag poll may take
  before it fails and dumps all sixteen flags and results.

Both take decimal or `0x` hex and must be non-zero; an unusable value fails
immediately rather than silently disabling the bound. One heartbeat line goes to
stderr every 1 M cycles with elapsed time, clock rate and the current phase, so
an hour of simulation is distinguishable from a hang.

## Host sizing

Verilation of this shape needs about 9 GB resident:

```
Walltime 257.466 s (elab=11.537, cvt=239.373); cpu 270.757 s on 16 threads; allocated 8918.695 MB
```

That 8.9 GB is the floor, not a preference. On an 8 GB machine it does not
finish: Verilator settles at 4.6–4.9 GB and thrashes swap, and the 1×16 attempt
ran 3 h 50 m without writing a model. A 16 GB host has room for it, which is
what CI's standard runner has; the recipe host below has 30 GB and elaborates
in ~4 minutes.

Threads barely move it: 270.757 s of CPU inside 257.466 s of wall time is
effectively one core, and 239 s of that wall time is the conversion stage, so a
4-vCPU host pays about the same as a 16-vCPU one. The Makefile enforces the
memory floor (`check-host`, 10 GB available, `HOST_MEM_FLOOR_MB=0` to override)
so an undersized host fails with its own figure instead of being OOM-killed
mid-elaboration.

## Building and running it on the aarch64 build host

The host is `ubuntu@2.31.100.64` (`ubuntu-32gb-fsn1-1`): 16 vCPU, 30 GB,
aarch64, Ubuntu 26.04, with Verilator 5.046 under `~/tools/verilator-5.046` and
the riscv32 toolchain, LLVM and musl trees beside it in `~/tools`. There is no
`rsync`-based path from the Windows working copy, so the tree travels as a tar.

### 1. Stage the source (from the repo root)

```
tar czf /tmp/vx-src.tgz \
  --exclude=./build32 --exclude=./build64 --exclude=./build \
  --exclude=./scratchpad --exclude=./.git --exclude='*/obj_dir' .
```

Normalise line endings first (`sed -i 's/\r$//'` on the files the build reads):
the tree stores LF, but a file carried out of a Windows checkout arrives as CRLF
and the far side's Makefiles and shell rules trip on it.

### 2. Push and extract

```
scp /tmp/vx-src.tgz ubuntu@2.31.100.64:~/vx-src.tgz
ssh ubuntu@2.31.100.64 'rm -rf ~/vortex-t0 && mkdir -p ~/vortex-t0 &&
  tar xzf ~/vx-src.tgz -C ~/vortex-t0 && rm -f ~/vx-src.tgz'
```

### 3. A tool dir pinned to Verilator 5.046

`~/tools/verilator` on that host is 5.028, so build against 5.046 explicitly —
that is the version every local run of this bench used:

```
mkdir -p ~/tools-vx
ln -sfn "$HOME/tools/verilator-5.046" ~/tools-vx/verilator
for d in riscv32-gnu-toolchain llvm-vortex libc32 libcrt32 gnu; do
  ln -sfn "$HOME/tools/$d" ~/tools-vx/$d
done
```

### 4. Configure — `--osversion=ubuntu/focal` is required

```
cd ~/vortex-t0 && mkdir -p build32 && cd build32
../configure --xlen=32 --tooldir="$HOME/tools-vx" --osversion=ubuntu/focal
```

Without the flag `configure` stops with `Error: Unsupported OS.` and exit -1.
`detect_osversion` maps `/etc/os-release` codenames through a table that knows
bionic, focal, jammy and noble only (jammy and noble both map to
`ubuntu/focal`), so an Ubuntu 26.04 host resolves to `unsupported` and the OS
check rejects it before anything is copied into the build dir. `OSVERSION` is
otherwise only a path component for the prebuilt toolchain bundles
(`<repo>/<tool>/$OSVERSION/...` in `ci/toolchain_install.sh.in`), and this host's
tool dir is populated by hand, so any value the table accepts works.

### 5. Rebuild softfloat natively, even though the path says x86_64

The archive path the bench Makefile links —
`third_party/softfloat/build/Linux-x86_64-GCC/softfloat.a` — is a fixed output
directory in `third_party/softfloat`, not a statement about architecture. A tree
carried from an x86-64 machine therefore hands an aarch64 linker an x86-64
archive, and the link fails with:

```
softfloat.a: Relocations in generic ELF (EM: 62)
softfloat.a: error adding symbols: file in wrong format
```

Rebuild it with the host compiler; it lands in the same x86_64-named directory,
which is what the Makefile expects:

```
cd ~/vortex-t0/third_party
make -C softfloat/build/Linux-x86_64-GCC clean
make softfloat
file softfloat/build/Linux-x86_64-GCC/softfloat.a   # must say aarch64
```

`make -C third_party softfloat` also works from a clean tree; the explicit
`clean` first is what removes an archive carried over from another host.

### 6. Run the lane, detached

```
cd ~/vortex-t0/build32
nohup make -C hw/unittest run-t0-cluster CONFIGS="<the CONFIGS string above>" \
  > ~/t0-run.log 2>&1 &
```

Verilation is skipped on a later run once `VVX_t0_cluster_tb_top.mk` is newer
than its inputs; `make -C hw/unittest/t0_cluster clean` forces it again.

## Reading the log

`[cfg]` is the resolved configuration, `[hb]` lines carry cycle count, elapsed
time, kHz and phase, and the end of the run is either the `PASSED - T0 16-core
boot: 16/16 result words over SBA` block with per-stage cycle counts, or a
`FAIL <file>:<line>:` line (core/flag/result dumps, sentinel, aliased word,
guard). Failures go to unbuffered stderr and the summary to buffered stdout, so
both matter: a run with `[hb]` lines and no `FAIL` line is still working.

At the frozen shape the only Verilator diagnostics are the two pre-existing ones
in `VX_stream_arb.sv`; nothing in the memory funnel or the SBA tag widths
reports a width mismatch.
