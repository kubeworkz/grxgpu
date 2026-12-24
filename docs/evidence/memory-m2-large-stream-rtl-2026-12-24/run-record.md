# M2 larger single-channel RTL stream gate — LPDDR5, 2026-12-24

Run for the larger stream workload on one LPDDR5 x16 channel. This is a
bounded RTLSim result with the behavioral PHY, not a physical LPDDR5 bus or
silicon measurement. M2 stays single-channel; no HBM3e, H100/H200, multi-stack,
multi-channel or shared LLC change was made.

## 1. Worktree and change set

- Worktree: `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu`
- Branch: `dxa-credit-fix`
- HEAD: `eb4d44b9a`
- The changes below are uncommitted. No commit or push was made for this run.

Files changed for this run:

```text
 M ci/dram_rtlsim_bw_case.py
 M ci/testcases/dram.yaml
 M hw/rtl/VX_gpu_pkg.sv
 M hw/rtl/mem/VX_dram_attach.sv
 M hw/unittest/dram_attach/main.cpp
 M hw/unittest/dram_top/main.cpp
 M sim/rtlsim/processor.cpp
?? docs/evidence/memory-m2-large-stream-rtl-2026-12-24/run-record.md
```

## 2. Root-cause fix found by the larger workload

The old 24-bit DRAM window mapped logical block 8 to physical column 8. Column
8 is the reserved inline-ECC check column (`CHECK_COL=8`), not a data column,
so `VX_dram_ctrl` rejected those requests. The `copybuf -n64` buffers stayed
below block 8; `-n128` and larger reached block 8 and stalled the kernel.

The address window is now dense over the 8 data columns per row:

- `VX_DRAM_DATA_COLS=8`, `VX_DRAM_DATA_COL_BITS=3`.
- `VX_DRAM_ADDR_WIDTH = VX_DRAM_DATA_COL_BITS + VX_DRAM_BANK_BITS + VX_DRAM_ROW_BITS`
  = 23 bits for the LPDDR5 geometry, so the logical window is 512 MiB.
- `VX_dram_attach` subtracts `WINDOW_BASE_BLK` and translates the logical block
  address to physical `{row, bank, col}` with a 3-bit data column. The physical
  check column remains column 8.
- `sim/rtlsim/processor.cpp` uses the same dense column mapping. Check-column
  writes are not stored in the behavioral RAM because check-column reads derive
  the check block from the current data blocks.
- The attach and top benches use the dense logical geometry and check the column
  bound, the dense column boundary, the next block after the boundary and
  external pass-through above the window.

Unit benches run after the fix:

```bash
cd build32
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-attach run-dram-top
```

Result:

```text
DRAM-window decode: ok (cycle 348)
non-window pass-through: ok (cycle 12)
response and tag routing: ok (cycle 367)
simultaneous two-port requests: ok
part-derived bank geometry: ok (16 banks, 4 bank bits)
address boundaries: ok
refresh and ECC wiring: ok (cycle 579)
PASSED!
PASSED - DRAM top smoke: Vortex write/read through attach and behavioral PHY
```

Note for Track L1: the dense single-channel decode makes the current shared
window 512 MiB, not the 1 GiB assumed in
`docs/proposals/memory_l1_two_channel_lpddr5_plan.md` §2.2. The L1 window plan
needs a decision before implementation; this run does not change L1.

## 3. Larger stream gate

New case: `dram:rtl-stream-lpddr5-x16` in `ci/testcases/dram.yaml`.

- Shape: bounded `--clusters=1 --cores=4`, `copybuf -n128`.
- Part/config: LPDDR5, `LPDDR5_16Gb_x16`, `LPDDR5_6400`, 16-bit channel,
  16384 Mb, 4 bank groups x 4 banks, 16 row bits, 4 column bits,
  `ALL_BANK_TIMER`, ECC `SECDED`, DRAM window base `65536`.
- Injection: `VX_RTLSIM_DRAM_ECC_INJECT=1`.
- Behavioral PHY peak used for utilization: 12.8 GB/s (32 B/cycle at 400 MHz).
- Gate requirements: `PASSED!`; response status complete; positive PHY writes
  and reads; positive timer refresh count; at least one refresh interleaved in
  the active command window (`refs_in_window`); ECC check blocks and at least
  one corrected single-bit error with no uncorrected error; byte arithmetic
  matches data plus check blocks; active-window and whole-run bandwidth floors;
  active-window utilization floor.

Floors defined for this case:

```text
active-window bandwidth floor   1.8 GB/s   (14.1% of 12.8 GB/s)
active-window utilization floor 14.0%      (1.792 GB/s)
whole-run bandwidth floor       1.4 GB/s   (10.9% of 12.8 GB/s)
interleaved refresh minimum     1
corrected ECC minimum           1
```

The existing `dram:rtl-bw-lpddr5-x16` case and its 1.9 GB/s active-window and
0.9 GB/s whole-run floors are unchanged.

Command (from `build32/` in WSL, after a clean RTLSim rebuild):

```bash
TOOLDIR=/home/kubew/tools VX_XLEN=32 python3 -m pytest ci \
  -k "rtl-bw-lpddr5-x16 or rtl-stream-lpddr5-x16" \
  -q --strict-markers -s
```

RTLSim was rebuilt cleanly first with `make -C sim/rtlsim clean` and
`make -C sw/runtime/rtlsim clean`. The run used the bounded 1x4 shape.

### 3.1 New larger case output (`-n128`)

```text
DRAM-RTLSIM-BW-CASE: ./ci/blackbox.sh --driver=rtlsim --app=copybuf --args=-n128 --clusters=1 --cores=4
DRAM_PHY: enabled=1 cycles=4443 phy_writes=128 phy_reads=152 phy_refs=2 timer_refs=1 refs_in_window=1 ecc_corrected=1 ecc_uncorrected=0 ecc_sticky=1 ecc_uncorr_sticky=0 ecc_syndrome=0x07
DRAM_BW: source=rtlsim bytes=17920 data_blocks=140 check_blocks=140 cycles=3684 bytes_per_cycle=4.864 GBps=1.946 at 400 MHz run_cycles=4443 run_GBps=1.613 (behavioral PHY, active command window)
PASSED!
DRAM-RTLSIM-BW-CASE: active_window_gbps=1.946 min_gbps=1.800 util_pct=15.2 min_util_pct=14.0 peak_gbps=12.8 run_gbps=1.613 min_run_gbps=1.400 bytes=17920 data_blocks=140 check_blocks=140 cycles=3684 run_cycles=4443 bytes_per_cycle=4.864 clock_mhz=400 phy_writes=128 phy_reads=152 timer_refs=1 refs_in_window=1 ecc_corrected=1 ecc_uncorrected=0
```

### 3.2 Existing case output (`-n64`, unchanged)

```text
DRAM-RTLSIM-BW-CASE: ./ci/blackbox.sh --driver=rtlsim --app=copybuf --args=-n64 --clusters=1 --cores=4
DRAM_PHY: enabled=1 cycles=3666 phy_writes=64 phy_reads=80 phy_refs=2 timer_refs=1 refs_in_window=0 ecc_corrected=0 ecc_uncorrected=0 ecc_sticky=0 ecc_uncorr_sticky=0 ecc_syndrome=0x00
DRAM_BW: source=rtlsim bytes=9216 data_blocks=72 check_blocks=72 cycles=1735 bytes_per_cycle=5.312 GBps=2.125 at 400 MHz run_cycles=3666 run_GBps=1.006 (behavioral PHY, active command window)
PASSED!
DRAM-RTLSIM-BW-CASE: active_window_gbps=2.125 min_gbps=1.900 util_pct=16.6 min_util_pct=0.0 peak_gbps=12.8 run_gbps=1.006 min_run_gbps=0.900 bytes=9216 data_blocks=72 check_blocks=72 cycles=1735 run_cycles=3666 bytes_per_cycle=5.312 clock_mhz=400 phy_writes=64 phy_reads=80 timer_refs=1 refs_in_window=0 ecc_corrected=0 ecc_uncorrected=0
```

Test result:

```text
2 passed, 685 deselected in 95.75s (0:01:35)
```

## 4. Measured result

| Metric | `-n64` old gate | `-n128` larger gate |
|---|---:|---:|
| Clusters / cores | 1 / 4 | 1 / 4 |
| Active command window | 1735 cycles, 2.125 GB/s, 5.312 B/cycle | 3684 cycles, 1.946 GB/s, 4.864 B/cycle |
| Active-window utilization | 16.6% | 15.2% |
| Active-window floor | 1.900 GB/s | 1.800 GB/s, 14.0% utilization |
| Whole-run window | 3666 cycles, 1.006 GB/s, 2.514 B/cycle | 4443 cycles, 1.613 GB/s, 4.033 B/cycle |
| Whole-run utilization | 7.9% | 12.6% |
| Whole-run floor | 0.900 GB/s | 1.400 GB/s |
| RTL PHY bytes / data / check blocks | 9216 B / 72 / 72 | 17920 B / 140 / 140 |
| PHY write / read block commands | 64 / 80 | 128 / 152 |
| Timer refs / refs in active window | 1 / 0 | 1 / 1 |
| ECC corrected / uncorrected | 0 / 0 | 1 / 0 |
| ECC syndrome / sticky | 0x00 / 0 | 0x07 / 1 |

The larger workload moves twice as many user copy bytes and twice as many
controller data and check blocks. Its whole-run rate rises from 1.006 to
1.613 GB/s (7.9% to 12.6% of peak) because startup and drain idle cycles are
amortized over more traffic. The active window is slightly slower than the
`-n64` window because one timer refresh now falls inside the active command
window and the longer run carries more write/read drain. The new floors clear
the measured values with headroom:

```text
active window: 1.946 >= 1.800 GB/s, 15.2% >= 14.0%
whole run:     1.613 >= 1.400 GB/s (12.6% of peak)
```

## 5. One-channel busy evidence (reads, writes, refresh, ECC)

- **Writes and reads:** the active window contains 128 write block commands and
  152 read block commands, 280 block commands total. That is 140 data-column
  blocks and 140 inline-ECC check-column blocks at 64 B each: 280 x 64 =
  17920 B.
- **Refresh:** `phy_refs=2`, `timer_refs=1`, `refs_in_window=1`. One is the
  controller init refresh; the timer-driven refresh falls between active block
  commands and the following access completes after it. The controller
  backpressures new requests while refresh drains and precharges.
- **ECC:** check-column blocks are present in the same active window
  (`check_blocks=140`). With single-bit injection, the controller reports
  `ecc_corrected=1`, `ecc_uncorrected=0`, `ecc_sticky=1`,
  `ecc_uncorr_sticky=0`, `ecc_syndrome=0x07` and the copy result still prints
  `PASSED!`.
- **Busy window:** during the 3684 active-window cycles the controller accepts
  280 block commands, including the interleaved refresh and ECC check traffic;
  it is not idle waiting for host input. The 1.946 GB/s active-window rate is
  15.2% of the 12.8 GB/s behavioral-PHY peak.

## 6. Checks and limits

- `git diff --check` passed.
- The larger stream case and the old single-channel case both passed on the
  rebuilt bounded RTLSim model.
- The attach and top Verilator benches passed with the dense address map.
- This result uses a behavioral PHY and RTLSim throughput accounting at the
  512-bit controller/PHY boundary. It is not a physical LPDDR5 bus, PHY,
  package or silicon measurement.
- No SimX model, perf baseline, HBM3e, multi-channel or shared LLC change was
  made.
