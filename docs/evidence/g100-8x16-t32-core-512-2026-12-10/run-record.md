# G100 8×16 SimX 512³ GEMM CORE Profile Run Record, 32-Thread Geometry — 2026-12-10

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX with the CORE profiler on; one workload
- **Purpose:** File the CORE profile (`VORTEX_PROFILING=1`) at the 32-thread
  tensor geometry, so
  [grxgpu_tensor_engine](../../proposals/grxgpu_tensor_engine.md) §8.3 cites a
  log instead of a reported figure. The same case with the TCU gate profiler is
  filed in
  [g100-8x16-t32-sgemm-512-2026-12-10](../g100-8x16-t32-sgemm-512-2026-12-10/run-record.md).
- **Source owner / operator:** Kubeworkz / Codebuff agent
- **Independent reviewer / review date:** OPEN
- **Date:** 2026-12-10 (host local date, EST)

## Result

| Field | Value |
|---|---|
| Workload | `m 512 n 512 k 512`, fp16 input, fp32 output |
| Grid | 32 × 8 = 256 CTAs; block 128 × 1; CTA tile M=64 (warps=4) |
| WGMMA tile | M=16, N=16, K=16 |
| Outcome | `PASSED!` (host fp32 reference, pooled-buffer verify) |
| Retired instructions | 959,488 |
| Cycles | 3,196,416 |
| IPC | 0.300 |
| Exit status | 0 (the log ends at `PASSED!`) |
| App elapsed field | `Elapsed time: 1.32431e+07 ms` (about 3.7 h) |
| Log | [sgemm-512-t32-core-simx.log](sgemm-512-t32-core-simx.log), SHA-256 `d841bf46526fa3f5694ea6e556c232719b9d2bf9737d70f749781c003a549e42` |

The header lines of the log are:

```
config: test=(8 clusters x 16 cores, DXA=2) device=(8 clusters x 128 cores), wait timeout=86400s
input type: fp16, output type: fp32
WGMMA tile: M=16, N=16, K=16
CTA tile: M=64 (warps=4)
grid: 32x8
block: 128x1
matrix A: 512x512
matrix B: 512x512
smem: 2560 bytes
```

The summary lines are:

```
PERF: tcu-fedp: total_tcu_uops=524288, array_util~=0%
PERF: instrs=959488, cycles=3196416, IPC=0.300
PASSED!
```

The cycle and instruction counts equal the ones in the TCU-gate record for the
same case, so turning the CORE profiler on did not move the timing.

## Profile counters

The log carries 925 lines: 7 per core for 128 cores, the aggregate block, and
the summary. Every core printed the same stall and instruction-mix lines, so
the table below holds for all 128.

| Metric | Value |
|---|---|
| `scrb` stall | 0% (per core, mean 0.08%, max 2% on one core) |
| `sfu`, `alu`, `lsu`, `opds`, `tcu`, `fetch`, `ibuf`, `fpu` stall | 0% |
| Instruction mix: alu / lsu / sfu / fpu / tcu | 29% / 1% / 14% / 1% / 55% |
| Scheduler idle | 103% (per-core range 100–106%) |
| Occupancy | 4.0 warps (100%) |
| SIMT utilization | 32.0 (100%) |
| Retired instructions per core | 7,496, IPC 0.002 |
| Cycles per core | 3,025,560 to 3,196,416 |
| Loads / stores per core | 768 / 2,304 |
| `ifetch_lat` per core | about 155 to 164 cycles |
| `load_lat` per core | 3,752.98 to 40,680.90 cycles |
| `loads` / `stores`, all cores | 98,304 / 294,912 |
| `load_lat`, all cores | 24,458.45 cycles |
| `total_tcu_uops` | 524,288, `array_util~=0%` |

Two points to read correctly:

1. **No stall category is hot in this log.** `scrb` is 0% on every core (one
   core reads 2%), and the scheduler reports idle above 100%. The time is in
   the instruction stream and in load latency, not in a stall counter.
2. **The mix is TCU-heavy.** WGMMA is 55% of retired instructions, alu 29%,
   DXA loads 14%. The TCU itself does not stall.

## Relation to the older §8.3 table

The proposal's earlier §8.3 table reported scrb 92%, sfu 96%, alu 62% and a
13.68-cycle load latency. This log reports scrb 0%, sfu 14%, alu 29% and a
mean load latency of 24,458 cycles per core. The two cannot come from the same
run, configuration or profiler version, and the older table records neither
the thread geometry nor a log, so it stays unfiled and this record does not
support it.

## Source and configuration

| Item | Identity / result |
|---|---|
| Repository | `https://github.com/kubeworkz/grxgpu` |
| Branch | `dxa-credit-fix` |
| Code under test | `e4c2fc8c702285718358a1a7db9a031a76a662e2`; every commit between it and the filing HEAD is a docs change |
| Revision detail | [repo-rev.txt](repo-rev.txt), SHA-256 in [SHA256SUMS](SHA256SUMS) |
| Worktree | `C:\Users\kubew\.freebuff\worktrees\47822b9e\grxgpu`, built through WSL at `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu` |
| Configuration | RV32, 8 clusters × 16 cores, 4 warps, **32 threads**, issue width 4, LMEM 16 KB, L2 and L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores. Key values: [resolved-config.txt](resolved-config.txt) |
| Thread override | `CONFIGS="-DVX_CFG_NUM_THREADS=32"` in `build32_t32` |
| Kernel defines | `WGMMA_RS` + `WGMMA_DXA_DOUBLE_BUFFER` |
| Build | `build32_t32` in the worktree, `configure --xlen=32`, artifacts dated 2026-12-10 11:48–11:49 EST |
| Host | [host.txt](host.txt): Ubuntu 24.04.3 under WSL2, x86_64, 13th Gen Intel i5-1335U, 6 logical CPUs |

Artifact hashes, taken from the build tree that holds them now. They equal the
values in the TCU-gate record for the same build:

| Artifact | SHA-256 |
|---|---|
| `build32_t32/sw/VX_config.h` | `333086dc99131f3f3a8199f95e4aa897d85e0d0c11cc36c41650a85389c8d63f` |
| `build32_t32/tests/regression/sgemm_tcu_wg_dxa/sgemm_tcu_wg_dxa` | `7b0d1918fcfa24b15649f2c290d0576e36770d607ab5084bae163c6aab6f5564` |
| `build32_t32/tests/regression/sgemm_tcu_wg_dxa/kernel.vxbin` | `c7da39e08eebcc2df4e2e0ffe9e7ee7968fc213ccfc4d222224bd1fe7ca8a930` |

## Command

The exact invocation was not captured. The log is the whole output of a
detached run that wrote straight to the file, and its counters are the set the
proposal calls the CORE profile (`VORTEX_PROFILING=1`). The workload arguments
are the ones in the header block above.

## Bounded disposition

This record establishes one local correctness pass and one CORE profile for the
512×512×512 fp16 GEMM at the 32-thread geometry on the recorded configuration,
commit and host. It is `run-passed-pending-review`, not independently
reproduced. It does not establish the profile at the 4-thread geometry, which
has no filed CORE log, and it does not reconcile the older §8.3 table with
these counters. Input and output bytes were generated by the app's fixed seed
and were not saved, so binary-level input/golden replay is still OPEN.
