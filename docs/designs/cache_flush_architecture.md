# Vortex Cache Flush Architecture

The cache flush machinery implements whole-cache invalidate-and-writeback plus the
reset-time tag initialization. SimX mirrors the fence path in `Cache::Impl` — it
walks every bank and models the RTL handshake, input lock, and post-walk drain delay
before returning the response. This document covers the RTL.

**Files:**
- [hw/rtl/cache/VX_cache_flush.sv](../../hw/rtl/cache/VX_cache_flush.sv) (per-bank state machine)
- [hw/rtl/cache/VX_cache_init.sv](../../hw/rtl/cache/VX_cache_init.sv) (cache-level FSM + input lock)
- [hw/rtl/cache/VX_cache_bank.sv](../../hw/rtl/cache/VX_cache_bank.sv) (sel arbitration, flush request forwarding, tag/data write paths)
- [hw/rtl/cache/VX_cache_tags.sv](../../hw/rtl/cache/VX_cache_tags.sv) (tag and dirty write semantics)
- [hw/rtl/cache/VX_cache_data.sv](../../hw/rtl/cache/VX_cache_data.sv) (data read and dirty-byte clear paths, WB only)
- [hw/rtl/core/VX_dcr_flush.sv](../../hw/rtl/core/VX_dcr_flush.sv) (DCR-driven flush trigger)
- [hw/rtl/VX_socket.sv](../../hw/rtl/VX_socket.sv) (passes `IS_LLC` to both L1 caches)
- [sim/simx/mem/cache.cpp](../../sim/simx/mem/cache.cpp) (SimX fence timing model)
- [sim/simx/types.h](../../sim/simx/types.h) (SimX arbiters and memory crossbar used by the fence path)

---

## 1. What "flush" means here

Vortex caches expose **one** flush primitive: an *entire-cache* invalidate-and-writeback.
A flush request is a `MemReq` with the `mem_bus_attr_t.is_flush` bit set at
`MEM_ATTR_FLUSH_OFFS` (bit 0, defined in
[VX_gpu_pkg.sv](../../hw/rtl/VX_gpu_pkg.sv)). There is no line-granular invalidate, no
way-granular invalidate, no tag-only invalidate, and no software-addressable per-line
writeback. The only thing software can ask for is "drain this cache." (The AMO
subsystem's non-LLC probe path performs its own inline single-line
writeback-invalidate without touching this machinery — see
[§5](#5-relationship-to-line-granular-invalidation).)

A cache flush walks every line in every way and:

- in **write-back** mode: emits a writeback for each dirty line, then clears valid+dirty.
- in **write-through** mode: clears valid only (no writebacks ever — the line is already
  coherent with memory).

The same primitive is reused for the **reset-time tag init** (clears all valid bits) via a
dedicated `STATE_INIT` that runs once before `STATE_IDLE`.

After the walk, the flush request itself travels through the cache hierarchy as a normal
core request:

- At the **last-level cache** (`IS_LLC=1`), the bank completes the request locally with a
  zero response. It releases its MSHR entry, installs no line, and issues no downstream
  memory request.
- At any **non-LLC cache**, the bank allocates an MSHR entry, records it in the per-bank
  `flush_table`, and forwards the request downstream as a read miss carrying the flush
  attribute. When the downstream response returns, `flush_fill_sel` suppresses the line
  install and fill forwarding. The MSHR replay then returns a zero response upstream.
- `eff_hit` gating on the replay prevents that replay from issuing a second memory
  request. `fwd_head` also excludes `flush_table` entries so a response always returns
  through the replay path.

`VX_socket` passes `IS_LLC(DCACHE_IS_LLC)` to both the dcache and the icache. Thus the
icache also completes a flush locally when L1 is the last level (L2 and L3 disabled).

---

## 2. End-to-end flow

```
SW writes DCR command
  └─► VX_dcr_flush  (synthesizes MemReq with is_flush=1, injects into cache request stream)
        └─► cache port — arbitrated with the normal request stream
              └─► VX_cache_init  (input gate at cache top)
                    │   • detects is_flush on any input port
                    │   • blocks other input ports (stalls upstream)
                    │   • waits BANK_SEL_LATENCY drains (no_inflight_reqs)
                    │   • pulses per_bank_flush_begin to ALL banks
                    └─► VX_cache_flush  (per bank — 6-state FSM)
                          • IDLE → WAIT1 (mshr_empty && bank_empty)
                          • WAIT1 → FLUSH (counter walk)
                          • FLUSH → WAIT2 (all banks; drain pipeline and mreq_queue)
                          • WAIT2 → DONE (1-cycle pulse)
                          • DONE → IDLE
                          └─► drives flush_valid into the bank's sel arbiter
                                └─► S0 (cache_tags.flush=1, cache_data read if WB+dirty)
                                      └─► S1/stC → mreq_queue.push (writeback if dirty)
                    │   • waits for ALL flush_end
                    │   • releases the input that carried the flush request
                    └─► flush request enters a bank as a core request (is_flush=1)
                          • LLC bank: local zero response, no memory request
                          • non-LLC bank: forward downstream as read miss;
                            suppress line install; replay zero response upstream
  └─► response returns to VX_dcr_flush; done stays high until req drops
SW polls DCR status, observes flush done
```

---

## 3. Components

### 3.1 `VX_cache_flush` — per-bank state machine

**6 states, ~3 bits of state register:**

| State        | Purpose                                                      |
|--------------|--------------------------------------------------------------|
| `STATE_INIT` | Reset-time tag clear. Walks `[0, 2^LINE_SEL_BITS)` counter, drives `flush_init` ⇒ `cache_tags.init`. Does **not** writeback (lines are X at reset, no dirty bit yet). |
| `STATE_IDLE` | Wait for `flush_begin` pulse from `VX_cache_init`.           |
| `STATE_WAIT1`| Stall until `mshr_empty` and `bank_empty` so the bank pipeline, MSHR, and memory-request queue are quiet before evicting. |
| `STATE_FLUSH`| Walk counter. Width is `LINE_SEL_BITS + (WB ? WAY_SEL_BITS : 0)`. Drives `flush_valid`, `flush_line`, `flush_way`. Increments on `flush_ready`. |
| `STATE_WAIT2`| **Every bank** waits `bank_empty` so its pipeline and pending writebacks drain before the cache reports completion. |
| `STATE_DONE` | 1-cycle `flush_end` pulse to `VX_cache_init`.                |

**Notable behaviors:**
- The reset state is `STATE_INIT`, not `STATE_IDLE`.
- `STATE_INIT` latches an incoming `flush_begin` pulse into `flush_pending_r` and emits
  `STATE_DONE` *immediately* once init completes — init already invalidated everything,
  so an explicit flush would be redundant.
- `flush_pending_n` shadow logic only handles `STATE_INIT` overlap; a flush pulse
  arriving during `STATE_DONE` would be lost, but `VX_cache_init` is the upstream gate
  and never issues one there.
- `STATE_WAIT2` is not restricted to bank 0. Each bank waits for its own `bank_empty`
  before its `flush_end`. `bank_empty` (`no_pending_req`) covers both the pipeline and
  the memory-request queue.

**Counter width:**
- WT: `LINE_SEL_BITS` only. Walks each line once; `cache_tags` clears all ways
  in parallel (`do_flush = flush && (!WRITEBACK || way_en)`).
- WB: `LINE_SEL_BITS + WAY_SEL_BITS`. Walks each `(way, line)` separately because
  writeback emits one sector-granular `mreq_queue` entry per dirty sector.

### 3.2 `VX_cache_init` — cache-level FSM + input lock

5-state FSM:

| State        | Purpose                                                      |
|--------------|--------------------------------------------------------------|
| `STATE_IDLE` | Pass requests through. Detect `flush_req_enable` (any input has `is_flush=1`). |
| `STATE_WAIT1`| Wait for `BANK_SEL_LATENCY * NUM_BANKS` outstanding xbar requests to drain (only when there is xbar latency; bypass otherwise). |
| `STATE_FLUSH`| 1 cycle. Pulses `flush_begin = {NUM_BANKS{1}}` to all banks. |
| `STATE_WAIT2`| Accumulate `flush_done |= flush_end` until all banks pulse done. |
| `STATE_DONE` | Release the lock specifically for the input ports that had `is_flush=1`, so the synthetic flush request enters the cache. Other inputs stay locked until their `req_ready` retires the flush ack — then return to IDLE. |

**Input lock mechanism** (the load-bearing piece for correctness):

```systemverilog
wire input_enable = ~flush_req_enable || lock_released[i];
core_bus_out_if[i].req_valid = core_bus_in_if[i].req_valid && input_enable;
core_bus_in_if[i].req_ready  = core_bus_out_if[i].req_ready && input_enable;
```

While a flush is in flight, every input port presents `valid=0` downstream and `ready=0`
upstream. Upstream stalls. Only the input that originated the flush gets unlocked
(`lock_released_n = flush_req_mask`) so its `MemReq` actually enters the cache and
generates the response acknowledgement. After `STATE_DONE`, normal traffic resumes.

### 3.3 `VX_dcr_flush` — DCR-driven flush trigger

Instantiated in [VX_core.sv](../../hw/rtl/core/VX_core.sv) for the icache, in
[VX_mem_unit.sv](../../hw/rtl/core/VX_mem_unit.sv) between LSU port 0 and the dcache,
and in [VX_graphics.sv](../../hw/rtl/VX_graphics.sv) for the graphics caches.

Synthesizes a degenerate `MemReq` (rw=0, addr=0, data=0, byteen=0, tag=0,
`attr = 1 << MEM_ATTR_FLUSH_OFFS`, AMO sideband zero) when `dcr_flush_if.req=1`.
`dcr_flush_if.done` is driven by a level-held `flush_done_r` that stays high until the
initiator drops `req`. A 1-bit `flush_inflight_r` register prevents re-injection while
the previous request is in flight.

A 2:1 `VX_mem_bus_arb` (`ARBITER="P"`, `STICKY=1`) merges the synthetic flush with the
normal request stream. The core stream is priority input 0 and the flush is input 1, so
flush waits until normal traffic is idle, then enters. In `VX_core`, the icache flush is
also gated behind `dcr_flush_dcache_if.done` so it does not forward to the shared next
level while the dcache is still evicting.

The trigger from `VX_dcr_data` is fanned out to both L1 caches (and the graphics caches
when enabled), so one `CMD_CACHE_FLUSH` invalidates instruction and data caches.

### 3.4 `VX_cache_tags` — what `flush=1` does

Each way stores a tag plus a per-sector valid vector; per-sector dirty bits live in a
separate LUTRAM (writeback only). Per way:

```systemverilog
wire do_flush = flush && (!WRITEBACK || way_en);
wire do_fill  = fill && way_en;
// line_write includes init, fill, flush, and AMO invalidate
wire [SEC-1:0] valid_wr =
      (do_init || do_flush) ? {SEC{1'b0}}
    :  do_inval             ? (read_valid[i] & ~sec_oh)
    :  do_fill              ? (fill_refill ? (read_valid[i] | sec_oh) : sec_oh)
    :                          read_valid[i];
```

So `flush=1` clears the valid vector of the addressed line/way. In WT mode, ALL ways
flush together (no `way_en` gate). In WB mode, only the addressed way
(`evict_way == i`) flushes — the bank's `flush_way` from `VX_cache_flush` walks the way
axis. In WB mode it also clears the dirty bits for the flushed line/way. A store write
hit updates only the dirty LUTRAM, not the tag store.

Reset behavior is separately handled by `STATE_INIT` driving `init=1`, which writes the
same all-zero valid vector to all ways at the indexed line. So tag SRAM does **not** need
asynchronous reset — nicer for FPGA / Block RAM mapping.

### 3.5 `VX_cache_data` — what `flush=1` does (WB only)

In write-back mode, `cache_data` reads the line on flush so the writeback path can pick
up the data:

```systemverilog
wire slice_read = (read && word_en) || ((fill || flush) && WRITEBACK);
```

The dirty-bytes byteen RAM (when `DIRTY_BYTES=1`) reads on flush so the writeback's
byteen tracks per-byte dirty marks, and it clears those dirty-byte masks on flush. The
data array itself is not written on flush. In WT mode `cache_data` ignores `flush`
entirely.

### 3.6 `VX_cache_bank` — sel arbitration

The bank pipeline gives flush its own slot in the priority arbiter, with priority
`init > replay > fill > flush > creq`. The FSM asserts `flush_valid` only after
`mshr_empty && bank_empty` in `STATE_WAIT1`, and all banks wait `bank_empty` again in
`STATE_WAIT2`, so fills and outstanding memory requests finish around the walk.

`flush_ready` (= `flush_grant && !(WRITEBACK && mreq_queue_alm_full) && !pipe_stall`)
gates the FSM's counter. `pipe_stall` is
`crsp_queue_stall || amo_chain_stall || wb_hold`. Under WB mode with a near-full mreq
queue, the walk pauses until egress drains.

### 3.7 Flush request completion across cache levels

In addition to the whole-cache walk, the originating flush `MemReq` traverses the bank
pipeline as a core request with `attr[MEM_ATTR_FLUSH_OFFS]` set (`flush_req_st0`). The
bank forces it onto the miss path (`lk_st0.is_hit` is masked by `~flush_req_st0`):

- **LLC bank (`IS_LLC != 0`):** `flush_local_st1`/`flush_local_stc` make the request
  count as an effective hit. It releases its MSHR entry at S1, pushes no `mreq_queue`
  entry, installs no tag/data state, and responds with zero data via the core response
  queue.
- **Non-LLC bank:** the request allocates an MSHR entry and sets its bit in
  `flush_table` when `IS_LLC == 0`. The normal miss path pushes one downstream read
  request with the flush attribute. On the response (`mem_rsp_fire`), matching
  `flush_fill_sel` marks the fill as passthru (`is_passthru_fill`) so `cache_tags` and
  `cache_data` do not install the line, and clears `fwd_active_r` so no fill forwarding
  occurs. The MSHR replay then returns zero data via `flush_replay_st1`/`flush_replay_stc`.
  All memory-request push paths use `~eff_hit_stc` for replays, so the replay does not
  issue a second memory request.

Thus the lower level's response can return only after its own flush request completes.
The LLC terminates the request; each intermediate level suppresses the returned line
and passes a zero response upward.

SimX models the same sequence in `Cache::Impl`: a pending fence locks all core
inputs, delays the bank walk by the `VX_cache_init`/`VX_cache_flush` handshake
cycles, and waits for the post-walk drain plus bank-pipeline latency before
returning the fence response.


---

## 4. Efficiency analysis

### 4.1 Area

The flush subsystem is **lightweight by design** — it reuses the bank's existing tag/data
write ports.

| Component        | Storage                                      |
|------------------|----------------------------------------------|
| `VX_cache_flush` | 3 bits state, 1 bit pending, ~10 bits counter. ~14 FF / bank. |
| `VX_cache_init`  | 3 bits state, NUM_BANKS-bit `flush_done`, NUM_REQS-bit `lock_released`, UUID register. ~15-20 FF for typical configs. |
| `VX_dcr_flush`   | 2 control bits (`flush_inflight_r`, `flush_done_r`) + a 2:1 `VX_mem_bus_arb`. ~5 FF + arbiter. |
| `VX_cache_bank`  | `flush_table`: MSHR_SIZE bits per bank. |
| Tag / data RAM   | **No extra storage.** Reuses existing write ports. |
| Mreq queue       | **No extra entries.** Writebacks share the existing fill-request queue. |

Combinational additions: a few muxes in the bank's sel path (`addr_sel`, `tag_sel`),
`do_flush_st0`/`do_flush_st1` decode, the conditional writeback-emit mux, and the
`flush_table`/`eff_hit` checks — all small.

Area is essentially "free" relative to the cache tag/data SRAMs.

### 4.2 Speed

**Steady-state** flush time (cycles, ignoring fill/replay drain):

| Mode | Walk count                                     |
|------|------------------------------------------------|
| WT   | `LINES_PER_BANK` = `CACHE_SIZE / (LINE_SIZE * NUM_BANKS * NUM_WAYS)` |
| WB   | `LINES_PER_BANK * NUM_WAYS`                    |

For the default L1 dcache (`CACHE_SIZE=16384, LINE_SIZE=64, NUM_BANKS=2, NUM_WAYS=4`):
`LINES_PER_BANK = 32`. WT flush ≈ 32 cycles + drain, banks in parallel.

For the default L2 (`CACHE_SIZE=1MB, LINE_SIZE=128, NUM_BANKS=4, NUM_WAYS=8`):
`LINES_PER_BANK = 256`. WB flush ≈ `256 × 8 = 2048` walk cycles per bank, all banks in
parallel, plus writeback cycles for the dirty fraction serialized through `mreq_queue`.

**Pre-flush latency** (cycles before the walk starts):

- `STATE_WAIT1` waits for `mshr_empty` and `bank_empty`. Worst case = the longest
  in-flight memory roundtrip or pending pipeline/queue drain, typically dozens of cycles.
- `BANK_SEL_LATENCY` drain in `VX_cache_init` — 1-2 cycles for typical xbar buffer
  sizes.

**Post-flush latency**: every bank's `STATE_WAIT2` waits `bank_empty` (pipeline and
mreq queue drained), so completion is bounded by the slowest bank's queue drain. After
the walk, the flush request also traverses down to the LLC and its zero response returns
through each level.

**Throughput coupling:** because `flush > creq` priority and the input lock blocks all
new traffic during the walk, the cache is essentially *off* for the duration of the
flush. Other warps' loads/stores stall. Flush is linear in cache size and intended as an
infrequent operation — it is not a fine-grained primitive.

### 4.3 Correctness invariants

1. **Atomicity vs. normal traffic.** Once a flush is in flight, no normal core_req can
   reach the bank pipeline.
   - Enforced by `VX_cache_init`'s input lock (`input_enable=0` while `flush_req_enable`
     until `lock_released[i]`).
   - **Corollary:** `STATE_FLUSH` in the bank assumes the only in-flight requests are its
     own walk entries. `pipe_stall = crsp_queue_stall || amo_chain_stall || wb_hold`,
     which cannot pile up unrelated traffic because no new core requests are entering.

2. **No fills in flight when the walk starts.** Otherwise a fill could install a fresh
   line behind the walk pointer and survive the flush.
   - Enforced by `STATE_WAIT1` waiting for `mshr_empty && bank_empty`. Conservative — an
     MSHR with pending writes (in WT mode) also blocks, even though those don't install
     lines.

3. **Reset-time tag valid bits are 0.** Tag SRAM is not async-reset; instead `STATE_INIT`
   walks all lines on power-up.
   - **Corollary:** the cache must NOT accept any input while in `STATE_INIT`. The
     bank's `init_valid` gate covers this — every other source is masked off by the
     highest-priority `init_valid`.

4. **All banks finish before the cache releases the flush request.** `VX_cache_init.STATE_WAIT2`
   waits for the AND of `flush_end` across all banks before unlocking the originating
   input.

5. **Every bank drains its own writebacks before `flush_end`.** `STATE_WAIT2` in
   `VX_cache_flush` waits on `bank_empty` in every bank — no bank_id special case. Each
   bank's `mreq_queue` and pipeline must empty before its completion pulse, so all dirty
   writebacks are issued downstream before the cache reports done. The flush request is
   then decoded by the normal core-request path: the LLC bank terminates it locally,
   and lower levels forward it and wait for the downstream response.

6. **Init walk is one-shot per reset.** No way to re-enter `STATE_INIT` mid-operation.
   `flush_pending_r` only handles the case where `flush_begin` arrives during init; it
   does not re-init.

**Edge cases:**

- Flush during init → `flush_pending_r` records it; init ends → `STATE_DONE` pulse
  fires. The init walk stands in for the flush walk (correct because init
  invalidated everything anyway).
- Multiple input ports racing the flush flag → the FOR loop in `STATE_IDLE` scans
  descending and overwrites the UUID, so the lowest-indexed matching port's UUID wins;
  all matching inputs are unlocked together at the end.
- DCR-driven flush during a normal load → core traffic is the priority arbiter input
  and `STICKY=1` on the arbiter, so the flush waits until the core stream is idle and
  then enters; the input lock holds newer traffic until the walk finishes.
- `STATE_WAIT2`'s `bank_empty` does NOT re-check `mshr_empty` (already enforced by
  WAIT1); the implicit invariant is that nothing fills the MSHR during the walk,
  which the input lock guarantees.
- Lower-level flush response returns with data that must not be installed →
  `flush_fill_sel` forces passthru install suppression and clears `fwd_active_r`; the
  MSHR replay returns zero data and does not issue another memory request.

---

## 5. Relationship to line-granular invalidation

The flush machinery is deliberately **not** the substrate for fine-grained
invalidation: it is whole-cache only, counter-driven (no external address input),
and freezes all cache inputs for the duration of the walk.

Where a single line must be written back and invalidated — the non-LLC cache levels
forwarding an atomic operation downstream — the AMO subsystem uses its own inline
probe path in the bank pipeline: the request probes the tag, emits a writeback if
the line is dirty, invalidates the single line, and forwards the operation, all
without stalling unrelated traffic. It reuses the same tag/data SRAM write ports as
flush but bypasses the flush FSM and `VX_cache_init` entirely. See
[multicache_amo_coherence.md](multicache_amo_coherence.md) and
[atomic_memory_operations.md](atomic_memory_operations.md).

---

## 6. Fence timing and SimX memory-path parity

A mixed load-plus-fence stress loop was about 44% slower on RTLSim than SimX.
The main cause was two SimX memory-path differences, fixed in `sim/simx/types.h`:

- `TxCrossBar` used the first non-empty input for each output and ignored its
  `ArbiterType`. The RTL bank crossbar round-robins between input ports. With two
  cores issuing bursty load/store traffic around fences, fixed priority changed
  the DRAM request order and row conflicts. SimX now grants round-robin per
  output, using the configured arbiter type.
- `TxArbiter` grouped inputs contiguously (`o * R + r`). RTL `VX_stream_arb`
  maps input `i = r * NUM_OUTPUTS + o`. For 4-to-2 and 8-to-4 arbiters this
  changed which ports contended. SimX now uses the RTL mapping and encodes and
  decodes responses with it.

Measured split on the lean probe (2 cores, 16 iterations, HBM2 unless noted):

- Cold-miss memory timing, no fences: mode 104 (src load + dst store) is
  2656 SimX vs 2657 RTLSim cycles; mode 102 is 2504 vs 2516. These match.
- Fence lock only, repeated fences: legacy mode 7 is 4728 vs 4732 cycles.
  This matches.
- Fence every 4 + load/store: mode 103 is 4630 vs 4601 cycles. Mode 105 is
  4615 vs 4996 (was 3816 vs 4996, 30.9% RTL slower). With DDR4, mode 105 is
  3795 vs 3784; with HBM3 it is 7220 vs 8763. The remaining 8% on mode 105
  scales with DRAM timing, so it is memory-path timing, not fence-lock timing.

One-core DDR4 check with the corrected 1-core build (`-DVX_CFG_NUM_CORES=1`,
`-DVX_CFG_NUM_CLUSTERS=1`), 16 iterations, 16 active threads, one line per
thread per iteration:

| Pattern | SimX cycles | RTLSim cycles |
|---|---:|---:|
| store only, no fence | 4949 | 4804 |
| load + store, no fence | 5881 | 5778 |
| fence only | 10181 | 10241 |
| load + fence | 12565 | 12558 |
| load + store + fence | 13577 | 13534 |
| store + fence | 11280 | 12616 |

The first five rows match within about 1%. The store + fence row is the known
residual: RTLSim is 1336 cycles (11.8%) slower at `n=16`. The per-iteration
slope is about 654 cycles on SimX and 746 cycles on RTLSim; `n=1` matches
(1461 vs 1418), and the gap grows with each iteration and with the number of
active threads. Without stores, fences match; without fences, stores match.

This corner is not modeled exactly. In RTL, when a fence presents at the cache
input, `VX_cache_init` locks the inputs immediately and the bank waits for
`mshr_empty && bank_empty` before its walk. Store misses that are still in
flight at that point replay into the bank while the lock is active. SimX models
the lock, arm delay, walk, and response with separate fixed delays and drains
its MSHR and request queues before the walk, so it does not reproduce the
exact per-cycle overlap between pending store-miss replays, fence input lock,
writeback queue drain, and the following iteration's memory traffic. The walk
itself was also corrected to match RTL order: `VX_cache_flush` counts set in
low bits and way in the high bits, so SimX now walks way-major and
set-inner, not set-major. That correction alone moved store + fence from 11204
to 11280 cycles; the remaining 1336-cycle gap needs a cycle-accurate model of
the cache-init/store-miss overlap and is documented here rather than approximated
with another tuning constant.

A follow-up split on the store + fence case (one core, DDR4, 16 threads,
16 iterations, one 64 B line per thread per iteration) measured the gap:
at delay 16 between store and fence, SimX and RTLSim fence flush times match
(flush_lt 8385 vs 8646, and walk_lt 16640 in both). At delay 0, flush_lt is
9637 on SimX and 11692 on RTLSim; the extra wait before the walk is 1252 vs
3046 cycles over 65 fences. The walk itself is identical, so the whole
residual is the pre-walk quiescence wait for in-flight store misses.

A per-fence trace of the RTL `STATE_WAIT1` wait explains the size. RTLSim
waits about 40 cycles on each fence for one warp's four store misses, about
160 cycles per iteration. SimX batches all four warps' 16 store misses before
the first fence and waits about 82 cycles once per iteration, while the other
three fences walk with no wait. The gap is therefore the fence/store issue
order (which warp reaches its fence while other warps' store misses are still
in flight), not the cache walk or writeback drain. Reproducing it needed the
core store/fence issue order to match.

SimX `dispatcher.cpp` selected issue lanes round-robin for every FU, while
RTL `VX_lane_dispatch` uses a fixed-priority arbiter (`TYPE "P"`) that keeps
selecting the lowest issue lane. Under a fence this difference let SimX issue
later warps' stores before the first warp's fence and batch their misses.
SimX now switches the LSU dispatcher to fixed priority once a fence is seen in
the LSU issue queues, so each warp's fence stays ordered with its stores. On
the clean store + fence probe (one core, DDR4, 16 threads, 16 iterations,
delay 0), SimX is 11853 cycles vs RTLSim 12380 (gap 527, 4.4%); fence_lt is
11061 vs 11609 and flush_lt is 9987 vs 10730. Before the change SimX was
11088 cycles (a 1292-cycle gap). At delay 16, SimX is 11878 cycles vs RTLSim
12142. The trace order now matches RTL: each warp's store is followed by its
fence, and fences serialize in warp order instead of batching all stores
before the first fence. The remaining gap is mostly the pre-walk wait for
the warp's four store misses and is left documented rather than tuned with a
constant.

On the general `vecadd` model_parity case (1 cluster, 4 cores), round-robin
SimX measured 84692 cycles vs RTLSim 90929 (6.9% gap). Applying fixed priority
to all dispatchers lowered SimX to 83420 cycles and widened the gap to 8.3%,
while LSU-only fixed priority gave 84068. The fence-gated LSU dispatcher stays
at 84692 cycles, equal to round-robin, and local store + fence probe runs gave
14136 (round-robin), 14888 (full LSU priority), and 14888 (fence-gated LSU
priority) cycles.

The earlier one-core mode-108 measurement (5556 vs 6928) did not reproduce on
the corrected 1-core probe build.

The `fence -n16` test still matches on the 1-core DDR4 build: 692
instructions, 2528 SimX vs 2547 RTLSim cycles, both PASSED. The `cache_flush
-n16` test matches too: 181 instructions, 1565 vs 1588 cycles, both PASSED.
