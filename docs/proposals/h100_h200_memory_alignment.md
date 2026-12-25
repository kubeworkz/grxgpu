# H100 / H200 Memory Alignment Plan

**Status:** Proposal. Planning only. No RTL, configuration, model or vendor
change is authorized by this document.
**Date:** 2026-12-23.
**Scope:** the memory hierarchy and device-memory path needed to move G100
toward the memory class of NVIDIA H100 and H200.
**Scope review (2026-12-23):** The H100/H200 comparison is a reference, not an
approved product target. The first milestone is only a config-driven
single-channel baseline. The next product target is a **wider multi-channel
LPDDR5 path** (Track L); **HBM3e is a separate long-term/stretch track**
(Track H) behind PDK, package, interposer and supplier-PHY gates. HBM3e
profiles, HBM multi-stack work and 50 MB shared LLC work stay behind the
Track H re-open gate (H-R) and H0/H1 in §4.
**Related:** [Path B DRAM proposal](dram_path_b.md) owns the first LPDDR5
channel and its verification; [G100 / Hopper Parity](g100_hopper_parity.md)
records F5; [memory controller and I/O plan](g100_memory_controller_and_io_driver_plan.md)
owns PHY, package and electrical work; [G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
records the LPDDR5 PHY/BGA/pinout/SI selection and the HBM3e evidence gate.

---

## 1. Target

The target is "Hopper-class memory", not a claim that G100 has Hopper silicon.

| GPU | Device memory | Peak bandwidth | On-chip cache | ECC |
|---|---|---|---|---|
| H100 SXM5 | 80 GB HBM3, 5 stacks | 3.35 TB/s | 50 MB L2 | SECDED |
| H200 SXM | 141 GB HBM3e, 6 stacks | 4.8 TB/s | Hopper memory system | SECDED |

The reference target has five parts:

1. Make the single-channel memory part and timing selection config-driven.
2. Raise the single-channel controller to complete DRAM rules: bank groups,
   refresh, timing coverage and enough work in flight.
3. Provide ECC/RAS with counter and fault reporting for the single channel.
4. Measure achieved bandwidth on a stated single-channel workload and
   configuration.
5. After the single-channel gate in §4, take the wider LPDDR5 product track:
   two channels first and four channels as the target option. The H100 50 MB
   L2 is a reference point, not an immediate design requirement.
6. Keep the HBM3e track separate. Re-open HBM3e only after the LPDDR5
   multi-channel product has a measured, passing memory fabric, recorded LLC
   behavior, a working driver/runtime path and an approved area/power budget.
   Add HBM3/HBM3e profiles, multi-stack HBM support and any shared LLC work
   only after the Track H re-open gate (H-R) and H0/H1 in §4 pass. Until then,
   do not build HBM3e as the next product target.

A bandwidth number is a result only after a stated workload, configuration and
driver measure it. Datasheet peak bandwidth is a ceiling, not an achievement.

---

## 2. State of the tree

| Area | Current state | Effect |
|---|---|---|
| Controller RTL | `VX_dram_ctrl.sv` is one channel, 64 B block, flat bank numbering, fixed timing parameters, request queue of 8, one active read/write sequence, SECDED with inline check bytes | Good first controller; not enough for bank-group timing, refresh scheduling or bandwidth hiding |
| Top attachment | `VX_dram_attach.sv` wires one controller and routes one DRAM window; `Vortex.sv` ties `refresh_req` to zero | Real refresh scheduling is missing; multi-channel routing is deferred |
| PHY boundary | `VX_dram_phy_wrapper.sv` is a command/data/training wrapper; the DRAM test uses a behavioral PHY | HBM PHY, interposer and package are supplier hard IP, not RTL |
| Memory model | `sim/common/dram_sim.cpp` selects HBM2, HBM3, LPDDR5 or DDR4 from `VX_DRAM_STD`; presets live in `sim/common/dram_configs.h` | Standard selection is an environment variable, not a configuration value; model and RTL can disagree |
| Platform config | `VX_config.toml` has an LPDDR5 geometry preset, DRAM disabled by default, L2 disabled by default and 1 MB when enabled | No configuration contract for single-channel part, timing and refresh settings |
| Last-level cache | Per-cluster L2 exists; global L3 exists and is disabled by default | No shared cache at the H100 capacity is enabled or measured; this is product-gated work |
| Existing proposals | Path B and the I/O plan cover the first LPDDR5 path and physical boundary | This plan builds on them; it does not replace them |

Some older documents still say that no DRAM controller exists. The controller,
attachment, PHY wrapper and controller bench have since landed. Those documents
need a status note when this plan starts.

### 2.1 Measured single-channel RTL utilization (2026-12-23)

The bounded `dram:rtl-bw-lpddr5-x16` gate runs `copybuf -n64` on 1 cluster ×
4 cores with one LPDDR5 x16 16 Gb channel at 6400 MT/s, a behavioral PHY and
inline ECC. The single-channel peak is 12.8 GB/s (32 B/cycle at 400 MHz).

| Metric | Value | Share of 12.8 GB/s peak |
|---|---:|---:|
| Active command window | 2.125 GB/s (5.312 B/cycle, 1735 cycles) | 16.6% |
| Active-window gate floor | 1.900 GB/s | 14.8% |
| Whole run, including idle and drain | 1.006 GB/s (2.514 B/cycle, 3666 cycles) | 7.9% |
| Whole-run gate floor | 0.900 GB/s | 7.0% |

The active window moves 9216 B in 144 block commands (72 data blocks and 72
inline-ECC check blocks). The SimX model stream baseline (`-n65536`) is
4.672 GB/s whole-run (11.681 B/cycle, 36.5% of peak). The RTLSim figure is a
bounded behavioral-PHY floor, not a physical LPDDR5 bus measurement. It leaves
large headroom before widening the channel count.

**Larger stream gate (2026-12-24).** The new `dram:rtl-stream-lpddr5-x16` case
runs `copybuf -n128` on the same bounded 1x4 shape after fixing the dense
data-column address map (3 column bits, 512 MiB window). With timer refresh
and an injected corrected ECC error inside the active window, it measures:

| Metric | `-n64` old gate | `-n128` larger gate |
|---|---:|---:|
| Active command window | 2.125 GB/s, 16.6% of peak | 1.946 GB/s, 15.2% of peak |
| Active-window floor | 1.900 GB/s | 1.800 GB/s and 14.0% utilization |
| Whole run, including idle and drain | 1.006 GB/s, 7.9% of peak | 1.613 GB/s, 12.6% of peak |
| Whole-run floor | 0.900 GB/s | 1.400 GB/s |
| Timer refs in active window | 0 | 1 |
| ECC corrected / uncorrected | 0 / 0 | 1 / 0 |

The larger workload doubles the moved blocks and raises whole-run utilization
from 7.9% to 12.6% while carrying reads, writes, one interleaved refresh and
inline-ECC check traffic. The old `rtl-bw-lpddr5-x16` case and its 1.9 / 0.9
GB/s floors stay unchanged. Evidence:
[memory-m2-large-stream-rtl-2026-12-24](../evidence/memory-m2-large-stream-rtl-2026-12-24/run-record.md).

---

## 3. Gaps to close

### In scope for the first milestone

| Gap | Needed for |
|---|---|
| Config-driven single-channel standard, geometry and timing selection | Comparable SimX and RTLSim configurations on one channel |
| Bank-group state and complete DRAM timing rules | Correct command scheduling, row and bank parallelism on one channel |
| Refresh timer and scheduler | Correct long-running operation without external refresh pulses |
| Multiple outstanding reads and writes, write buffering and merging | Bandwidth and latency hiding on one channel |
| ECC checks, error injection, counters and fault reporting | Reliability checks for the single-channel path |
| Software-visible counters and fault status | Debug, validation and acceptance tests |
| Single-channel stream benchmark and model parity | Measured baseline with a stated configuration |

### Behind the product gate

| Gap | Needed for |
|---|---|
| Multi-channel LPDDR5 geometry, interleave, address decode and routing (Track L) | Aggregate bandwidth above one channel on the product path |
| New HBM3/HBM3e and H100/H200 model profiles (Track H) | Comparing the stretch memory class in the model |
| HBM stack/channel geometry and fabric (Track H) | Aggregate HBM bandwidth, if the stretch track is approved |
| HBM timing rules and HBM ECC policy (Track H) | A product HBM path, if Track H is selected |
| Shared LLC sizing up to the H100 50 MB reference (Track H) | A product cache capacity and reuse target |
| LPDDR5 or HBM PHY, interposer, package and signal integrity | Physical product; outside the in-tree plan |

---

## 4. Phases and gates

### M0 — Freeze the target and single-channel configuration contract

- Record the target split: wider LPDDR5 (Track L) is the next product target;
  HBM3e (Track H) is a separate stretch track. Keep H100 and H200 as
  reference points; do not make both an immediate product requirement.
- Add `VX_config.toml` fields for the single-channel memory standard, channel
  width, density, bank groups, banks per group, rows, columns, timing profile,
  refresh profile and ECC mode.
- Make the resolved configuration the single source of truth for RTL and
  simulation. Keep environment overrides only as debug aids.
- Keep the single-channel shape for this milestone. Do not add HBM3e profiles,
  multi-stack model work or LLC changes here.

**Gate:** resolved configuration names every single-channel memory parameter;
default builds still use the existing low-end configuration; RTL and SimX read
the same values.

### M1 (first milestone) — Config-driven single-channel baseline

Implementation detail: [M1 single-channel plan](memory_m1_single_channel_plan.md).

- Pass the resolved configuration from SimX to `DramSim` instead of using
  `VX_DRAM_STD`.
- Use the existing single-channel presets only. Start with the LPDDR5 x16
  preset; keep existing HBM2, HBM3 and DDR4 cases unchanged.
- Add copy and stream cases that report bytes, cycles and achieved GB/s with
  the full configuration.
- Do not add H100/H200 profiles, HBM3e profiles or multi-stack configurations.

**Gate:** one single-channel stream case runs and reports a measured GB/s
figure with its full configuration; no existing DRAM case moves.

### M2 — Complete the single-channel controller

- Add bank-group state and timing rules: bank-group and bank timing, short and
  long delays, row activation limits and read/write turnaround.
- Add a refresh timer and scheduler. Connect `refresh_req` in the top level.
- Allow several outstanding reads and writes. Add write buffering, merging and
  drain policy so the controller can keep one channel busy.
- Keep the existing ECC path. Add ECC error injection, counters and fault
  reporting for the single-channel path. HBM-specific ECC belongs to Track H.
- Extend `hw/unittest/dram_ctrl/` with bank-group, refresh, concurrency,
  write-merge and ECC fault cases. Keep the protocol checker; weaken it only in
  negative tests that must fail.

**Gate:** the controller bench passes every case; one channel reaches the
utilization floor agreed in M0; existing DRAM smoke tests still pass.

### Track L — Wider LPDDR5 product track (recommended next target)

M0–M2 are the shared prerequisites and stay single-channel. All Track L work
starts after gate L0.

| Gate | Work | Gate to pass before the next |
|---|---|---|
| L0 | Close M1 and M2 on one channel | M1 and M2 pass; the bounded RTLSim gate passes the 1.9 GB/s active-window floor and the 0.9 GB/s whole-run floor; SimX/RTLSim parity holds; no multi-channel change yet |
| L1 | 2-channel LPDDR5 x16 bring-up (25.6 GB/s peak; 2 × 12.8 GB/s) | Product decision approves two channels and the area/power budget; attach, top and address map are parameterized; per-channel tags, refresh, ECC and counters work; fair arbitration between clusters and DXA; a 2-channel stream case reports measured GB/s with configuration; single-channel and HBM2-default cases do not move; parity holds within tolerance |
| L2 | 4-channel LPDDR5 x16 target option (51.2 GB/s peak; 8–16 GB capacity with 16–32 Gb devices) | Area, power and package pin budget approved for four channels; a 4-channel stream case reports measured GB/s; shared LLC sizing is decided from measured workload and SRAM area/power only if needed; 50 MB is not a target |
| L3 | Product integration and verification | LPDDR5 PHY supplier selected; package pin list signed per [Physical Memory Path Selection](g100_physical_memory_path_selection.md); long-run ECC and refresh injection pass; results are labelled model, board or silicon |

### Track H — HBM3e long-term / stretch track (separate, not next product target)

HBM3e does not block Track L, and Track L does not promise HBM. HBM3e stays
closed until the Track L product has all four re-open prerequisites below.
No Track H profile, RTL, vendor order or product commitment starts before
gate H-R and gate H0.

| Re-open prerequisite | Evidence required |
|---|---|
| R-L1: Measured, passing memory fabric | Four-channel LPDDR5 target (and two-channel bring-up where applicable) stream/copy cases report measured GB/s with full configuration; training/init, parity, refresh and ECC gates pass; results state model, board or silicon and include no failing memory-fabric gate |
| R-L2: LLC behavior | Shared-LLC behavior for the LPDDR5 product is measured and recorded, or a product decision records that no shared LLC is added; sizing follows measurement, and no HBM-class LLC target is implied |
| R-L3: Driver/runtime path | Driver and runtime load and run a stated workload through the multi-channel DRAM window on the product build path, with status, telemetry and error reporting; JTAG-only or model-only results do not count |
| R-L4: Approved area/power budget | Product decision approves the LPDDR5 multi-channel area, power, package and thermal budget for the target configuration; HBM3e estimates do not substitute for this approval |

| Gate | Work | Gate to pass before the next |
|---|---|---|
| H-R | Re-open gate | Track L product evidence R-L1 through R-L4 is complete and recorded | All four prerequisites are met before H0 work starts |
| H0 | Supplier and physical gate | Named advanced node/PDK, HBM3e PHY hard IP quote, silicon interposer and package path, power-delivery and signal-integrity plan, and a reviewed JEDEC or vendor timing profile and channel map; the required evidence is listed in [Physical Memory Path Selection](g100_physical_memory_path_selection.md) §6 |
| H1 | Model profiles and ECC policy | HBM3e profiles added and marked approximate until a reviewed profile exists; HBM on-die/stack ECC forwarding, counters, injection and fault behavior defined and approved. Policy is recorded in [DRAM ECC reporting](../designs/dram_ecc_reporting.md); HBM3e profiles and RTL remain gated |
| H2 | Multi-stack fabric and optional shared LLC | Address decode for stack, channel, pseudo-channel, bank group, bank, row and column; per-channel tags and fair arbitration; selected stack profile runs a stream kernel with measured GB/s; shared-LLC test passes if in scope, sized from measurement; existing SRAM and LPDDR5 paths still pass; SimX/RTLSim parity holds |
| H3 | Full-scale verification and prototype | Run the selected 5-stack or 6-stack-like profile where the part confirms its channel map; working sets larger than the selected LLC; single-bit, double-bit and refresh collision injection; U55C board HBM used as the prototype stand-in and labelled prototype |
| H4 | Physical HBM path | Outside this proposal: HBM PHY hard IP, silicon interposer, package design, training, power delivery and signal-integrity signoff; no in-tree result closes it and the evidence gate is in [Physical Memory Path Selection](g100_physical_memory_path_selection.md) §6 |

### Product gate

Track L gates start when M1 and M2 pass and one channel reaches the agreed
stream-efficiency floors in §2.1. Track H gates need the Track L product
re-open gate H-R (measured, passing memory fabric, LLC behavior, driver/runtime
path and approved area/power budget), their own product decision, and the
supplier and package conditions in H0. Until the relevant track gate passes,
do not add HBM3e or H100/H200 profiles, multi-stack HBM work, multi-channel
work beyond the active Track L gate, or a 50 MB shared LLC. Until H-R and H0
pass, do not build HBM3e as the next product target.

---

## 5. Main touch points

### First milestone and single-channel work

| File or block | Planned change |
|---|---|
| `VX_config.toml` | Single-channel part, geometry, timing, refresh and ECC settings |
| `hw/rtl/VX_gpu_pkg.sv` | Single-channel geometry parameters |
| `hw/rtl/Vortex.sv` | Refresh connection and status readout |
| `hw/rtl/mem/VX_dram_attach.sv` | Single-channel routing and refresh connection |
| `hw/rtl/mem/VX_dram_ctrl.sv` | Bank groups, timing, refresh, more in-flight work and ECC checks |
| `hw/rtl/mem/VX_dram_phy_wrapper.sv` | Single-channel PHY boundary and status signals |
| `sim/common/dram_sim.cpp`, `sim/common/dram_configs.h` | Config-driven selection of existing single-channel presets |
| `sim/simx/mem/` | Pass resolved single-channel memory configuration |
| `hw/unittest/dram_ctrl/`, `hw/unittest/dram_top/` | Bank-group, refresh, ECC, concurrency and smoke checks |
| `tests/regression/`, `ci/testcases/` | Single-channel stream/copy bandwidth and parity cases |
| `docs/` | Status notes in Path B and Hopper parity when old claims change |

### Track L product-gated work (wider LPDDR5)

| File or block | Planned change |
|---|---|
| `VX_config.toml` | Channel count and width, package pin plan and optional LLC sizing after L0/L1 |
| `hw/rtl/Vortex.sv`, `VX_dram_attach.sv` | Multi-channel attachment, channel decode and response routing |
| `hw/rtl/Vortex.sv`, `hw/rtl/libs/` | Fair arbitration between clusters and DXA across channels |
| `hw/rtl/mem/VX_dram_phy_wrapper.sv` | Channelized PHY boundary and training/status signals |
| `sim/simx/mem/`, `sim/common/` | Multi-channel LPDDR5 model and interleave |
| `hw/unittest/`, `tests/regression/`, `ci/testcases/` | Multi-channel stream, ECC and refresh checks |

### Track H product-gated work (HBM3e)

| File or block | Planned change |
|---|---|
| `VX_config.toml` | HBM3e profile, multi-stack geometry and LLC sizing only after H0/H1 |
| `hw/rtl/Vortex.sv`, `VX_dram_attach.sv` | Multi-stack and pseudo-channel attachment and routing |
| `hw/rtl/mem/VX_dram_ctrl.sv` | HBM timing and HBM ECC policy when selected |
| `sim/common/dram_sim.cpp`, `sim/common/dram_configs.h` | HBM3/HBM3e and H100/H200 profiles and multi-stack model work |
| `hw/rtl/mem/VX_dram_phy_wrapper.sv` | HBM PHY boundary and training/status signals |
| `hw/unittest/`, `tests/regression/`, `ci/testcases/` | Multi-stack, optional LLC and full-scale prototype checks |

---

## 6. Risks and open decisions

1. **Model fidelity (Track H).** The vendored model has HBM3, not a reviewed
   HBM3e profile. An approximate HBM3e profile can guide architecture work only
   after gate H0, and it is not timing signoff.
2. **ECC policy (product-gated for HBM).** HBM3/HBM3e adds on-die ECC and
   stack-level reliability. The policy is decided in
   [DRAM ECC reporting](../designs/dram_ecc_reporting.md): on-die ECC is
   opaque and not forwarded; each channel/pseudo-channel keeps independent
   controller SECDED counters and flags; software sees per-channel status with
   no merged hardware status. The HBM ECC path stays gated until H0/H1.
3. **LLC area (product-gated).** A 50 MB cache is a product-node area decision.
   It is not a configuration target for the first milestone and not a promise
   for the 28 nm T0 baseline.
4. **Exact HBM channel map (product-gated).** Confirm the number of stacks,
   channels and pseudo-channels from the selected part datasheet before freezing
   profiles.
5. **Physical boundary.** HBM PHY, interposer and package are external work.
   They must not block in-tree single-channel work, and model results must not
   be presented as physical validation. LPDDR5 physical path selections are in
   [Physical Memory Path Selection](g100_physical_memory_path_selection.md);
   HBM3e remains behind H0/H1/H4.
6. **Scope control.** Host links, NVLink, MIG partitioning and confidential
   computing are separate features. Add them only if a product requirement
   names them.
7. **Track separation.** A Track L result does not authorize Track H work, and
   a Track H decision does not freeze Track L. Do not mix the two tracks in one
   change or one budget. HBM3e re-open requires all four H-R prerequisites
   (R-L1 to R-L4) plus H0/H1/H4.

---

## 7. First three actions

1. Record the target split: wider LPDDR5 is Track L, the next product target;
   HBM3e is Track H, a separate long-term/stretch track.
2. Close M1 and M2 on one channel and pass the bounded RTLSim floors (1.9 GB/s
   active window, 0.9 GB/s whole run) before opening gate L0 and Track L
   multi-channel work.
3. Start Track L with the 2-channel LPDDR5 x16 bring-up after L0; keep the
   4-channel target option and Track H behind their own budgets and gates.
4. Keep HBM3e closed until the LPDDR5 multi-channel product meets R-L1 to R-L4
   and gate H-R.

---

## 8. References

- NVIDIA H100 SXM / H200 SXM memory specifications:
  <https://docs.nvidia.com/reference-architectures/hgx-ai-factory-h100-h200-b200/components>
- NVIDIA Hopper architecture in depth (H100 50 MB L2, HBM3 controllers):
  <https://developer.nvidia.com/blog/nvidia-hopper-architecture-in-depth>
- NVIDIA H200 product specifications (141 GB HBM3e, 4.8 TB/s):
  <https://www.nvidia.com/en-us/data-center/h200/>
