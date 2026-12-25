# Track L1 Implementation Plan — Two-Channel LPDDR5 x16 Bring-Up

**Status:** Proposal. Planning only. No RTL, configuration, model, test or vendor
change is authorized by this document.
**Date:** 2026-12-23.
**Parent:** [H100 / H200 Memory Alignment Plan](h100_h200_memory_alignment.md) §4 Track L gate L1.
**Builds on:** [M1 single-channel plan](memory_m1_single_channel_plan.md),
[M2 RTL controller plan](memory_m2_rtl_controller_validation_plan.md).
**Scope:** bring up two LPDDR5 x16 channels behind the existing `VX_dram_attach`
boundary: channel decode, per-channel tags and responses, independent refresh
and ECC, fair arbitration, and the stream and parity gates. Four channels
(gate L2), HBM3e (Track H), shared LLC work and physical PHY selection stay
outside this plan.

**Gate note:** HBM3e remains closed until the Track L product meets the
re-open gate in [H100 / H200 Memory Alignment Plan](h100_h200_memory_alignment.md)
§4. L1 work in this plan does not open Track H.

---

## 1. Milestone goal

A two-channel build selects `LPDDR5` x16, 16 Gb, 6400 MT/s on two channels
from `VX_config.toml`. The single-channel decode stays a dense 23-bit, 512 MiB
window. Two channels do not share that 512 MiB window; L1 needs a new 1 GiB
two-channel window at `0x4000_0000`–`0x8000_0000` that interleaves 64 B blocks
across the two channels. Both channels run independent controllers with their
own timing, refresh timer, ECC counters and fault state. Traffic from every
memory port reaches both channels without starvation.

At the end of L1:

1. A bounded 1 cluster × 4 core RTLSim stream gate reports aggregate bandwidth
   for both channels and passes the agreed active-window and whole-run floors.
2. A SimX stream case reports the two-channel model rate.
3. A model-parity case runs the same two-channel build on SimX and RTLSim and
   matches retired instructions exactly and cycles within the existing 5%
   tolerance.
4. Existing single-channel LPDDR5, default HBM2 and test-SRAM paths do not move.

The recommended starting floors are 1.8× the measured single-channel floors:
3.4 GB/s aggregate active-window and 1.6 GB/s aggregate whole-run. They are
proposals to confirm at L1 start; calibrate once from the first measured run,
record the result, and never lower a floor silently.

Out of scope for L1:

- Four channels, channel counts above two, and L2 sizing rules.
- HBM3e profiles, HBM stack geometry, HBM ECC policy and shared LLC sizing.
- New PHY commands, per-bank refresh and physical PHY or package selection.
- Changing the default `VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS=1` behavior.

---

## 2. Configuration and address map

### 2.1 New configuration field

Add one field to `[platform_memory]` in `VX_config.toml`:

| Field | Type | Default | Allowed values | Consumer |
|---|---|---|---|---|
| `VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS` | integer | `1` | `1`, `2` | RTL attach/top/shim, model check, tests |

Validation:

1. `VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS` must be 1 or 2 in L1.
2. When `VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE` is set, the DRAM model channel
   count `VX_CFG_PLATFORM_MEMORY_NUM_BANKS` must equal `DRAM_CHANNELS`. Add a
   static assertion in the RTL package and a startup check in `DramSim` so a
   build cannot model one channel and instantiate two.
3. The two-channel LPDDR5 test configurations set `NUM_BANKS=2` and
   `DRAM_CHANNELS=2` with the existing LPDDR5 part tuple, geometry, base
   address and `ALL_BANK_TIMER` refresh. All other fields keep their M1/M2
   meaning.
4. `VX_DRAM_CHANNELS` is emitted into `VX_config.vh` and `VX_config.h` from the
   resolved configuration. Re-run `../configure` in `build32` after the edit.
   Do not inject `-D` overrides.

### 2.2 Window and channel decode

Single-channel decode is dense over the 8 data columns per row. It uses
`VX_DRAM_DATA_COL_BITS = 3` and
`VX_DRAM_ADDR_WIDTH = DATA_COL_BITS + BANK_BITS + ROW_BITS = 23` bits for the
LPDDR5 geometry. The single-channel window is therefore 512 MiB, and the
physical ECC check column (`CHECK_COL=8`) is outside the logical block range:

```text
DATA_COL_BITS      = 3
CHANNEL_ADDR_BITS  = 3 + 4 + 16 = 23
single-channel window blocks = 1 << 23 = 512 MiB
```

**Two channels do not share the single-channel 512 MiB window.** Sharing it
would give each channel only 256 MiB. L1 needs a new two-channel window plan:
a 1 GiB window at the existing base `0x4000_0000`–`0x8000_0000`, with one
64 B block interleaved between channels. This keeps the base fixed and ends at
the T0 test-SRAM window at `0x8000_0000`; it does not collide with it. The
single-channel window stays at `0x4000_0000`–`0x6000_0000` and is unchanged;
the upper 512 MiB is unused by `channels=1`.

Parameterize the logical window from the channel count:

```text
WINDOW_ADDR_BITS = CHANNEL_ADDR_BITS + $clog2(CHANNELS)
window_blocks    = 1 << WINDOW_ADDR_BITS
window_size      = CHANNELS * 512 MiB     # 512 MiB for 1ch, 1 GiB for 2ch

block_index      = (addr - DRAM_BASE_ADDR) / 64
channel          = (CHANNELS == 1) ? 0 : block_index[0]
channel_addr     = block_index >> $clog2(CHANNELS)
```

- `channels=1`: `WINDOW_ADDR_BITS=23`, 512 MiB window, `channel=0`, and
  `channel_addr` is the 23-bit dense block address. The single-channel window,
  decode and behavior do not move.
- `channels=2`: `WINDOW_ADDR_BITS=24`, new 1 GiB window, `channel` is
  `block_index[0]`, and `channel_addr` is 23 bits. Each channel maps a full
  512 MiB dense address space; channel 0 gets even block indices and channel 1
  gets odd block indices.
- Each channel's 23-bit `channel_addr` uses the dense 3-bit data-column
  translation in `VX_dram_attach`. The ECC check column stays physical column
  8 and is never a logical block address.
- Add static assertions that
  `WINDOW_ADDR_BITS == CHANNEL_ADDR_BITS + $clog2(CHANNELS)` and that
  `channel_addr` fits `CHANNEL_ADDR_BITS`; the decode must be lossless.
- Requests outside the selected window still pass to `ext_if` unchanged. For
  `channels=2`, the window is `0x4000_0000`–`0x8000_0000` (1 GiB).
- The model's channel mapping must match this block-bit decode. Verify the
  ramulator front-end channel mapping with two channel-local addresses and fix
  any mismatch before the stream gate; do not accept different interleave in
  RTL and SimX.

L1 uses low-bit block interleave only. Higher-order or XOR interleave is
deferred to L2 if measurements show a need.

---

## 3. RTL changes

### 3.1 `VX_dram_attach`

Extend `VX_dram_attach` with `NUM_CHANNELS` (default 1) instead of adding a
separate top module. The external interface keeps the same `mem_if`/`ext_if`
ports and the same module name for `Vortex.sv`, the attach bench and the shim.

- Compute `channel` and `channel_addr` per selected request as in §2.2.
- Instantiate `NUM_CHANNELS` `VX_dram_ctrl` blocks, each with its own queue,
  timing state, refresh input and ECC state. Controllers do not share tags,
  counters or bank state.
- Present a per-channel request/response interface to the top level so the
  PHY boundary is replicated: `cmd_*`, `wr_*`, `rd_*`, `train_*`, `enabled`,
  refresh status and ECC status all carry a channel index. Use packed vectors
  or unpacked arrays that survive Verilator 5.046; document the chosen shape
  once in the attach header and apply it to `Vortex.sv`, `rtlsim_shim.sv` and
  the benches.
- Keep the single-channel case bit-identical in behavior: same 23-bit,
  512 MiB window, same dense address map, same PHY pins for channel 0, same
  counters. Do not enlarge the single-channel window for L1.

### 3.2 Per-channel tags and responses

- Each channel controller keeps its own outstanding request tag space. Extend
  the controller tag from `{port, upstream_tag}` to
  `{channel, port, upstream_tag}`. The channel field is checked against the
  responding controller; a mismatch fails in simulation. The attach strips the
  channel and port bits before returning the upstream tag.
- Responses from the two channels may arrive in any order and for the same
  upstream port in the same cycle. Add one round-robin response arbiter per
  upstream port over the channels. A channel holds `rsp_ready` high only when
  its response wins; non-selected channels wait without losing data or tags.
- Backpressure is end-to-end: if one port stalls its response channel, the
  other port must still make progress on either channel. The per-port response
  arbiter must not block an unrelated port.
- Assertion/bench check: a response tag always returns to the requesting port
  with the original upstream tag, and no two channels respond into one port in
  the same cycle.

### 3.3 Request and channel arbitration

- Requests are distributed by channel decode. If both ports target the same
  channel in one cycle, use a round-robin arbiter per channel (not one global
  arbiter that can favor one channel's traffic).
- If one channel's `req_ready` is low, a request for the other channel must
  still be able to issue in that cycle from another port. Do not serialize the
  channels behind one shared request register.
- Fairness is measured, not assumed: under continuous traffic from two ports,
  both ports must receive service on both channels, and neither port may be
  starved by the other. Record the service counts in the attach bench and the
  stream evidence.
- The internal controller scheduler remains FR-FCFS with the existing write
  drain threshold. L1 does not change single-channel scheduling.

### 3.4 Refresh

- Instantiate one `VX_dram_refresh_timer` per channel, with `.ready` from that
  channel's `enabled`. `refresh_req` goes only to its channel controller.
- Refresh stays independent per channel. A refresh on channel 0 must not force
  channel 1 to stop issuing commands; it may only share the upstream request or
  response arbiter.
- Each channel must still hold `T_RFC`, precharge open banks with `T_RPAB` and
  issue one all-bank `REF` every `T_REFI` after enable. No request is dropped,
  duplicated or reordered on either channel across refresh.
- Keep `refresh_pending`/`refresh_active` per channel for benches; do not add
  a product pin.

### 3.5 ECC

- ECC stays the existing inline 64+8 SECDED per block, instantiated inside each
  channel controller. Each channel keeps independent corrected/uncorrected
  counters, sticky flags, uncorrected flag, last-syndrome register and
  simulation injection inputs.
- Top-level status is per channel. For compatibility, keep the existing scalar
  status outputs as channel 0 under `NUM_CHANNELS == 1`; for two channels,
  expose per-channel vectors and define channel 0 in the low lane. Update the
  shim, `processor.cpp` and the benches to read the per-channel shape.
- Do not merge or OR counters across channels. A single-bit or double-bit
  injection on channel 0 must change only channel 0's status; channel 1 stays
  clean. Add a mixed case with errors on both channels at different words and
  check each counter and syndrome.
- Partial-write read-modify-write and uncorrectable-write abort behavior stay
  per channel.

### 3.6 Shims and benches

- `sim/rtlsim/rtlsim_shim.sv`: expose one `dram_phy_*` port group per channel
  under `VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE`, with channel-indexed command,
  write, read, training and status signals.
- `sim/rtlsim/processor.cpp`: keep one behavioral `DramPhyModel` per channel.
  Bind each model to the same RAM with the matching channel map so channel 0
  and channel 1 each map their 512 MiB dense address space inside the 1 GiB
  two-channel window and do not alias.
- `DRAM_PHY` and `DRAM_BW`: report per-channel counts and a summed `DRAM_BW`
  aggregate line. Keep `source=rtlsim`, block/byte accounting and the active
  command window definition unchanged. For two channels, define the active
  window from the first accepted block command on either channel to the last
  accepted block command on either channel, while also printing
  `ch0_bytes`, `ch1_bytes` and per-channel cycle counts so balance is checked.
- Existing `hw/unittest/dram_top` and `dram_attach` benches gain a two-channel
  build; the controller bench stays one channel because each channel uses an
  unmodified controller instance.

---

## 4. Tests and gates

All commands run from `build32/` in WSL with `TOOLDIR=/home/kubew/tools`. Use
bounded shapes only: do not run an unbounded 8×16 Verilation on the local WSL
tree.

### 4.1 Attach and top-level benches

Extend `hw/unittest/dram_attach/` with a two-channel build:

1. **Decode boundaries.** Requests to the last block of channel 0 and the first
   block of channel 1 land on the expected channel; a request outside the 1 GiB
   two-channel window still uses `ext_if`; no address in the window maps
   outside `ADDR_WIDTH` bits.
2. **Tags and responses.** Two ports issue overlapping reads and writes to both
   channels, return responses out of order, and check port, tag, data and ECC
   status. Include a same-cycle response collision on one port and a stalled
   response on the other port.
3. **Fairness.** Both ports stream to both channels for a fixed window; check
   both ports get service on both channels, no starvation, and record the split.
4. **Refresh.** Run enough cycles for `T_REFI`; check both channels show
   periodic `REF`, refresh on one channel does not stop the other, and data and
   tags survive refresh.
5. **ECC isolation.** Inject single-bit and double-bit errors on each channel
   and on both channels at once; check per-channel counters, sticky flags and
   syndromes stay independent.
6. **Mutation checks.** Redefine at least the channel-select bit, tag channel
   check, response arbiter fairness and refresh isolation; each mutation must
   make the bench fail.

Extend `hw/unittest/dram_top/` with a two-channel build and check the timer
refresh on both channels, data readback through the top-level memory port and
per-channel ECC status. Keep the single-channel top smoke unchanged.

Add targets in `hw/unittest/Makefile`:
`run-dram-attach-2ch` and `run-dram-top-2ch`; update `ci/testcases/unittest.yaml`
with two `script` or `make` cases and their `touches` lists. Keep the existing
single-channel cases in place.

### 4.2 SimX stream case

Add `dram:stream-lpddr5-x16-2ch` in `ci/testcases/dram.yaml`:

- Configs: LPDDR5 part tuple and geometry, `NUM_BANKS=2`, `DRAM_CHANNELS=2`,
  `ALL_BANK_TIMER`, ECC `SECDED`.
- Run: `ci/dram_stream_case.py --std LPDDR5 --org LPDDR5_16Gb_x16
  --timing LPDDR5_6400 --channel-width 16 --density 16384 --channels 2
  --clock-mhz 400 --args=-n65536` (script gains `--channels 2` expectation).
- Checks: `PASSED!`; the `DRAM:` line reports `channels=2` and the requested
  part; moved bytes and cycles are positive; the case prints the model rate
  with configuration and labels it a SimX whole-run rate.
- The measured two-channel model rate must exceed the one-channel model rate;
  record both in the same evidence record. Do not set an arbitrary model
  speedup ratio until the first run is recorded.

### 4.3 Bounded RTLSim stream gate

Extend `ci/dram_rtlsim_bw_case.py` and add `dram:rtl-bw-lpddr5-x16-2ch`:

- Configs: the single-channel LPDDR5 gate configs plus `NUM_BANKS=2` and
  `DRAM_CHANNELS=2`; keep `--clusters=1 --cores=4`, `--args=-n64`, the 400 MHz
  check and the bounded shape check.
- Parse the per-channel `DRAM_BW` fields and the aggregate line. Require:
  - reported clock 400 MHz and requested part tuple;
  - `ch0_bytes > 0` and `ch1_bytes > 0`;
  - `bytes == (data_blocks + check_blocks) * 64` on each channel and in total;
  - each channel's `DRAM_PHY` writes + reads equals its `DRAM_BW` blocks;
  - each channel has data and inline-ECC check blocks;
  - active window does not exceed the run; whole run does not precede it;
  - aggregate active-window bandwidth >= the agreed floor (starting proposal
    3.4 GB/s) and aggregate whole-run bandwidth >= the agreed floor (starting
    proposal 1.6 GB/s);
  - channel balance: each channel carries at least 25% of the aggregate bytes
    in this bounded run. This catches a decode that sends all traffic to one
    channel. If the workload is too small to balance evenly, record the actual
    split and set the balance gate from a two-port bench instead of weakening
    the byte-count checks.
- Keep the single-channel `rtl-bw-lpddr5-x16` case and its 1.9 / 0.9 GB/s
  floors unchanged.
- File the run with the command, resolved config, per-channel counts, aggregate
  rate, floor values and the single-channel comparison.

### 4.4 Model parity gate

Add a `check: model_parity` case for two-channel `copybuf` on the bounded 1×4
shape after the SimX timing model mirrors the two-channel RTL behavior:

- Same app, args, configs and clock on both drivers; `DRAM:` reports
  `channels=2` on both.
- Exact retired-instruction match.
- Cycle agreement within the existing 5% tolerance. Do not widen the tolerance
  to absorb a divergence; model the behavior in SimX.
- If the model cannot match two-channel controller timing in L1, the parity
  case stays red and blocks L1; it is not replaced by a stream-only check.

---

## 5. Work order and gate

1. Add `VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS`, generate the macros and add the
   `NUM_BANKS == DRAM_CHANNELS` validation.
2. Extend `VX_dram_attach` with decode, two controllers, per-channel tags,
   response arbitration, per-channel refresh and ECC status; keep channel count
   1 behavior unchanged.
3. Update `Vortex.sv`, `rtlsim_shim.sv`, `processor.cpp`, benches and model
   channel mapping.
4. Add the attach/top two-channel cases and mutation checks; pass them before
   running full apps.
5. Add SimX two-channel stream case, bounded RTLSim two-channel stream gate and
   two-channel parity case.
6. Run the existing single-channel RTLSim gate, M1/M2 cases and one default
   SimX smoke guard to prove no move.
7. File `docs/evidence/memory-l1-lpddr5-2ch-rtl-<date>/run-record.md` with
   commands, resolved configuration, per-channel counts, aggregate rates and
   verification results.

**Gate to pass L1:**

1. Two-channel attach and top benches pass all decode, tag, response,
   fairness, refresh, ECC and mutation cases.
2. SimX two-channel stream case passes and reports a rate above the one-channel
   model baseline.
3. Bounded RTLSim two-channel stream gate passes both aggregate floors and the
   balance check, with both channels active and per-channel byte/block
   arithmetic checked.
4. Two-channel model parity passes with exact instructions and cycles within
   tolerance.
5. Existing single-channel LPDDR5 gate, M1/M2 cases and default HBM2/test-SRAM
   behavior do not move.
6. No four-channel, HBM3e, shared LLC or physical PHY change is present.

---

## 6. Risks and open questions

1. **Window capacity.** The new 1 GiB two-channel window gives 512 MiB per
   channel. That is below each LPDDR5 device capacity; L2 must decide whether
   the 4-channel target keeps the window or relocates the test-SRAM window.
   Record the limit in the stream evidence.
2. **Model channel map.** Ramulator's address-to-channel mapping must match
   the RTL block-bit decode. Check and align it in SimX before trusting stream
   parity; a mismatch is a model bug, not a tolerance issue.
3. **Request issue rate.** Two upstream ports with one request per port per
   cycle can still serialize if the attach uses one shared request register.
   The per-channel request arbiter and its bench need to keep both channels
   feedable.
4. **Status reporting shape.** Per-channel top-level status changes the shim
   and runtime readout shape. Keep channel 0 compatibility for the
   single-channel build and document the two-channel readout.
5. **PHY boundary shape.** Replicating the PHY pins per channel is the
   in-tree contract; the physical package and PHY are Track L3 work.
6. **Floor calibration.** The 3.4 / 1.6 GB/s starting floors are 1.8× the
   measured single-channel floors. Confirm them at L1 start, then keep them
   fixed unless a documented, reviewed calibration run changes them.
