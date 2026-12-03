# T-G-5a — Elaborate and lint 1 cluster × 16 cores

**Test ID:** T-G-5a. **Tier:** L2 (cluster/socket RTL, Verilator elaboration).
**Result:** PASS at the elaboration tier: the frozen T0 configuration
elaborates with zero `%Error`. This is a test-level result, not a G3 gate
result, and it is not a simulation of anything.
**Contract row:** G-5 (1 × 16 cluster and cluster memories), open conformance
item, in the Approved v1.0 contract (SHA-256
`6eed0cc55917238346446f2fe5c36b8dc1324cad5d733af5f26f432a0b4bd38d`).
**Plan method:** [T-G-5a row](../../../../proposals/g100_t0_g3_hardening_plan.md).
**Test owner:** System/SoC architect. **Run date:** 2026-11-30.
**Prepared by:** engineering agent; not an approver and not a signatory.
**Selection:** the plan lists T-G-5a first in G-5 because every later 16-core
claim — boot, full-grid workload, edge shapes — is read off a netlist that has
to elaborate in that shape first. It needs no board, no ECC decision and no
plan revision.

## Run identity

| Item | Value |
|---|---|
| Run commit | `416a361ef8db94a0de83eb3f2db782e3eaab4a65` |
| Run tree | `8150464e84ac606a84919ae05b0a337ab3283747` |
| Export | `git archive HEAD`, 75,698,612 bytes, SHA-256 `f2c311c50554b1649bc2c78889782fd5e6d67812f01cacf5a384178001bb4856`; extracted clean, no working-tree files |
| `hw/rtl/VX_cluster.sv` | blob `10079aec281d947888990058d1512a7cf2f4e5b8`; the log carries 0 references to `VX_cluster_impl`, i.e. the plain cluster, not the hierarchical overlay |
| T0 configuration | the proposed `CONFIGS` of the G1 audit, resolver SHA-256 `cd5336232fa98454009574121e0b25cc98feb3530a50675874ba98738c154cda`; resolved `NUM_CLUSTERS=1`, `NUM_CORES=16`, `NUM_WARPS=4`, `NUM_THREADS=4`, `SOCKET_SIZE=1`, `L2_ENABLED=0` |
| Toolchain | Verilator 5.054 (2026-11-01, `rev vUNKNOWN-built20261110-e4c9411`); the tools tree at `/home/ubuntu/vx/tools` |
| Host | Ubuntu 26.04.1 LTS, x86_64, 16 vCPU, 30 GiB RAM; configured from `~/vx/head-t0/build` with `../configure --xlen=32 --tooldir=$TOOLS --osversion=ubuntu/focal` (the last flag is required because `configure`'s codename table has no entry for 26.04) |
| Command | derived from the driver's own rule: `make -n verilate` in `build/sim/rtlsim`, then the printed argument vector re-run with `--cc`/`--exe`/`-CFLAGS`/`-LDFLAGS`/`--Mdir`/`-o` dropped and `--lint-only` added |
| Runner | [`lint.py`](lint.py), SHA-256 `2d852bd9b66b2f2848ef719f52c21a945c00c9821a18729cae6b79b846bd3aa9` |
| Raw log | [`run.log`](run.log), 108,074 bytes, SHA-256 `33f8251e91ffccbbf844f1d51e847d3eb2de85a02d717446de75dcbaa483abf1` |
| Seed | none — elaboration only |

The exact `CONFIGS`, the full `verilator` argument vector, and the wall-clock
line are all inside `run.log`, so the flags above are checkable rather than
transcribed.

`third_party/` is a submodule and so is absent from a `git archive`; this run
symlinked the build host's copy, which came from the same tarball the 8×16
model was built from. Lint does not read it — it appears only in `-I` paths and
in the `-CFLAGS` of a command that never compiled anything — but the run
identity is stated rather than left implied.

## Result

`exit=0`, 0 `%Error`. Verilator reports `Walltime 271.660 s (elab=31.174,
cvt=233.478, bld=0.000); cpu 281.863 s on 16 threads; allocated 19,130.035 MB`,
against a runner wall time of 272.2 s.

| Check | Measured | Mark |
|---|---|---|
| Elaborates at `NUM_CLUSTERS=1` | one cluster instance, `rtlsim_shim.vortex.g_clusters[0]` | observed |
| Elaborates at `NUM_CORES=16` | 16 cores inside that cluster | observed |
| Verilator `%Error` | 0 | observed |
| Elaboration time | 31.2 s; 271.7 s total for lint | observed |
| Peak allocation | 19.1 GB | observed |
| Warnings | 68: 64 `LATCH`, 2 `MULTIDRIVEN`, 1 `WIDTHTRUNC`, 1 `UNUSEDSIGNAL` | observed, not reviewed |

The warning inventory is reported as it landed. The repository runs Verilator
with `-Wno-fatal` and `-Wall`, so these are the design's existing warning
population at this configuration, not new ones introduced here; none has been
waived, and T-V-1's coverage review is where a disposition belongs.

One `WIDTHTRUNC` is worth naming: `hw/rtl/libs/VX_stream_arb.sv:85` drives
`sel_out` (1 bit) from a 3-bit `sel_tmp_u` in
`dcr_socket_arb.rsp_arb`. It is a warning, not an error, and it is not part of
this test's exit criterion.

## What this does and does not show

It shows the frozen T0 configuration is a netlist Verilator can build: 1
cluster, 16 cores, TCU and DXA enabled, L2 off, no `%Error`.

It does **not** show that any core boots, that a CTA is dispatched, that an
instruction retires, or that the cluster's memory path carries a fill. Those
are T-G-5b and T-G-5c, and neither has been run at this shape.

## Discarded first attempt

The first lint of this session ran against `/home/ubuntu/vx/repo`, a staged
tree that still has the hierarchical-build overlay installed (`VX_cluster.sv`
replaced by the facade, `VX_cluster_impl.sv` added). It elaborated and exited 0
at the same configuration, but it is not the committed tree, so it is not filed
and is not this result. The run above is the clean export.

## Open items

- **T-G-5b is blocked, not run.** No bench boots 16 cores and reads result
  words over SBA; see [its record](../T-G-5b/record.md).
- **Warnings unreviewed.** 68 warnings at this configuration, none waived.
- **Lint is not simulation.** `--lint-only` elaborates and checks; it does not
  schedule.
- **One host, one run.** No repeat build, so the 19.1 GB figure is a single
  measurement.

## Reproduction

```sh
git archive --format=tar.gz -o head.tgz HEAD
tar xzf head.tgz -C tree && cd tree && mkdir build && cd build
../configure --xlen=32 --tooldir=$TOOLS --osversion=ubuntu/focal
CONFIGS='-DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=16 -DVX_CFG_NUM_WARPS=4 \
  -DVX_CFG_NUM_THREADS=4 -DVX_CFG_ISSUE_WIDTH=4 -DVX_CFG_NUM_DXA_CORES=2 \
  -DVX_CFG_EXT_TCU_ENABLE -DVX_CFG_EXT_DXA_ENABLE \
  -DVX_CFG_TCU_WGMMA_ENABLE -DWGMMA_NRC=16' \
  BUILD_DIR=$PWD LOG_PATH=$PWD/t-g-5a-lint.log python3 lint.py
```

[`run.sh`](run.sh) is the same sequence with the paths of this run.
