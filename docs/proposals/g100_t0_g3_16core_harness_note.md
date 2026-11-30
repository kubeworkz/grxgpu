# T0 16-Core Harness for T-G-5b — Scoping Note

**Status:** Draft for review — scoping note only. It specifies a top, an image
and a bench; it writes no RTL, adds no test, and claims no evidence.
**Question it answers:** what would let G3 row T-G-5b ("boot 16 cores, 16/16
result words over SBA") run as a test, and what is in the way of building it.
**Row it unblocks:** [T-G-5b record](../evidence/g100-t0-g3-2026-11-21/runs/T-G-5b/record.md)
and the T-G-5b bullet in the [G3 hardening plan](g100_t0_g3_hardening_plan.md)
§4.6.
**Prepared by:** engineering agent supporting the G100-T0 program, 2026-11-30.
The author is not an approver and does not sign the G3 record.

---

## 1. Why the row needs a top, not an invocation

The row wants three things at the same instant: sixteen cores executing, a
result word per core, and SBA access to those words. The tree has each piece
separately and never together:

| Piece | Exists as | Wired to |
|---|---|---|
| One core that boots through the KMU | [VX_t0_dbg_tb_top.sv](../../hw/unittest/t0_dbg/VX_t0_dbg_tb_top.sv) | exactly one `VX_core #(.CORE_ID(0))`, through one [`VX_t0_core_attach`](../../hw/rtl/dbg/VX_t0_core_attach.sv) |
| SBA and its arbitration | [VX_t0_dbg_top.sv](../../hw/rtl/dbg/VX_t0_dbg_top.sv) | one `VX_dm_sba` and one [`VX_t0_mem_arb`](../../hw/rtl/dbg/VX_t0_mem_arb.sv) with two requestors |
| Sixteen cores in a cluster | [VX_cluster.sv](../../hw/rtl/VX_cluster.sv) | sixteen sockets and their memory master ports; no SBA, no debug module, no boot sequencer |
| Device-wide barrier | [`VX_gbar_unit`](../../hw/rtl/mem/VX_gbar_unit.sv), instantiated by `Vortex` | not instantiated in any bench |

Nothing under `hw/unittest/` instantiates `VX_cluster`. So the work is a new
top and a bench under it, not a flag on an existing run. The cheap-looking
alternatives are all false passes: a 1-core SBA run is not 1/16 of this row,
and a runtime-compared 8×16 `demo` run compares words in the host, not over
SBA.

## 2. The shape the top has to elaborate

The top is only meaningful at the frozen T0 configuration, which T-G-5a
already elaborated clean:

| Knob | Value | Consequence for the harness |
|---|---|---|
| Clusters × cores | 1 × 16 | one `VX_cluster`, whose `busy` is the whole device's `busy` |
| Socket size | 1 | 16 sockets of one core each; the cluster's per-socket KMU fan-out is already a 1:16 broadcast |
| Warps × threads | 4 × 4 | one CTA per core at `BLOCK_X = 16` fills one warp-set per core |
| TCU / DXA | on / on | DXA's `gmem` ports already join the cluster's L2 arbiter; idle DXA needs no bench support |
| L2 / L3 | off / off | the cluster's L2 wrapper runs `PASSTHRU (!VX_CFG_L2_ENABLED)`, so the cluster's memory master ports are L1 miss traffic, and there are two of them (`L2_MEM_PORTS = 2` at elaboration) |
| D-cache write policy | write-through | `VX_CFG_DCACHE_WRITEBACK = int(dcache_is_llc and single_core)`; at 16 cores `single_core` is false, so stores leave the core for memory (`DCACHE_WRITEBACK = 0` at elaboration). This is the only reason an SBA read can see a core's result word at all |
| XLEN | 32 | `VX_dm_sba` addresses with 32 bits and the test SRAM is 32-bit addressed; the existing `hw-t0` lane is already pinned to `xlen: [32]` |

The two derived values in that table — the pair of cluster memory ports and
the write-through d-cache — are read off an elaboration of this shape; the
run and its counts are filed at
[T-G-5b-shape](../evidence/g100-t0-g3-2026-11-21/runs/T-G-5b-shape/record.md).
Sixteen sockets, two ports and one d-cache per socket are also what the
elaborated instance tree shows, not only what the toml computes.

Two facts about the frozen shape matter later. First, the L1s exist inside
`VX_socket` (icache and dcache per socket), so the SBA sits on the memory side
of a cache hierarchy, not on a core's ports as it does today. Second, the
cluster's memory ports are one 64 B line per request, which matches the test
SRAM's line width, so no width converter is needed — only an arbiter.

## 3. What exists and can be reused unchanged

| Piece | File | What the new top gets |
|---|---|---|
| JTAG TAP, DTM, DM, SBA, boot sequencer, KMU | [hw/rtl/dbg/](../../hw/rtl/dbg/) | the whole debug island: `VX_jtag_tap`, `VX_jtag_dtm`, `VX_dm`, `VX_dm_sba`, `VX_t0_boot`, `VX_kmu` |
| SBA address contract | [`VX_dm_sba.sv`](../../hw/rtl/dbg/VX_dm_sba.sv) | 32-bit word accesses inside `0x8000_0000–0x8003_FFFF` (`addr[31:18] == 14'h2000`), 64 B line requests with a 4-byte `byteen`; `sberror` 1/2/3/4 for timeout, out-of-range, misaligned, unsupported size |
| Boot sequencer | [`VX_t0_boot.sv`](../../hw/rtl/dbg/VX_t0_boot.sv) | 20 DCR writes then a KMU `start` pulse; `GRID_X/Y/Z` are already parameters, so 16 CTAs is a parameter value, not a change |
| Cluster | [`VX_cluster.sv`](../../hw/rtl/VX_cluster.sv) | 16 sockets, `VX_kmu_arb` broadcast, `VX_dcr_arb`, `VX_gbar_arb`, L2 passthru, 2 memory master ports, `busy` |
| Device barrier | [`VX_gbar_unit`](../../hw/rtl/mem/VX_gbar_unit.sv) | instantiable as-is; the T0 bench currently fakes it with `req_ready = 1`, which cannot serve a kernel that uses barriers |
| Test memory | [`VX_t0_test_sram.sv`](../../hw/rtl/dbg/VX_t0_test_sram.sv) | 4096 × 64 B (256 KiB), byte-enable writes, one outstanding request, `oob` on a decode miss |
| Bench driver and lane | [`hw/unittest/t0_dbg/`](../../hw/unittest/t0_dbg/), [`hw/unittest/Makefile`](../../hw/unittest/Makefile) `run-t0`, [`ci/testcases/unittest.yaml`](../../ci/testcases/unittest.yaml) `hw-t0` | DMI/SBA helpers, `load_boot_image`, `poll_sba`, the CI lane pattern to copy |
| RTL discovery | [`hw/unittest/common.mk`](../../hw/unittest/common.mk) | sources are discovered by include directory, so a new module in `hw/rtl/dbg/` needs no Makefile edit |

## 4. What must be new

### 4.1 A cluster top

A sibling of `VX_t0_dbg_top` in `hw/rtl/dbg/`: the same JTAG/DM/SBA/boot/KMU
island, with the single-core attachment replaced by one `VX_cluster`. Its
boundaries:

- `core_kmu_if` → `cluster.kmu_bus_if` (the island's KMU broadcasts; the
  cluster fans out to 16 sockets).
- `mem_bus_if[2]` ← the cluster's 2 memory master ports through the funnel of
  4.2, with the SBA as a third input.
- `cluster.dcr_bus_if` tied to an idle request (as
  `VX_t0_dbg_tb_top.sv` ties off the core's), unless the bench needs a DCR
  source; nothing in the boot path writes cluster DCRs.
- `cluster.gbar_bus_if` → `VX_gbar_unit`, so a barrier in the image retires
  instead of hanging.
- `cluster.reset = reset | ndmreset | ~boot_en`, the same expression the island
  uses for the core, so `ndmreset` also invalidates the L1s — the property a
  re-boot check relies on.
- Expose `boot_busy`, `boot_done`, `boot_error`, `cluster.busy`, and the
  funnel's `oob`/stall hooks the way the current TB exposes `sram_stall` and
  `sram_oob`.

### 4.2 A memory funnel: 2 cluster ports + SBA → 1 SRAM port

`VX_t0_mem_arb` arbitrates exactly two requestors and re-renders the response,
which is sound for one core that mints its own tag but not for sixteen L1s
that route responses by tag. The new module must:

- arbitrate SBA first, then the two cluster ports round-robin, with one
  outstanding request at a time (the SRAM is single-outstanding);
- pass `req_data` and `rsp_data` through whole, including the full tag, so a
  cluster response reaches the L1 that issued it;
- give the SBA the same starvation bound the single-core arbiter gives it
  today, so a polling bench cannot be locked out by fetch traffic.

### 4.3 A tag-preserving test memory

`VX_t0_test_sram` stores and returns a `UUID_WIDTH + 1` tag. The cluster's
memory ports carry `L2_MEM_TAG_WIDTH`, which is
`CACHE_BYPASS_TAG_WIDTH(L2_NUM_REQS, L2_MEM_PORTS, …)` — the L1 request index,
the line/word offset and the L2 tag — because the bypassed L2 has one request
port per socket L1 port and only 2 memory ports. Returning a truncated tag would misroute responses
between sockets. The SRAM's `TAG_W` must become a parameter (and the bench
must pass `L2_MEM_TAG_WIDTH`); this is a few lines and is the least obvious
piece of the whole job.

### 4.4 A per-core result map

A fixed window in the test SRAM, one word per core, keyed on something that is
actually unique per core. The candidates are not equivalent:

| Key | CSR | Unique per core? |
|---|---|---|
| `%coreid` | `VX_CSR_CORE_ID` = `0xCC2` | **Yes.** `VX_socket` binds `CORE_ID = SOCKET_ID * VX_CFG_SOCKET_SIZE + core_id`, and `SOCKET_ID = CLUSTER_ID * NUM_SOCKETS + socket_id` |
| `%ctaid` | `VX_CSR_CTA_ID` = `0xCD0` | No. It is the dispatcher slot (`assign cta_csrs.cta_id = cur_slot_r`), so every core reports 0 for its first CTA once they run in parallel |
| `%blockIdx.x` | `VX_CSR_CTA_BLOCK_ID_X` = `0xCD6` | Yes for a 16-CTA grid, because the KMU's global block index is broadcast per CTA, but it identifies the CTA, not the core that ran it |

Use `%coreid`: it is the property the row asserts. Layout: sentinel word at
`0x8000_2000 + 64 * core_id` and a done flag at `+4` in the same line, sixteen
entries to `0x8000_23FF`, with a guard word at
`0x8000_2000 + 64 * 16` that no core should ever touch. A 64 B stride gives
each core its own line, so a lost store cannot be hidden inside a line that
another core also touched, and an off-by-one core id lands on the guard
instead of on core 0.

Expected values must be distinct and derived from the core id, for example
`0xC0DE0000 | core_id` for the result and `0xC0DE1000 | core_id` for the flag.
Then a missing core, a duplicated store, or two cores aliased onto one address
all show up as a specific comparison failure rather than as a plausible word.

### 4.5 A small boot image

`t0_image.S` is a 4 KiB self-copying SRAM walker, sized for one core against a
private port. Through a single-outstanding SRAM shared by sixteen cores its
walk is both unnecessary and slow. The new image needs about 20 instructions:
read `%coreid`, read `%nthreads`/`%ncores` for the block shape if needed,
compute its expected word, store it, `fence`, store its flag, spin. It must be
linked at `0x80000000`, stay under the 4 KiB the loader asserts, and not use
the walker's self-copy trick (which exists only because that test overwrites
its own code lines).

### 4.6 A bench driver

Reuse `main.cpp`'s DMI/SBA helpers and the `hw-t0` lane pattern. Differences
from the single-core bench:

- clear the sixteen sentinels and the guard over SBA before boot;
- assert `boot_en`, wait for `boot_done`/`boot_error` with the sequencer's
  bound, then poll flags over SBA with a cycle budget and report the cycles
  used;
- read each result word **once** and compare against the expected value; do
  not poll-until-match on the result itself, which would accept a wrong word
  that later got overwritten;
- re-boot after `ndmreset` and repeat the readout once.

### 4.7 A test lane

A `t0_cluster` directory under `hw/unittest/`, a `run-t0-cluster` target in
`hw/unittest/Makefile`, and a `hw-t0-cluster` catalog entry pinned to
`xlen: [32]` with `touches: [hw/rtl, hw/unittest/t0_cluster]`, mirroring
`hw-t0`.

## 5. Checks the bench must make

1. **Elaboration** — the top elaborates at 1 cluster × 16 cores with 0
   `%Error` and no waived warnings, and the instance tree shows 16 sockets.
2. **SBA contract before boot** — word write/read; `0x8004_0000` returns
   `sberror = 2`; `0x8000_0002` returns `sberror = 3`; a stalled SRAM returns
   `sberror = 1` and the SBA recovers.
3. **Boot** — `boot_done` without `boot_error`, and all sixteen cores observe
   the launch (sixteen flags).
4. **16/16 result words** — every entry equals `0xC0DE0000 | core_id`, and the
   sixteen values are pairwise distinct.
5. **Aliasing guards** — no entry is still at its sentinel when all flags are
   set; the guard word one past the map is unchanged; exactly sixteen flags.
6. **Re-boot** — after `ndmreset`, the reload-then-boot sequence reproduces
   16/16, which catches one-shot bus and tag-routing bugs that a single run
   passes.
7. **Bounded time** — the run completes inside a stated cycle budget, with the
   observed count recorded; the number is a correctness bound, not a
   performance claim.

## 6. What this top will not prove

- **Not G-5 conformance.** It exercises one 16-core cluster boots and is
  readable; cluster memories, the L2 path and the 16-CTA TCU workload are
  T-G-5c and T-G-5e.
- **Not coherency.** The SBA reads memory on the far side of the L1s. At this
  shape the dcache is write-through, so a retired store is visible, but no
  ordering rule between an SBA read and an in-flight write-through is being
  proven here — that is T-G-5e's subject, and the top must not be cited as
  evidence for it.
- **Not a performance measurement.** One single-outstanding SRAM serializes
  sixteen cores' fetch traffic; cycle counts from this bench say nothing about
  the real memory system.
- **Not the `xrt` path.** It is a Verilator bench like the rest of
  `hw/unittest/`.

## 7. Risks and open questions

- **Tag width (highest risk).** Getting `TAG_W` wrong does not fail loudly; it
  routes a response to the wrong socket and shows up as a hung core. Check 6
  is the intended detector.
- **DCR tie-off.** With cluster DCRs idle, nothing flushes or configures the
  L1s. That is fine for a boot readout; if a later row needs a flush, the top
  must grow a DCR source rather than fake one.
- **Barrier unit.** Instantiating `VX_gbar_unit` costs an arbiter and a unit
  the cluster already expects; tying the port off instead would make any image
  with a barrier hang, and would be a trap for whoever reuses the top.
- **sv2v.** The bench path is Verilator-only, but the cluster's interface
  arrays are the kind of construct that already needed aliases elsewhere
  (see the DXA DCR and LMEM aliases in `VX_cluster.sv`); keep the new top to
  plain generate loops and interface ports.
- **Approver questions.** Is a 64 B result stride acceptable, or should the map
  pack sixteen words into one line? Should the re-boot check be part of
  T-G-5b or deferred to T-G-5d's relaunch row? Should the top also carry the
  host DCR port now, so T-G-5e does not need a second top?

## 8. Rough size and order of work

No change to `VX_cluster`, `VX_socket`, `VX_core` or the SBA is required; the
work is additive.

| Step | New or changed | Rough size |
|---|---|---|
| 1 | `VX_t0_test_sram` tag parameter | ~5 lines |
| 2 | Memory funnel module | ~100–130 lines |
| 3 | Cluster top | ~150–200 lines |
| 4 | Boot image | ~60 lines of RV32I assembly |
| 5 | Bench driver | ~150–200 lines of C++ |
| 6 | Makefile target and catalog lane | ~40 lines |
| 7 | Run at the frozen shape, file the log and its hash | one run |

Steps 1–2 are worth landing first and exercising with the existing single-core
bench, because they are the pieces that can break the current test; the cluster
top is then a wiring job over proven parts.

Steps 1–2 are implemented: `VX_t0_test_sram` takes a `TAG_WIDTH`, and
`VX_t0_mem_funnel` has replaced the two-requestor arbiter in the single-core
top at one port, so the existing `t0_dbg` bench exercises it unchanged and
passes. The two-port, 64-bit-tag shape elaborates but has no stimulus yet, so
rotation between two live cluster ports is still unproven; the
[run record](../evidence/g100-t0-g3-2026-11-21/runs/T-G-5b-funnel/record.md)
says exactly which checks that bench does and does not cover.
