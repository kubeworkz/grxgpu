# T-G-5b — Boot 16 cores, 16/16 result words over SBA

**Test ID:** T-G-5b. **Tier:** L2 in the plan's index, but the readout the row
demands lives at L1 (see below).
**Result:** **BLOCKED — not run.** No bench in this tree boots more than one
core, and the readout the row specifies (16 result words over SBA) is on the
other side of a top that does not exist. No log is filed because nothing ran.
**Contract row:** G-5 (1 × 16 cluster and cluster memories), open conformance
item, in the Approved v1.0 contract (SHA-256
`6eed0cc55917238346446f2fe5c36b8dc1324cad5d733af5f26f432a0b4bd38d`).
**Plan method:** [T-G-5b row](../../../../proposals/g100_t0_g3_hardening_plan.md).
**Test owner:** System/SoC architect. **Run date:** none.
**Prepared by:** engineering agent; not an approver and not a signatory.

## Why it cannot run as written

T-G-5b needs three things at once: sixteen cores executing, a result word per
core, and SBA access to those sixteen words. This tree has each piece
separately and never together.

| Piece | Where it exists today | What it is wired to |
|---|---|---|
| A core that boots through the KMU | [`VX_t0_dbg_tb_top.sv`](../../../../../hw/unittest/t0_dbg/VX_t0_dbg_tb_top.sv) | exactly one `VX_core #(.CORE_ID(0))`, whose I/D interfaces go through one [`VX_t0_core_attach`](../../../../../hw/rtl/dbg/VX_t0_core_attach.sv) |
| SBA and its arbitration | [`VX_t0_dbg_top.sv`](../../../../../hw/rtl/dbg/VX_t0_dbg_top.sv) | one `VX_dm_sba` and one [`VX_t0_mem_arb`](../../../../../hw/rtl/dbg/VX_t0_mem_arb.sv) with two requestors: that core and the SBA |
| Sixteen cores in a cluster | [`VX_cluster.sv`](../../../../../hw/rtl/VX_cluster.sv) | sixteen sockets and their memory master ports; no SBA, no debug module, no boot sequencer |

Nothing under `hw/unittest/` instantiates `VX_cluster` at all — the cluster is
reached only through `Vortex` by the rtlsim driver — and the T0 island top
instantiates no cluster. So "boot 16 cores and read 16 words over SBA" is a
top-level wiring job, not a test invocation.

The plan's own tier assignment understates this: the SBA is L1 equipment and
the sixteen cores are L2 equipment, so the row implicitly asks for a top that
joins the two tiers. That is a plan-level observation, not a claim of
non-conformance, and it is recorded here because it is what blocks the row.

## What the shape check did establish

[T-G-5a](../T-G-5a/record.md) elaborated 1 cluster × 16 cores at the frozen
configuration with zero errors. The netlist side of "16 cores" therefore exists
and closes; what is missing is the harness that boots them and the SBA path
that reads them back.

## What closing it requires

1. A top that instantiates one `VX_cluster` at 16 cores and gives it a memory
   side the debug path can reach — that means either sixteen `VX_t0_core_attach`
   equivalents on the socket interfaces, or the test SRAM and SBA arbiter wired
   to the cluster's memory master port.
2. A KMU broadcast to sixteen cores with the boot sequencer's existing
   `boot_done`/`boot_error` semantics (today the sequencer drives one core).
3. A result map: a distinct word per core, written by that core, at a fixed
   address SBA can read without aliasing sixteen cores onto one word.
4. A bench that runs the existing `t0_image.S` shape per core, then reads
   16/16 words over SBA and compares each against the expected value — not a
   sample, and not a runtime-side comparison.

That is new RTL and a new bench, plus a model of a 16-core cluster with the T0
island attached. It is not a reconfiguration of anything that exists, which is
why this record stops at BLOCKED rather than reporting a 1-core result as a
partial pass.

## Nearest available evidence, explicitly not this row

Two things are within reach and neither is T-G-5b:

- The 8×16 traced `demo` run filed beside
  [`record.md`](../../../g100-8x16-facade-2026-11-25/record.md) booted 128 cores
  through the rtlsim runtime and passed, but the result words are compared by
  the host runtime, not over SBA, and the configuration is 8 clusters.
- The single-core T0-A bench reads result words over SBA and is the mechanism
  this row needs to extend from one core to sixteen.

## Open items

- **No log, no run.** Nothing was executed for this row.
- **No partial claim.** A 1-core SBA result is not 1/16 of a 16-core result and
  is not recorded as one.
