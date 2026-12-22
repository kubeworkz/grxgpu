# G100 8×16 SimX 128³ GEMM Run Record, aarch64 Host — 2026-12-11

- **Record status:** `run-passed-pending-review`
- **Run class:** SimX without extra profiling counters; one workload, three runs
- **Purpose:** Show that an aarch64 build host reaches the same cycle count as
  the x86_64 laptop for the same 128×128×128 fp16 GEMM once the device compiler
  is the same `llvm-vortex` clang revision, and record what a stale device build
  does to that comparison. Backs the toolchain paragraph in
  [install_vortex](../../../install_vortex.md) and the reproducibility note in
  [grxgpu_tensor_engine](../../../proposals/grxgpu_tensor_engine.md) §8.
- **Source owner / operator:** Kubeworkz / Codebuff agent
- **Independent reviewer / review date:** OPEN
- **Date:** 2026-12-11 (UTC, from the log timestamps)

## Result

| Field | Value |
|---|---|
| Workload | `m 128 n 128 k 128`, fp16 input, fp32 output |
| Grid | 16 × 8 = 128 CTAs; block 16 × 1; CTA tile M=16 (warps=4) |
| WGMMA tile | M=4, N=8, K=8 |
| Outcome | `PASSED!` (host fp32 reference, pooled-buffer verify) |
| Retired instructions | 512,768 |
| Cycles | 304,168 |
| IPC | 1.686 |
| Exit status | 0 |
| App elapsed field | `Elapsed time: 192501 ms` (about 3.2 min) |
| Log | [sgemm-128-simx.log](sgemm-128-simx.log), SHA-256 `8b83b6e23297e7e25efcce438f1528e817ce1dce69fb6fe95081386421ab3a9a` |

The summary lines of the log are:

```
Elapsed time: 192501 ms
verify result
PERF: instrs=512768, cycles=304168, IPC=1.686
PASSED!
```

These are the laptop's figures for the same case, to the cycle and the
instruction: the x86_64 host reports 304,168 cycles and 512,768 instructions for
this shape. The two hosts also produce a byte-identical device binary (see the
artifact table). What was not identical before this run was the compiler.

## What the three logs show

| Run | Device build at run time | Cycles / instrs | Log |
|---|---|---|---|
| A. Laptop's `kernel.vxbin` copied into the aarch64 tree | foreign device binary; compiler on this host was still `f44a6bb2af` | 304,168 / 512,768 | [sgemm-128-simx-laptop-kernel.log](sgemm-128-simx-laptop-kernel.log) |
| B. `4c836512a6` clang installed, **no** clean rebuild of the device dirs | new compiler present, old objects still linked | 282,608 / 511,232 | [sgemm-128-simx-stale-objects.log](sgemm-128-simx-stale-objects.log) |
| C. `4c836512a6` clang installed and the device dirs rebuilt clean | new compiler and new objects | 304,168 / 512,768 | [sgemm-128-simx.log](sgemm-128-simx.log) |

Run B is the point of this record. `make` does not track the compiler as a
dependency of the device objects, so configuring a new tool dir and running
`make` again relinked the old `kernel.vxbin` and reproduced the old count. The
swap only took effect after `make clean` in `sw/kernel`, `sw/runtime/stub` and
`tests/regression/sgemm_tcu_wg_dxa`, followed by a rebuild of all three. Runs A
and C then agree exactly, and their `kernel.vxbin` matches the x86_64 build.

Run A kept no artifact hash from the moment of the run; it is filed for the
cycle count only. Run B's pre-rebuild `kernel.vxbin` hash was not recorded
either. The artifact hashes below are from the tree that produced run C.

## Source and configuration

| Item | Identity / result |
|---|---|
| Repository | `https://github.com/kubeworkz/grxgpu` |
| Code under test | tree stamped `21e7627db` (`SOURCE_REV.txt` on the server); no non-docs commit between it and the filing HEAD `dadf57b32` |
| Revision detail | [repo-rev.txt](repo-rev.txt), SHA-256 in [SHA256SUMS](SHA256SUMS) |
| Configuration | RV32, 8 clusters × 16 cores, 4 warps, 4 threads, issue width 4, LMEM 16 KB, L2 and L3 disabled, TCU `TFR` with WGMMA and FP16 enabled, 2 DXA cores. Key values: [resolved-config.txt](resolved-config.txt). |
| Kernel defines | `WGMMA_RS` + `WGMMA_DXA_DOUBLE_BUFFER` |
| Build | `build32` on the server, `configure --xlen=32 --tooldir=$HOME/tools-4c836512 --osversion=ubuntu/focal`; device artifacts dated 2026-12-11 00:44 UTC |
| Host | [host.txt](host.txt): Ubuntu 26.04.1 LTS, aarch64, ARM Neoverse-N1, 16 vCPU, 30 GiB RAM; GCC 15.2.0, CMake 4.2.3, GNU Make |
| Kernel toolchain | `/home/ubuntu/tools-4c836512/llvm-vortex/bin/clang`, `clang version 20.1.8 (... 4c836512a60c0b965bb298104e084cd0f07ca962)`, built on this host at that revision |

Generated artifacts, SHA-256 (files are in the server build tree, not in this
directory):

| Artifact | SHA-256 | Same as x86_64 record? |
|---|---|---|
| `build32/sw/VX_config.h` | `333086dc99131f3f3a8199f95e4aa897d85e0d0c11cc36c41650a85389c8d63f` | yes |
| `build32/tests/regression/sgemm_tcu_wg_dxa/kernel.vxbin` | `57776c040a6dec700db5f70c34c570700ad7395ee2a16454ffe8197d89fedda3` | yes, equals the 512³ 4-thread record's `kernel.vxbin` |
| `build32/tests/regression/sgemm_tcu_wg_dxa/kernel.elf` | `b01571a36f7178afc5ac6e45be6a4b5e8315e88a7b17b659d476f93a34249820` | yes |
| `build32/tests/regression/sgemm_tcu_wg_dxa/sgemm_tcu_wg_dxa` | `8402c50fac1299a19a87747467ac9d5e1ee6a68d9b32bd67cd41a91a1513ddc4` | no, this is the aarch64 host build |

The `kernel.vxbin` md5 on the server is `53721adb9030487877aedf2a9a1a997a`,
the value quoted in the install note. The device binary and `VX_config.h` match
the x86_64 build byte for byte; only the host-side executable is rebuilt per
architecture, and it does not change the simulated cycles.

## Command

Run from the test directory in the `build32` tree on the server:

```sh
cd ~/grxgpu-t4/build32/tests/regression/sgemm_tcu_wg_dxa
LD_LIBRARY_PATH=$HOME/grxgpu-t4/build32/sw/runtime:$HOME/grxgpu-t4/build32/sw/runtime/simx \
VORTEX_DRIVER=simx ./sgemm_tcu_wg_dxa -m 128 -n 128 -k 128 -t 86400
```

The run was started detached and wrote straight to the log file, so the log is
the whole output of the process. Profiling counters were off: the log carries
the summary `PERF` line but no `tcu` or `tcu-gate` lines.

## Bounded disposition

This record establishes one local correctness pass and one cycle count for the
128×128×128 fp16 GEMM on the recorded 8×16 configuration at the recorded source
revision, on an aarch64 host whose device compiler and `kernel.vxbin` match the
x86_64 host's. It also records that a compiler swap without a clean rebuild of
the device directories leaves the old cycle count in place. It is
`run-passed-pending-review`, not independently reproduced. It does not establish
cycle parity for other shapes, other configurations, the Verilated rtlsim
driver, FPGA timing or fit, or silicon behavior, and it does not show that all
simulator runs are host-independent. Input and output bytes were generated by
the app's fixed seed and were not saved, so binary-level input/golden replay is
still OPEN.
