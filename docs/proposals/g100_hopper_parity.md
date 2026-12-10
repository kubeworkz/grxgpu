# G100 / Hopper Parity — Four Candidate Features

**Status:** Proposal — no RTL, SimX or ISA change is made by this document.
Every touch point below was opened and read, not inferred from a grep.
**Scope:** `hw/rtl/dxa/`, `hw/rtl/core/VX_bar_unit.sv`,
`hw/rtl/mem/VX_gbar_unit.sv`, `hw/rtl/core/VX_alu_int.sv`,
`sim/simx/dxa/`, `sim/simx/barrier_unit.cpp`, `sim/simx/alu_unit.cpp`,
`sw/kernel/include/{vx_dxa.h,vx_barrier.h,vx_intrinsics.h}`,
`hw/unittest/`, `ci/testcases/{dxa,model_parity,unittest}.yaml`
**Baseline:** read from the tree; nothing was measured for this document.
**Related:** [grxgpu_tensor_engine.md](grxgpu_tensor_engine.md) (DXA operand
delivery, DSMEM B-tile sharing)

---

## 1. Summary

Hopper adds four SM-level mechanisms that matter to a tiled kernel:
descriptor-driven copies that reduce while writing (TMA), a barrier whose
arrival counts bytes (mbarrier `expect_tx`), cluster-scope synchronisation
(`cluster.sync()`), and fused min/max ALU forms (DPX).

G100 already has a descriptor copy engine, an event-counted barrier with a
software `expect_tx()`, a cross-CTA rendezvous, and a device-wide barrier. Two
of the four features narrow an existing mechanism; the other two are new logic.

| # | Feature | New RTL | Risk | Depends on | Order |
|---|---------|---------|------|------------|-------|
| F1 | DXA store direction with element-wise reduction | large (new write path + reduce stage) | medium | F2 for its natural use | 3 |
| F2 | Byte-counted completion for the existing event barrier | small (widen completion attr, widen event field) | low | — | 2 |
| F3 | Cluster-scoped barrier | small (scope field on the existing gbar) | medium (semantics; SimX-only DSMEM) | RTL DSMEM decision | 4 |
| F4 | DPX-style fused ALU ops | small (ALU cases + decode + model) | low | — | 1 |

Verification is the same two-legged shape everywhere: a unit bench under
`hw/unittest/` driving the new hardware against a stub model, plus a
`model_parity` case running one kernel on SimX and RTLSim. The parity gate
(exact retired-instruction match, cycles within the case tolerance, default
5%) is never widened; a divergence is modelled, not absorbed.

---

## 2. State of the tree

Rows marked ★ are the ones a feature below builds on; the feature sections do
not restate them.

| # | Fact | Consequence |
|---|------|-------------|
| 1 | DXA is a one-way gather: `VX_dxa_gmem_req.sv` is a read issuer ("GMEM bus interface (reads only)", line 53) handing CLs to `VX_dxa_smem_wr.sv` ("writes only", line 67) | A store direction is a new path, not a mode bit |
| 2 | The LMEM DMA channel is already bidirectional and shared: TCU reads with `tcu_lmem_if.req_data.rw = 1'b0` through the same arbiter DXA writes through (`VX_mem_unit.sv:150-240`) | A store needs **no new LMEM port** |
| 3 | Descriptor-table `meta` consumes 7 bits (dims 3, elemsz 2, layout 2); SWIZZLE/INTERLEAVE/L2PROMO are widths and offsets only, decoded by nothing | F1 can take reserved encoding space with no ABI break |
| 4 | The request `meta` operand is a different word: `desc[3:0]` at `[3:0]`, barrier id at `[30:4]` | The two `meta` fields must not be conflated in the ABI |
| 5 | Multicast lives in the drain (`VX_dxa_smem_wr.sv`: `is_multicast`, `cta_mask`, `smem_stride`), not in `VX_dxa_dispatch.sv`, a plain stream dispatcher | F1's `cta_mask` semantics belong to `smem_wr` |
| 6 ★ | Completion is detected on the LMEM write bus (`VX_mem_unit.sv:170-200`) and pushes the **barrier address only**, attr = `{last_pkt, bar_addr}` | F2's payload has no size; the attr width is what widens |
| 7 ★ | `expect_tx(count)` exists for `barrier` and `gbarrier` (`vx_barrier.h:44-55,84-89`), encoded as `count \| 0x80000000` in rs2 of a CUSTOM0 op; `vx_dxa.h` already calls it per transfer, including `expect_tx(2)` for a multicast pair | F2 is not "add expect_tx" but "count bytes, not transfers" |
| 8 ★ | The predicate is implemented in `VX_bar_unit.sv:104-160` and in `BarrierUnit::event_attach`/`event_release`: `events += size_m1 + 1` on attach, `-= 1` per release, release at `events == 1 && count == 0` | The state machine exists; units and widths change |
| 9 ★ | Barrier state is two stores: `{mask, count, events}` plus a 1-bit phase store; `phase_r` is a registered read at the presented address | A new field is a `BAR_STATEW` widening |
| 10 ★ | `gbar_req_t` is `{id, size_m1, core_id}`; `VX_gbar_unit.sv` keeps `barrier_masks[id][NUM_GCORES]` and releases on `popcount == size_m1`; `VX_bar_unit` hard-assigns `core_id = CORE_ID` ("device-wide") | No scope field; two clusters on the same id share one mask |
| 11 ★ | Integer ALU has no min/max: 14 of 16 four-bit `INST_ALU_*` codes used (0001, 0110 free), sub-decoded by `op[3:2]`; `rs3_data` exists in the execute bundle (used by WGATHER) | F4 reuses `rs3` and the free codes |
| 12 | `VX_alu_unit.sv` is a lane-dispatch/PE-switch wrapper with a fixed result path and no per-op latency table | F4 keeps the existing result path |
| 13 | DSMEM exists in SimX and the kernel API only; `grep -i dsmem hw/rtl` is empty | F3's cooperation benches are SimX-only until DSMEM reaches RTL |
| 14 | TCU covers TF32/FP16/BF16/FP8 and MXFP8/MXBF8/MXFP4 with per-block scales | The *formats* are ahead of H100, which has FP8 but no FP4 or microscaling. The *rate* is not: see [gpu_chip_design](../designs/gpu_chip_design.md) §2. Format support is not proposed here |

Multi-cluster benches use `hw/unittest/t0_cluster/README.md` (Verilator 5.046,
AArch64 host, 257 s to elaborate and emit, then a linked boot check).

---

## 3. F1 — DXA store direction with element-wise reduction

### 3.1 What the Hopper block performs

TMA moves a tile global↔shared from a tensor descriptor; on the shared→global
direction it reduces while writing (add/min/max, bitwise and/or), so a tile
write becomes an accumulate without a return trip through the SM.

### 3.2 What G100 would gain

With row 1, every result that must reach global memory leaves through LSU
stores after sitting in LMEM. Kernels that accumulate tile results — split-K
epilogue, row-sum denominators, scatter-add — pay a read-modify-write loop of
ALU instructions and store traffic per tile on top of the gather that produced
the values. A store direction makes it one descriptor walked by an engine that
already knows the address pattern.

### 3.3 RTL touch points

| File | Change |
|------|--------|
| `hw/rtl/dxa/VX_dxa_pkg.sv` | Direction and reduce-op fields in the descriptor-table `meta` (row 3 gives the space; the `STATIC_ASSERT(DXA_DESC_META_TOTAL_BITS <= $bits(desc_data.meta))` in setup must stay satisfied). Not in the request `meta` word (row 4). |
| `hw/rtl/dxa/VX_dxa_setup.sv` | Decode the fields into `dxa_setup_params_t`; validate with `RUNTIME_ASSERT` in the existing style: reduce is legal only with the store direction, and the direction must reject destination layouts whose inverse walk is not implemented. |
| `hw/rtl/dxa/VX_dxa_smem_wr.sv` | Becomes the drive side for a store: the walk that produces `out_smem_byte_addr` today, consumed in reverse. Row 5 makes this also the place where a store's `cta_mask` meaning is decided — scatter one reduced tile per receiver, or reject. |
| `hw/rtl/dxa/VX_dxa_gmem_req.sv`, or a new sibling | The gmem write issuer: write-request formatting, byte enables, reduced payload. Genuinely new — the existing module tracks in-flight *read* tags and synthesises OOB entries for the drain. |
| `hw/rtl/dxa/VX_dxa_smem_wr.sv` (notify path) | Today the last CL carries `notify_smem_done` in its bus attr so completion is detected from the LMEM write. A store needs the mirror: the last gmem write beat carries the release. |
| `hw/rtl/dxa/VX_dxa_addr_gen.sv` | Reuse the odometer. K-major is rank ≤ 2 by an existing `RUNTIME_ASSERT`; Flat/BlockMajor are permutations from `dxa_tiled_dest_byte()`. Inverting them is shift/mask work of the same shape, but it is the piece that can fail to amortise — see open question 1. |
| `hw/rtl/dxa/VX_dxa_core.sv` | Instantiate the reduce stage between the LMEM read response and the write issuer. No new LMEM port (row 2). |
| `sim/simx/dxa/` | Mirror direction and reduce in the timing model, same change. |
| `sw/kernel/include/vx_dxa.h` | ABI for the new descriptor bits and the store issue form. |

No new `VX_CFG_*` bit: direction and reduce ride in the descriptor, so a build
without DXA is unaffected.

### 3.4 What it would prove

That the descriptor engine is bidirectional and tile accumulation can be
expressed without ALU instructions. The measurable claim is the instruction
count and store traffic of a split-K epilogue, not raw cycles: the win is real
only if the reduce stage is fed from the LMEM DMA read rather than a serialised
loop.

### 3.5 Verification plan

1. **Unit bench** — new `hw/unittest/dxa_store_reduce/`, modelled on the
   existing unit benches: stub global-memory model with a scoreboard, a
   descriptor table preloaded with a case matrix (1-D and 2-D, row-major and
   K-major, one and several receivers), and an expected-value checker. Integer
   add/min/max/and/or bit-exact over random tiles plus boundary patterns
   (all-zero, all-ones, mixed sign). Floating-point reduction is out of scope
   for the first cut; if added it needs a defined reduction order before it can
   be checked bit-exactly.
2. **Model parity** — `tests/regression/dxa_store_reduce/` plus a case in
   `ci/testcases/dxa.yaml` beside `model_parity-copy` and
   `model_parity-copy-mcast`. Exact retired-instruction match; cycles within the
   default tolerance, with bytes-in-flight modelled rather than tolerated.
3. **Perf twin** — a `perf_gate` case on the same kernel. If the twin does not
   move, the feature is not earning its area and should be withdrawn rather
   than tuned.

---

## 4. F2 — Byte-counted completion for the existing event barrier

### 4.1 What the Hopper block performs

An mbarrier arrival can declare an expected transaction size
(`arrive.expect_tx`); producers arrive implicitly by completing transfers,
decrementing the byte counter, and a consumer's `wait` releases only when
thread arrivals and the byte count are both satisfied.

### 4.2 What is actually missing

Rows 6–9 give the mechanism; the gap is granularity. One event equals one
*transfer*, the completion payload carries no size, and the attach amount
arrives in `barrier_t.size_m1` (width `BAR_SIZE_W =
max(NW_WIDTH, NGC_WIDTH, CLOG2(MAX_BAR_EVENTS))`) against an accumulator of
`EVENT_WIDTH = CLOG2(MAX_BAR_EVENTS + 1)`. A consumer must therefore predict
how many transfers a tile takes and keep that prediction in step with tile
size, element size and multicast fan-out. Byte counting removes the
prediction: the producer declares bytes, the completion credits bytes, and one
descriptor shape works at any tile size.

### 4.3 RTL touch points

| File | Change |
|------|--------|
| `hw/rtl/dxa/VX_dxa_smem_wr.sv` | Put the transfer's byte (or beat) count into the completion attribute on the last CL, next to `bar_addr`. The drain already counts words (`wr_done_count`). |
| `DXA_LMEM_ATTR_W` (and `LMEM_DMA_ATTR_W`), `hw/rtl/core/VX_mem_unit.sv` | Widen the attribute so `{last_pkt, bar_addr, tx_bytes}` fits, and extend the `bank_wr_attr` construction at `VX_mem_unit.sv:192`. This is the real cost of F2. |
| `hw/rtl/dxa/VX_dxa_completion.sv` | Push the count with the event instead of the barrier id alone; the multicast FIFO depth argument (`NUM_WARPS` receivers in `NUM_WARPS` cycles) is unchanged. |
| `hw/rtl/core/VX_bar_unit.sv` | A transaction counter beside `events` in `barrier_state_store` (row 9: a `BAR_STATEW` widening), credited from the completion path, with the release predicate extended to `events == 1 && count == 0 && tx == 0`. Under-credit must raise, not wrap. |
| `hw/rtl/VX_gpu_pkg.sv` | `barrier_t` gains the byte-count form; `BAR_STATEW`/`EVENT_WIDTH`/`BAR_SIZE_W` are the widths to revisit. The wait path already distinguishes arrive from wait by `rd != 0` (see the intrinsic's comment), so a new form must not collide with that rule. |
| `sim/simx/barrier_unit.cpp`, `sim/simx/dxa/` | Mirror the counter and the credit in `event_attach`/`event_release`; `event_release` currently asserts `events > 0`, which becomes a two-field check. |
| `sw/kernel/include/vx_barrier.h`, `vx_intrinsics.h` | A byte-counting `expect_tx_bytes(n)`; keep the event-count form, since `vx_dxa.h` depends on it (row 7). |

Alternative for review: carry the byte count in the descriptor and credit from
the DXA setup side instead of widening the attr. Cheaper on the memory bus, but
it puts the credit ahead of the data — the ordering guarantee F2 exists to
provide. The attr is the honest place.

### 4.4 What it would prove

That operand delivery is exact at any tile size: the consumer unblocks on the
last byte of the tile it named, not on a transfer count it had to predict. This
is what makes F1's store path composable with double buffering, and it removes
the tile-shape coupling of `vx_dxa.h`'s one-event-per-transfer pattern.

### 4.5 Verification plan

1. **Unit bench** — `hw/unittest/bar_tx/`, driving `VX_bar_unit` directly with a
   synthetic completion source: inject N bytes over M cycles and assert the wait
   releases on the cycle the counter reaches zero. The important cases are
   negative: one byte short must keep it blocked, an over-credit must raise
   rather than wrap, a thread arrival alone must not release a barrier with a
   pending byte count, and the existing event-count form must behave exactly as
   before (the regression that protects `vx_dxa.h`).
2. **Model parity** — `tests/regression/async_barrier_tx/` (DXA gather →
   byte-counted wait → consume, checksum over the tile) with a case in
   `ci/testcases/dxa.yaml`. Exact instruction match; the cycle model must include
   completion latency, so the case is a real lockstep check.
3. **Race bench** — a variant with deliberately small tiles so an early release
   produces a torn checksum. It must fail under a mutated barrier; keep the
   mutation as a documented negative test, not a build option.

---

## 5. F3 — Cluster-scoped barrier

### 5.1 What the Hopper block performs

`cluster.sync()` synchronises every block of a thread-block cluster, a scope
between the block and the grid, so blocks cooperating through distributed
shared memory can rendezvous without a grid-wide barrier.

### 5.2 What is actually missing

Two of the three scopes exist: `group_barrier` shares one bar slot across CTAs
on a core (bar address `{wid=0, bar_id}`) and is the documented rendezvous that
makes the DXA-multicast `expect_tx` ordering safe; `gbarrier` reaches
`VX_gbar_unit` device-wide (row 10). Missing is the scope between them — cores
within one cluster — and row 10 also means the mask is keyed by barrier id
alone, so two clusters on the same id and `size_m1` can satisfy each other's
barrier. With the mailbox SimX-only (row 13), the alternative in RTL is a
polled global-memory loop.

### 5.3 RTL touch points

| File | Change |
|------|--------|
| `hw/rtl/VX_gpu_pkg.sv` | Add a cluster id (or cluster mask) to `gbar_req_t`; revisit `NGC_WIDTH`, which today sizes both `size_m1` and `core_id` device-wide. |
| `hw/rtl/core/VX_bar_unit.sv` | The hard-assigned `core_id = NGC_WIDTH'(CORE_ID)` ("device-wide") is where the scope is chosen. The soft request already carries `is_global`, so a third class is the smallest encoding change. |
| `hw/rtl/mem/VX_gbar_unit.sv` | Gate the arrival bit by the requested scope rather than writing `barrier_masks[id][core_id]` unconditionally, or instantiate one unit per cluster and reach the device unit hierarchically. Decide by area and by how barrier ids are allocated across scopes. |
| `hw/rtl/mem/VX_gbar_arb.sv`, `hw/rtl/VX_cluster.sv`, `Vortex.sv` | Arbitration and routing between cluster-scope and device-scope requests; the unit is instantiated once in `Vortex.sv` today. |
| `sim/simx/barrier_unit.cpp`, `sim/simx/socket.h` (`global_barrier_arrive`), `sim/simx/cluster.cpp` | Mirror the scope; the cluster model already owns the core set. |
| `sw/kernel/include/vx_barrier.h` | `cluster_barrier` with the same arrive/wait/expect_tx shape as `barrier` and `gbarrier`. |

**Dependency:** a cluster barrier demonstrated in RTL with distributed shared
memory rather than plain global-memory cooperation requires DSMEM in RTL first
(row 13). This proposal does not add it; F3's motivating use case is half-SimX
until that exists.

### 5.4 What it would prove

That synchronisation cost can be scoped to the cooperating set: a cluster
rendezvous does not wait for a slow cluster, and two clusters can reuse a
barrier id without interfering. It gives the gbar path a second, independent
client and produces the straggler number that currently has to be assumed.

### 5.5 Verification plan

1. **Unit bench** — `hw/unittest/gbar_scope/`, driving the bus interface
   directly: two clusters arriving on the same id, one late; assert the
   cluster-scope release happens without the late cluster, the device-scope
   release does not, and an arrival from outside the scope never counts.
2. **Multi-core bench** — a 16-core boot-style check built with the committed
   recipe in `hw/unittest/t0_cluster/README.md` (Verilator 5.046, AArch64 host,
   the `run-t0-cluster` lane configuration), extended with a round of
   cluster-scope and device-scope barriers per core and a per-core result word
   compared over the SBA path.
3. **Model parity** — extend `tests/regression/cta_cluster` into a parity case,
   and keep `async_gbarrier` as the device-scope regression so a scope bug
   cannot be masked by the cluster case passing.
4. **Straggler measurement** — one cluster sleeps for a known number of cycles;
   report device-barrier wait versus cluster-barrier wait. This is the number
   that justifies the scope.

---

## 6. F4 — DPX-style fused ALU ops

### 6.1 What the Hopper block performs

DPX adds fused integer forms — three-input min/max, add-then-clamp,
compare-select chains — that collapse the branchless inner loops of dynamic
programming: Smith-Waterman's max-of-three-plus-score, Floyd-Warshall's
min-of-sum.

### 6.2 What G100 would gain

With row 11, min/max today is SLT plus a CZEQ/CZNE select, and max-of-three is
three compares and two selects before the add. The ALU is the widest replicated
block in the core, so a fused op is cheap against the instructions it removes,
and the two free codes plus `rs3` mean a three-input form needs neither operand
plumbing nor an encoding extension.

### 6.3 RTL touch points

| File | Change |
|------|--------|
| `hw/rtl/VX_gpu_pkg.sv` | The new `INST_ALU_*` codes and their class/`is_signed` decode. The encoding is heavily overlaid (`class = op[3:2]`, `signed = op[0]`, `is_sub = op[1]`, zero-compare = `op[3:1] == 3'b101`), so choosing code and class is the design decision, not an afterthought. |
| `hw/rtl/core/VX_alu_int.sv` | The fused operations as extra cases in the existing result mux: `min3`/`max3` over signed/unsigned, `add`+`min`/`max` with clamp, and a 3-way select reading `rs3_data`. Timing stays on the existing single-result path (row 12). |
| `hw/rtl/core/VX_decode.sv`, `hw/rtl/core/VX_uop_packld.sv` | Map the encoding to the ALU op. If a form needs a third source register as an *immediate* operand, the decoder is the file that changes — the execute bundle already carries `rs3_data`. |
| `sim/simx/alu_unit.cpp` | Same semantics at the same latency, same change. |
| `sw/kernel/include/vx_intrinsics.h` | Intrinsics so kernels do not hand-write the asm. |
| `hw/unittest/Makefile`, `ci/testcases/unittest.yaml` | A lane that *executes* the new bench, not one that only builds it. |

Gate the ISA surface behind a `VX_CFG_EXT_DPX_ENABLE`-style option if the
opcode space stays opt-in like the other extensions; the ALU logic itself is
always present.

### 6.4 What it would prove

That the integer ALU has headroom and a small fused-op set moves a real DP
kernel's instruction count. The claim is per-cell instruction count on
Smith-Waterman and Floyd-Warshall against a scalar reference, plus the ALU
utilisation change — not a synthetic microbenchmark.

### 6.5 Verification plan

1. **Unit bench** — `hw/unittest/dpx_alu/`, exhaustive over small domains (every
   3-input combination for 8-bit signed/unsigned inputs) plus boundary vectors
   for the full 32-bit range (`INT_MIN`, `INT_MAX`, 0, −1, clamp edges), in the
   style of the existing `amo_unit` and FPU benches. For a fused op the
   exhaustive small-domain sweep is stronger than random full-width vectors,
   because the corner is in the comparison, not the adder.
2. **Model parity** — `tests/regression/dpx_dp/`: a small Smith-Waterman
   alignment and a Floyd-Warshall pass over a fixed matrix, checked against a
   scalar result computed in the same kernel. Exact instruction match is
   automatic (same binary), so the case's real job is keeping SimX and RTL ALU
   semantics identical.
3. **Perf twin** — `perf_gate` case on the same kernel with the instruction
   count reported. The cheapest of the four to justify, so it should carry the
   clearest number.

---

## 7. Sequencing

1. **F4 first.** Isolated, additive, exhaustively verifiable, and it exercises
   the ALU decode path F2's new barrier form will also touch.
2. **F2 second.** A payload widening plus one counter — the cheapest way to stop
   `vx_dxa.h` encoding tile shapes into a transfer count.
3. **F1 third.** The largest piece. It should not start until F2 has landed,
   because a store path without exact visibility reintroduces the prediction F2
   removes.
4. **F3 last.** Its cost/benefit depends on a decision this document does not
   make: whether DSMEM reaches RTL. If it does not, F3 remains a scope
   refinement whose main value is the straggler measurement.

Each step lands RTL, SimX and the parity case together. A step that cannot
produce its parity case is not ready to land.

---

## 8. Non-goals

- **TMA descriptor delivery through LMEM.** G100 passes descriptors through the
  DXA descriptor table plus the request operand; moving them into LMEM is a
  second feature with its own coherence question.
- **Warp specialisation and a producer/consumer compiler.** The primitives are
  only useful if kernels can express producer/consumer structure, but that is a
  programming-model change.
- **Transformer Engine software (FP8 scaling policy, dynamic recast).** The TCU
  already has the FP8 and microscaling data paths; what is missing is the
  kernel-library layer. Having the narrower formats is not the same as having
  the throughput: the tensor ceiling at the widest warp is 262 TFLOPS against
  H100's 989 dense FP16, and no measured run reaches the ceiling because
  operand fetch blocks it ([gpu_chip_design](../designs/gpu_chip_design.md)
  §2.1).
- **MIG, confidential computing, in-network reduction.** System features; G100
  has no partitioning or fabric to hang them on.
- **New swizzle or interleave modes.** Those fields exist in the descriptor meta
  and nothing decodes them (row 3). Filling them in is a separate proposal with
  a SimX-side writer to match; F1 only reuses the reserved space.

---

## 9. Open questions

1. **Inverting the destination walk for stores.** Flat and BlockMajor are
   permutations produced by `dxa_tiled_dest_byte()`; K-major is rank ≤ 2 by an
   existing assertion. Can each be inverted with the same shift/mask arithmetic
   the forward walk uses, or must the store direction restrict itself to
   row-major? Answer before committing to F1's descriptor ABI.
2. **Store + multicast.** Does `cta_mask` on a store mean "reduce once and
   scatter the result to every receiver", or "gather each receiver's
   contribution and reduce across the cluster"? The former is cheap; the latter
   is a cross-core reduction and needs DSMEM in RTL.
3. **Where the byte count lives.** On the completion attribute (honest ordering,
   wider LMEM DMA attr) or in the descriptor (cheap, credits ahead of data). F2
   picks the attribute; review should confirm the attr width is acceptable in
   the LMEM DMA path.
4. **Barrier encoding budget.** `vx_barrier_expect_tx` already distinguishes
   arrive from wait by `rd != 0` and marks itself with bit 31 of rs2. F2 adds a
   form and F3 adds a scope; do those fit the same instruction, or does the
   barrier opcode need a second encoding before either lands?
5. **ALU opcode space.** Two of sixteen four-bit codes are free, and the
   encoding is sub-decoded by class. Is a fused set expressible in those two
   codes, or does it need a wider `INST_ALU_BITS` — which would touch every
   decode site and the SimX model at once?
