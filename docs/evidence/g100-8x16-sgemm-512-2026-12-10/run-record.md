# G100 8×16 SimX 512³ GEMM Run Record — 2026-12-10

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX with profiling (`VORTEX_PROFILING=11`); one workload
- **Purpose:** Produce a filed log for the 512×512×512 fp16 GEMM on the G100
  configuration (8 clusters × 16 cores) that backs the tensor-rate figure in
  [grxgpu_tensor_engine](../../proposals/grxgpu_tensor_engine.md) §1 and
  [gpu_chip_design](../../designs/gpu_chip_design.md) §2.
- **Source owner / operator:** Kubeworkz / Codebuff agent
- **Independent reviewer / review date:** OPEN
- **Date:** 2026-12-10 (host local date, EST)

## Result

| Field | Value |
|---|---|
| Workload | `m 512 n 512 k 512`, fp16 input, fp32 output |
| Grid | 64 × 32 = 2,048 CTAs; block 16 × 1; CTA tile M=16 (warps=4) |
| WGMMA tile | M=4, N=8, K=8 |
| Outcome | `PASSED!` (host fp32 reference, pooled-buffer verify) |
| Retired instructions | 30,881,792 |
| Cycles | 13,796,500 |
| IPC | 2.238 |
| Exit status | 0 |
| App elapsed field | `Elapsed time: 1.26733e+07 ms` (about 3.5 h) |
| Log | [sgemm-512-simx.log](sgemm-512-simx.log), SHA-256 `1d3a096e3b1a804b4f7f8c06158e2210abf9ac8c24b70d91c369d7e4bba54125` |

The two summary lines of the log are:

```
PERF: tcu-gate: total_a_only=0 (0%), total_b_only=917504 (100%), total_both=0 (0%), avg_pend_a=0.0, avg_pend_b=2.4, total_hold=917504 cycles (0.1% of cycles)
PERF: instrs=30881792, cycles=13796500, IPC=2.238
PASSED!
```

## Derived figures

| Figure | Derivation | Value |
|---|---|---|
| FLOP/cycle | 2·512³ / 13,796,500 | 19.46 |
| Rate at the 2 GHz design clock | 19.46 × 2·10⁹ | 38.9 GFLOPS |
| Share of the 262 TFLOPS RTL ceiling | 38.9 / 262,000 | 0.015% |
| Below H100 dense FP16 (989 TFLOPS) | 989,000 / 38.9 | about 25,000× |
| Below B200 dense FP16 (2,250 TFLOPS) | 2,250,000 / 38.9 | about 58,000× |

The 2 GHz clock is the design-target clock of the G100 specification, not a
clock this simulation models: the SimX platform clock is 400 MHz
(`VX_CFG_PLATFORM_CLOCK_RATE=400`). The cycles above are the measurement; the
GFLOPS figure is derived from them.

## Profile counters

`VORTEX_PROFILING=11` printed 259 `PERF` lines: two per core for 128 cores,
plus two totals.

| Metric | Per core | Total (128 cores) |
|---|---|---|
| `b_only` gate stall | 7,168 (100% of gate events) | 917,504 |
| `a_only` / `both` | 0 / 0 | 0 / 0 |
| `avg_pend_b` | 2.4 cycles | 2.4 |
| `avg_pend_a` | 0.0 | 0.0 |
| `tbuf_stalls` | 7,168 | 917,504 |
| `tbuf_cache_hits` | 0 | 0 |
| `lmem_reads` | 3,072 | 393,216 |

Two points to read correctly:

1. **`100% b_only` is a share of gate events, not of time.** Every gate that
   fires waits on the B tile and none waits on A alone. The holds add up to
   7,168 cycles per core against 13,796,500 cycles, printed as 0.1% of cycles.
   So the tensor unit is blocked on B whenever it is gated, but the gates
   themselves are not where most of the 13.8M cycles go.
2. **These per-core counters differ from the profile table in
   [grxgpu_tensor_engine](../../proposals/grxgpu_tensor_engine.md) §8.2**,
   which reports 24,576 `b_only`, `avg_pend_b` 1.8, 8,192 `lmem_reads` and a
   3,145,728 total. That earlier profile has no filed log. This run and that
   run are not the same profile, and the §8.2 table is not evidence from this
   log.

The earlier figures in the same proposal series also differ slightly from this
run: the proposal reports 13,760,999 cycles at IPC 2.244 for the same
instruction count. This run retires the identical 30,881,792 instructions at
13,796,500 cycles and IPC 2.238, which is 35,501 cycles (+0.26%) more. The
instruction count matches, so the kernel is the same; the change is in
simulator timing. The documents now quote the filed count.

## Source and configuration

| Item | Identity / result |
|---|---|
| Repository | `https://github.com/kubeworkz/grxgpu` |
| Branch / commit | `dxa-credit-fix` at `e4c2fc8c702285718358a1a7db9a031a76a662e2` (docs-only commit on top of `72cf12800`) |
| Worktree | `C:\Users\kubew\.freebuff\worktrees\47822b9e\grxgpu`, built through WSL at `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu` |
| Revision detail | [repo-rev.txt](repo-rev.txt), SHA-256 in [SHA256SUMS](SHA256SUMS) |
| Configuration | RV32, 8 clusters × 16 cores, 4 warps, 4 threads, issue width 4, LMEM 16 KB, L2 and L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores. Full define set: [resolved-config.txt](resolved-config.txt). |
| Kernel defines | `WGMMA_RS` + `WGMMA_DXA_DOUBLE_BUFFER`, `VORTEX_PROFILING=11` at run time |
| Build | `build32` inside the worktree, `configure --xlen=32`; `make -C sw/runtime` for SimX, then the test app |
| Host | [host.txt](host.txt): Ubuntu 24.04.3 under WSL2, x86_64, 13th Gen Intel i5-1335U, 6 logical CPUs, 5.8 GiB RAM; GCC 13.3.0, CMake 3.29.6 |
| Kernel toolchain | `/home/kubew/tools/llvm-vortex/bin/clang++`, `--target=riscv32-unknown-elf`, sysroot `/home/kubew/tools/riscv32-gnu-toolchain` |

Generated artifacts, SHA-256 (files are in the build tree, not in this
directory):

| Artifact | SHA-256 |
|---|---|
| `build32/sw/VX_config.h` | `333086dc99131f3f3a8199f95e4aa897d85e0d0c11cc36c41650a85389c8d63f` |
| `build32/sw/runtime/libsimx.so` | `d16099a962f977e59f3d5f740f076792709018fa604bd9616e6dee30a6ba7e42` |
| `build32/sw/runtime/libvortex-simx.so` | `bfab149add5e7069ed4242aed39579333b26b9db7e06cba2a1af73a277955a46` |
| `build32/tests/regression/sgemm_tcu_wg_dxa/sgemm_tcu_wg_dxa` | `a041c6b087df9c73a3435486a154e040485735469a4e44f54179d0840b49b09a` |
| `build32/tests/regression/sgemm_tcu_wg_dxa/kernel.vxbin` | `57776c040a6dec700db5f70c34c570700ad7395ee2a16454ffe8197d89fedda3` |
| `build32/tests/regression/sgemm_tcu_wg_dxa/kernel.elf` | `b01571a36f7178afc5ac6e45be6a4b5e8315e88a7b17b659d476f93a34249820` |

## Command

Run from the test directory in the `build32` tree:

```sh
LD_LIBRARY_PATH=<build32>/sw/runtime:<build32>/sw/runtime/simx \
VORTEX_DRIVER=simx VORTEX_PROFILING=11 \
./sgemm_tcu_wg_dxa -m 512 -n 512 -k 512
```

The run was started detached and wrote straight to the log file, so the log is
the whole output of the process. The app prints `Elapsed time` before the
profile lines; its value is quoted verbatim above.

## Bounded disposition

This record establishes one local correctness pass and one cycle count for the
512×512×512 fp16 GEMM on the recorded 8×16 configuration, commit and host,
with profiling on. It is `run-passed-pending-review`, not independently
reproduced. It does not establish cycle parity with the Verilated rtlsim
driver, FPGA timing or fit, silicon behavior, or the tensor-rate ceiling of the
RTL datapath. Input and output bytes were generated by the app's fixed seed and
were not saved, so binary-level input/golden replay is still OPEN.
