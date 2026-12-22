# G100 8×16 SimX 128³ GEMM with L2 — 32-Thread Geometry, 2026-12-22

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX with profiling; L2 enabled
- **Purpose:** Test the L2 hypothesis: check DXA/L2 hangs and L2 read hit rate on a small 128³ GEMM before the 512³ run.
- **Date:** 2026-12-22

## Result

| Field | Value |
|---|---|
| Workload | `m 128 n 128 k 128`, fp16 input, fp32 output |
| Grid | 8 × 2 = 16 CTAs; block 128 × 1; CTA tile M=64 (warps=4) |
| WGMMA tile | M=16, N=16, K=16 |
| Outcome | `PASSED!` (no hang) |
| Retired instructions | 18,624 |
| Cycles | 33,898 |
| IPC | 0.549 |
| FLOP/cycle | 2·128³ / 33,898 = **123.73** |
| Rate at 2 GHz design clock | 247.46 GFLOPS (derived) |
| Log | [sgemm-128-t32-l2-simx.log](sgemm-128-t32-l2-simx.log), SHA-256 `da2307c019487c252bd4d96746bdf51ec911454e3d9525e23d976c5c6fcca860` |
| Cache log | [sgemm-128-t32-l2-cache-simx.log](sgemm-128-t32-l2-cache-simx.log), SHA-256 `ec02cc365f7e1b2cd46fbac763c57019552feed210d2b19a8005e588325d537c` |

The 128³ grid uses only 16 CTAs, so it does not fill all 128 cores. Its FLOP/cycle figure is not directly comparable to the 512³ run.

## L2 hit rate

`VORTEX_PROFILING=5` reports per-cluster L2 counters:

- Cluster 0 (reported at core 0): `reqs=15465, miss_r=1962 (hit=80%), miss_w=5760 (hit=0%), evicts=0`
- Cluster 1 (reported at core 16): `reqs=1031, miss_r=391 (hit=40%), miss_w=384 (hit=0%), evicts=0`

Read hit rate is **80%** on the busy cluster. The L2 cache did not hang DXA.

## Profile counters (VORTEX_PROFILING=11)

- `tcu: total_tbuf_stalls=8448, total_tbuf_cache_hits=0, total_lmem_reads=7936`
- `tcu-gate: total_b_only=2816 (33%), total_both=5632 (67%), avg_pend_a=10.9, avg_pend_b=20.6, total_hold=8448 cycles (1.8% of cycles)`

## Source and configuration

- **Code under test:** HEAD `47e8a8f39dcd591ccaa5b5856d7eeb7ebf689087`, plus pre-existing uncommitted worktree changes (including `sim/common/dram_sim.cpp`, `tests/regression/Makefile`, `ci/testcases/*`, and untracked `sim/common/dram_configs.h`).
- **Build:** `build32_t32_l2`, `../configure --xlen=32 --tooldir=/home/kubew/tools`, then build with `CONFIGS="-DVX_CFG_NUM_THREADS=32 -DVX_CFG_L2_ENABLE"`.
- **Configuration:** RV32, 8 clusters × 16 cores, 4 warps, 32 threads, issue width 4, LMEM 16 KB, L2 enabled (1 MiB per cluster, 128 B line, 64 B sector), L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores.
- **Kernel defines:** `WGMMA_RS` + `WGMMA_DXA_DOUBLE_BUFFER`.
- **Host:** WSL2, Linux 6.18.33.2-microsoft-standard-WSL2, 6 logical CPUs.

Commands:

```sh
B=/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu/build32_t32_l2
cd $B/tests/regression/sgemm_tcu_wg_dxa
LD_LIBRARY_PATH=$B/sw/runtime:$B/sw/runtime/simx VORTEX_DRIVER=simx VORTEX_PROFILING=11 \
  ./sgemm_tcu_wg_dxa -m 128 -n 128 -k 128 -t 3600
LD_LIBRARY_PATH=$B/sw/runtime:$B/sw/runtime/simx VORTEX_DRIVER=simx VORTEX_PROFILING=5 \
  ./sgemm_tcu_wg_dxa -m 128 -n 128 -k 128 -t 3600
```

## Bounded disposition

This record establishes one local SimX correctness pass and one cycle count for 128³ FP16 GEMM with L2 enabled at the 32-thread geometry, plus L2 read hit counters from a second identical run. It does not establish RTL parity, timing closure, silicon behavior, or performance of larger shapes by itself.
