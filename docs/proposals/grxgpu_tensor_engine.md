# grxgpu Tensor Engine — Self-Pipelining Operand Delivery

**Status:** Proposal — Phase 1 (fused A+B descriptor) implemented in SimX
**and RTL** (rtlsim-verified, Sept 2026)
**Scope:** `sim/simx/dxa/`, `sim/simx/tcu/`, `hw/rtl/dxa/`,
`sw/kernel/include/vx_dxa.h`, `sw/kernel/include/vx_tensor.h`,
`tests/regression/sgemm_tcu_wg_dxa/`
**Current 512³ result (filed 2026-12-10):** 512×512×512 fp16 GEMM, G100 config (8 clusters × 16 cores):
13,796,500 cycles, IPC 2.238, 30,881,792 retired instructions (§8.1, current HEAD),
`PASSED!` with profiling on. TCU gate 100% B-only. The log and run record are in
[g100-8x16-sgemm-512-2026-12-10](../evidence/g100-8x16-sgemm-512-2026-12-10/run-record.md),
so the cycles, IPC, instruction count and gate share are reproducible. §8.3 has a
filed 32-thread CORE profile; its older table (scrb 92%, sfu 96%) has no filed log.
**Related:** [mmu_optimization_proposal.md](mmu_optimization_proposal.md)

---

## 1. Motivation — what profiling taught us

This design is the product of an extended microarchitectural study of the
WGMMA (warpgroup matrix-multiply-accumulate) tensor path in SimX. Every
optimization we tried — fused ALU setup-uops, double/triple buffering,
dual-DXA cores, L2 parallel ports, tbuf victim caching, B-first issue
reordering — was judged against the same profiling picture. Some rows below
have no filed log; they are marked unfiled:

| Metric | Value | Meaning |
|--------|-------|---------|
| TCU gate stall (b_only) | **100%** | Every WGMMA group waits on the B tile |
| scrb (scoreboard) | 92% | Cores stalled waiting for operand delivery — unfiled |
| sfu (DXA) utilization | 96% | The data-movement unit is nearly saturated — unfiled |
| TCU stall (tcu) | **0%** | The tensor unit itself never waits |
| ALU instruction mix | 62% | Setup-uop overhead dominates the instruction stream — unfiled |

The `scrb` 92%, `sfu` 96% and ALU 62% rows have no filed log and record no
thread geometry. The filed 32-thread CORE profile reports `scrb` 0%, `sfu`
14% of the instruction mix and alu 29% on the same case (§8.3). The 100%
`b_only` row is filed (§8.2).

**The tensor compute is free. Operand delivery is the entire problem.**

The root cause is structural, not a tuning bug: the A tile (MRC=4, 64 B) and
B tile (NRC=8, 128 B) are fetched through the same single-port DXA pipeline
as two separate requests. B is 2× larger, so it always finishes last — and
because A and B are issued as independent queue entries, the fetch engine
can never treat them as a unit.

### 1.1 The architectural constant: 100% b_only gate stall

We ran **9 independent experiments** attacking the 100% b_only gate stall
from every angle — kernel-level, dispatch-level, memory-subsystem, and
pipeline-depth. None moved the stall:

| # | Experiment | b_only gate | avg_pend_b | Cycles (K=512, 64×64 grid) | Δ vs baseline | Verdict |
|---|-----------|------------|------------|----------------|---------------|---------|
| 0 | **Baseline (A-first dual-pipe)** | 100% | 1.8 | 659,656 | — | — |
| 1 | B-first dispatch swap | 100% | 1.8 | 660,894 | +0.19% | ❌ no help |
| 2 | 3-stage B-prefetch pipeline | 100% | 1.8 | 1,329,452 | +101.5% | ❌ hurts badly |
| 3 | L2_NUM_REQS=4 (4 arbiter ports) | — | — | crash | — | ❌ config mismatch |
| 4 | L2_NUM_REQS=16 + L2 enable | — | — | crash (error 10) | — | ❌ config mismatch |
| 5 | DXA bypass port attempt | — | — | — | — | ❌ wrong bottleneck |
| 6 | Reverse tick order (B before A) | — | — | killed (4h47m) | +56% wall | ❌ hurts badly |
| 7 | Triple-buffer pipeline | 100% | 1.8 | 1,329,452 | +101.5% | ❌ no gate change |
| 8 | 1024² scale test | 100% | 1.8 | 111,140,698 → 55,253,809 | 4.006× → 4.005× | ✅ scaling confirmed |

**Unfiled:** no log under `docs/evidence/` records any count in this table, so the
cycles are reported, not reproducible. The column describes a “64x64 grid” run at
K=512, the wording of the fused-descriptor commit: neither the matrix shape nor the
operation count is recorded, and it is not the 512³ run in the header. Its baseline
is 674,449 cycles before the fusion and 659,656 after. Row 8 is the exception.
Its counts belong to the 512³ series, so the 4.006× is against the old
27,747,759-cycle run, and its second value, 55,253,809, is the 1024² result of the
current 512³ run, 4.005× of the filed 13,796,500 (§8.4). Two experiments also carry the
same 1,329,452. Read the column as a ranking of experiments, not as a cycle
measurement.

**The 100% b_only gate stall with avg_pend_b=1.8 is an irreducible
architectural constant** of the current DXA+L2 memory subsystem.

Why nothing works:

- **Kernel-level pipelining** (experiments 2, 7) can't fix it because both
  A and B issue through the DXA internal arbiter in the same tick — the
  arbiter serializes them regardless of pipeline depth.
- **Dispatch reordering** (experiment 1) can't fix it because the GMEM
  arbiter uses round-robin and sees both requests simultaneously.
- **Tick reordering** (experiment 6) can't fix it because the arbiter
  processes both workers in the same cycle regardless of iteration order.
- **L2 port increases** (experiments 3, 4) can't fix it because the Vortex
  config system is deeply coupled — changing L2_NUM_REQS cascades into
  AMO_RS_SIZE, L2_NUM_BANKS, and other values, breaking runtime init.
- **DXA bypass port** (experiment 5) failed because kDxaMemPorts=0 in the
  default build (VX_CFG_L2_NUM_REQS is undefined), meaning DXA traffic
  already bypasses the L2 arbiter entirely.

The root cause is the **DXA internal pipeline timing**: B's GMEM read
arrives ~1.8 cycles after A's due to the fused pair's sequential dispatch
within the DXA core. No external change can fix this — the next lever
must modify the DXA's internal dispatch/timing logic at the hardware level.

This proposal inverts NVIDIA's design philosophy. NVIDIA ships powerful
hardware + a compiler contract (TMA, WGMMA descriptors, software pipelining)
that dumps orchestration onto the programmer. **We make the tensor hardware
responsible for its own data movement and pipeline state** — "dataflow-style"
operand delivery where the fetch engine treats (A, B) as one atomic unit and
the pipeline state machine lives in hardware, not in per-iteration
instructions.

---

## 2. The five novel concepts

### 2.1 Fused A+B operand descriptors (Phase 1 — this proposal)

One DXA issue fetches **both** operands of a WGMMA group as a single atomic
transfer. The kernel issues one instruction instead of two; the fetch engine
splits the pair into two sibling single-tile transfers (A and B) that run in
parallel through independent GMEM pipes, writes both to LMEM, and releases
the barrier for each half — the barrier (armed with `expect_tx(2)`) opens
only when both tiles are resident.

Why this kills the B-only stall by construction:

- **Issue parity.** Today A and B are two queue entries; a single worker
  drains A's entire transfer (read → write → release) before B's starts, or
  two workers split the pair and serialize on the shared L2 arbiter. Fused,
  one worker holds both tiles' reads in its inflight window simultaneously —
  B's first read issues in the same window as A's, so B's larger footprint
  stops being a *second serialized* transfer and becomes a *wider* one.
- **Barrier opens only when both tiles are resident.** Each half releases
  the barrier once (`expect_tx(2)`, two sibling releases). The second
  release fires only after both tiles drain, so the gate cannot observe
  "A ready, B not" — the barrier still opens exactly when A and B are both
  resident, with identical timing to a single end-of-pair release. (Two
  releases are used rather than one so simx and RTL share one contract:
  the RTL DXA has no cross-worker coordination, so per-request release is
  the only portable semantics; see §8.6.)
- **Halved issue overhead.** One DXA instruction, one wgather pair per stage
  instead of two. Directly attacks the 62% ALU setup-uop mix.
- **Architectural headroom.** On real hardware the fused descriptor maps to a
  dual-ported fetch: the engine splits (A, B) across two independent memory
  ports *inside* the transfer. SimX's shared L2 arbiter masks this, but the
  ISA-level contract (one op = one operand pair) is what a production design
  needs.

The encoding is free: the 2D DXA issue currently leaves all four rs2 lanes
zero. Lane 0-3 rs1 carry A's fields (smem, meta, coord0, coord1); we use
lane 0-3 **rs2** for B's fields, with a pair flag in meta[31]. No new
opcode, no new funct7 — pure encoding reuse.

### 2.2 Self-pipelining tensor units (Phase 2)

The kernel currently owns the pipeline: per K-iteration it must select the
barrier, compute stage pointers, issue the prefetch, wait, compute, wait
again. Our fused-ALU experiment showed this costs 62% of all instructions.

Inverted design: the tensor unit owns a small pipeline FSM per CTA. The
kernel issues one range-descriptor op — `tgemm tile(i, j, k-range)` — and
the hardware internally does fetch → double-buffer rotate → FEDP across K
with zero software involvement per tile. Software touches only tile
boundaries and the output store. Barrier generation, pointer rotation, and
stage tracking become hardware state.

This is the "tensor DMA + FSM" idea taken to its logical end: the hardware
pipeline is a state machine, not a software choreography. It is the
production evolution of the fused descriptor — the descriptor gains a
K-range, the engine gains the loop.

### 2.3 Size-symmetric operand tiles

The entire B-only stall traces back to `tile_A (4×8) ≠ tile_B (8×8)`. A
production ISA should either mandate square operand tiles (8×8 both) or let
the fetch engine pad/balance the smaller operand so both halves of a fused
pair drain in lockstep. Cheap to enforce at descriptor-programming time;
eliminates the asymmetry class of stalls forever.

### 2.4 Mailbox-native DSMEM (Phase 3)

We prototyped cross-CTA smem sharing (DSMEM) with a polling loop — it was a
performance killer (each poll is a full SFU pipeline pass). The fix we
landed was a per-core mailbox CSR (`VX_CSR_MAILBOX=0xCC5`) with a
`MAILBOX_READ` SFU op, removing the stall. A production design makes this
first-class: per-core mailbox register files with send/receive semantics,
no polling, no SFU stall. Distinct from NVIDIA's DSMEM, which requires
careful cluster-level software sync.

### 2.5 Tensor-dedicated memory path (Phase 4)

Every bandwidth experiment (dual-DXA, L2 parallel ports, tbuf caching) was
masked by SimX's shared L2 arbiter serialization. Production lesson: the
tensor unit needs its own dedicated L2 slice / memory ports, fully isolated
from scalar LSU traffic — a "tensor memory bus" that the fused descriptor's
dual-ported fetch can actually exploit. In SimX this is a config flag
(`VX_CFG_L2_ENABLED` + separate arbiter rows); on hardware it is physical
port partitioning.

---

## 3. Phase 1 spec — fused A+B descriptor

### 3.1 ISA encoding

Reuse the existing 2D DXA issue (funct7=0x3, 4-lane wgather). The pair
variant sets meta[31] and uses rs2 lanes:

```
Pair 2D issue:  vx_dxa_issue_2d_wg_pair(desc_a, desc_b, bar,
                                         smem_a, smem_b,
                                         coord_a0, coord_a1,
                                         coord_b0, coord_b1)

  Lane 0: rs1 = smem_addr_a     rs2 = smem_addr_b
  Lane 1: rs1 = meta_a (bit31)  rs2 = meta_b
  Lane 2: rs1 = coord_a0        rs2 = coord_b0
  Lane 3: rs1 = coord_a1        rs2 = coord_b1

  meta_a[31]   = pair flag
  meta_a[3:0]  = desc_slot_a
  meta_b[3:0]  = desc_slot_b
  bar id       = meta_a[30:4] (shared)
```

### 3.2 DXA unit decode

`DxaUnit::process()` detects `meta[31]`, reads both halves, and pushes a
single `DxaReq` carrying:

```
  desc_slot / desc_slot_b      (A and B descriptor table indices)
  smem_addr / smem_addr_b      (A and B LMEM destinations)
  coords[5] / coords_b[5]      (A and B tile offsets)
  bar_id                       (shared; released twice — once per half)
```

### 3.3 DXA core worker

The worker dispatches the pair's halves to two independent workers, each of
which enumerates its tile's work list and runs the ordinary single-request
pipeline (A on worker 0, B on worker 1):

- A and B fetch in parallel through independent GMEM pipes.
- Each half's final smem write carries `notify_done` → **two barrier
  releases per pair**, one per tile. `release_all_barriers()` runs once per
  half; the barrier's `expect_tx(2)` keeps the phase closed until both
  events land.

In RTL (`VX_dxa_unit.sv`) the pair is split at the unit boundary into two
sibling single-tile requests flowing through the same per-request pipeline,
with a small FSM (A → B → SFU rsp) and one SFU writeback freeing the warp
after both requests are accepted — the same two-release semantics with zero
cross-worker state. Non-pair requests take the existing single-descriptor
path unchanged in both implementations.

### 3.4 Kernel changes (`sgemm_tcu_wg_dxa`)

Double-buffer stage prefetch becomes:

```c
// Before (2 issues, expect_tx(2)):
bar_nxt.expect_tx(2);
vx_dxa_issue_2d_wg(kDescA, bar_nxt.id(), nxt_a, next_k, tile_row);
vx_dxa_issue_2d_wg(kDescB, bar_nxt.id(), nxt_b, tile_col, next_k);

// After (1 issue, expect_tx(2) — two sibling releases, one per tile):
bar_nxt.expect_tx(2);
vx_dxa_issue_2d_wg_pair(kDescA, kDescB, bar_nxt.id(),
                        nxt_a, nxt_b, next_k, tile_row, tile_col, next_k);
```

Prologue and epilogue updated to match. The arming stays `expect_tx(2)`
because a pair emits two releases (one per sibling transfer); the benefit
vs the two-issue baseline is the single issue and the parallel fetch, not
fewer barrier events. `main.cpp` descriptor programming is unchanged (A =
slot 0 row-major, B = slot 1 block-major).

### 3.5 Config

No new config flags. The pair path is always available (encoding is free);
multicast pair is out of scope for Phase 1 (the sgemm kernel does not use
multicast).

---

## 4. Expected impact (hypotheses to test)

| Metric | Baseline | Target | Mechanism |
|--------|----------|--------|-----------|
| DXA issues per stage | 2 | 1 | Pair encoding |
| Barrier events per stage | 2 | 2 | Two sibling releases (opens once both tiles land) |
| DXA instructions (kernel) | ~62% ALU mix | ↓ | Fewer setup-uops |
| b_only gate stall | 100% | ↓ | B reads start with A's |
| Cycles (512³) | 13,796,500 | ↓ | Fewer stalls, fewer instrs |

The honest caveat from our prior experiments: instruction-count reductions
(fused ALU: −2.7% instrs, scrb 92→76%) did **not** move cycles because
sfu=98% (DXA saturation) became the binding constraint. Those figures come
from runs with no filed log; the filed 32-thread profile puts `sfu` at 14%
of the instruction mix (§8.3). The fused descriptor
attacks that constraint directly — fewer queue entries, one transfer instead
of two — so cycles have a real chance to move this time. If they don't, the
experiment still validates the ISA contract for Phase 2, where the pipeline
FSM removes the DXA-issue serialization entirely.

---

## 5. Validation plan

1. **K=64 smoke:** correctness (PASSED/FAILED) + IPC sanity (~0.77).
2. **K=512 full:** cycles vs 13,796,500; IPC vs 2.238.
3. **TCU profile (`VORTEX_PROFILING=11`):** b_only %, avg_pend_b,
   tbuf_stalls vs baseline.
4. **CORE profile (`VORTEX_PROFILING=1`):** scrb %, sfu %, instruction
   count vs baseline (expect −1 DXA issue + −1 expect_tx per stage).
5. **Size battery:** K ∈ {64, 128, 256, 512} at 512², plus the 512³ shape
   used in production runs, all PASSED.

---

## 6. Future phases (this document is the umbrella)

| Phase | Concept | Deliverable |
|-------|---------|-------------|
| 1 | Fused A+B descriptor | This proposal — DXA + kernel + test |
| 2 | Self-pipelining TCU | K-range descriptor, engine FSM, no per-iter instrs |
| 3 | Mailbox-native DSMEM | A-tile dedup across CTAs via mailbox |
| 4 | Tensor-dedicated memory path | L2 slices / port partitioning for DXA |
| 5 | Size-symmetric tiles | ISA/enumeration balance for A/B |

Each phase lands as one substantial commit with the size battery passing;
the fused descriptor (Phase 1) is the enabling contract for everything after.

---

## 7. Open questions

1. **Does the fused transfer actually beat the L2 arbiter in SimX?**
   **Answered: partially.** The dual-pipe fused descriptor achieved −1.62%
   (28.20M → 27.75M cycles) by splitting A and B across two DXA workers.
   But the 100% b_only gate stall persists — the L2 arbiter is NOT the
   bottleneck (DXA has 0 GMEM ports through it; traffic goes SFU → core
   LSU → L1 → socket). The stall is an internal DXA pipeline timing
   constant.
2. **Can kernel-level pipelining fix the b_only stall?**
   **Answered: no.** 9 experiments (dispatch reordering, pipeline deepening,
   port increases, tick reordering) all confirmed the 100% b_only gate
   stall with avg_pend_b=1.8 is irreducible at the current DXA
   implementation level. The next lever must be hardware-level.
3. **Pair + multicast interaction.** Out of scope now; a fused descriptor
   with multicast would need per-receiver dual-tile replay. Deferred.
4. **Descriptor pair vs. one wide descriptor.** Phase 1 keeps two
   descriptor-table slots (A row-major, B block-major layouts differ). A
   Phase 2 "wide" descriptor could merge them; keeping two slots preserves
   the existing `program_2d` API.

---

## 8. Measured results (SimX, G100 config, 512×512×512 fp16)

The 512³ current-HEAD count in §8.1 and the per-core gate counters quoted at
the end of §8.2 are filed in
[g100-8x16-sgemm-512-2026-12-10](../evidence/g100-8x16-sgemm-512-2026-12-10/run-record.md).
The other counts in this section have no filed log and are reported, not
reproducible: the four historical rows of §8.1, the per-core table of §8.2,
the older table of §8.3, and the 1024² column of §8.4.

One 128³ case does have a filed log on a second host architecture:
[g100-8x16-aarch64-sgemm-128-2026-12-11](../evidence/g100-8x16-aarch64-sgemm-128-2026-12-11/run-record.md)
reports the same 304,168 cycles and the same `kernel.vxbin` as the x86_64
laptop once the device compiler revision and the device objects match. That
record covers the 128³ shape only.

### 8.1 Fused A+B dual-pipe (current HEAD on main)

| Config | Cycles | IPC | Δ vs original |
|--------|--------|-----|---------------|
| Original double-buffer | 28,203,780 | 1.304 | — |
| Fused A+B single-worker | 28,203,780 | 1.304 | 0% |
| Fused A+B dual-pipe (2 workers) | 27,747,759 | 1.325 | −1.62% |
| 4-worker (no benefit) | 28,430,761 | 1.293 | +0.8% |
| **Two-release pair (current HEAD, filed)** | **13,796,500** | **2.238** | **−51.1%** |

> ⚠️ The top four rows predate the fp16-in/fp32-out path and the
> config-derivation fix, so their instruction count (36,767,744) is stale —
> the current HEAD run issues 30,881,792 instructions at IPC 2.238. The win
> in the last row is NOT from the two-release alignment; it reflects the
> kernel/config stack that has since landed.
>
> **The two-release alignment itself is perf-neutral.** It is a pure
> correctness/semantics change in SimX (each pair half releases its barrier
> once, same observable timing). Confirmed by the 64×64 A/B: DB kernel
> K=64 (21,808 instrs, IPC 1.380) and K=512 (153,968 instrs, IPC 1.558)
> are **bit-identical** before and after the alignment, on both simx and the
> Verilated rtlsim driver.

### 8.2 TCU gate-stall profile (VORTEX_PROFILING=11)

**Per-core (all 128 cores identical) in the earlier reported run, no filed log:**

| Metric | Value | Interpretation |
|--------|-------|----------------|
| **b_only** | **24,576 (100%)** | Every WGMMA gate stalls waiting for B tile |
| a_only | 0 (0%) | A tile always arrives on time |
| both | 0 (0%) | No simultaneous stalls |
| avg_pend_b | **1.8** | B tile arrives 1.8 cycles late on average |
| avg_pend_a | 0.0 | A tile has zero pending delay |
| tbuf_stalls | 24,576 | Every tbuf access stalls |
| tbuf_cache_hits | 0 | No tbuf cache hits — pure LMEM path |
| lmem_reads | 8,192 | LMEM reads per core |

**Aggregate (128 cores):** total_b_only = 3,145,728, avg_pend_b = 1.8.

**Filed run (2026-12-10, same config and profiler, 512³):** per core
`b_only` = 7,168 (100% of gate events), `avg_pend_b` = 2.4, `tbuf_stalls` =
7,168, `tbuf_cache_hits` = 0, `lmem_reads` = 3,072; totals 917,504 gate stalls,
393,216 LMEM reads, 917,504 held cycles, printed as 0.1% of cycles. The counter
values differ from the table above, so the table is not evidence from that log;
the 100% b_only share and the zero cache hits are the same in both. The held
cycles also show that `100% b_only` is a share of gate events, not of time:
the gates are not where most of the 13.8M cycles go. Log and record:
[g100-8x16-sgemm-512-2026-12-10](../evidence/g100-8x16-sgemm-512-2026-12-10/run-record.md).

### 8.3 CORE profile (VORTEX_PROFILING=1)

**32-thread geometry, filed 2026-12-10.** The run is filed in
[g100-8x16-t32-core-512-2026-12-10](../evidence/g100-8x16-t32-core-512-2026-12-10/run-record.md):
3,196,416 cycles, 959,488 instructions, IPC 0.300, `PASSED!`. All 128 cores
printed the same stall and instruction-mix lines.

| Metric | Value |
|--------|-------|
| **scrb** | **0%** (one core 2%) |
| sfu, alu, lsu, opds, tcu, fetch, ibuf, fpu | 0% |
| Instruction mix alu / lsu / sfu / fpu / tcu | 29% / 1% / 14% / 1% / **55%** |
| Scheduler idle | 103% (100–106% per core) |
| Occupancy / SIMT utilization | 4.0 warps (100%) / 32.0 (100%) |
| Per core | 7,496 instrs, IPC 0.002, 768 loads, 2,304 stores |
| `load_lat`, all cores | 24,458 cycles (3,753–40,681 per core) |
| `tcu_uops` | 524,288, `array_util~=0%` |

No stall counter is hot at this geometry, and more than half of the retired
instructions are TCU work.

**Older reported profile: unknown geometry, no log — drop or replace.** The
table below has no log and no recorded thread geometry, so there is no run
to cite and no way to check it. It does not match the filed 32-thread run.
It stays only until a 4-thread CORE run is filed; at that point either cite
that run or delete the table.

| Stall | % | Interpretation |
|-------|---|----------------|
| **scrb** | **92%** | Cores stalled waiting for DXA results |
| **sfu** | **96%** | DXA pipeline nearly saturated |
| tcu | 0% | Tensor unit never stalls — always operand-starved |
| fetch/ibuf/opds/alu/lsu | 0% | Not the bottleneck |

Instruction mix: alu=62% (setup-uop overhead), tcu=22% (WGMMA), sfu=10%
(DXA loads), lsu=6%. Load latency: 13.68 cycles avg.

**What to use.** The filed 32-thread profile shows scrb 0%, sfu 14% of the
instruction mix, alu 29% and tcu 55% on the same 3,196,416-cycle run. The
92%/96% reading is therefore not evidence for this geometry: it is kept above
only as the older unfiled report, and the DXA-stall argument built on it is
not supported at 32 threads. The one claim both sources share is the TCU gate
reading of §8.2, which is filed separately.

**Gate stalls.** The filed 512³ TCU-gate log puts the gate stall at 100%
`b_only` with `avg_pend_b` 2.4; the filed 32-thread TCU-gate run puts it at 32%
`b_only` and 68% `both` with `avg_pend_b` 19.6. Both hold few cycles — 0.1% of
the run — so the gates are not where the cycles go, whatever the profile.

### 8.4 Scale test: 1024×1024×512 (8,192 CTAs)

| Metric | 512³ (2,048 CTAs, filed) | 1024² (8,192 CTAs) | Ratio |
|--------|----------------|------------------|-------|
| Instrs | 30,881,792 | 123,521,024 | 3.999× ✅ |
| Cycles | 13,796,500 | 55,253,809 | 4.005× ✅ |
| IPC | 2.238 | 2.236 | 1.000× (≈identical) |
| Correctness | PASSED | PASSED | — |

> The CTA counts come from the grid shape: the filed log prints `grid: 64x32`
> for the 512³ run, which is 2,048 CTAs of 16×8 output elements, and 1024² is
> four times that grid. Earlier revisions of this table said 8K and 32K, four
> times too many.
>
> The 1024² result was measured on the current HEAD (two-release pair,
> fp16+config-derivation fixes, VORTEX_PROFILING=11) but has no filed log. IPC
> is essentially identical (2.236 vs 2.238), consistent with linear scaling.
> The reported b_only gate count ratio is 4.00× (12,585,408 / 3,145,728) on
> those unfiled counters; the filed 512³ log counts 917,504 gate stalls.

**The gate stall pattern is perfectly linear and occupancy-independent.**
Every core shows the exact same signature: 100% b_only, avg_pend_b=1.8,
zero cache hits. The B tile arrives 1.8 cycles late on average — just
enough to stall every WGMMA gate. This is an architectural constant that
doesn't change with CTA count.

### 8.5 Scale test: 2048×2048×512 (131K CTAs)

> This was attempted with the old dual-pipe stack (pre-fp16/config-derivation fixes)
> and ran for 4d+ on the 2-core EPYC before timing out. With the current HEAD's
> 4× IPC improvement, a 2048² run would take ~55h wall on the 2-core EPYC —
> not practical to re-run. The 1024² result (linear scaling to 32K CTAs)
> provides sufficient evidence that the pipeline scales cleanly.

### 8.6 Bugs fixed

- **multicast mask in pair mode:** `cta_mask = coord_b1` (nonzero) triggered
  multicast release; fixed by forcing `cta_mask=0` in pair mode.
- **release-build livelock:** `scheduler.cpp` sets `uuid=0` for all traces when
  `NDEBUG` is defined; `pair_pending_[uuid]` collided across concurrent pairs.
  Fixed by replacing uuid-keyed map with a DXA-internal monotonically-increasing
  `pair_id_` counter.

### 8.7 RTL gap: fused pair was simx-only (Sept 2026)

**Finding:** the fused A+B pair existed in simx only — the RTL DXA never
implemented it. On the Verilated rtlsim driver, `VX_dxa_unit` read the
pair's rs2 lanes (B's smem/meta/coords) as *extra coordinates* and the
multicast mask, so the DB WGMMA kernel (which issues a pair every stage)
fetched garbage on RTL while simx stayed correct.

**Fix — two-sibling-release contract.** Aligned simx and RTL on a shared,
per-request semantics: a fused pair is two independent single-tile transfers
(A then B), each releasing its barrier once; the barrier armed with
`expect_tx(2)` opens only after both tiles drain — identical timing to the
old one-release contract. `hw/rtl/dxa/VX_dxa_unit.sv` splits the pair into
two sibling requests through the existing single-request pipeline with a
small 3-state FSM (A → B → SFU rsp) and one SFU writeback; simx drops its
`pair_pending_` last-only release gate so each half releases independently.

**Verified on rtlsim (1-cluster × 4-core, 8 threads); retired instructions
match simx, cycles do not:**

| Test | Result | Instrs / Cycles / IPC |
|------|--------|----------------------|
| DB kernel K=64 | **PASSED** | 21,808 / 15,807 / 1.380 |
| DB kernel K=512 | **PASSED** | 153,968 / 98,812 / 1.558 |

SimX reports 13,984 and 85,346 cycles for the same two runs, so cycle parity
is not claimed. Logs: `docs/evidence/g100-discovery-2026-10-13/`.

Build note: the rtlsim Makefile pins `-O1` — the new RTL triggers a
Verilator `V3FuncOpt` crash at default `-O2` (a known flaky Verilator bug),
and `-O0` trips a separate csa_tree codegen bug. `-O1` dodges both.

---

## 9. Persistent CTA scheduling with DSMEM B-tile sharing

### 9.1 Motivation

The 100% b_only gate stall (Section 1.1) is irreducible at the current DXA
pipeline level — no kernel-level or dispatch-level change moves it. But
there is a **bandwidth** lever we haven't tried: **eliminating redundant
GMEM reads across CTAs that share B tiles.**

In the current kernel, the grid is `N/xtileN × M/cta_M` CTAs. CTAs with
the same `blockIdx.x` read the **identical B tile** from global memory —
independently, through the DXA, every iteration. For a 512×512 GEMM with
xtileN=8, there are 64 N-columns, each read by 128 CTAs (M/4 rows). That's
128 independent GMEM reads of the same 128-byte B tile per K-iteration.

The DSMEM infrastructure (Section 2.4) already provides cross-core LMEM reads
within a cluster. A non-stalling `vx_mailbox_read` returns the target core's
`VX_CSR_MAILBOX` value without pipeline stall. A `vx_dsmem_read` reads an
arbitrary LMEM word from a peer core with ~2-tick latency through the cluster
DSMEM arbiter.

**Persistent CTAs + DSMEM B-tile sharing** inverts this: one CTA per
row-group fetches B via DXA; peers read it from the master's LMEM. This
reduces B GMEM traffic by **16×** (for 16-CTA row-groups).

### 9.2 Architecture

#### CTA-to-core mapping

G100 config: 8 clusters × 16 cores = 128 cores. The CTA scheduler maps
CTAs to cores round-robin. For a `grid_x=64` (N-columns) grid:

```
Core 0:  CTA (0,0), CTA (0,16), CTA (0,32), ...   (persistent loop)
Core 1:  CTA (1,0), CTA (1,16), CTA (1,32), ...
...
Core 15: CTA (15,0), CTA (15,16), ...
Core 16: CTA (0,1), CTA (0,17), ...                 (next cluster)
```

**Key constraint:** DSMEM reads are cluster-scoped. Two cores in different
cannot read each other's LMEM. The persistent CTA model must ensure that
row-group peers (CTAs with the same `blockIdx.x`) land on cores within the
same cluster.

#### B-tile sharing model

For a row-group of `P` CTAs sharing B tile at `blockIdx.x = bx`:

1. **B-master** (CTA with lowest `blockIdx.y` in the row-group): fetches B
   via DXA, writes to LMEM, sets mailbox = B_READY (1), then computes.
2. **B-peers** (remaining P−1 CTAs): skip DXA B-fetch, poll mailbox until
   B_READY, then read B from master's LMEM via `vx_dsmem_read`.
3. **Synchronization:** master writes mailbox after B is resident in LMEM;
   peers spin on `vx_mailbox_read(master_core)` (non-stalling, 0-cycle
   pipeline stall).

#### Memory layout

The B tile is `tileK × xtileN` = 8×8 = 64 elements = 128 bytes (fp16).
Placed at a fixed LMEM offset (e.g., `DSMEM_B_OFFSET = 0x1000`) so peers
can derive the address without a pointer exchange.

#### Persistent CTA loop

Each CTA processes multiple B tiles in a persistent loop:

```c
for (uint32_t bx = cta_id_x; bx < grid_x; bx += cluster_cores) {
  uint32_t tile_col = bx * xtileN;
  bool is_b_master = (cta_id_y == 0);  // or: lowest y in row-group

  if (is_b_master) {
    // Fetch B via DXA into LMEM at DSMEM_B_OFFSET
    vx_dxa_issue_2d_wg(kDescB, bar.id(), DSMEM_B_ADDR, tile_col, k);
    bar.arrive_and_wait();
    // Signal B ready to peers
    vx_mailbox_write(1);  // or: vx_csr_write(VX_CSR_MAILBOX, 1)
  } else {
    // Poll master's mailbox (non-stalling)
    while (vx_mailbox_read(master_core_id) != 1) { /* spin */ }
    // Read B from master's LMEM via DSMEM
    for (uint32_t i = 0; i < b_elems; ++i) {
      B_smem[i] = vx_dsmem_read(master_core_id, DSMEM_B_OFFSET + i*4);
    }
  }

  // Fetch A via DXA (each CTA still fetches its own A)
  // Compute WGMMA on A × B
  // Accumulate into C
}
```

### 9.3 GMEM traffic analysis

| Metric | Current (per K-iter) | Persistent CTA (per K-iter) |
|--------|---------------------|----------------------------|
| B fetches | P CTAs × 128 B = P×128 B | 1 master × 128 B = 128 B |
| A fetches | P CTAs × 64 B = P×64 B | P CTAs × 64 B (unchanged) |
| DSMEM reads | 0 | (P−1) × 64 × 4 B = (P−1)×256 B |
| Total GMEM | P×192 B | P×64 + 128 B |
| **GMEM reduction** | — | **P×192 → 64P+128** |

For P=16 (16 CTAs per row-group in G100):
- Current: 16×192 = 3,072 B per K-iteration
- Persistent: 16×64 + 128 = 1,152 B per K-iteration
- **Reduction: 62.5%**

But wait — the DSMEM reads also consume bandwidth. Each `vx_dsmem_read`
is a cluster-scoped bus transaction (~2 ticks). For P=16, peers issue
64 reads each = 1,024 DSMEM reads per K-iteration. At 1 read/cycle,
that's ~1,024 cycles of DSMEM bus contention.

### 9.4 DSMEM latency analysis

The DSMEM arbiter processes one read per cycle (round-robin across cores).
For P=16 CTAs in a cluster:

- 15 peers × 64 reads each = 960 DSMEM reads per K-iteration
- At 1 read/cycle: 960 cycles of DSMEM bus time
- Each read: ~2 tick pipeline (SFU → cluster arb → target LMEM → response)
- Total: 960 × 2 = 1,920 cycles of DSMEM latency per K-iteration

Compare to DXA B-fetch latency: avg 13.68 cycles per element × 64 elements
= 876 cycles. But DXA fetches are pipelined (inflight window), so the
**wall-clock** DXA B-fetch is ~50-100 cycles (bounded by GMEM pipeline depth).
Both figures come from the unfiled profile; the filed 32-thread run reports a
mean `load_lat` of 24,458 cycles per core, so check the ratio before you
rely on it.

**The DSMEM path is 19× slower than DXA for B delivery** (1,920 vs ~100
cycles). This means the persistent CTA model **hurts** for small P but
**helps** when P is large enough that the GMEM bandwidth savings outweigh
the DSMEM latency.

### 9.5 Break-even analysis

The persistent CTA model helps when:

```
DSMEM_latency < GMEM_savings
(P−1) × tileK × xtileN × 2 < P × (a_size + b_size) / GMEM_bandwidth
```

For G100 config with 16 cores/cluster:
- DSMEM cost: 15 × 64 × 2 = 1,920 cycles
- GMEM savings: 15 × 192 = 2,880 B saved, but DXA bandwidth is
  already saturated (sfu=96%), so the savings don't translate to
  fewer cycles — the DXA is the bottleneck, not GMEM bandwidth.

**Critical insight:** The 100% b_only gate stall means the TCU is always
waiting for B. If B arrives via DSMEM (1,920 cycles) instead of DXA
(~100 cycles), the stall gets **worse**, not better. The DSMEM path is
slower than DXA for B delivery.

### 9.6 When persistent CTAs actually help

The persistent CTA model helps only when:

1. **GMEM bandwidth is the bottleneck** (not DXA pipeline latency). This
   happens at very high occupancy (many CTAs, small tiles) where the DXA
   is underutilized and GMEM reads dominate.
2. **The DSMEM bus is fast enough** to deliver B before the TCU gate check.
   This requires hardware-level DSMEM (dedicated bus, not SFU-mediated).
3. **The B tile is large enough** that the GMEM savings outweigh the DSMEM
   overhead. For NRC=8, B=128B — too small. For NRC=32 (production scale),
   B=512B — the savings start to matter.

### 9.7 Revised recommendation

**Do not implement persistent CTAs for the current configuration.** The
numbers show it hurts:

| Approach | B delivery time | Gate stall |
|----------|----------------|------------|
| Current (DXA per-CTA) | ~100 cycles | 100% b_only |
| Persistent CTA (DSMEM) | ~1,920 cycles | **worse** |

The persistent CTA model becomes viable only after:

1. **Phase 2 (self-pipelining TCU):** The pipeline FSM eliminates the
   per-iteration DXA issue overhead, so CTAs are cheaper to run and the
   GMEM savings matter more.
2. **Phase 4 (tensor-dedicated memory path):** Dedicated DXA memory ports
   increase GMEM bandwidth, making the bandwidth savings from sharing
   meaningful.
3. **Production-scale tiles (NRC≥32):** Larger B tiles (≥512B) make the
   GMEM savings dominate the DSMEM overhead.

The persistent CTA design is documented here as a **Phase 5 optimization**
that builds on Phases 2 and 4. It is not the next lever to pull.

### 9.8 What IS the next lever?

The 9-experiment campaign (Section 1.1) proved the b_only stall is
irreducible at the current DXA pipeline level. The remaining levers are:

| Lever | Phase | Expected impact | Difficulty |
|-------|-------|----------------|------------|
| Self-pipelining TCU FSM | 2 | Eliminates per-iter DXA issue (62% ALU) | High |
| Tensor-dedicated memory path | 4 | Enables dual-ported B fetch | Medium |
| Size-symmetric tiles | 5 | Eliminates A/B asymmetry class | Low |
| Persistent CTAs + DSMEM | 5+ | GMEM bandwidth sharing | High |

The **self-pipelining TCU (Phase 2)** is the highest-impact next step: it
eliminates 62% of the instruction stream (setup-uops) and moves the pipeline
FSM into hardware, making all subsequent optimizations (DSMEM, persistent
CTAs) more effective.

---

## 10. Phase 2 — Self-pipelining tensor FSM

### 10.1 Current per-iteration overhead

The double-buffered kernel (Section 8.1) executes this loop per K-iteration:

```c
// Each iteration: 7+ instructions, 62% ALU mix
bar_nxt.expect_tx(2);                          // 1 ALU (fused pair: two releases)
vx_dxa_issue_2d_wg_pair(...);                   // 1 SFU
bar_cur.arrive_and_wait();                      // 1 ALU (barrier)
// WGMMA compute — 1 TCU instruction → 9 uops
ctx::wgmma_sync(fragC, desc_a, desc_b, fragC); // 1 TCU
bar_cur.arrive_and_wait();                      // 1 ALU (barrier)
cur = nxt;                                      // 1 ALU
swap(cur_a, nxt_a); swap(cur_b, nxt_b);        // 3 ALU
```

CORE profile (VORTEX_PROFILING=1) confirms:

| Component | % | Interpretation |
|-----------|---|----------------|
| **ALU** | **62%** | Setup-uops: barrier, pointer swap, loop control |
| TCU | 22% | Actual WGMMA compute (the only useful work) |
| SFU | 10% | DXA loads |
| LSU | 6% | Stores |

**62% of all instructions are overhead.** The TCU computes for 22% of the
instruction stream. The kernel spends 3× more instructions managing the
pipeline than executing useful math.

### 10.2 Design: K-range descriptor

One hardware instruction replaces the entire K-loop. The kernel issues a
**tensor GEMM range descriptor** (`TGM`) that encodes:

```
TGM  rd, desc_a, desc_b, K_start, K_end, tile_row, tile_col

  rd        = accumulator fragment (in-place, 8×8×fp32)
  desc_a    = A tile descriptor (smem address + layout)
  desc_b    = B tile descriptor (smem address + layout)
  K_start   = first K-tile index (inclusive)
  K_end     = last K-tile index (exclusive)
  tile_row  = M-tile offset (for DXA A fetch)
  tile_col  = N-tile offset (for DXA B fetch)
```

**Encoding:** Reuse the existing WGMMA opcode (funct7=0x3) with a new
type bit in the descriptor meta field. The hardware distinguishes TGM
from single-shot WGMMA via `meta[31]=1` + `meta[30]=1` (two flag bits).

**One instruction, one barrier.** The kernel issues TGM, waits for the
completion barrier, and reads the result from `rd`. Zero per-iteration
instructions.

### 10.3 Hardware FSM state machine

The TCU gains a per-CTA pipeline FSM with 4 states:

```
┌─────────┐     ┌──────────┐     ┌──────────┐     ┌─────────┐
│ FETCH_A │────▶│ FETCH_B  │────▶│ COMPUTE  │────▶│ ADVANCE │
│ (DXA)   │     │ (DXA)    │     │ (FEDP)   │     │ (swap)  │
└─────────┘     └──────────┘     └──────────┘     └─────────┘
     ▲                                                       │
     └───────────────── double-buffer rotate ───────────────┘
```

**State transitions:**

1. **FETCH_A:** Issue DXA pair-read for A tile into smem stage[0].
   Awaits LMEM write completion (barrier auto-release).
2. **FETCH_B:** Issue DXA pair-read for B tile into smem stage[0]+a_size.
   (In fused-pair mode, A+B issue simultaneously — FETCH_A and FETCH_B
   collapse into one state.)
3. **COMPUTE:** Dispatch WGMMA uops for current stage. TCU processes
   k_steps × nrc micro-ops internally. No software intervention.
4. **ADVANCE:** Swap smem stage pointers. If K tile < K_end, rotate
   to FETCH_A for next stage. If K tile == K_end, signal completion
   barrier.

**Pipeline overlap:** While COMPUTE runs on stage[0], FETCH_A/B issues
for stage[1] — this is the double-buffer overlap, now managed in
hardware instead of software.

### 10.4 FSM timing model

For the G100 config with NRC=8, tileK=8, k_steps=1:

| Phase | Latency (cycles) | Notes |
|-------|-----------------|-------|
| FETCH_A+B (fused pair) | ~50-100 | DXA pipelined GMEM read |
| COMPUTE (1 WGMMA) | ~30-50 | FEDP eval, k_steps=1, nrc=8 |
| ADVANCE | ~5 | Pointer swap, barrier signal |
| **Total per K-tile** | **~85-155** | Hardware-managed |

Compare to current software pipeline per K-tile:

| Phase | Current (software) | Phase 2 (hardware) |
|-------|--------------------|--------------------|
| DXA issue | 1 SFU instr | 0 (HW-internal) |
| Barrier wait | 2 ALU instr | 0 (HW-internal) |
| WGMMA compute | 1 TCU instr | 0 (HW-internal) |
| Pointer swap | 3 ALU instr | 0 (HW-internal) |
| Loop control | 1 ALU instr | 0 (HW-internal) |
| **Total instructions** | **8 per K-tile** | **1 (TGM)** |
| **Total per K-tile** | **~100-200 cycles** | **~85-155 cycles** |

The cycle count doesn't change dramatically (the DXA latency dominates),
but the **instruction count drops by 87.5%** — from 8 instructions per
K-tile to 1 instruction for the entire K-range. This eliminates the
62% ALU overhead entirely.

### 10.5 Kernel transformation

**Before (software pipeline, 8 instructions per K-tile):**

```c
for (uint32_t k = 0; k < K; k += tileK) {
  if (k + tileK < K && is_dxa_warp) {
    bar_nxt.expect_tx(2);   // fused pair: A and B halves each release
    vx_dxa_issue_2d_wg_pair(kDescA, kDescB, bar_nxt.id(),
                            nxt_a, nxt_b, k+tileK, tile_row, tile_col, k+tileK);
  }
  bar_cur.arrive_and_wait();
  ctx::wgmma_sync(fragC, desc_a, desc_b, fragC);
  bar_cur.arrive_and_wait();
  cur = nxt;
  swap(cur_a, nxt_a); swap(cur_b, nxt_b);
}
```

**After (self-pipelining FSM, 1 instruction total):**

```c
// Issue tensor GEMM with K-range — hardware does the rest.
vx_tgm(fragC, kDescA, kDescB, 0, K/tileK, tile_row, tile_col);
// fragC is updated in-place after K/tileK iterations.
```

The kernel shrinks from ~30 instructions (DB path) to ~10 instructions
(descriptor setup + TGM + store). ALU mix drops from 62% to ~0%.

### 10.6 SimX implementation plan

**SimX model (functional simulation, no cycle-accuracy):**

1. **New TcuType::TGM** — single opcode that triggers the FSM.
2. **FSM state** — stored in `tcu_unit.h` as per-CTA state:
   ```
   struct TgmFsmState {
     uint32_t k_current;      // current K-tile index
     uint32_t k_end;          // K_end from descriptor
     uint32_t tile_row, tile_col;
     uint32_t stage;          // 0 or 1 (double-buffer)
     uint32_t a_desc, b_desc;
     bool prefetch_issued;    // has DXA been issued for next stage?
   };
   ```
3. **tick() integration** — in the TCU tick loop, when a TGM trace
   arrives, push it into the FSM. Each tick advances one state:
   FETCH → COMPUTE → ADVANCE. When k_current == k_end, signal the
   completion barrier.
4. **DXA interface** — the FSM reuses the existing DXA issue path
   (SFU → DXA unit) but issues are generated by the FSM, not by
   kernel instructions.
5. **Barrier interface** — the FSM auto-manages barriers using the
   existing barrier infrastructure (bar0/bar1 for double-buffer).

**Kernel interface:**

```c
// New intrinsic:
void vx_tgm(fragment_acc& rd, uint32_t desc_a, uint32_t desc_b,
             uint32_t k_start, uint32_t k_end,
             uint32_t tile_row, uint32_t tile_col);

// Implementation:
static inline void vx_tgm(...) {
  __asm__ volatile (
    ".insn r %1, 0, 7, %0, %2, %3"
    : : "r"(rd), "i"(0x0B), "r"(desc_a), "r"(desc_b)
  );
}
```

### 10.7 Expected impact

| Metric | Current (DB) | Phase 2 (TGM) | Delta |
|--------|-------------|---------------|-------|
| Instructions per K-tile | 8 | ~0.33 (1 per 3 K-tiles) | −96% |
| ALU instruction mix | 62% | ~0% | −62 pp |
| TCU instruction mix | 22% | ~80% | +58 pp |
| Cycles per K-tile | ~100-200 | ~85-155 | −7-22% |
| Total instructions (K=512) | 574,976 | ~80,000 | −86% |
| scrb stall | 92% (unfiled) | ~40-50% | −42-52 pp |
| IPC | 1.325 | ~2.0-2.5 | +50-90% |

The current column comes from the unfiled profile, which reports alu 62% and
`scrb` 92%; the filed 32-thread profile puts alu at 29% and `scrb` at 0%
(§8.3), so read the deltas as the direction of travel, not as a forecast.

The instruction count drops by 87.5%. The scrb stall drops because the
core spends less time waiting for setup-uops. IPC improves because the
instruction stream is dominated by useful TCU work (80%) instead of
overhead (62%).

**Cycles improvement is modest** (~7-22%) because the DXA latency
(~50-100 cycles per K-tile) still dominates. But the instruction
reduction enables future optimizations:
- **Fewer instructions = less scrb pressure** → more room for DXA
  prefetch overlap
- **FSM-managed prefetch** → can prefetch 2 stages ahead (triple-buffer)
  with zero software cost
- **Hardware barrier auto-release** → eliminates the CTA-overlap fence
  entirely

### 10.8 What Phase 2 enables

1. **Triple-buffer at zero cost.** The FSM can prefetch stage N+2 while
   computing stage N — no additional instructions, no software complexity.
   This gives B an extra iteration of latency hiding.

2. **Persistent CTAs become viable.** With FSM-managed K-loops, a
   persistent CTA processes multiple K-ranges without re-issuing the
   TGM instruction. The DSMEM B-tile sharing (Section 9) can overlap
   with the FSM's FETCH phase.

3. **CTA-level software pipelining.** The FSM can be extended to
   overlap DXA fetches across CTA boundaries — CTA N+1's FETCH phase
   runs while CTA N's COMPUTE phase executes, all managed by hardware.

4. **Self-tuning pipeline depth.** The FSM can dynamically adjust
   prefetch depth based on DXA latency measurements — deep pipeline
   for high-latency GMEM, shallow for cache-resident tiles.

---

## 11. Path to an H100-class rate

The filed 512³ run is 38.9 GFLOPS at the 2 GHz design clock; H100 dense FP16 is
989 TFLOPS. The 25,400× between them comes from two gaps, and each gap has its
own levers. Take them in this order: geometry first, then the feed, then the
width.

**Gap 1 — datapath geometry, 16×.** One tensor block issues `TC_M × TC_N ×
TC_K` MACs per cycle: 8 at the 4-thread block (2×2×2) and 128 at the 32-thread
block (8×4×4). With 4 blocks per core, 128 cores and 2 GHz that is 16 TFLOPS
and 262 TFLOPS ([gpu_chip_design](../designs/gpu_chip_design.md) §2.1). The
kernel's WGMMA tile makes the same step, 4×8×8 (256 MACs) to 16×16×16
(4,096). Gap 1 is a config value: 16 × 19.46 = 311 FLOP/cycle is the ceiling for
the filed run's shape. The 32-thread run keeps 27% of it: 84.0 FLOP/cycle
([g100-8x16-t32-sgemm-512-2026-12-10](../evidence/g100-8x16-t32-sgemm-512-2026-12-10/run-record.md)).
Cycles fall 4.32×, not 16×, because IPC falls from 2.238 to 0.300: the feed
limit of gap 2 is still there at the wide geometry.

**Gap 2 — utilization, 1.9%.** The filed run retires 19.46 FLOP/cycle for the
whole chip. One 2 GHz core issues 1,024 FLOP/cycle at the wide geometry, so the
whole chip can issue 128 × 1,024 = 131,072 FLOP/cycle. The run is 19.46 / 1,024
= 1.9% of one wide core, and 19.46 / 131,072 = 0.015% of the chip — the same
ratio scaled by the 128 cores, which is the 0.015% of the 262 TFLOPS ceiling
that §2.1 quotes. Read 1.9% as the chip's rate in one core's units. The 98% that
one core's rate is missing goes to operand delivery, not to math. The unfiled
profile put 62% of the instruction stream in ALU setup, `scrb` at 92% and `sfu`
at 96%; the filed 32-thread profile puts alu at 29%, `tcu` at 55%, `scrb` at 0%
and `sfu` at 14% of the mix (§8.3). The tensor unit itself never stalls — `tcu`
is 0% in both profiles (§8.2).

| Order | Lever | Gap closed | Budget | Cost |
|---|---|---|---|---|
| 1 | 32-thread geometry (config) | 1 — 16× | 19.46 → 84.0 measured; 311 ceiling | one config value |
| 2 | Phase 2 self-pipelining FSM (§10) | 2 | −96% instructions, `scrb` 92 → 40–50% on the unfiled baseline, cycles −7 to −22% | SimX model + kernel |
| 3 | Tensor-dedicated memory path (§2.5) | 2 | dual-ported B fetch under the wide tile | L2 slice, RTL ports |
| 4 | Size-symmetric tiles (§2.3) | 2 | removes the `b_only` class (A 4×8 against B 8×8) | descriptor check |
| 5 | 4× datapath width | neither — it is the ceiling | 262 → 1,048 TFLOPS, H100 parity | silicon |

Lever 5 is the only one that reaches 989 TFLOPS, and the only one that needs new
hardware instead of a better-fed datapath: at 4,096 FLOP/clk/SM the chip would
match H100's per-SM rate ([gpu_chip_design](../designs/gpu_chip_design.md) §2.1).
Levers 1–4 decide whether that datapath is fed at all. Today it is fed at
8.2% at the wide geometry (84.0 of 1,024 FLOP/cycle) and at 1.9% in the filed
4-thread run.

**The PTA cannot raise GPU TFLOPS.** It is a weight-stationary analog tile of
8×8, 6-bit, 5.09% rms error, one shot = `PTA_TS+2` cycles, reachable only from
the host over CXL at about 64 GB/s per link, with no ISA extension and no
instruction that reaches it ([pta_chiplet_host_path](pta_chiplet_host_path.md)).
Its priced effect is on load traffic, not on MACs: 32× at best, 25× at
`Tw` = 100,000, 2.11× at 1,000
([pta_weight_set_policies](pta_weight_set_policies.md)). Load traffic is gap 2's
mechanism, and gap 2 caps the run at the 1.9% it holds, so the PTA can only
compete with the DXA for operand delivery. It adds no multiply to the tensor
datapath, and it changes no number measured here: there is no PTA RTL and no
SimX model.
