# G100 / Hopper Parity — Candidate Features for the SM and the System Boundary

**Status:** Proposal — no RTL, SimX or ISA change is made by this document.
Every SM-level touch point below was opened and read, not inferred from a grep.
The system-level features (F5–F7) have no counterpart block in the tree: their
rows record an absence and name the block that must be bought or designed.
**Scope, SM level:** `hw/rtl/dxa/`, `hw/rtl/core/VX_bar_unit.sv`,
`hw/rtl/mem/VX_gbar_unit.sv`, `hw/rtl/core/VX_alu_int.sv`,
`sim/simx/dxa/`, `sim/simx/barrier_unit.cpp`, `sim/simx/alu_unit.cpp`,
`sw/kernel/include/{vx_dxa.h,vx_barrier.h,vx_intrinsics.h}`,
`hw/unittest/`, `ci/testcases/{dxa,model_parity,unittest}.yaml`
**Scope, system level:** `hw/rtl/VX_cluster.sv` (L2 instantiation),
`hw/rtl/cache/`, `hw/rtl/libs/VX_mem_bank_adapter.sv`,
`hw/rtl/{libs,mem}/*_to_axi.sv`, `VX_config.toml`, `third_party/ramulator/`,
`sim/simx/mem/`, [vortex_gem5_integration](../designs/vortex_gem5_integration.md),
[gpu_chip_design](../designs/gpu_chip_design.md) §§2–3, 7 and 11,
[g100_production_baseline](g100_production_baseline.md) §7,
[g100_t0_interface_contract](g100_t0_interface_contract.md) §§5, 11
**Baseline:** read from the tree; nothing was measured for this document.
**Related:** [grxgpu_tensor_engine.md](grxgpu_tensor_engine.md) (DXA operand
delivery, DSMEM B-tile sharing, §11 order of levers),
[pta_chiplet_host_path.md](pta_chiplet_host_path.md) (die-to-die link)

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

The four features above are SM-local. They do not change the comparison that
matters most: the filed GEMM runs 38.9 GFLOPS against H100's 989 TFLOPS, and
that gap is operand delivery first, memory bandwidth second, datapath width
third ([gpu_chip_design](../designs/gpu_chip_design.md) §2.1). Hopper's other
advertised features are not SM blocks at all — they are the memory, link and
host boundary. This revision adds that boundary as three more candidates.

| # | Feature | New RTL | Risk | Depends on | Order |
|---|---------|---------|------|------------|-------|
| F5 | Device memory: DRAM-class controller first, HBM3e second | a controller design plus PHY hard IP | high (IP, package, PDK) | F6 or a host path to load data | B2 |
| F6 | Host and chip-to-chip link (PCIe/CXL first, NVLink-class second) | bridge RTL plus PHY hard IP | high (IP, protocol) | — | B3 |
| F7 | Operand delivery for the tensor path | L2 port count and TCU feed buffers | medium (measured, but no RTL yet) | — | B1 |

F5–F7 differ from F1–F4 in three ways, and the plan must say so plainly. They
have no existing block to narrow; they need hard IP that is bought, not
written; and they cannot be verified by `model_parity` alone, because no model
of the IP exists in the tree. Each one therefore starts with a decision and a
supplier quote, not with a commit.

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
| 14 | TCU covers TF32/FP16/BF16/FP8 and MXFP8/MXBF8/MXFP4 with per-block scales | The *formats* are ahead of H100, which has FP8 but no FP4 or microscaling; the *rate* is not ([gpu_chip_design](../designs/gpu_chip_design.md) §2) |
| 15 | The only memory-side RTL is `VX_mem_bank_adapter.sv` — word→byte address mapping, bank select with optional interleave, a read-tag buffer and a port-to-bank crossbar — plus the `*_to_axi.sv` bridges | It routes and re-tags. It has no command scheduler, no row or bank state, no refresh and no ECC. F5 is a controller design, not a wrapper |
| 16 | The shared L2 is real RTL: `VX_cache_wrap` instantiated in `VX_cluster.sv` as `l2cache`, sized by `VX_CFG_L2_SIZE`, with `VX_CFG_L2_MEM_PORTS` and `VX_CFG_L2_NUM_BANKS` | A last-level cache exists and its capacity and port count are config values. Capacity is the one H100 table row G100 can change without new logic — at SRAM area cost |
| 17 | `VX_CFG_L2_ENABLE = false` in `VX_config.toml`; the 8×16 builds enable it at 8 MB | Any bandwidth claim must state which build it came from, because the default build has no L2 |
| 18 | T0 has no DRAM, HBM, L2, IOMMU or hardware coherency: a 256 KB test SRAM at `0x8000_0000`, reached over JTAG, and no PCIe/DDR/HBM/NVLink pins | F5 and F6 cannot be demonstrated on the T0 die at all |
| 19 | [gpu_chip_design](../designs/gpu_chip_design.md) §2 and §7 carry HBM3e 128 GB at ~6.4 TB/s and 18 × ~1.8 TB/s NVLink as *targets*; the [product brief](../grxgpu_g100_product_brief.md) row G100-E06 says HBM3e is not established for the candidate; the [G0 record](../grxgpu_g100_g0_authorization.md) authorizes neither | F5 and F6 are proposals to create the capability, not descriptions of one. No document may quote 128 GB or 6.4 TB/s as a G100 property |
| 20 | `third_party/ramulator/` is vendored, carries LPDDR5, HBM2 and HBM3 models, and built at the discovery pin — `libramulator.so` is in the build record of `docs/evidence/g100-discovery-2026-10-13/` | SimX already links it. `sim/common/dram_sim.cpp` builds an HBM2 system (8 Gb, 2 Gbps, FR-FCFS, all-bank refresh) and `sim/simx/mem/memory.cpp` returns every response from that model. The standard is hard-coded; the RTL has no counterpart |
| 21 | [vortex_gem5_integration](../designs/vortex_gem5_integration.md) exposes a BAR window onto in-process `simx::RAM`; `pin_size` defaults to 0, and backing VRAM through gem5 `SimpleMemory` is listed there as not built | The host sees device memory as a plain RAM array. The 4 GB figure is a host-runtime setting, not a device property |
| 22 | The filed 32-thread GEMM keeps 84.0 of 1,024 FLOP/cycle (8.2%) and stalls on the B tile in 100% of fired WGMMA groups | F7's target is the feed, not the FEDP datapath; the datapath is not the constraint at either geometry |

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

## 7. F5 — Device memory: HBM3e, and a DRAM-class path first

### 7.1 What the Hopper block performs

H100 carries 80 GB of HBM3 at 3.35 TB/s, reached through on-die memory
controllers and stacked DRAM on the package. The bandwidth is the point: the
tensor units are fed from it, and the capacity sets which model fits.

### 7.2 What G100 has, and what it does not

Row 16 gives a real L2. Row 15 gives a bank adapter and an AXI bridge. In the
RTL, nothing reads a DRAM command truth table. There is no row buffer, no bank group, no
refresh timer, no write-leveling, no ECC on the memory path, and no PHY,
package or pin-out (row 18). The 128 GB figure in the architecture document is
a target for a die that does not exist, at a node the tapeout line does not
have.

### 7.3 Two paths, and why the order is forced

**Path A — the architecture table's HBM3e target of 128 GB at ~6.4 TB/s.**
Needs an advanced node, a silicon interposer, 6–8 stacks and their PHYs, plus a
package team. It is the row that would put G100 ahead of H100 on capacity, and
the row furthest from anything the project can build or check today.

**Path B — one DRAM-class channel on the tapeout die.** A DDR4 or LPDDR4/5
controller and PHY, one or two channels, a few GB. Far below H100, and the
first configuration that can boot a real kernel from real memory instead of a
256 KB SRAM. [g100_production_baseline](g100_production_baseline.md) §7 row P08
already names this as the open gap; this section is how it closes.

Take Path B first. It produces the controller, the address map, the ECC and the
software path that Path A reuses, and it can fail cheaply. Path A without Path
B is a datasheet entry.

### 7.4 Touch points

| File or block | Change |
|---------------|--------|
| new `hw/rtl/mem/VX_dram_ctrl.sv` | Command scheduler, bank/row state, refresh, ECC generate/check, write buffering. Genuinely new logic, the largest single block in this document |
| `hw/rtl/libs/VX_mem_bank_adapter.sv` | It maps word to byte addresses, selects a bank, re-tags reads and crossbars port to bank. It becomes the client of a real bank/rank/bank-group decode, not the owner of it |
| `hw/rtl/{libs,mem}/*_to_axi.sv` | The AXI seam stays; the controller sits behind it, so the core-side buses do not change |
| `hw/rtl/VX_gpu_pkg.sv` | Physical address map: where DRAM sits relative to the L2 and the test SRAM, and the interleave granularity |
| `VX_config.toml` | A `VX_CFG_MEM_TYPE`-style option, so a build without a controller still elaborates. The T0 configuration must keep working |
| `sim/simx/mem/`, `sim/common/dram_sim.cpp` | The timing model exists and is already in the response path. What is missing is a selectable standard: the HBM2 preset sits in the constructor, so no case can state a different part |
| `third_party/ramulator/` | Row 20: the models and the link into SimX exist. Making the standard a config value, and adding an LPDDR5 or HBM3 preset beside the HBM2 one, is the work |
| PHY, package, pin list | Not in the tree and not writable here. Supplier IP, a package substrate and a pin-out decision |

### 7.5 What it would prove

That the RTL path to device memory carries a stream at the rate its controller
and its DRAM standard allow, and that the design can hold a working set larger
than its SRAM. The simulator already models that timing (row 20), so the claim
here is about the RTL and the controller. The measurable claims are achieved
GB/s at a stated standard, and time-to-solution for a GEMM whose operands do
not fit in L2. A capacity number is not a result; a measured stream rate on a
known configuration is.

### 7.6 Verification plan

1. **Model case** — a copy and a stream kernel in SimX, with the DRAM standard
   named and the rate computed from beats and cycles rather than taken from a
   datasheet. The model already has HBM2 timing, so this case reports what that
   model reaches; it does not prove the RTL path.
2. **Controller bench** — `hw/unittest/dram_ctrl/`: a DRAM behaviour model
   behind the controller, a protocol checker on the command bus, and cases for
   refresh collision, bank conflict, ECC single-bit correct and double-bit
   detect, and write-after-read to the same row. The tree holds one such model,
   ramulator's `ddr4_model.svp` under
   `third_party/ramulator/verilog_verification/`, driven from a ModelSim flow.
   It holds no HBM3 or LPDDR5 Verilog model, so the bench pins either the part
   the tree can model or a model it does not have.
3. **FPGA path** — the architecture document's §8.1 names the U55C board's HBM
   and high-speed transceivers as the prototype stand-in for the missing link
   and memory PHYs ([gpu_chip_design](../designs/gpu_chip_design.md) §8.1).
   Running the L2 and the DXA against that HBM is the only route to a real
   memory system before tapeout.

Silicon correlation is out of reach until a PHY and a board exist. Say so in
any result that quotes a bandwidth figure.

---

## 8. F6 — Host and chip-to-chip link

### 8.1 What the Hopper block performs

H100 has PCIe 5.0 x16 to the host and 18 NVLink 4 links at 900 GB/s aggregate
to other GPUs, with peer-to-peer copies, atomics and multicast across them.

### 8.2 What G100 has

No link, no PHY, no pins (row 18). The host path today is JTAG and the SBA; the
simulator exposes a BAR window onto in-process RAM, with `pin_size` off by
default (row 21). The architecture document agrees:
its §8.1 states that the NVLink transport and PHY RTL are not in the tree, and
describes the link layer and memory-side adapter as the design to write
([gpu_chip_design](../designs/gpu_chip_design.md) §8.1). So the 18 × ~1.8 TB/s
row is a target, and the widest honest statement about it is equality with
B200's 1.8 TB/s, not existence.

### 8.3 Three link classes, in cost order

| Class | Purpose | Cost |
|-------|---------|------|
| PCIe 5.0/6.0 x16 controller + PHY | Card attach, kernel load, host copies. Required for any sellable part, not only for scale-out | Standard IP from a foundry or interface vendor; a known integration, still months of work |
| CXL or a private D2D link | Chiplet attach, PTA weight streaming, peer memory | A D2D PHY at modest per-lane rate; [pta_chiplet_host_path](pta_chiplet_host_path.md) already prices about 64 GB/s per link |
| NVLink-class bandwidth (1.8 TB/s target) | Multi-GPU scale-out at Hopper's rate | A custom PHY at 100+ Gb/s per lane. Beyond the current supplier path; not a v1 feature |

The useful insight is that the *software* contract of NVLink — peer copies,
multicast, device-side atomics — can be modelled and shipped over PCIe/CXL
first. Bandwidth parity comes later, if ever. "NVLink-style" must therefore be
defined as a contract, not a number, or the claim is empty.

### 8.4 Touch points

| File or block | Change |
|---------------|--------|
| `hw/rtl/Vortex_axi.sv`, new link bridge | The existing seam is an AXI master per bank, one by default. The bridge sits on that master side, so the core side does not change, and it adds the completer role the seam does not have |
| `hw/rtl/VX_gpu_pkg.sv` | Peer address window and the aperture decode; a second device must be addressable without aliasing local DRAM |
| `sim/simx/processor_impl.h`, `sim/simx/mem/` | Each Processor attaches one `RAM` and one memory model. A peer needs a second Processor and an address path between the two; neither exists |
| [vortex_gem5_integration](../designs/vortex_gem5_integration.md) | The existing BAR window becomes a two-device window; host↔VRAM today is in-process RAM with no coherency |
| `sw/runtime/` | New API: no peer copy, peer write or device fence exists today. `mmio_fence()` orders host MMIO writes only |
| PHY and connector | Supplier IP and board work |

### 8.5 What it would prove

That a kernel can move data between devices without a host bounce buffer, at a
measured rate over a defined link. The claim is GB/s over the modelled or
built link and the latency of a peer fence — not a comparison to NVLink until a
link with comparable per-lane rate exists.

### 8.6 Verification plan

1. **Two-device model case** — a kernel that splits a matrix across two devices,
   exchanges the boundary panels, and checks the product against a
   single-device reference. Model parity on the same kernel in RTLSim.
2. **Ordering bench** — `hw/unittest/link_order/`: a store followed by a peer
   fence followed by a load must observe the store. Run the negative form with
   the fence removed; it must fail, and stay in the suite as that negative test.
3. **Bandwidth case** — beats and cycles reported as GB/s at a stated
   configuration. Two devices in one simulator are not silicon; label the result
   accordingly.

---

## 9. F7 — Operand delivery for the tensor path

### 9.1 What Hopper does that G100 does not

Hopper's tensor path is fed by TMA and a dedicated shared-memory to tensor-core
route, so an operand tile arrives without passing through the load/store pipe
as a stream of per-thread accesses. G100 fetches A and B through one DXA
pipeline and hands them to the TCU from LMEM.

### 9.2 What is measured

The filed 32-thread run keeps 84.0 of a 1,024 FLOP/cycle ceiling — 8.2% — and
every fired WGMMA group waits on the B tile (`b_only` 100%). At that geometry
the mix is 55% TCU, 29% ALU setup, 14% DXA, 1% LSU, and `scrb` is 0%
([t32-sgemm](../evidence/g100-8x16-t32-sgemm-512-2026-12-10/run-record.md),
[t32-core](../evidence/g100-8x16-t32-core-512-2026-12-10/run-record.md)). The
`b_only` holds are 0.1% of the run, so the loss sits around the unit, not in it.
It is setup instructions, one port, and tile shape.

### 9.3 The three feed levers

[grxgpu_tensor_engine](grxgpu_tensor_engine.md) §11 orders these against the
same measurements. This section is the RTL view, in the same order.

| Lever | What changes | Why it is next |
|-------|--------------|----------------|
| Self-pipelining FSM | Setup uops leave the instruction stream; the engine walks the tile itself | The 29% ALU share is overhead in the mix |
| Second B port | A second read port at the DXA and a TCU feed buffer wide enough to use it | The B tile is twice A's and arrives on one port |
| Size-symmetric tiles | The descriptor makes A and B the same byte size, so the `b_only` class stops existing | A descriptor and kernel check, not new logic |

The FEDP rate does not change; the feed comes up to it. The 4× datapath
widening that would reach H100's 989 TFLOPS is lever 5 of that table, and it is
a silicon decision, not this proposal's.

**The port question comes before the port work.** Experiments 3 and 4 there set
`L2_NUM_REQS` to 4 and to 16 and both crashed. The toml shows why the value is
not free; each line below is one key in `VX_config.toml`:

- `VX_CFG_L2_NUM_BANKS = pow(2, clog2(min(L2_NUM_REQS, 16)))` — the request
  count sets the bank count, and stops raising it at 16.
- `VX_CFG_AMO_RS_SIZE = max(NUM_WARPS, up(NUM_CORES × NUM_WARPS / L2_NUM_BANKS))`
  — the reservation size divides by that bank count, so it moves with it.
- `VX_CFG_L2_MEM_PORTS = min(L2_NUM_BANKS, PLATFORM_MEMORY_NUM_BANKS)`, and
  `VX_CFG_PLATFORM_MEMORY_NUM_BANKS` is 2. The memory side of the L2 cannot
  pass two ports however high the request count goes.

So the chain is request count → bank count → AMO reservation size and memory
port count. The three are not independent knobs: `L2_NUM_BANKS` comes from the
request count, and `AMO_RS_SIZE` comes from `L2_NUM_BANKS`, not from the
request count.

Only one of the three is SimX-only. `VX_CFG_L2_NUM_BANKS` and
`VX_CFG_L2_MEM_PORTS` are generated into the RTL header as well as the
simulator's, and the platform cap of 2 shapes real RTL ports, so neither is a
simulator question. The request-count override is the exception: no RTL file
reads it, and the two sides get their count from different places.

**Simulator side.** `VX_CFG_L2_NUM_REQS` has no default in the toml; it is an
override only, listed under `[[param]]`. SimX gives it a value in
`sim/simx/constants.h` (`NUM_SOCKETS × L1_MEM_PORTS`), and the simulator feeds it
to the generated `VX_CFG_L2_NUM_BANKS` and `VX_CFG_AMO_RS_SIZE`, and to
`kDxaMemPorts = min(VX_CFG_NUM_DXA_CORES, VX_CFG_L2_NUM_REQS)` in
`sim/simx/dxa/dxa_core.cpp`. Experiments 3 and 4 set that override, and the
simulator failed at initialisation. So a modelled port count needs a simulator
fix first: derive the request count as the RTL does, or give the override one
consistent value, instead of one number reaching the bank count, the AMO queue
and the DXA ports at once.

**RTL side.** The override plays no part here. `VX_gpu_pkg.sv` computes its own
`L2_NUM_REQS`, so the bank count and the AMO reservation size follow from that
local value inside the package, and the DXA reaches the L2 through
`DXA_L2_GMEM_PORTS = MIN(NUM_DXA_CORES, L2_SOCKET_REQS)` behind one round-robin
arbiter. A wider L2 gives it no second port, and the memory side stays capped at
`VX_CFG_PLATFORM_MEMORY_NUM_BANKS`, which is 2. A second RTL port is therefore
new logic plus a platform port decision, and no simulator value gates it.

So the lever has three steps, and only the third waits for the first: add the
DXA read port in RTL; widen the TCU feed buffer; fix the simulator's request
count so the model can express the same port count. The RTL work can start
today. The parity case in §9.6 needs both sides, so it runs when the third step
lands — not before.

### 9.4 Touch points

| File | Change |
|------|--------|
| `sw/kernel/include/vx_dxa.h`, `vx_tensor.h` | Symmetric tile shapes; the descriptor pair is already fused (Phase 1) |
| `hw/rtl/dxa/VX_dxa_setup.sv`, `VX_dxa_addr_gen.sv` | Validity rule for a symmetric pair; one walk, not two |
| `hw/rtl/tcu/VX_tcu_abuf.sv`, `VX_tcu_bbuf.sv`, `VX_tcu_unit.sv` | The A and B buffers are separate modules already; the change is depth and a second fill port, tagged so A and B do not serialise |
| `VX_config.toml`, `hw/rtl/VX_gpu_pkg.sv` | `VX_CFG_L2_NUM_BANKS` derives from the request count and `VX_CFG_AMO_RS_SIZE` from the bank count. That coupling is a SimX-side fix, so it does not change this file (§9.3) |
| `hw/rtl/dxa/` read issue | `DXA_L2_GMEM_PORTS` is a `MIN()` behind one arbiter. A second read port is new logic here, not a larger L2 request count (§9.3) |
| `sim/simx/tcu/`, `sim/simx/dxa/` | Same port count and buffer depth in the timing model, or the parity case is measuring the model, not the design |

### 9.5 What it would prove

That the chip's measured FLOP/cycle moves toward its own ceiling without a new
datapath. The claim is FLOP/cycle on the same filed 512³ kernel and the same
binary, before and after, with the 32-thread configuration stated. Nothing else
counts: a gate that stops firing is not a speedup.

### 9.6 Verification plan

1. **Same-case comparison** — rerun `tests/regression/sgemm_tcu_wg_dxa` at the
   filed configuration, file the log under `docs/evidence/`, and quote
   FLOP/cycle and cycles. Keep the old log so the delta is checkable.
2. **Model parity** — the same kernel on RTLSim; exact instruction match, cycles
   within tolerance.
3. **Perf gate** — a `perf_gate` case so a later change cannot quietly undo the
   feed improvement.

---

## 10. Sequencing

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

The system track runs beside it, in its own order, because its steps depend on
suppliers rather than on each other:

| # | Step | Why here | Gate to pass before the next |
|---|------|----------|-------------------------------|
| B1 | F7 operand delivery | Costs no IP, and it is the measured gap | Filed rerun with a stated FLOP/cycle delta. The symmetric-tile and FSM parts can land alone; the RTL port can start at once, but its parity case waits on the SimX request-count fix (§9.3) |
| B2 | F5 Path B: one DRAM-class channel | Makes the memory path real and makes B1's gain meaningful at scale | Controller bench passes; a stream rate is reported |
| B3 | F6 PCIe/CXL host and D2D link | Every sellable part needs a host path; the D2D form also serves the PTA chiplet | Two-device model case passes with the fence bench |
| B4 | F5 Path A: HBM3e | Needs the node, interposer and package that B2 buys time to select | Supplier IP, package and PDK evidence |
| B5 | NVLink-class bandwidth | Only after a custom PHY path exists | A per-lane rate comparable to Hopper's |

B1 and B2 are the only system steps that can be completed inside this tree.
B3 needs IP; B4 and B5 need a package team and a foundry relationship. State
the step, not the product, in every plan and every document that cites this one.

---

## 11. Non-goals

- **TMA descriptor delivery through LMEM.** G100 passes descriptors through the
  DXA descriptor table plus the request operand; moving them into LMEM is a
  second feature with its own coherence question.
- **Warp specialisation and a producer/consumer compiler.** The primitives are
  only useful if kernels can express producer/consumer structure, but that is a
  programming-model change.
- **Transformer Engine software (FP8 scaling policy, dynamic recast).** The TCU
  already has the FP8 and microscaling data paths; what is missing is the
  kernel-library layer. The formats are not the throughput: the widest-warp
  ceiling is 262 TFLOPS against H100's 989 dense FP16, and operand fetch keeps
  every measured run below it ([gpu_chip_design](../designs/gpu_chip_design.md)
  §2.1).
- **MIG, confidential computing, in-network reduction.** System features; G100
  has no partitioning or fabric to hang them on.
- **New swizzle or interleave modes.** Those fields exist in the descriptor meta
  and nothing decodes them (row 3). Filling them in is a separate proposal with
  a SimX-side writer to match; F1 only reuses the reserved space.
- **Choosing a memory vendor or a PHY.** F5 names the blocks and the order; it
  does not name a supplier, a part number or a price. Those are procurement
  decisions with their own evidence.
- **A package or interposer decision.** HBM3e forces a silicon interposer and a
  stack count; both are package-team work. F5 Path A cannot start without it.
- **A multi-GPU switch or fabric.** F6 gives two devices a link and a fence. It
  does not build a switch, a routing layer or NVSwitch-equivalent hardware.
- **Remote direct memory access and in-network reduction.** Both need a fabric
  that does not exist here; they are listed with MIG in the Hopper feature set
  that G100 does not pursue.
- **Quoting a bandwidth or TFLOPS figure as a G100 property.** Every number in
  F5 and F6 is a target or a model result. A measured rate at a stated
  configuration is the only form either feature may report.

---

## 12. Open questions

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
6. **Which memory generation fits the first silicon.** F5 Path B assumes a
   DDR4 or LPDDR4/5 channel on the tapeout package. Does the package and the
   400–800 MHz clock plan support it, and does the pin budget exist on the QFN
   assumed in [g100_production_baseline](g100_production_baseline.md) §7 row
   P11? Answer before a controller is designed.
7. **Where coherency ends.** The L2 is a write-back cache in some
   configurations (row 17). A peer write through a link must either probe it or
   bypass it. Probing is more hardware; bypassing costs bandwidth. F6 needs one
   answer before its fence semantics can be specified.
8. **What "NVLink-style" means as an acceptance criterion.** Bandwidth parity is
   a custom-PHY programme. If the criterion is the software contract — peer
   copy, multicast, device-side atomics, a fence — then PCIe/CXL can carry it and
   the feature is reachable. The two readings differ by years, so the sponsor
   must pick one.
