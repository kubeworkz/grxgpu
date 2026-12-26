# G100 Physical Memory Path Selection — LPDDR5 PHY, BGA Package, Pinout and Signal Integrity

**Status:** Selection record and proposal. Planning only. No PHY license,
package order, foundry slot, tapeout or product commitment is authorized by
this document.
**Date:** 2026-12-25.
**Update 2026-12-26:** D-11 selects the differential `clk`/`clk_n` clock path.
The provisional budget is 151 signal / 213 power-ground balls on the same 364
active balls; one ground ball is proposed for `clk_n`. D-34 and PI must confirm.
**Scope:** the first bonded-memory package revision for the multi-channel
LPDDR5 product path: PHY supplier selection, BGA package, signal/power/ground
pin budget, pinout plan and signal-integrity plan. It also records the minimum
supplier evidence needed before an HBM3e product commitment.
**Related:** [Path B DRAM proposal](dram_path_b.md);
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md);
[Memory PHY and Wrapper Checklist](g100_memory_phy_wrapper_checklist.md);
[Pad-Ring and Package Pinout Checklist](g100_pad_ring_package_checklist.md);
[Electrical Interface Spec](g100_electrical_interface_spec.md);
[IO Decision Register](g100_io_decision_register.md);
[DRAM ECC Reporting and HBM3e Policy](../designs/dram_ecc_reporting.md);
[H100 / H200 Memory Alignment Plan](h100_h200_memory_alignment.md).

Values below are planning selections, not supplier quotes or signoff results.
The process node and PDK revision (D-01) remain open. The selected PHY,
package and thermal paths are not ordered or frozen until the package owner
and supplier confirm them.

---

## 1. Summary

1. **Target memory interface:** four LPDDR5 x16 channels at 6400 MT/s
   (51.2 GB/s peak), with a two-channel bring-up option (25.6 GB/s peak) on
   the same package and ball map. This is the Track L product target; HBM3e is
   a separate stretch track, not the next product target.
2. **PHY supplier:** select **Synopsys DesignWare LPDDR5/4/4X PHY** as the
   primary supplier for quote and qualification. Its public product data
   lists LPDDR5 operation up to 6400 Mbps, a DFI 5.0 controller interface,
   embedded calibration/training, and an optional dual-channel architecture.
   Two dual-channel macros cover the four-channel target; one covers the
   two-channel bring-up option. **Cadence LPDDR5/4X PHY** is the alternate
   supplier; **Innosilicon LPDDR5/5X/4/4X PHY** is the second alternate.
   This selection is conditional on node/PDK availability (D-01, D-22), a
   written quote, license approval (D-30), and confirmation that the vendor
   accepts the Path B controller across the DFI-style boundary (D-23, risk
   R4).
3. **BGA package:** select one common **19 x 19 mm, 0.8 mm pitch, 20 x 20
   ball-grid flip-chip BGA** with a 6 x 6 depopulated center for the thermal
   pad/lid and under-die decoupling: 400 grid sites, 364 active balls. The
   two-channel bring-up and four-channel target use the same package and ball
   map. The two-channel option leaves channels 2 and 3 unbonded.
4. **Pin budget:** 151 signal balls and 213 power/ground balls after the D-11
   differential clock. Signal balls are 136 memory pins (4 x 34) plus 15
   board-control pins (`clk` and `clk_n`). Power/ground is 99 ground, 36 core,
   8 board I/O, 16 PHY control, 12 LPDDR5 VDD1, 16 VDD2 and 26 VDDQ balls.
   One ground ball is reassigned to `clk_n`; PI and the package owner must
   confirm it.
5. **Signal integrity:** a 10-layer board stackup plan with dedicated ground
   reference planes, per-channel edge escape, differential CK/WCK/DQS routing
   rules, per-channel ZQ isolation, pre-layout and post-layout SI/PI analysis,
   and first-article eye/training measurement. The board SI/PI engineer and
   package owner must sign the final stackup, ball map and limits.
6. **T0-A boundary:** **unchanged.** T0-A remains JTAG plus the 256 KB test
   SRAM on QFN-128 with the memory port unbonded. Bonded memory belongs to
   this later package revision (T0-B or first product revision), not to T0-A.
7. **HBM3e gate:** HBM3e is not the next product target. Re-open it only after
   the LPDDR5 multi-channel product has measured, passing memory fabric, LLC
   behavior, a driver/runtime path and an approved area/power budget, plus
   supplier PHY, silicon interposer, package, thermal and PDK evidence. Both
   parts of the gate are recorded in §6 and keep Track H at H-R/H0/H1/H4.

---

## 2. LPDDR5 PHY supplier selection

### 2.1 Candidate comparison

| Candidate | Public capability relevant to this path | Role |
|---|---|---|
| **Synopsys DesignWare LPDDR5/4/4X PHY** | LPDDR5 up to 6400 Mbps; DFI 5.0 controller interface; embedded calibration processor and training; optional dual-channel architecture for two independent channels in less area than two separate PHYs | **Primary** for quote and qualification |
| **Cadence LPDDR5/4X PHY** | LPDDR5 operation up to 6400 Mbps; DFI 5.0/5.1 class controller interface; public TSMC 7 nm brochure states it can connect to a third-party DFI-compliant memory controller | **Alternate** |
| **Innosilicon LPDDR5/5X/4/4X PHY** | LPDDR5 up to 6400 Mbps; DFI 4.0/4.1/5.0 support; x16/x32/x64 data path; discrete memory package support | **Second alternate** |

Public product references (accessed 2026-12-25, not quotes or node
availability statements):

- Synopsys LPDDR5/4/4X PHY:
  <https://www.synopsys.com/designware-ip/interface-ip/ddr/lpddr54-phy.html>
- Cadence LPDDR5/4X PHY for TSMC 7 nm:
  <https://www.cadence.com/en_US/home/resources/brochures/lpddr-5-4X-4-phy-ip-tsmc-7nm-br.html>
- Innosilicon LPDDR5/5X/4/4X PHY and controller:
  <https://innosilicon.com/ip-solution/lpddr5x>

### 2.2 Selection and conditions

- Select the Synopsys LPDDR5/4/4X PHY as the primary path for formal quote,
  node availability confirmation and wrapper integration. Use two dual-channel
  macros for the four-channel target and one for the two-channel bring-up
  option, if the selected node's configuration supports that arrangement.
- Keep Cadence as the alternate if the primary cannot meet the node,
  dual-channel, DFI-version, power or license conditions. Keep Innosilicon as
  the second alternate.
- The PHY must support LPDDR5 x16 at 6400 MT/s, the selected DRAM part family
  and the Path B controller boundary. It owns CK/WCK generation, DQ/DQS
  drive and termination, ZQ calibration, training and PHY test modes.
- Confirm in the quote that the vendor allows a separate controller across
  the DFI-style boundary. If the vendor requires its paired controller,
  record the change before Path B B2.2 locks the wrapper. This is risk R4 and
  decision D-23.
- Prove the exact DFI signal map, clock ratio, reset order and training
  handshake in the wrapper integration spec (D-25, D-26).
- Hold the existing DDR4 x16 fallback trigger: no LPDDR5 PHY available at the
  selected node, or its power/pin cost breaks the budget.
- Do not order, license or represent a supplier as selected for silicon until
  D-01, D-22, D-23 and D-30 close. No purchase is authorized here.

---

## 3. BGA package and pin budget

### 3.1 Package selection

| Item | Selection |
|---|---|
| Package class | Flip-chip BGA (not T0-A QFN-128) |
| Body / pitch | 19 x 19 mm nominal, 0.8 mm pitch |
| Ball grid | 20 x 20 = 400 sites, 6 x 6 center depopulated = 36 sites, 364 active balls |
| Die attach | Flip-chip for pad pitch, inductance and 6400 MT/s signal integrity; no wire-bond option for this target |
| Thermal path | Exposed central thermal pad/lid over the depopulated center, with thermal vias to the board thermal plane; confirm with package/thermal analysis (D-35) |
| Package reuse | One common package and ball map for four-channel target and two-channel bring-up; two-channel option leaves channels 2 and 3 unbonded |
| T0-A package | QFN-128 unchanged; memory port remains unbonded |

The package vendor, availability at the selected node, lead time, tooling and
cost remain for the package owner and commercial review (D-32). Exact ball
numbers are assigned when the package owner freezes the ball map (D-34).

### 3.2 Signal pin budget

| Group | Signals | Count | Notes |
|---|---|---:|---|
| LPDDR5 channel 0 | DQ[15:0], DQS_t/c[1:0], CA[6:0], CK_t/c, WCK_t/c, CS, RESET, ZQ | 34 | x16 channel |
| LPDDR5 channel 1 | Same group as channel 0 | 34 | x16 channel |
| LPDDR5 channel 2 | Same group as channel 0 | 34 | Populated on four-channel target; unbonded on two-channel bring-up |
| LPDDR5 channel 3 | Same group as channel 0 | 34 | Populated on four-channel target; unbonded on two-channel bring-up |
| Board control | TCK, TMS, TDI, TDO, TRST_N, clk, clk_n, reset, boot_en, test_mode, boot_busy, boot_done, boot_error, ndmreset, core_reset | 15 | Differential 400 MHz LVDS clock on clk/clk_n; one ground ball reassigned to clk_n |
| **Total signal balls** | | **151** | **83** used by two-channel bring-up; 68 memory balls unbonded |

### 3.3 Power and ground ball budget

| Rail / group | Balls | Purpose |
|---|---:|---|
| Ground | 99 | Return paths, high-speed pair reference, thermal/ground field and distributed ground; one ball moved to clk_n |
| Core supply | 36 | Core logic, fabric, controller, shared cache if enabled |
| 3.3 V board I/O | 8 | JTAG, clock, reset, boot, test and status groups |
| PHY control | 16 | PHY control and DFI-side rail per PHY datasheet (D-08) |
| LPDDR5 VDD1 1.8 V | 12 | 3 balls per x16 channel |
| LPDDR5 VDD2 1.05 V | 16 | 4 balls per x16 channel |
| LPDDR5 VDDQ 0.5 V | 26 | Per-channel I/O supply, 6 balls per channel plus 2 common |
| **Total power/ground balls** | **213** | **151 signal + 213 power/ground = 364 active balls** |

These counts are a first allocation for package and PI review, not a frozen
ball map. The PHY and LPDDR5 datasheets must confirm the rail list, current
estimates and voltage tolerances (D-08, D-38). The package owner must confirm
that the 213 power/ground balls meet the IR-drop target and that one ground
ball can move to `clk_n`; if not, a package or grid change reopens D-32.

### 3.4 Pinout plan

The ball map uses the 20 x 20 grid outside the 6 x 6 center keep-out:

- **Channel quadrants:** place each 34-signal LPDDR5 channel in one edge
  quadrant/zone so its DQ, DQS, CK, WCK, CA, CS, RESET and ZQ balls face its
  DRAM device and escape on the outer rows. Do not place high-speed memory
  balls in the inner rows behind the center keep-out.
- **Channel order:** channel 0 and channel 1 on opposite or adjacent edges for
  the two-channel bring-up option; channels 2 and 3 use the remaining edge
  zones so the same board can depopulate them for the two-channel build.
- **Differential pairs:** assign DQS_t/c, CK_t/c and WCK_t/c to adjacent balls
  with a ground ball next to each pair. Assign `clk` and `clk_n` to adjacent
  balls with a ground reference in the board-control zone. Keep ZQ isolated at
  the edge with a short connection to its calibration resistor and a ground
  return.
- **Board control:** place JTAG, clock, reset, boot, test and status balls in
  one corner/edge zone for connector and test-point access, away from
  high-speed memory pairs.
- **Power and ground:** distribute ground and rail balls across the array and
  around each memory channel; place decoupling under or near the center field;
  keep the thermal pad clear of signal escape routes.
- **Ball-map revision:** the frozen map needs a revision number, pin/net names
  matching the electrical interface spec, and package-owner signature. This
  document fixes the grouping and counts, not the final ball coordinates.

---

## 4. Signal-integrity and power-integrity plan

| Area | Plan | Gate evidence |
|---|---|---|
| Board stackup | 10-layer, 1.6 mm nominal thickness, at least three continuous ground/reference planes, outer layers for memory escape and inner layers for power/ground; final stackup from board SI/PI analysis | Board stackup drawing and impedance table signed by SI/PI |
| Escape routing | 0.8 mm BGA escape with memory signals on outer rows; use microvias/HDI only if the package owner confirms the stackup; keep each channel contiguous to its DRAM footprint | Escape study and layer-count review |
| Impedance | Single-ended DQ/CA target 50 ohm +/-10%; differential DQS/CK/WCK target 100 ohm +/-10%; override only from PHY/DRAM datasheet and SI report | Pre-layout and post-layout impedance check |
| Length and skew | Keep DQ within each byte lane matched, DQS aligned to its byte lane, and CK/WCK pairs matched; set final length/skew limits from the PHY/DRAM timing budget and post-layout SI | SI report with flight-time/skew table per channel |
| Return paths and crosstalk | Ground ball/return via near every DQS/CK/WCK pair and every layer change; no split-plane crossings under memory signals; keep CA/CS/RESET away from DQ pairs; keep ZQ isolated | Post-layout SI report for crosstalk and return-path checks |
| Power integrity | Per-channel decoupling, rail ripple and IR-drop analysis for core, 3.3 V, PHY and LPDDR5 rails; verify the 213 power/ground ball allocation, the ground-to-clk_n reassignment and power-up sequencing | PI/IR-drop report and regulator/sequencing review |
| PHY models | Use selected vendor PHY IBIS/SPICE and package models; vendor training/calibration signoff models for pre-silicon checks | Model list and IC-1/IC-3 simulation plan |
| Measurement | Leave test points for rails, clock, JTAG and I/O loopback; no long probe stubs on DQ/DQS/CK/WCK; measure memory eye/training on first article | First-article measurement record labeled board/silicon |
| Signoff rule | No package freeze or order until package owner signs pinout and power/ground budget and SI/PI review passes; any unsupported channel/rate claim is recorded as open | IO-5 gate record |

The signal-integrity plan does not replace the PHY vendor's compliance and
package/board signoff. It defines the inputs and review gates owned by the
program. Any change to channel count, rate, package or stackup reopens the
affected SI/PI analysis.

---

## 5. T0-A boundary and rollout

- **T0-A stays exactly as frozen:** QFN-128, JTAG only, 256 KB test SRAM,
  memory port unbonded, no memory balls. This selection does not change the
  T0-A v1 interface contract or package.
- **First bonded-memory revision:** this flip-chip BGA package supports the
  two-channel bring-up option first, then the four-channel target on the same
  package and ball map.
- **Bring-up order:** 2-channel LPDDR5 x16 board and PHY bring-up, then
  4-channel population, with the same PHY supplier and wrapper boundary.
- **Commercial hold:** package/OSAT choice, PHY license, foundry slot and
  tapeout remain under the existing approval flow (D-30, D-32, G4).

---

## 6. HBM3e re-open gate and minimum evidence before any product commitment

HBM3e is a separate Track H stretch path, not the next product target. This
record selects no HBM3e supplier, stack, interposer or package and adds no
HBM3e profile or RTL. HBM3e stays closed until the LPDDR5 multi-channel product
has all four Track L prerequisites:

| Prerequisite | Evidence | Owner / gate |
|---|---|---|
| Measured, passing memory fabric | Four-channel LPDDR5 target (and two-channel bring-up where applicable) stream/copy results with full configuration; training/init, parity, refresh and ECC gates pass; labeled model, board or silicon | VER + CTRL / Track L L2-L3 |
| LLC behavior | Shared-LLC behavior measured and recorded, or product decision records that no shared LLC is added; sizing from measurement | SoC + VER + COM / Track L L2-L3 |
| Driver/runtime path | Driver and runtime load and run a stated workload through the multi-channel DRAM window on the product build path, with status, telemetry and error reporting | Runtime + Driver + VER / Track L L3 |
| Approved area/power budget | Product decision approves LPDDR5 multi-channel area, power, package and thermal budget for the target configuration | Product + SI/PI + PKG / Track L L2-L3 |

After Track L prerequisites exist, the following supplier and physical evidence
is required at H0/H1/H4 before any HBM3e product commitment:

| Evidence | Required content | Owner / gate |
|---|---|---|
| Supplier PHY | Named HBM3e PHY hard IP, node/PDK compatibility, channel/pseudo-channel mapping, DFI/controller boundary, quote and license status | Foundry + PHY + COM / H0 |
| Silicon interposer and package | Interposer/stack geometry, TSV/microbump/bridge path, package body and ball map, assembly/test path, supplier confirmation | PKG + SI/PI / H0, H4 |
| Thermal | Stack/interposer/package thermal model, power map, cooling boundary and measured or supplier-validated thermal evidence for the target envelope | SI/PI + PKG / H0, H4 |
| PDK evidence | Named advanced node/PDK revision, HBM PHY IP availability, libraries/corners, extraction/signoff decks and rights | Foundry + COM / H0 |
| Power delivery and SI/PI | HBM rail plan, decoupling, IR-drop/ripple and signal-integrity plan for the stack/interposer/package | SI/PI / H0, H4 |
| Timing/channel profile | Reviewed JEDEC or vendor timing profile, stack/channel/pseudo-channel map and refresh/ECC assumptions | SoC + VER / H0, H1 |
| ECC behavior | HBM3e on-die/stack ECC policy and software-visible fault behavior per [DRAM ECC Reporting](../designs/dram_ecc_reporting.md) | SoC + VER / H1 |

Until the four Track L prerequisites and the H0 evidence exist, do not build
an HBM3e product target, buy HBM3e IP, freeze an HBM package or present an
HBM3e bandwidth figure as a result. The HBM3e ECC policy is decided, but the
HBM3e path remains gated.

---

## 7. Open items and next steps

| Step | Action | Exit / evidence |
|---|---|---|
| P-1 | Confirm node/PDK (D-01) and LPDDR5 PHY availability at that node (D-22) | Written foundry/vendor availability note |
| P-2 | Request quotes and license terms from the primary and alternates (D-23, D-30) | Quote comparison and license review; no order |
| P-3 | Confirm separate-controller permission and DFI 5.0/5.1 signal map (D-23, D-25) | Vendor confirmation and wrapper integration spec |
| P-4 | Package owner confirms 19 x 19 mm 0.8 mm 364-ball BGA option, lead time and cost (D-32, D-33) | Package owner record; no order |
| P-5 | Freeze provisional ball map, 151 signal / 213 power-ground allocation and thermal pad (D-34, D-35); confirm the ground-to-clk_n reassignment (D-11) | Revisioned ball map with pin/net names |
| P-6 | Run pre-layout and post-layout SI/PI review, escape study and rail current estimates (D-36, D-37, D-38) | SI/PI/IR-drop report signed by owner |
| P-7 | Confirm T0-A QFN-128 boundary remains unchanged (D-40) | Interface contract signoff |
| P-8 | Keep HBM3e closed until the Track L prerequisites and §6 H0 evidence exist; do not build HBM3e as the next product target | Track H H-R/H0 gate record |

No RTL, `VX_config.toml`, simulation case, package file or board file is
changed by this selection record.
