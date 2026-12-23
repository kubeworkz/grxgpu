# M2 single-channel RTL controller validation — LPDDR5, 2026-12-23

Runs for the M2 controller timing, refresh and ECC validation. The controller,
attach and top-level results are Verilator RTL results. The bounded RTLSim
smoke is an RTLSim result. The M1 and default results are SimX timing-model
results. None are silicon measurements.

## 1. Worktree commit and uncommitted change list

- Worktree: `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu` (Windows:
  `C:\Users\kubew\.freebuff\worktrees\47822b9e\grxgpu`)
- Branch: `dxa-credit-fix`
- HEAD commit: `236c661e78ce95cce7afa57caa35869512e754cf`
  (`236c661e7 sim: select and validate the DRAM part from VX_config`)
- All M2 changes below are uncommitted. No commit was made for this run.

M2-related uncommitted files:

```text
 M VX_config.toml
 M ci/gen_config.py
 M ci/testcases/unittest.yaml
 M hw/rtl/VX_gpu_pkg.sv
 M hw/rtl/Vortex.sv
 M hw/rtl/mem/VX_dram_attach.sv
 M hw/rtl/mem/VX_dram_ctrl.sv
 M hw/unittest/Makefile
 M hw/unittest/common.mk
 M hw/unittest/dram_attach/Makefile
 M hw/unittest/dram_attach/VX_dram_attach_top.sv
 M hw/unittest/dram_attach/main.cpp
 M hw/unittest/dram_ctrl/Makefile
 M hw/unittest/dram_ctrl/VX_dram_ctrl_top.sv
 M hw/unittest/dram_ctrl/dram_model.cpp
 M hw/unittest/dram_ctrl/dram_model.h
 M hw/unittest/dram_ctrl/dram_types.h
 M hw/unittest/dram_ctrl/main.cpp
 M hw/unittest/dram_ctrl/protocol_checker.cpp
 M hw/unittest/dram_ctrl/protocol_checker.h
 M hw/unittest/dram_top/Makefile
 M hw/unittest/dram_top/VX_dram_top_tb_top.sv
 M hw/unittest/dram_top/dram_top_image.S
 M hw/unittest/dram_top/main.cpp
 M sim/common/dram_sim.cpp
?? docs/proposals/memory_m2_rtl_controller_validation_plan.md
?? hw/rtl/mem/VX_dram_refresh_timer.sv
```

Full `git status --short` snapshot (also includes pre-existing worktree changes
outside M2):

```text
 M VX_config.toml
 M ci/gen_config.py
 M ci/install_dependencies.sh
 M ci/perf/baselines/perf_gate.json
 M ci/perf/baselines/tensor.json
 M ci/testcases/dxa.yaml
 M ci/testcases/model_parity.yaml
 M ci/testcases/perf_gate.yaml
 M ci/testcases/regression.yaml
 M ci/testcases/tensor.yaml
 M ci/testcases/unittest.yaml
 M docs/designs/cache_flush_architecture.md
 M docs/designs/vortexpipe_architecture.md
 M hw/rtl/VX_gpu_pkg.sv
 M hw/rtl/Vortex.sv
 M hw/rtl/mem/VX_dram_attach.sv
 M hw/rtl/mem/VX_dram_ctrl.sv
 M hw/unittest/Makefile
 M hw/unittest/common.mk
 M hw/unittest/dram_attach/Makefile
 M hw/unittest/dram_attach/VX_dram_attach_top.sv
 M hw/unittest/dram_attach/main.cpp
 M hw/unittest/dram_ctrl/Makefile
 M hw/unittest/dram_ctrl/VX_dram_ctrl_top.sv
 M hw/unittest/dram_ctrl/dram_model.cpp
 M hw/unittest/dram_ctrl/dram_model.h
 M hw/unittest/dram_ctrl/dram_types.h
 M hw/unittest/dram_ctrl/main.cpp
 M hw/unittest/dram_ctrl/protocol_checker.cpp
 M hw/unittest/dram_ctrl/protocol_checker.h
 M hw/unittest/dram_top/Makefile
 M hw/unittest/dram_top/VX_dram_top_tb_top.sv
 M hw/unittest/dram_top/dram_top_image.S
 M hw/unittest/dram_top/main.cpp
 M sim/common/dram_sim.cpp
 M tests/regression/Makefile
 M tests/vulkan/Makefile
 M tests/vulkan/cflow/main.c
 M tests/vulkan/compute/main.c
 M tests/vulkan/ssbo/main.c
 ? third_party/cocogfx
?? docs/proposals/h100_h200_memory_alignment.md
?? docs/proposals/memory_m2_rtl_controller_validation_plan.md
?? hw/rtl/mem/VX_dram_refresh_timer.sv
?? scratchpad/
?? sw/runtime/obj/
?? tests/regression/cache_flush/
?? tests/vulkan/probe14/
?? tests/vulkan/raster_features/
```

## 2. Resolved `VX_config.toml` fields and generated timing macros

Default `[platform_memory]` fields in `VX_config.toml`:

```text
VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE=false
VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD=HBM2
VX_CFG_PLATFORM_MEMORY_DRAM_ORG=HBM2_8Gb
VX_CFG_PLATFORM_MEMORY_DRAM_TIMING=HBM2_2000Mbps
VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH=128
VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY=8192
VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE=OFF
VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE=SECDED
VX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR=1073741824
VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS=4
VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP=4
VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS=16
VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS=4
```

Selected LPDDR5 bench configuration used by `run-dram-lpddr5` and the
`run-dram-top`/`run-dram-attach` LPDDR5 builds:

```text
VX_CFG_PLATFORM_MEMORY_NUM_BANKS=1
VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE=1        (attach/top; top build)
VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD=LPDDR5
VX_CFG_PLATFORM_MEMORY_DRAM_ORG=LPDDR5_16Gb_x16
VX_CFG_PLATFORM_MEMORY_DRAM_TIMING=LPDDR5_6400
VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH=16
VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY=16384
VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE=ALL_BANK_TIMER
VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE=SECDED
VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS=4
VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP=4
VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS=16
VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS=4
```

`VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE=OFF` is used only by the additional
`run-dram-lpddr5-eccoff` profile. It generates `VX_DRAM_ECC_ENABLE=0`; the
default and LPDDR5 runs generate `VX_DRAM_ECC_ENABLE=1`.

Generated timing macros in `build32/hw/VX_config.vh` and
`build32/sw/VX_config.h` (after `../configure`):

```text
#ifdef VX_CFG_PLATFORM_MEMORY_DRAM_TIMING_LPDDR5_6400
  VX_DRAM_T_RCD   15    VX_DRAM_T_RAS   34    VX_DRAM_T_RP    15
  VX_DRAM_T_RPAB  17    VX_DRAM_T_RC    49    VX_DRAM_T_RFC  224
  VX_DRAM_T_WR    40    VX_DRAM_T_RTP    6    VX_DRAM_T_CCD_S  2
  VX_DRAM_T_CCD_L  4    VX_DRAM_T_WTR_S 16    VX_DRAM_T_WTR_L 23
  VX_DRAM_T_RTW_S 12    VX_DRAM_T_RTW_L 14    VX_DRAM_T_RRD_S  4
  VX_DRAM_T_RRD_L  4    VX_DRAM_T_FAW   16    VX_DRAM_T_REFI 3124
#else
  VX_DRAM_T_RCD    3    VX_DRAM_T_RAS    6    VX_DRAM_T_RP     2
  VX_DRAM_T_RPAB   2    VX_DRAM_T_RC     1    VX_DRAM_T_RFC    6
  VX_DRAM_T_WR     4    VX_DRAM_T_RTP    1    VX_DRAM_T_CCD_S  1
  VX_DRAM_T_CCD_L  1    VX_DRAM_T_WTR_S  2    VX_DRAM_T_WTR_L  2
  VX_DRAM_T_RTW_S  2    VX_DRAM_T_RTW_L  2    VX_DRAM_T_RRD_S  1
  VX_DRAM_T_RRD_L  1    VX_DRAM_T_FAW    4    VX_DRAM_T_REFI    0
#endif
```

Refresh and ECC enable macros:

```text
VX_DRAM_REFRESH_TIMER_ENABLE = 1 (VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE_ALL_BANK_TIMER), else 0
VX_DRAM_ECC_ENABLE           = 0 (VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE_OFF), else 1
```

## 3. Exact build and run commands

All commands ran in WSL from `build32/` with `TOOLDIR=/home/kubew/tools` for
Verilator builds. The M1 SimX and default SimX runs used no `VX_DRAM_*`
environment variables; the M1 `stream-lpddr5-x16` case itself sets deliberately
wrong legacy `VX_DRAM_*` values to prove the compiled config wins.

```bash
cd /mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu/build32
../configure

TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-lpddr5
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-lpddr5-eccoff
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-attach
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-top

VX_XLEN=32 python3 -m pytest ci \
  -k "stream-lpddr5-x16 or config-mismatch-rejected"
VX_XLEN=32 python3 -m pytest ci -k "regression and copybuf"

./ci/blackbox.sh --driver=simx --app=copybuf --args=-n4096
```

The final `blackbox.sh` command is the direct app invocation that produced the
default `DRAM:` and `PERF:` lines shown below; the pytest guard ran the same
case.

## 4. Controller bench output

### 4.1 Directed profile (`run-dram`)

```text
./dram_ctrl
dram_ctrl bench: banks=4 rows=256 cols=16 block=64B
init/training sequence: ok (cycle 39)
open and closed row transitions: ok (cycle 105)
bank conflict: ok (cycle 113)
write-after-read same row: ok (cycle 75)
timing rules: ok (cycle 136)
bank-group timing: ok (cycle 284)
write buffer drain: ok
write backpressure: ok (stalled 9 cycles, cycle 43)
refresh collision: ok (cycle 159)
refresh timer: skipped (disabled)
ECC single-bit correct: ok (cycle 94)
ECC double-bit detect: ok (cycle 54)
ECC injection/reporting: ok (cycle 116)
RMW abort on uncorrectable: ok (cycle 91)
ECC under traffic: ok (cycle 115)
ECC mode off: skipped (ECC enabled)
partial write RMW: ok (cycle 75)
partial write RMW with ECC correction: ok (cycle 75)
invalid column reject: ok (cycle 51)
PASSED!

./dram_ctrl --mutation-test
mutation drop-init-ref: ok (weakened init_ref; 1 affected cases failed)
mutation hide-pre: ok (weakened row_state,ref_closed; 3 affected cases failed)
mutation wr-without-valid: ok (weakened wr_data; 11 affected cases failed)
mutation ignore-wr-ready: ok (no rule weakened; 1 affected cases failed)
mutation hide-training-done: ok (weakened training; 1 affected cases failed)
mutation short-trcd: ok (weakened trcd; 1 affected cases failed)
mutation short-tras: ok (weakened tras; 1 affected cases failed)
mutation early-act-after-pre: ok (weakened trp; 1 affected cases failed)
mutation early-cmd-after-ref: ok (weakened trfc; 1 affected cases failed)
mutation early-pre-after-wr: ok (weakened twr; 1 affected cases failed)
mutation early-rd-after-wr: ok (weakened twtr; 1 affected cases failed)
mutation early-wr-after-rd: ok (weakened trtw; 1 affected cases failed)
mutation early-ref-after-pre: ok (weakened ref_trp; 1 affected cases failed)
mutation bad-partial-be: ok (weakened wr_be,check_col; 1 affected cases failed)
mutation bad-check-col: ok (weakened check_col; 1 affected cases failed)
mutation bad-check-lane: ok (weakened check_lane; 1 affected cases failed)
mutation short-trc: ok (weakened trc; 1 affected cases failed)
mutation short-tfaw: ok (weakened tfaw; 1 affected cases failed)
mutation short-tccd-l: ok (weakened tccd; 1 affected cases failed)
mutation short-trrd-l: ok (weakened trrd; 1 affected cases failed)
mutation short-trtp: ok (weakened trtp; 1 affected cases failed)
mutation ecc-flag-missing: ok (no rule weakened; 2 affected cases failed)
mutation ecc-counter-missing: ok (no rule weakened; 3 affected cases failed)
mutation rmw-abort-write: ok (no rule weakened; 1 affected cases failed)
MUTATION TESTS PASSED!
```

### 4.2 Selected LPDDR5 profile (`run-dram-lpddr5`)

```text
./dram_ctrl_lpddr5
dram_ctrl bench: banks=16 rows=65536 cols=16 block=64B
init/training sequence: ok (cycle 292)
open and closed row transitions: ok (cycle 437)
bank conflict: ok (cycle 437)
write-after-read same row: ok (cycle 360)
timing rules: ok (cycle 744)
bank-group timing: ok (cycle 921)
write buffer drain: ok
write backpressure: ok (stalled 8 cycles, cycle 296)
refresh collision: ok (cycle 764)
refresh timer: ok (interval 3124 cycles, cycle 6544)
ECC single-bit correct: ok (cycle 375)
ECC double-bit detect: ok (cycle 307)
ECC injection/reporting: ok (cycle 369)
RMW abort on uncorrectable: ok (cycle 372)
ECC under traffic: ok (cycle 680)
ECC mode off: skipped (ECC enabled)
partial write RMW: ok (cycle 360)
partial write RMW with ECC correction: ok (cycle 360)
invalid column reject: ok (cycle 292)
PASSED!

./dram_ctrl_lpddr5 --mutation-test
mutation drop-init-ref: ok (weakened init_ref; 1 affected cases failed)
mutation hide-pre: ok (weakened row_state,ref_closed; 3 affected cases failed)
mutation wr-without-valid: ok (weakened wr_data; 11 affected cases failed)
mutation ignore-wr-ready: ok (no rule weakened; 1 affected cases failed)
mutation hide-training-done: ok (weakened training; 1 affected cases failed)
mutation short-trcd: ok (weakened trcd; 1 affected cases failed)
mutation short-tras: ok (weakened tras; 1 affected cases failed)
mutation early-act-after-pre: ok (weakened trp; 1 affected cases failed)
mutation early-cmd-after-ref: ok (weakened trfc; 1 affected cases failed)
mutation early-pre-after-wr: ok (weakened twr; 1 affected cases failed)
mutation early-rd-after-wr: ok (weakened twtr; 1 affected cases failed)
mutation early-wr-after-rd: ok (weakened trtw; 1 affected cases failed)
mutation early-ref-after-pre: ok (weakened ref_trp; 1 affected cases failed)
mutation bad-partial-be: ok (weakened wr_be,check_col; 1 affected cases failed)
mutation bad-check-col: ok (weakened check_col; 1 affected cases failed)
mutation bad-check-lane: ok (weakened check_lane; 1 affected cases failed)
mutation short-trc: ok (weakened trc; 1 affected cases failed)
mutation short-tfaw: ok (weakened tfaw; 1 affected cases failed)
mutation short-tccd-l: ok (weakened tccd; 1 affected cases failed)
mutation short-trrd-l: ok (weakened trrd; 1 affected cases failed)
mutation short-trtp: ok (weakened trtp; 1 affected cases failed)
mutation short-tccd-s: ok (weakened tccd; 1 affected cases failed)
mutation short-trrd-s: ok (weakened trrd; 1 affected cases failed)
mutation short-refi: ok (no rule weakened; 1 affected cases failed)
mutation ecc-flag-missing: ok (no rule weakened; 2 affected cases failed)
mutation ecc-counter-missing: ok (no rule weakened; 3 affected cases failed)
mutation rmw-abort-write: ok (no rule weakened; 1 affected cases failed)
MUTATION TESTS PASSED!
```

Additional LPDDR5 `ECC_MODE=OFF` profile (`run-dram-lpddr5-eccoff`): all
non-ECC cases passed, ECC-only cases were skipped as expected, and
`ECC mode off: ok (cycle 338)` passed; refresh timer passed with interval 3124
cycles.

## 5. Attach and top-level results

### 5.1 Attach bench (`run-dram-attach`)

```text
./dram_attach
DRAM-window decode: ok (cycle 348)
non-window pass-through: ok (cycle 12)
response and tag routing: ok (cycle 367)
simultaneous two-port requests: ok
part-derived bank geometry: ok (16 banks, 4 bank bits)
address boundaries: ok
refresh and ECC wiring: ok (cycle 579)
PASSED!
```

The refresh and ECC wiring case covers the attach-level refresh request path and
the ECC counters, sticky status, syndrome and injection inputs.

### 5.2 Top-level smoke (`run-dram-top`)

```text
./dram_top
PASSED - DRAM top smoke: Vortex write/read through attach and behavioral PHY
  cycles=9418 phy writes=4 reads=10 refs=4 timer_refs=3
  ecc corrected=1 uncorrected=1 sticky=1 uncorr_sticky=1 syndrome=0x42
```

Refresh and ECC values reported by the top-level test:

| Item | Value |
|---|---:|
| Cycles | 9418 |
| PHY writes / reads | 4 / 10 |
| Total refresh commands (`refs`) | 4 |
| Timer-driven refresh commands (`timer_refs`) | 3 |
| ECC corrected counter | 1 |
| ECC uncorrected counter | 1 |
| `ecc_fault_sticky` | 1 |
| `ecc_fault_uncorrected` | 1 |
| `ecc_last_syndrome` | 0x42 |

## 6. M1 SimX and default SimX smoke results

### 6.1 M1 SimX cases

Command from `build32/` with no `VX_DRAM_*` environment variables:

```bash
VX_XLEN=32 python3 -m pytest ci \
  -k "stream-lpddr5-x16 or config-mismatch-rejected"
```

Result:

```text
collected 685 items / 683 deselected / 2 selected
ci/test_runner.py ..                                                     [100%]
================= 2 passed, 683 deselected in 97.65s (0:01:37) =================
```

Both M1 cases passed:

- `stream-lpddr5-x16`: LPDDR5 x16 single-channel stream case passed.
- `config-mismatch-rejected`: configuration mismatch rejection case passed.

### 6.2 Default SimX smoke guard

Command from `build32/` with no `VX_DRAM_*` environment variables:

```bash
VX_XLEN=32 python3 -m pytest ci -k "regression and copybuf"
```

Result:

```text
collected 685 items / 684 deselected / 1 selected
ci/test_runner.py .                                                      [100%]
================= 1 passed, 684 deselected in 91.22s (0:01:31) =================
```

Direct default `copybuf` output from
`./ci/blackbox.sh --driver=simx --app=copybuf --args=-n4096`:

```text
copybuf vortex2: n=4096 buf=16384B moved=32768B
DRAM: std=HBM2 org=HBM2_8Gb timing=HBM2_2000Mbps channel_width=128 density=8192Mb tx=32B channels=2
PERF: instrs=22528, cycles=5636, IPC=3.997
PASSED!
```

The default part remains HBM2 (`HBM2_8Gb`, `HBM2_2000Mbps`, 128-bit channel
width, 8192 Mb density, two channels) and the result matches the M1 default
record (`instrs=22528, cycles=5636, IPC=3.997`). The validation did not edit
the perf baselines. `ci/perf/baselines/perf_gate.json` and
`ci/perf/baselines/tensor.json` still had their pre-existing uncommitted diffs,
and their checksums stayed unchanged during this validation:

```text
a8e29cd67bd98ee210946f06e9daaaebe1c0a46bab3e2dc963d2b161337f973c  ci/perf/baselines/perf_gate.json
309b05e1b2a58c72a053c272675ffdeab235b56e66ade672eec8b26e4b42dba5  ci/perf/baselines/tensor.json
```

## 7. Bounded 1 cluster x 4 cores RTLSim smoke

The RTLSim shim now connects the DRAM PHY boundary (`dram_phy_*`), `dram_enabled`
and the ECC status outputs to the `Vortex` instance under
`VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE`. `sim/rtlsim/processor.cpp` models training,
command/response handshakes, read latency and the check column backed by the
simulator's `RAM` store. The smoke overrides the DRAM window base to the runtime
allocation base (`0x10000`) so the copy buffers and kernel arguments use the
DRAM controller, and sets `VX_RTLSIM_DRAM_ECC_INJECT=1` to flip one data bit on
the first data-column read so the ECC correction path and status pins are
exercised while the copy still passes.

Command run from `build32/` with `TOOLDIR=/home/kubew/tools`, DRAM enabled and
the LPDDR5 x16 part selected:

```bash
CONFIGS="-DVX_CFG_PLATFORM_MEMORY_NUM_BANKS=1 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_ENABLE \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_LPDDR5 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_ORG_LPDDR5_16Gb_x16 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_TIMING_LPDDR5_6400 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH=16 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_DENSITY=16384 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE_ALL_BANK_TIMER \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS=4 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP=4 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS=16 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS=4 \
  -DVX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR=65536" \
TOOLDIR=/home/kubew/tools VX_RTLSIM_DRAM_ECC_INJECT=1 ./ci/blackbox.sh \
  --driver=rtlsim --app=copybuf --args="-n64" \
  --clusters=1 --cores=4
```

Output:

```text
copybuf vortex2: n=64 buf=256B moved=512B
DRAM: std=LPDDR5 org=LPDDR5_16Gb_x16 timing=LPDDR5_6400 channel_width=16 density=16384Mb tx=32B channels=1
DRAM_PHY: enabled=1 cycles=3666 phy_writes=64 phy_reads=80 phy_refs=2 timer_refs=1 ecc_corrected=1 ecc_uncorrected=0 ecc_sticky=1 ecc_uncorr_sticky=0 ecc_syndrome=0x07
DRAM_BW: source=rtlsim bytes=9216 data_blocks=72 check_blocks=72 cycles=1735 bytes_per_cycle=5.312 GBps=2.125 at 400 MHz run_cycles=3666 run_GBps=1.006 (behavioral PHY, active command window)
PERF: instrs=384, cycles=435, IPC=0.883
PASSED!
```

Without `VX_RTLSIM_DRAM_ECC_INJECT`, the same run passes with
`ecc_corrected=0 ecc_uncorrected=0 ecc_sticky=0 ecc_uncorr_sticky=0
ecc_syndrome=0x00` and the same `cycles=3666 phy_writes=64 phy_reads=80
phy_refs=2 timer_refs=1` and `DRAM_BW` counts.

Summary:

| Item | Value |
|---|---:|
| Clusters / cores | 1 / 4 |
| DRAM part | LPDDR5_16Gb_x16, LPDDR5_6400, 16-bit channel, 16384 Mb |
| Moved bytes | 512 |
| RTLSim total cycles / kernel cycles | 3666 / 435 |
| PHY writes / reads / refs | 64 / 80 / 2 |
| RTL PHY bytes (data / check blocks) | 9216 (72 / 72 blocks of 64 B) |
| RTL active command window | 1735 cycles, 5.312 B/cycle, 2.125 GB/s at 400 MHz |
| RTL whole-run rate | 3666 cycles, 2.514 B/cycle, 1.006 GB/s at 400 MHz |
| RTL active-window utilization | 16.6% of 12.8 GB/s (32 B/cycle) peak |
| RTL whole-run utilization | 7.9% of 12.8 GB/s peak |
| Timer-driven refs | 1 |
| ECC corrected / uncorrected | 1 / 0 (with single-bit injection) |
| ECC syndrome / sticky | 0x07 / 1 |
| Instructions | 384 |
| Kernel IPC | 0.883 |

### Verification notes

The Verilator build no longer reports `PINMISSING` for the DRAM PHY or ECC
status pins; the only DRAM-related warnings are the existing `PINCONNECTEMPTY`
warnings for the unused `refresh_pending` and `refresh_active` outputs in
`Vortex.sv`. The RTLSim PHY derives the inline ECC check column from the current
RAM data blocks on a check-column read because host command-processor DMA writes
the backing RAM directly. After the kernel goes idle, the driver ticks until the
controller has no command activity for 512 cycles and at least one timer-driven
REF has occurred, so queued writes reach the shared RAM before host readback.

The `DRAM_BW` line measures the RTLSim behavioral PHY traffic. Each accepted
PHY block read or write counts as 64 B at the 512-bit controller/PHY boundary,
including the ECC check-column blocks. The active command window runs from the
first accepted block command to the last accepted block command, inclusive. The
9216 B total is 144 block commands (72 data-column blocks and 72 check-column
blocks); the 512 B user copy payload is moved inside that controller traffic.
The one 16-bit LPDDR5-6400 channel has a 12.8 GB/s (32 B/cycle at 400 MHz)
peak, so 2.125 GB/s is 16.6% active-window utilization and 1.006 GB/s is 7.9%
over the whole bounded run. This is an RTLSim behavioral-PHY figure, not a
physical LPDDR5 bus or silicon measurement.

The bounded path is enforced by the `dram:rtl-bw-lpddr5-x16` case in
`ci/testcases/dram.yaml`, which runs `ci/dram_rtlsim_bw_case.py` with 1 cluster
and 4 cores. The script parses `DRAM_BW`, checks the block-byte and rate
arithmetic against the 400 MHz clock and the `DRAM_PHY` write/read totals,
requires data and inline-ECC check blocks, and asserts minimum bandwidths of
1.9 GB/s active-window (14.8% of the 12.8 GB/s peak) and 0.9 GB/s whole-run
(7.0% of peak, covering idle and drain cycles). The measured 2.125 GB/s
active-window and 1.006 GB/s whole-run clear those floors.

```bash
VX_XLEN=32 python3 -m pytest ci -k "rtl-bw-lpddr5-x16" -q --strict-markers -s
```

Result: `active_window_gbps=2.125 min_gbps=1.900 run_gbps=1.006
min_run_gbps=0.900 bytes=9216 data_blocks=72 check_blocks=72 cycles=1735
run_cycles=3666 bytes_per_cycle=5.312 clock_mhz=400` and
`1 passed, 685 deselected`.

M2 stays single-channel; no HBM3e, H100/H200, multi-stack, multi-channel or
shared LLC changes were made. `git diff --check` passed.
