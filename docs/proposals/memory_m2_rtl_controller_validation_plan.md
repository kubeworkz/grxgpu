# M2 Implementation Plan — Single-Channel RTL Controller Timing, Refresh and ECC Validation

**Status:** Proposal. Planning only. No RTL, configuration, model, test or vendor
change is authorized by this document.
**Date:** 2026-12-23.
**Parent:** [H100 / H200 Memory Alignment Plan](h100_h200_memory_alignment.md) §4 M2.
**Builds on:** [M1 single-channel plan](memory_m1_single_channel_plan.md).
**Scope:** validate the single-channel RTL controller against the LPDDR5 x16
part selected by `VX_config.toml`: bank-group and bank timing, all-bank refresh
timer and scheduler, and inline SECDED ECC injection and reporting. HBM3e,
H100/H200 profiles, multi-stack, multi-channel and shared LLC work stay behind
the product gate.

---

## 1. Milestone goal

The controller bench and the top-level DRAM smoke test prove that one
single-channel controller obeys the timing, refresh and ECC contract of the
selected LPDDR5 part. The selected part is:

```text
standard      = LPDDR5
org           = LPDDR5_16Gb_x16
timing        = LPDDR5_6400
channels      = 1
channel width = 16 bits (PHY boundary; controller block is 512 bits)
density       = 16384 Mb
geometry      = 4 bank groups x 4 banks = 16 banks, 16 row bits, 4 column bits
```

The existing protocol checker stays in force. It is weakened only in negative
mutation tests that must fail. Current directed bench cases, default RTL
behavior and M1 SimX cases do not move.

Out of scope for M2:

- New HBM3e, H100 or H200 profiles and HBM-specific ECC policy.
- Multi-stack, multi-channel, HBM PHY or interposer work.
- Shared LLC sizing or cache policy changes.
- Per-bank refresh, fine-granularity refresh and refresh-management commands.
- Changing the abstract PHY command set (`ACT`, `PRE`, `RD`, `WR`, `REF`).
- Claiming a stream-efficiency floor before M0/M2 agree its value.

## 2. Configuration contract

All fields stay in `[platform_memory]` in `VX_config.toml`. Enum fields use the
existing `[[enum]]` mechanism in `ci/gen_config.py`.

### New mode fields

| Field | Type | Default | Allowed values | Consumer |
|---|---|---|---|---|
| `VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE` | string enum | `OFF` | `OFF`, `ALL_BANK_TIMER` | model validation, RTL timer |
| `VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE` | string enum | `SECDED` | `OFF`, `SECDED` | RTL controller and bench |

`OFF` is the refresh default so default builds keep the current tied-off
behavior. The LPDDR5 test configurations set `ALL_BANK_TIMER`. `SECDED` is the
ECC default because the current controller always carries inline 64+8 check
bits; it preserves existing behavior.

No new numeric timing fields are added to `VX_config.toml`. Timing values must
not be copied into the TOML and allowed to drift from the model preset.

### Resolved timing profile

Extend `ci/gen_config.py` with one DRAM timing table keyed by the existing
`VX_CFG_PLATFORM_MEMORY_DRAM_TIMING` value. The table emits the resolved RTL
macros into both `VX_config.vh` and `VX_config.h`. `VX_gpu_pkg.sv` exposes them
as package constants. The LPDDR5_6400 row is:

| Parameter | Value (CK cycles) | Source |
|---|---:|---|
| `BANK_GROUP_BITS` / `BANKS_PER_GROUP_BITS` | 2 / 2 | LPDDR5_16Gb_x16 geometry |
| `T_RCD` | 15 | nRCD |
| `T_RP` / `T_RPAB` | 15 / 17 | nRP / nRPab |
| `T_RAS` / `T_RC` | 34 / 49 | nRAS / nRC |
| `T_WR` / `T_RTP` | 40 / 6 | WR-to-PRE (`nCWL + nBL_min + 1 + nWR`) / RD-to-PRE (`nRTP`) |
| `T_CCD_S` / `T_CCD_L` | 2 / 4 | nCCDS / nCCDL |
| `T_RRD_S` / `T_RRD_L` | 4 / 4 | resolved from tRRD at tCK = 1250 ps |
| `T_WTR_S` / `T_WTR_L` | 16 / 23 | WR-to-RD (`nCWL + nBL_min + nWTRS` / `nCWL + nBL_max + nWTRL`) |
| `T_RTW_S` / `T_RTW_L` | 12 / 14 | RD-to-WR (`nCL + nBL_min + 2 - nCWL` / `nCL + nBL_max + 2 - nCWL`) |
| `T_FAW` | 16 | resolved from tFAW at tCK = 1250 ps |
| `T_RFC` | 224 | nRFC, all-bank refresh |
| `T_REFI` | 3124 | nREFI, all-bank interval |
| `ECC_WIDTH` | 64 | 64 B block, inline check bytes |

The RTL values are effective command-to-command delays derived from the
preset, not raw JEDEC timing names. Keep the derivation in the generator table
with one comment per row so a preset change updates both the model and RTL.

Non-LPDDR5 timing entries keep the controller's current directed values
(`T_RCD=3`, `T_RAS=6`, `T_RP=2`, `T_RFC=6`, `T_WR=4`, `T_WTR=2`, `T_RTW=2`,
plus `T_RTP=0`, short/long pairs equal to those single values, and refresh off). This keeps default builds and the existing directed bench
profile on their old timing. Aligning other parts is product-gated.

### Validation rules

At `DramSim` construction, validate the selected tuple as in M1. In addition:

1. `ALL_BANK_TIMER` is accepted only when the selected timing profile supplies
   `T_REFI` and `T_RFC`; reject it for profiles without a timer row.
2. `SECDED` and `OFF` are accepted for the single-channel controller; reject
   unknown values.
3. The LPDDR5 test case sets `NUM_BANKS=1`, the M1 part tuple and geometry, and
   the two new mode fields. No environment variable selects timing, refresh or
   ECC.

After the edit, re-run `../configure` in `build32`. Do not inject `-D` overrides
to work around a stale generated header.

## 3. RTL changes

### 3.1 Geometry and bank groups

- Extend `VX_dram_ctrl` with bank-group geometry parameters. Keep `cmd_bank` as
  one flat bank index; derive `bank_group = bank >> BANKS_PER_GROUP_BITS` and
  the in-group bank index inside the controller and checker.
- Use the selected geometry (16 banks) in the LPDDR5 build. The existing
  directed build keeps 4 banks.
- Do not add JEDEC `ACT1`/`ACT2` or new PHY commands in M2. The abstract
  command boundary remains the same.

### 3.2 Bank and bank-group timing

Replace the single per-bank timing counters with per-bank and per-bank-group
state. The scheduler may issue a command only when all applicable rules allow
it:

- `ACT -> RD/WR`: `T_RCD` to the same bank.
- `PRE -> ACT`: `T_RP`; all-bank refresh precharge uses `T_RPAB`.
- `ACT -> PRE`: `T_RAS`; `ACT -> ACT` to the same bank also respects `T_RC`.
- `WR -> PRE`: `T_WR`; `RD -> PRE`: `T_RTP`.
- `RD -> WR`: `T_RTW_S` for a different bank group and `T_RTW_L` for the same
  group.
- Column-to-column: `T_CCD_S` for a different bank group, `T_CCD_L` for the
  same group.
- `WR -> RD`: `T_WTR_S` for a different bank group and `T_WTR_L` for the same
  group.
- Activation-to-activation: `T_RRD_S` / `T_RRD_L` and a sliding `T_FAW` window
  over four activations.

Keep FR-FCFS as the ready-command scheduler. It may choose only commands that
pass the timing, refresh and bank-state checks. Existing open-row policy stays.

### 3.3 Refresh timer and scheduler

- Add `VX_dram_refresh_timer.sv` in `hw/rtl/mem/`. It has `ENABLE`, `T_REFI`
  and `ready` inputs and emits a one-cycle `refresh_req` every `T_REFI` cycles
  while enabled and ready.
- Hold the timer in reset while the controller is in training or init, so the
  init refresh remains the first `REF`. Start the interval after the controller
  reports ready.
- Instantiate the timer in `Vortex.sv` under `VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE`
  and connect its output to `VX_dram_attach.refresh_req`. Remove the hard
  `1'b0` tie-off. `VX_dram_attach` continues to pass `refresh_req` to the
  controller.
- Keep the controller's `refresh_req` input as the external/test request. The
  refresh scheduler latches a pending request, stops new access issue, lets
  in-flight bursts finish, precharges all open banks with `T_RPAB`, issues one
  all-bank `REF`, blocks activation for `T_RFC`, then clears pending and
  resumes queued traffic.
- A refresh must not drop, duplicate or reorder a queued request. A read or
  write that is in flight completes before the refresh precharge. If a new
  request arrives during refresh, `req_ready` backpressures it.
- Expose `refresh_pending` and `refresh_active` from the controller for bench
  checks. Do not add a new top-level product pin.

### 3.4 ECC path

Keep the existing inline 64+8 SECDED per 64-bit word, reserved check column and
partial-write read-modify-write path.

- Add `ECC_ENABLE` so `OFF` bypasses check-bit generation/checking and `SECDED`
  keeps current behavior. Default is `SECDED`.
- Add a simulation-only injection input on `VX_dram_ctrl`:
  `ecc_inject_valid`, `ecc_inject_word`, `ecc_inject_lane` and
  `ecc_inject_double`. It flips one or two bits on the PHY read return before
  SECDED decode. It is gated by `ECC_INJECT_ENABLE` and `SIMULATION`; product
  top-level instances tie the inputs low. Stored-array corruption stays in the
  bench model so check-bit corruption is also covered.
- Keep `rsp_ecc_corrected` and `rsp_ecc_uncorrected` per response. Keep the
  32-bit corrected and uncorrected counters. Increment a counter once per
  response, not once per word.
- Add sticky fault reporting: `ecc_fault_sticky`, `ecc_fault_uncorrected` and
  `ecc_last_syndrome`. Clear only on reset or an explicit clear input. Expose
  them on `VX_dram_attach` and, together with the existing counters, on
  `Vortex.sv`.
- A single-bit error returns corrected data and sets the corrected flag. A
  double-bit error returns uncorrected data with the uncorrected flag; do not
  write it back or scrub it in M2.
- If a partial-write read-modify-write reads an uncorrectable block, abort the
  write, keep the stored block unchanged, report the uncorrected fault and let
  software retry. Do not regenerate check bits over corrupt data.

### 3.5 Existing concurrency and write buffer

Keep the request table (`REQ_DEPTH=8`), write buffer and drain threshold. M2
does not replace the scheduler or add a new request protocol. Add only the
ordering and merge behavior needed by the new cases:

- Several reads and writes may be outstanding across banks and groups.
- A pending write to the same block may merge, but a later read to that block
  must observe the merged write. A read must not bypass an older write to the
  same block.
- The drain threshold still drains buffered writes under read pressure. Refresh
  may drain or hold buffered writes but must not lose them.
- Verify backpressure on request, command, write-data and response channels
  without deadlock.

## 4. Bench and validation cases

### 4.1 `hw/unittest/dram_ctrl/`

Keep the current directed profile (4 banks, short timings) and add a selected
LPDDR5 profile (16 banks, 4 bank groups, LPDDR5_6400 timings). Parameterize the
bench constants from a profile header so both profiles run the same core cases.
The protocol checker learns bank-group and long/short rules; each new rule gets
a mutation that must make the checker fail.

Extend the bench with these cases:

1. **Bank-group timing.** Activate and access banks in the same group and in
   different groups. Check `T_CCD_S`/`T_CCD_L`, `T_WTR_S`/`T_WTR_L`,
   `T_RRD_S`/`T_RRD_L`, `T_FAW`, `T_RC`, `T_RAS`, `T_RP`, `T_RPAB`, `T_WR` and
   read/write turnaround. A violation must fail the protocol checker.
2. **Refresh scheduler.** Pulse refresh with open banks, a queued read, a queued
   write and a burst in flight. Check all banks precharge, one `REF`, `T_RFC`
   hold-off, no new `ACT` during refresh, and correct data after refresh.
3. **Refresh timer.** Instantiate the timer in the bench top. Check the first
   request after ready arrives at `T_REFI`, repeats at the interval, and does
   not fire during training/init. Check two consecutive refreshes do not break
   timing or drop traffic.
4. **Concurrency and write buffer.** Issue several reads and writes across
   groups, including same-block writes, row hits, row conflicts, backpressure
   and drain-threshold crossings. Check ordering, merged writes, response tags
   and data, and no dropped requests around refresh.
5. **ECC injection and reporting.** Inject single-bit and double-bit flips in
   data and check-bit positions on different words and lanes. Check corrected
   and uncorrected response flags, counters, sticky status, last syndrome and
   clean-response non-increment. Check `ECC_MODE=OFF` bypass and RMW abort on
   an uncorrectable read.
6. **ECC under traffic.** Inject corrected errors while reads, writes and
   refresh are active. Check no counter loss and no corrupted response data.

Mutation tests must cover at least: same-group and different-group timing,
`T_FAW`, refresh period, refresh precharge/`T_RFC`, ECC flag, ECC counter and
RMW abort.

### 4.2 `hw/unittest/dram_attach/`

- Build the attach bench with the selected LPDDR5 geometry (4 bank groups x 4
  banks) and timing profile.
- Check the flat bank index maps to the expected bank group and in-group bank.
- Check `refresh_req` reaches the controller and backpressures new requests.
- Check ECC counters, sticky status, syndrome and injection inputs are wired
  through the attach block.
- Keep the existing window, tag, geometry and request/response checks.

### 4.3 `hw/unittest/dram_top/`

- Add a selected LPDDR5 build with `DRAM_ENABLE=true` and the timer connected.
- Check the timer drives `refresh_req` through `VX_dram_attach` to the
  controller and that the PHY command stream shows periodic `REF` commands
  after init.
- Inject one corrected and one uncorrected error and check the top-level
  counters and sticky fault outputs.
- Keep the existing DRAM top smoke pass.

### 4.4 Test catalog

Update `ci/testcases/unittest.yaml`:

- Add `hw-dram-lpddr5` running the selected profile bench and its mutation
  tests. Add a `run-dram-lpddr5` target to `hw/unittest/Makefile`.
- Update `hw-dram` touches to include the timer, new controller files and the
  bench profile header.
- Update `hw-dram-attach` and `hw-dram-top` touches for the new RTL and timer.

Keep the two `ci/testcases/dram.yaml` M1 cases unchanged. They are the SimX
model guard and must still pass.

## 5. Commands and checks

Run from `build32/` in WSL. Use `TOOLDIR=/home/kubew/tools` for the WSL build.
After editing `VX_config.toml` or `ci/gen_config.py`, re-run `../configure`.

```bash
cd /mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu/build32
../configure
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-lpddr5
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-attach
TOOLDIR=/home/kubew/tools make -C hw/unittest run-dram-top
```

Run the M1 SimX cases and one default SimX smoke guard with no `VX_DRAM_*`
environment variables:

```bash
VX_XLEN=32 python3 -m pytest ci \
  -k "stream-lpddr5-x16 or config-mismatch-rejected"
VX_XLEN=32 python3 -m pytest ci -k "regression and copybuf"
```

The default guard must still report the M1 default HBM2 part and must not move
existing SimX cycles or perf baselines.

If the selected LPDDR5 build needs an RTLSim check, use the bounded 1 cluster x
4 cores configuration and `TOOLDIR=/home/kubew/tools`; do not run an unbounded
8x16 Verilation on the local WSL tree.

## 6. Evidence and pass gate

File one evidence record at
`docs/evidence/memory-m2-lpddr5-rtl-<date>/run-record.md` with:

1. Worktree commit and uncommitted change list.
2. Resolved `VX_config.toml` fields and generated timing macros.
3. Exact build and run commands.
4. Bench output for both directed and LPDDR5 profiles, including mutation
   results.
5. Attach and top-level results, including refresh count and ECC counter values.
6. M1 SimX case results and the default SimX smoke result.

**Gate to pass M2:**

1. The directed and selected LPDDR5 controller benches pass every timing,
   refresh, concurrency, write-buffer and ECC case.
2. Protocol checker mutation tests fail as expected for every weakened rule.
3. The timer-driven top-level test shows periodic refresh on the PHY command
   bus and no traffic loss across refresh.
4. Single-bit and double-bit errors are reported with correct counters and
   sticky status; uncorrectable RMW writes are aborted.
5. Existing DRAM smoke tests, M1 SimX cases and default SimX cycles still pass.
6. No HBM3e, H100/H200, multi-stack, multi-channel or shared LLC change is
   present.
