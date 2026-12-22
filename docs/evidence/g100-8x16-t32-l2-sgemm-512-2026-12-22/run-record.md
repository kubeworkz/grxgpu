# G100 8×16 SimX 512³ GEMM with L2 — 32-Thread Geometry, 2026-12-22

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX with TCU gate profiling (`VORTEX_PROFILING=11`); L2 enabled
- **Purpose:** Measure the 512³ FP16 GEMM with L2 enabled after the 128³ check passed, and compare cycles and FLOP/cycle against the L2-off run.
- **Date:** 2026-12-22

## Result

| Field | Value |
|---|---|
| Workload | `m 512 n 512 k 512`, fp16 input, fp32 output |
| Grid | 32 × 8 = 256 CTAs; block 128 × 1; CTA tile M=64 (warps=4) |
| WGMMA tile | M=16, N=16, K=16 |
| Outcome | `PASSED!` |
| Retired instructions | 959,488 |
| Cycles | **483,416** |
| IPC | 1.985 |
| FLOP/cycle | 2·512³ / 483,416 = **555.29** |
| Rate at 2 GHz design clock | **1,110.58 GFLOPS** (derived) |
| Share of 262 TFLOPS RTL ceiling | 0.424% |
| Below H100/H200 dense FP16 (989 TFLOPS) | about 890× |
| Cycle reduction vs L2-off 3,196,416 | **6.612×** |
| FLOP/cycle gain vs L2-off 83.98 | **6.61×** |
| Full-chip L2 read hit rate | **84.46%** (656,256 read requests, 101,991 read misses across 8 clusters) |
| Elapsed time | 797,756 ms |
| Log | [sgemm-512-t32-l2-simx.log](sgemm-512-t32-l2-simx.log), SHA-256 `08942e4cfadb1b02eb15cc69b34bb203c7248ed98376066be2eae7d7eec6b9cd` |
| Cache log | [sgemm-512-t32-l2-cache-simx.log](sgemm-512-t32-l2-cache-simx.log), SHA-256 `0d41f9f3dcb323a8449981172e8b777d04d82f7ede40033db71841f2d52cd938` |

The 2 GHz clock is the G100 design-target clock, not the SimX platform clock (400 MHz). The cycles are the measurement; GFLOPS is derived from cycles.

## Profile counters

- `tcu: total_tbuf_stalls=540672, total_tbuf_cache_hits=0, total_lmem_reads=507904`
- `tcu-gate: total_a_only=0 (0%), total_b_only=180224 (33%), total_both=360448 (67%), avg_pend_a=10.9, avg_pend_b=20.6, total_hold=540672 cycles (1.0% of cycles)`

## Full-chip L2 hit rate

A second 512³ run with `VORTEX_PROFILING=5` passed and matched the cycles: 483,416 cycles, 959,488 instructions, IPC 1.985, elapsed 833,588 ms. It prints one L2 line per cluster, 8 clusters in total:

- Each cluster: `reqs=94320, miss_w=12288 (hit=0%), evicts=0`, with read misses 11,594–13,674.
- Read requests per cluster = 94,320 − 12,288 writes = 82,032.
- Full-chip reads = 8 × 82,032 = 656,256; full-chip read misses = 101,991.
- **Full-chip L2 read hit rate = 84.46%**.

The earlier 128³ check with `VORTEX_PROFILING=5` passed with no hang and showed 80% read hit rate on the busy cluster. See [the 128³ record](../g100-8x16-t32-l2-sgemm-128-2026-12-22/run-record.md).

## Source and configuration

- **Code under test:** HEAD `47e8a8f39dcd591ccaa5b5856d7eeb7ebf689087`, plus pre-existing uncommitted worktree changes (including `sim/common/dram_sim.cpp`, `tests/regression/Makefile`, `ci/testcases/*`, and untracked `sim/common/dram_configs.h`).
- **Build:** `build32_t32_l2`, `../configure --xlen=32 --tooldir=/home/kubew/tools`, then build with `CONFIGS="-DVX_CFG_NUM_THREADS=32 -DVX_CFG_L2_ENABLE"`.
- **Configuration:** RV32, 8 clusters × 16 cores, 4 warps, 32 threads, issue width 4, LMEM 16 KB, L2 enabled (1 MiB per cluster, 128 B line, 64 B sector), L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores.
- **Kernel defines:** `WGMMA_RS` + `WGMMA_DXA_DOUBLE_BUFFER`.
- **Artifacts:** `libsimx.so` SHA-256 `24eb73418ee1775997da9c5cb858ed490f0313c4ea9fdffb604402565ab0760b`; `sgemm_tcu_wg_dxa` SHA-256 `2505897d058216876fd34fba2ee4e2a004eb755f82c45b678932a5c15692c5dd`; `kernel.vxbin` SHA-256 `c7da39e08eebcc2df4e2e0ffe9e7ee7968fc213ccfc4d222224bd1fe7ca8a930`.
- **Host:** WSL2, Linux 6.18.33.2-microsoft-standard-WSL2, 6 logical CPUs.

Command:

```sh
B=/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu/build32_t32_l2
cd $B/tests/regression/sgemm_tcu_wg_dxa
LD_LIBRARY_PATH=$B/sw/runtime:$B/sw/runtime/simx VORTEX_DRIVER=simx VORTEX_PROFILING=11 \
  ./sgemm_tcu_wg_dxa -m 512 -n 512 -k 512 -t 86400
```

## Bounded disposition

This record establishes one local SimX correctness pass and one cycle count for 512³ FP16 GEMM with L2 enabled at the 32-thread geometry. It is not independently reproduced and does not establish RTL parity, timing closure, or silicon behavior. The comparison against the L2-off 3,196,416-cycle run shows a 6.612× cycle reduction on this shape and configuration.
