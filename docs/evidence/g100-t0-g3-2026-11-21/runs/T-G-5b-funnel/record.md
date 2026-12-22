# T-G-5b-funnel — the tag parameter and the memory funnel, against t0_dbg

**Test ID:** none. This is steps 1 and 2 of the [16-core harness
note](../../../../proposals/g100_t0_g3_16core_harness_note.md) §8, not a G3 row
and not T-G-5b.
**Result:** the existing single-core `t0_dbg` bench **PASSES** with its memory
path running through the funnel, and the funnel plus the test memory elaborate
cleanly at a two-port, 64-bit-tag shape. No G3 row changes status.
**Run date:** 2026-11-30.
**Prepared by:** engineering agent; not an approver and not a signatory.

## What landed

| File | Change |
|---|---|
| `hw/rtl/dbg/VX_t0_test_sram.sv` | `TAG_WIDTH` parameter, default `UUID_WIDTH + 1`; the response tag register uses it instead of a fixed width |
| `hw/rtl/dbg/VX_t0_mem_funnel.sv` | new: SBA plus `NUM_PORTS` cluster ports into one memory port, SBA priority, rotating grant among the cluster ports, one request outstanding, full tag returned to the issuing port, response drained on reset |
| `hw/rtl/dbg/VX_t0_dbg_top.sv` | the single-core memory path now runs through `VX_t0_mem_funnel #(.NUM_PORTS(1))`; the core attach drives cluster port 0 |

`VX_t0_mem_arb.sv` is left in the tree and in its original state, but is no
longer in the datapath. It is cited by line in the signed-off ECC S0 evidence
(`docs/evidence/g100-t0-ecc-s0-2026-11-20/signoff.md`, row D12, and the debug
security review), so retiring it belongs with the cluster top that also
rewrites those citations, not with this step.

## How it was run

A copy of the clean export (`~/vx/head-t0`, `416a361ef`) was made as
`~/vx/funnel-t0`, the three files above were copied in, and the build was
reconfigured at XLEN 32 so its `VORTEX_HOME` pointed at the copy. The bench is
the unmodified `hw/unittest/t0_dbg` driver, image and checks; only the RTL it
elaborates changed.

```
make -C hw/unittest/t0_dbg        # Verilator 5.054, 19.6 s elab, 0 errors
./hw/unittest/t0_dbg/t0_dbg
PASSED - T0-A JTAG load/read, DMI busy, full-array walk and boot result
```

[run.log](run.log). That bench covers the SBA contract (word write/read,
out-of-range and misaligned error codes, timeout and recovery, `dmactive`
reset), the DMI/DTM checks, the 4096-line walking test through the core, and
the boot result word — all of it now through the funnel, including the SBA
reading while the core is fetching, which is the priority case.

The ports and tag width a cluster will need are not reachable from the
single-core bench, so they were elaborated separately: [probe.sv](probe.sv)
instantiates the funnel at `NUM_PORTS = 2` with `TAG_WIDTH = 64` and the test
memory at the same tag width, with all ports idle. Verilator 5.054 elaborates
it with no errors and no warnings ([probe.log](probe.log)).

## What this does and does not prove

Proven by simulation: the tag parameter does not change the bench's behaviour
at its default width; the funnel's grant, response routing, write-response
handling and reset drain carry every transaction the single-core bench makes,
including SBA priority against a fetching core.

Proven by elaboration only: the funnel's parameterisation at two ports and a
64-bit tag, and the test memory's wider tag register.

Not proven, and left to the cluster top: rotation between two *active* cluster
ports, a real wide tag travelling end to end, and any multi-core behaviour.
A two-port rotation has no witness until two requestors exist, which is step 3.

## Reproduction

```bash
# fresh copy, RTL swapped in, XLEN 32 build
cp -a ~/vx/head-t0 ~/vx/funnel-t0
cp <edited>/{VX_t0_dbg_top.sv,VX_t0_test_sram.sv,VX_t0_mem_funnel.sv} \
   ~/vx/funnel-t0/hw/rtl/dbg/
cd ~/vx/funnel-t0/build
../configure --xlen=32 --tooldir=/home/ubuntu/vx/tools --osversion=ubuntu/focal
make -C hw/unittest/t0_dbg && ./hw/unittest/t0_dbg/t0_dbg
```
