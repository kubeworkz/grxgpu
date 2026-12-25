# L1 per-channel DRAM ECC reporting and HBM3e policy — 2026-12-24

Run record for task #6: per-channel ECC counters and fault reporting for the
existing DRAM path, and the HBM3e ECC policy decision. The attach bench
results are Verilator RTL results. The RTLSim gate results are bounded
RTLSim results with the behavioral PHY. None are silicon measurements.

## 1. Worktree and change set

- Worktree: `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu`
- Branch: `dxa-credit-fix`
- Implementation commit: `270d8b5fb` (`Add per-channel DRAM ECC reporting and HBM3e policy`)
- The implementation commit is pushed to `origin`. This run record is added
  after that commit.

Files in the implementation commit:

```text
 ci/dram_rtlsim_bw_case.py
 ci/testcases/dram.yaml
 ci/testcases/unittest.yaml
 docs/designs/dram_ecc_reporting.md
 docs/proposals/h100_h200_memory_alignment.md
 hw/rtl/mem/VX_dram_attach.sv
 hw/unittest/Makefile
 hw/unittest/dram_attach_2ch/Makefile
 hw/unittest/dram_attach_2ch/VX_dram_attach_2ch_top.sv
 hw/unittest/dram_attach_2ch/main.cpp
 sim/rtlsim/processor.cpp
```

## 2. Policy decision and links

- Implementation and HBM3e policy record:
  [DRAM ECC Reporting and HBM3e ECC Policy](../../designs/dram_ecc_reporting.md)
- Two-channel LPDDR5 requirements:
  [Memory L1 Two-Channel LPDDR5 Plan](../../proposals/memory_l1_two_channel_lpddr5_plan.md)
  §3.5 and §3.6
- HBM3e gate context and H1 policy row:
  [H100 / H200 Memory Alignment Plan](../../proposals/h100_h200_memory_alignment.md)

Decision summary:

- The existing inline 64+8 SECDED path stays unchanged.
- Each DRAM channel keeps its own corrected counter, uncorrected counter,
  sticky fault flag, sticky uncorrected flag and last syndrome. Hardware does
  not sum or OR ECC status across channels.
- RTLSim prints one `DRAM_PHY` line per channel. `DRAM_BW_CH` carries the same
  per-channel ECC fields. The aggregate `DRAM_BW` line remains a bandwidth
  summary only.
- HBM3e on-die ECC is opaque and vendor-managed. It is not forwarded into
  controller counters. Each channel or pseudo-channel keeps independent
  controller SECDED status, with no hardware merge. In the baseline, software
  sees per-channel status and clear control; there is no interrupt, trap, bus
  error, scrubber or automatic retry. HBM3e profiles and RTL remain gated by
  Track H H0/H1.

## 3. Unit benches and test-case lint

Run from `build32/` in WSL:

```bash
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-attach-2ch
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-attach
python3 ci/testcase.py lint
```

Two-channel bench result:

```text
two-channel ECC isolation: ok (channel 0 corr=2 syndrome=0x85, channel 1 corr=1 syndrome=0xc1)
PASSED!
```

The bench checks clean status, channel 0 single-bit error, channel 1
double-bit error, channel 0-only fault clear preserving channel 1 state and
counters, mixed single-bit errors on both channels at different words, and
independent sticky, uncorrected and syndrome fields.

Existing single-channel bench result:

```text
DRAM-window decode: ok (cycle 348)
non-window pass-through: ok (cycle 12)
response and tag routing: ok (cycle 367)
simultaneous two-port requests: ok
part-derived bank geometry: ok (16 banks, 4 bank bits)
address boundaries: ok
refresh and ECC wiring: ok (cycle 579)
PASSED!
```

Test-case lint result:

```text
OK: 618 test cases across 36 categories
```

## 4. Bounded RTLSim ECC and channel gates

All runs use the bounded `--clusters=1 --cores=4` shape and the LPDDR5
`LPDDR5_16Gb_x16` / `LPDDR5_6400` / 16-bit channel / `SECDED` configuration.

| Gate | Channels | Injection | Result |
|---|---:|---|---|
| `rtl-stream-lpddr5-x16` | 1 | `VX_RTLSIM_DRAM_ECC_INJECT=1` | 1 passed, 703 deselected in 201.94s |
| `rtl-ecc-lpddr5-x16-2ch-isolate` | 2 | `VX_RTLSIM_DRAM_ECC_INJECT=1 VX_RTLSIM_DRAM_ECC_INJECT_CH=0` | 1 passed in 70.90s |
| `rtl-ecc-lpddr5-x16-2ch-mixed` | 2 | `VX_RTLSIM_DRAM_ECC_INJECT=1` | 1 passed in 54.64s |
| `rtl-bw-lpddr5-x16` | 1 | none | 3 passed, 701 deselected in 1259.96s (all three bandwidth gates) |
| `rtl-bw-lpddr5-x16-2ch` | 2 | none | included in the 3 passed run above |
| `rtl-bw-lpddr5-x16-4ch` | 4 | none | included in the 3 passed run above |

Commands:

```bash
TOOLDIR=/home/kubew/tools VX_XLEN=32 python3 -m pytest ci \
  -k "rtl-stream-lpddr5-x16" -q --strict-markers

TOOLDIR=/home/kubew/tools VX_XLEN=32 python3 -m pytest ci \
  -k "rtl-ecc-lpddr5-x16-2ch-isolate" -q

TOOLDIR=/home/kubew/tools VX_XLEN=32 python3 -m pytest ci \
  -k "rtl-ecc-lpddr5-x16-2ch-mixed" -q

TOOLDIR=/home/kubew/tools VX_XLEN=32 python3 -m pytest ci \
  -k "rtl-bw-lpddr5-x16" -q --strict-markers
```

The parser checks that every expected channel has exactly one `DRAM_PHY`
record with an in-range channel index, valid per-channel status, and matching
`DRAM_BW_CH` ECC fields. The single-channel check passed with the new
`channel=0` record. The two-channel isolation check passed with channel 0
corrected and channel 1 clean. The two-channel mixed check passed with both
channels reporting their own corrected fault and syndrome. The 1-, 2- and
4-channel bandwidth gates passed together with the same parser.

## 5. HBM3e scope

No HBM3e profile, timing, stack geometry or HBM ECC RTL was added. The policy
is recorded in the links in section 2, and the HBM3e path stays gated by Track
H H0/H1.
