# G100 8×16 SimX 512³ GEMM with L2 and Coalesced C Stores — 32-Thread Geometry, 2026-12-22

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX with L2 cache profile (`VORTEX_PROFILING=5`); L2 enabled; coalesced C stores through LMEM
- **Purpose:** Test whether staging the C tile in local memory and writing full rows cuts the 12,288 write misses per cluster seen in the L2 baseline, and measure the cycle and FLOP/cycle change.
- **Date:** 2026-12-22

## Kernel change

`tests/regression/sgemm_tcu_wg_dxa/kernel.cpp` now has an optional `WGMMA_COALESCE_C` epilogue:

1. Each warp stores its 16×16 C fragment to a row-major tile in local memory (`smem_c`, 4 KiB total).
2. A barrier syncs all warps.
3. All 128 threads copy the 64×16 tile to global memory in row-major order with consecutive threads on consecutive columns.

The baseline 483,416-cycle run used the same build and configuration without `-DWGMMA_COALESCE_C`.

## Result

| Field | L2 baseline | Coalesced C stores | Change |
|---|---:|---:|---:|
| Outcome | PASSED | **PASSED** | — |
| Cycles | 483,416 | **417,852** | **13.56% fewer** |
| Retired instructions | 959,488 | 1,087,488 | +13.3% |
| IPC | 1.985 | 2.603 | +31.1% |
| FLOP/cycle | 555.29 | **642.42** | **+15.7%** |
| Rate at 2 GHz design clock | 1,110.58 GFLOPS | **1,284.84 GFLOPS** | +15.7% |
| Full-chip read misses | 101,991 | **101,233** | −0.7% |
| Full-chip L2 read hit rate | 84.46% | **84.58%** | +0.12 pp |
| Full-chip write misses | 98,304 | **65,536** | **−33.3%** |
| Write misses per cluster | 12,288 | **8,192** | −33.3% |
| Total off-chip misses | 200,295 | **166,769** | −16.7% |
| Elapsed time | 833,588 ms | 778,351 ms | −6.6% |
| Log | [baseline](../g100-8x16-t32-l2-sgemm-512-2026-12-22/sgemm-512-t32-l2-cache-simx.log) | [coalesced log](sgemm-512-t32-l2-coalesced-cache-simx.log) | — |

## Cache counters

`VORTEX_PROFILING=5` printed one L2 line per cluster (8 clusters):

- Each cluster: `reqs=90256, miss_w=8192 (hit=0%), evicts=0`.
- Per-cluster read misses range from 11,708 to 14,139.
- Full-chip read requests = 8 × (90,256 − 8,192) = 656,512.
- Full-chip read misses = 101,233; read miss rate = 15.42%; read hit rate = 84.58%.
- Full-chip write misses = 8 × 8,192 = 65,536.
- Total misses = 166,769, down from 200,295 in the baseline.

Each CTA now produces 256 write misses for its 4 KiB C tile, 16 B per write request. The baseline produced 384 write misses per CTA (about 10.7 B per request). The new layout reduces write misses by one third, not six times, because the store requests are still smaller than a 64 B L2 sector.

## Sanity check: 128³

A 128³ run with the same kernel passed before the 512³ run:

- Cycles: 28,993 (baseline 33,898; 14.5% fewer).
- FLOP/cycle: 144.67 (baseline 123.73).
- Cluster 0 write misses: 3,840 (baseline 5,760).
- Log: [sgemm-128-t32-l2-coalesced-cache-simx.log](sgemm-128-t32-l2-coalesced-cache-simx.log), SHA-256 `7e864850598fe013bfff39ab726ef98eacf11048ea03e81ffb465e342f4064c5`.

## Source and configuration

- **Code under test:** HEAD `a6cd12642`, plus the uncommitted `tests/regression/sgemm_tcu_wg_dxa/kernel.cpp` coalesced-store change and pre-existing unrelated worktree changes (including `sim/common/dram_sim.cpp`).
- **Build:** `build32_t32_l2`; kernel/test rebuilt with `make -C tests/regression/sgemm_tcu_wg_dxa CONFIGS="-DVX_CFG_NUM_THREADS=32 -DVX_CFG_L2_ENABLE -DWGMMA_COALESCE_C"`.
- **Configuration:** RV32, 8 clusters × 16 cores, 4 warps, 32 threads, issue width 4, LMEM 16 KB, L2 enabled (1 MiB per cluster, 128 B line, 64 B sector), L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores.
- **Artifacts:** `kernel.vxbin` SHA-256 `0970504f31c217fd349f75cb56a25caf2ec9d340c25257777c60478f6d3fc7e8`; test binary SHA-256 `2505897d058216876fd34fba2ee4e2a004eb755f82c45b678932a5c15692c5dd`; `libsimx.so` SHA-256 `24eb73418ee1775997da9c5cb858ed490f0313c4ea9fdffb604402565ab0760b`.
- **Host:** WSL2, Linux 6.18.33.2-microsoft-standard-WSL2, 6 logical CPUs.

Command:

```sh
B=/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu/build32_t32_l2
cd $B/tests/regression/sgemm_tcu_wg_dxa
LD_LIBRARY_PATH=$B/sw/runtime:$B/sw/runtime/simx VORTEX_DRIVER=simx VORTEX_PROFILING=5 \
  ./sgemm_tcu_wg_dxa -m 512 -n 512 -k 512 -t 86400
```

## Bounded disposition

This record establishes one local SimX correctness pass and one cycle count for 512³ FP16 GEMM with L2 enabled and the coalesced-store epilogue, plus L2 cache counters. It is not independently reproduced and does not establish RTL parity, timing closure, or silicon behavior. The coalesced epilogue is an uncommitted test-kernel change at the time of this record.
