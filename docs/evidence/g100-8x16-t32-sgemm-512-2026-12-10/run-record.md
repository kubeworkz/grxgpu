# G100 8×16 SimX 512³ GEMM Run Record, 32-Thread Geometry — 2026-12-10

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX with profiling (`VORTEX_PROFILING=11`); one workload
- **Purpose:** Measure the same 512×512×512 fp16 GEMM at the 32-thread tensor
  geometry, so the 16× datapath step that
  [grxgpu_tensor_engine](../../proposals/grxgpu_tensor_engine.md) §11 calls gap 1
  is measured instead of argued. Compare the result with the filed 4-thread run
  in [g100-8x16-sgemm-512-2026-12-10](../g100-8x16-sgemm-512-2026-12-10/run-record.md)
  and with the 311 FLOP/cycle ceiling for this shape.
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
| Exit status | 0 |
| App elapsed field | `Elapsed time: 9.47232e+06 ms` (about 2.6 h) |
| Log | [sgemm-512-t32-simx.log](sgemm-512-t32-simx.log), SHA-256 `1a6e7ac4dfe61307936a3dec29b66f8e259c0ae13404fed4880538b3cae94db3` |

The app echo lines at the top of the log are:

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

The summary lines at the end are:

```
PERF: tcu: total_tbuf_stalls=532396, total_tbuf_cache_hits=0, total_lmem_reads=499628
PERF: tcu-gate: total_a_only=0 (0%), total_b_only=167810 (32%), total_both=364586 (68%), avg_pend_a=10.8, avg_pend_b=19.6, total_hold=532396 cycles (0.1% of cycles)
PERF: instrs=959488, cycles=3196416, IPC=0.300
PASSED!
```

## Derived figures

| Figure | Derivation | Value |
|---|---|---|
| FLOP/cycle | 2·512³ / 3,196,416 = 268,435,456 / 3,196,416 | 83.98 |
| Rate at the 2 GHz design clock | 83.98 × 2·10⁹ | 168.0 GFLOPS |
| Share of the 262 TFLOPS RTL ceiling | 168.0 / 262,000 | 0.064% |
| Share of one wide core's 1,024 FLOP/cycle | 83.98 / 1,024 | 8.2% |
| Share of the 311 FLOP/cycle ceiling for this shape | 83.98 / 311.4 | 27.0% |
| Gain over the filed 4-thread run | 83.98 / 19.46 | 4.32× |
| Cycle reduction against the 4-thread run | 13,796,500 / 3,196,416 | 4.32× fewer cycles |
| Instruction reduction against the 4-thread run | 30,881,792 / 959,488 | 32.2× |
| Below H100 dense FP16 (989 TFLOPS) | 989,000 / 168.0 | about 5,890× |
| Below B200 dense FP16 (2,250 TFLOPS) | 2,250,000 / 168.0 | about 13,400× |

The 311 ceiling is 16 × 19.46: the wide geometry issues 16× the MACs per
instruction, so a run that scaled perfectly would reach 311 FLOP/cycle. This
run keeps 27% of it, and 8.2% of one wide core's 1,024 FLOP/cycle issue rate.

The 2 GHz clock is the design-target clock of the G100 specification, not a
clock this simulation models: the SimX platform clock is 400 MHz
(`VX_CFG_PLATFORM_CLOCK_RATE=400`). The cycles above are the measurement; the
GFLOPS figure is derived from them.

## Profile counters

`VORTEX_PROFILING=11` printed 259 `PERF` lines: two per core for 128 cores,
plus two totals and one summary line.

| Metric | Per core | Total (128 cores) |
|---|---|---|
| `b_only` gate stall | 1,311 (32% of gate events) | 167,810 |
| `both` gate stall | 2,848 (68% of gate events) | 364,586 |
| `a_only` | 0 | 0 |
| `avg_pend_b` | 19.6 cycles | 19.6 |
| `avg_pend_a` | 10.8 cycles | 10.8 |
| `tbuf_stalls` | 4,159 | 532,396 |
| `tbuf_cache_hits` | 0 | 0 |
| `lmem_reads` | 3,903 | 499,628 |

Per-core spread is small: `b_only` runs 1,282 to 1,339 and `both` 2,839 to
2,858 across the 128 cores, so the mean above stands for every core.

Three points to read correctly:

1. **The gate mix changed with the geometry.** The 4-thread run was 100%
   `b_only`; this run is 32% `b_only` and 68% `both`, so most gate events now
   wait on A and B together rather than on B alone. `avg_pend_b` rose from 2.4
   to 19.6 cycles: each wide tile waits longer on operands.
2. **The holds are still not the cycles.** 4,159 held cycles per core against
   3,196,416 cycles is 0.1% of the run, as the log prints. The tensor unit is
   gated rarely; the cycles go to the instruction stream around it.
3. **`tbuf_cache_hits` stayed at 0.** No tile-buffer read hit the cache in this
   run, so every fetch went to LMEM: 499,628 LMEM reads in total against
   393,216 for the 4-thread run, on 4.3× fewer cycles.

## Why cycles fell 4.3×, not 16×

The instruction count fell 32.2×, from 30,881,792 to 959,488: the wider tile
retires 16× the MACs per WGMMA and the larger CTA tile (M=64 against M=16) cuts
the loop overhead. Cycles fell only 4.3× because IPC fell from 2.238 to 0.300.
The kernel now issues far fewer instructions per cycle, and the gates it does
hit wait much longer (`avg_pend_b` 2.4 → 19.6). This is the feed limit that
§11 gap 2 describes, still present at the wide geometry.

## Source and configuration

| Item | Identity / result |
|---|---|
| Repository | `https://github.com/kubeworkz/grxgpu` |
| Branch | `dxa-credit-fix` |
| Code under test | `e4c2fc8c702285718358a1a7db9a031a76a662e2`; no non-docs commit between it and HEAD `02ffaa445`, so the built code is that commit |
| Worktree | `C:\Users\kubew\.freebuff\worktrees\47822b9e\grxgpu`, built through WSL at `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu` |
| Revision detail | [repo-rev.txt](repo-rev.txt), SHA-256 in [SHA256SUMS](SHA256SUMS) |
| Configuration | RV32, 8 clusters × 16 cores, 4 warps, **32 threads**, issue width 4, LMEM 16 KB, L2 and L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores. Full define set: [resolved-config.txt](resolved-config.txt). |
| Thread override | `CONFIGS="-DVX_CFG_NUM_THREADS=32"` on the `sim/simx`, `sw/runtime` and app builds, in a separate tree `build32_t32`. The generated `sw/VX_config.h` keeps the toml default (4) and the CLI define wins. |
| Kernel defines | `WGMMA_RS` + `WGMMA_DXA_DOUBLE_BUFFER`, `VORTEX_PROFILING=11` at run time |
| Build | `build32_t32` inside the worktree, `configure --xlen=32`; artifacts dated 2026-12-10 11:48–11:49 EST |
| Host | [host.txt](host.txt): Ubuntu 24.04.3 under WSL2, x86_64, 13th Gen Intel i5-1335U, 6 logical CPUs, 5.8 GiB RAM; GCC 13.3.0, CMake 3.29.6 |
| Kernel toolchain | `/home/kubew/tools/llvm-vortex/bin/clang++`, `--target=riscv32-unknown-elf`, sysroot `/home/kubew/tools/riscv32-gnu-toolchain` |

Generated artifacts, SHA-256 (files are in the build tree, not in this
directory):

| Artifact | SHA-256 |
|---|---|
| `build32_t32/sw/VX_config.h` | `333086dc99131f3f3a8199f95e4aa897d85e0d0c11cc36c41650a85389c8d63f` |
| `build32_t32/sw/runtime/libsimx.so` | `117cac2b7a2dab164b1048e977c01df4437b061d074fdf6ea88206cce2cc983e` |
| `build32_t32/sw/runtime/libvortex-simx.so` | `8a4f99833904a414406fb38beac024d26ed7e4e90112373e020bb1fecae081fd` |
| `build32_t32/tests/regression/sgemm_tcu_wg_dxa/sgemm_tcu_wg_dxa` | `7b0d1918fcfa24b15649f2c290d0576e36770d607ab5084bae163c6aab6f5564` |
| `build32_t32/tests/regression/sgemm_tcu_wg_dxa/kernel.vxbin` | `c7da39e08eebcc2df4e2e0ffe9e7ee7968fc213ccfc4d222224bd1fe7ca8a930` |
| `build32_t32/tests/regression/sgemm_tcu_wg_dxa/kernel.elf` | `b863481eb566f9291ef25141c31249f13bd5e192959e48c62457ca4089f78846` |

`sw/VX_config.h` has the same SHA-256 as in the 4-thread record: that file
carries the toml defaults, and the thread count for this build came from
`-DVX_CFG_NUM_THREADS=32` on the compile line, not from the header.

## Command

Run from the test directory in the `build32_t32` tree:

```sh
B=<worktree>/build32_t32
nice -n 15 env LD_LIBRARY_PATH=$B/sw/runtime:$B/sw/runtime/simx \
VORTEX_DRIVER=simx VORTEX_PROFILING=11 \
./sgemm_tcu_wg_dxa -m 512 -n 512 -k 512 -t 86400
```

The run was started detached and wrote straight to the log file, so the log is
the whole output of the process. `nice -n 15` kept it below the 1024² run that
was still in flight on the same host. The shell's `time` report was
`real 157m53.534s`, `user 297m28.203s`, `sys 2m3.836s`; it is in the log after
`PASSED!` and is not part of the app's own output.

## Bounded disposition

This record establishes one local correctness pass and one cycle count for the
512×512×512 fp16 GEMM at the 32-thread tensor geometry on the recorded 8×16
configuration, commit and host, with profiling on. It is
`run-passed-pending-review`, not independently reproduced. It does not
establish cycle parity with the Verilated rtlsim driver, FPGA timing or fit,
silicon behavior, or that the geometry alone explains the difference from the
4-thread run: the CTA tile, the WGMMA tile and the grid all changed together
with the thread count. Input and output bytes were generated by the app's fixed
seed and were not saved, so binary-level input/golden replay is still OPEN.
