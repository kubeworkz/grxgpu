# G100 Pad-Ring and Package Pinout Checklist (Draft)

**Status:** Draft for IO-5 review. Planning only. No package, ball map,
foundry pad ring or purchase is frozen by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Provisional BGA package, pin budget, pinout and SI plan
are in [G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
§3-§4; this checklist remains open for package-owner signoff.
**Scope:** the IO-5 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
a checklist for the pad ring, ESD ring, BGA pinout, thermal pad and escape
routing for the first bonded-memory package.
**Related:** [Electrical Interface Spec](g100_electrical_interface_spec.md);
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md);
[I/O and ESD Library Checklist](g100_io_esd_library_checklist.md);
[Voltage-Domain and Level-Shifting Table](g100_voltage_domain_level_shifting_table.md);
[Memory PHY and Wrapper Checklist](g100_memory_phy_wrapper_checklist.md);
[T0 Interface Contract](g100_t0_interface_contract.md);
[Path B DRAM proposal](dram_path_b.md);
[G100 Production Baseline](g100_production_baseline.md).

Values marked **TBD** need the package owner, board layout, PHY vendor,
foundry library or thermal review.

---

## 1. Summary

1. **This package is a flip-chip BGA, not the T0-A QFN-128.** The common
   19 x 19 mm, 0.8 mm pitch package uses a 20 x 20 grid with a 6 x 6 center
   depopulation: 400 sites, 364 active balls. It bonds 150 signal balls for
   the four-channel target (136 memory plus 14 board-control signals) and uses
   82 signal balls for the two-channel bring-up (68 memory plus 14
   board-control signals), with channels 2 and 3 unbonded. It needs 214 power
   and ground balls. T0-A keeps its QFN-128 package with memory unbonded.
2. **The pad ring and the ESD ring are die-level choices.** They depend on the
   selected I/O library and PHY. The package must fit those cells and their
   spacing rules.
3. **The ball map is the contract between die, package and board.** Signal
   names and groups come from the electrical interface spec. Pin numbers are
   **TBD** until the package owner signs the ball map.
4. **The package owner owns the IO-5 gate.** The gate closes only when the
   package owner signs the pinout and power/ground budget, and the
   signal-integrity, power-integrity, IR-drop and thermal checks pass.
5. **No package order is authorized.** This checklist prepares the selection
   record and does not commit to a package vendor, ball count or price.

---

## 2. Input signal and pad budget

This is the draft budget from IO-1 through IO-4. Confirm every row before
the ball map freezes.

| Group | Signals | Count | Pad type | Domain | Notes |
|---|---|---:|---|---|---|
| JTAG | TCK, TMS, TDI, TDO, TRST_N | 5 | 3.3 V input or tri-state output | 3.3 V | Boundary-scan cells; TDO high-Z when not shifting |
| Clock / reset | clk, reset | 2 | Input | 3.3 V | Single-ended baseline; no clk_n ball in the 364-ball budget; a differential clock needs a rebudget |
| Boot | boot_en | 1 | Input with pull-down | 3.3 V | Strap sampled at reset |
| Test | test_mode | 1 | Input with default level | 3.3 V | DFT isolation |
| Status / debug | boot_busy, boot_done, boot_error, ndmreset, core_reset | 5 | Output | 3.3 V | Product or test-only retention **TBD** |
| Memory channel 0 (LPDDR5 x16) | DQ[15:0], DQS[1:0]_t/c, CA[6:0], CK_t/c, WCK_t/c, CS, RESET, ZQ | 34 | PHY-owned signal, bidir, output and analog ZQ | LPDDR5 and PHY rails | ZQ is an analog calibration pad |
| Memory channel 1 (LPDDR5 x16) | Same group as channel 0 | 34 | PHY-owned signal, bidir, output and analog ZQ | LPDDR5 and PHY rails | Second bring-up channel |
| Memory channel 2 (LPDDR5 x16) | Same group as channel 0 | 34 | PHY-owned signal, bidir, output and analog ZQ | LPDDR5 and PHY rails | Four-channel target only; unbonded in two-channel bring-up |
| Memory channel 3 (LPDDR5 x16) | Same group as channel 0 | 34 | PHY-owned signal, bidir, output and analog ZQ | LPDDR5 and PHY rails | Four-channel target only; unbonded in two-channel bring-up |

Signal totals:

| Configuration | Board control | Memory | Signal total |
|---|---:|---:|---:|
| Two-channel bring-up | 14 | 68 | **82** |
| Four-channel target | 14 | 136 | **150** |

The baseline uses a single-ended clock; no `clk_n` ball is allocated in the
364-active-ball budget, and a differential clock would need a new ball-budget
decision. The two-channel option leaves the 68 channel 2/3 memory balls
unbonded.

### 2.1 Power and ground ball budget

| Rail / group | Balls | Notes |
|---|---:|---|
| Ground | 100 | Return paths, high-speed pair reference, thermal/ground field and distributed ground |
| Core supply | 36 | Core logic, fabric, controller, shared cache if enabled |
| 3.3 V board I/O | 8 | JTAG, clock, reset, boot, test and status groups |
| PHY control | 16 | PHY control and DFI-side rail per PHY datasheet (D-08) |
| LPDDR5 VDD1 1.8 V | 12 | 3 balls per x16 channel |
| LPDDR5 VDD2 1.05 V | 16 | 4 balls per x16 channel |
| LPDDR5 VDDQ 0.5 V | 26 | Per-channel I/O supply, 6 balls per channel plus 2 common |
| **Power/ground total** | **214** | **150 signal + 214 power/ground = 364 active balls** |

The common package has 400 grid sites, 36 depopulated center sites and 364
active balls. The 214-ball power/ground allocation applies to both
configurations; the two-channel bring-up leaves the channel 2/3 signal balls
unbonded. Package and PI review must confirm the rail counts before freeze.

---

## 3. Pad-ring checklist

### 3.1 Die attach and pad arrangement

- [ ] Die attach is chosen: wire-bond BGA or flip-chip BGA. The task #7
      selection is flip-chip BGA; confirm pad pitch, pad opening, signal
      inductance and the 6400 MT/s memory interface.
- [ ] The pad ring has places for all 150 signal pads (four-channel) or 82
      signal pads (two-channel bring-up), the 214 power and ground pads, corner
      cells and fill cells.
- [ ] The PHY pad cells and the slow I/O cells fit the same pad-ring pitch and
      abutment rules.
- [ ] Pads are grouped to match the signal plan: four LPDDR5 channel groups
      near the PHY; channels 0 and 1 used for bring-up and channels 2 and 3
      unbonded in the two-channel build; JTAG, clock, reset, boot, test and
      status pins in a separate board-control area; ZQ pad isolated with its
      own ground return.
- [ ] High-speed memory pads are not mixed with the 3.3 V slow pads inside
      the same signal group.
- [ ] Boundary-scan cells sit on the functional digital I/O pads as required
      by IO-2 and IO-7.
- [ ] Test access pads or probe points needed by IO-7 have a ring location
      and do not break the ESD ring.

### 3.2 Power and ground pads

- [ ] The pad ring lists power and ground pads for every rail: core 36,
      3.3 V board I/O 8, PHY control 16, LPDDR5 VDD1 1.8 V 12, VDD2 1.05 V 16,
      VDDQ 0.5 V 26 (or the DDR4 fallback rails), and ground 100.
- [ ] Each rail has enough pads for its current and for IR drop, not only for
      the nominal voltage.
- [ ] Ground pads are placed next to high-speed memory pairs and around the
      clock pads to give a short return path.
- [ ] Decoupling pads or on-die decoupling cells listed in IO-2 have a place
      in the ring.
- [ ] Rail sequencing and inrush needs are recorded for the board and package
      review.
- [ ] Pad-ring rails do not create a path that drives one domain above its
      voltage limit during power-up, power-down or a fault.

### 3.3 ESD ring

- [ ] Every signal pad has a primary ESD clamp.
- [ ] Every power rail has a rail clamp, and every pair of rails that can be
      stressed together has a defined clamp path.
- [ ] The ESD bus or ring is continuous around the pad ring, including the
      corners and the fill cells.
- [ ] ESD cells meet the draft targets: HBM 2 kV, CDM 500 V and latch-up
      ±100 mA per JEDEC JESD78, or the foundry and PHY vendor approve a
      different class.
- [ ] PHY-owned ESD cells fit the same ring, clamp path and pad-to-pad spacing
      rules, or the PHY vendor documents an approved difference.
- [ ] No signal pad or test pad breaks the ring or bypasses its clamp.
- [ ] The fail-safe and hot-plug rules from IO-1 and IO-3 are met at the pad:
      no output drives a rail above its supply, and the board cannot drive an
      unpowered die through a signal pin.
- [ ] The ESD ring drawing and pad-to-pad spacing pass the package and
      foundry design-rule review.

---

## 4. BGA pinout checklist

- [ ] The BGA ball count, body size, pitch and rows/columns are stated and
      match the package owner's available option: 19 x 19 mm, 0.8 mm pitch,
      20 x 20 grid, 6 x 6 center depopulation, 400 sites, 364 active balls
      (150 signal and 214 power/ground).
- [ ] Every signal from the electrical interface spec has one ball and one
      net name. No signal is left unmapped and no ball is unassigned without a
      recorded reason.
- [ ] The 136 memory signals are arranged in four 34-signal channel groups
      near the PHY, on the package edge zones for escape. Channels 2 and 3 are
      unbonded in the two-channel bring-up. DQ byte lanes, DQS pairs, CK_t/c
      and WCK_t/c are arranged for clean pair routing and short return paths.
- [ ] ZQ has a short, isolated connection to its calibration resistor and a
      ground return for each channel; it is not routed through the memory
      signal field.
- [ ] The 14-signal board-control group (JTAG, clock, reset, boot, test,
      status) is placed for connector and test-point access, away from the
      high-speed memory pairs.
- [ ] Differential pairs (DQS_t/c, CK_t/c, WCK_t/c, and clk/clk_n if used)
      are assigned to adjacent balls with a ground reference.
- [ ] Power and ground balls are distributed across the array, not only at
      the edge: 100 ground, 36 core, 8 board I/O, 16 PHY control, 12 VDD1,
      16 VDD2 and 26 VDDQ. Every high-speed pair has nearby ground return
      balls.
- [ ] Ball assignment supports escape routing on the planned board stackup.
      Signals that need short, matched routes are not trapped in the inner
      rows.
- [ ] Pin numbering and net names match the IO-1 pin list exactly, so the
      package pinout, board schematic and BSDL use the same names.
- [ ] Unused or optional balls are marked with a keep-out or no-connect rule;
      in the two-channel bring-up, the 68 channel 2/3 memory balls are
      explicitly marked no-connect.
- [ ] The ball map has a revision number and a change record.

---

## 5. Thermal pad and thermal path checklist

- [ ] The package thermal path is chosen: exposed thermal pad/lid over the
      6 x 6 center depopulation, thermal balls or both. The die attach and
      thermal interface are named.
- [ ] The thermal pad or thermal ball field is sized for the 10 W envelope,
      with margin recorded from the thermal analysis.
- [ ] The thermal path has a defined connection to the board ground or
      thermal plane, with a documented number of thermal vias.
- [ ] The thermal pad does not block signal escape routing and does not break
      the ground return path of high-speed pairs.
- [ ] Solder coverage, void limits and reflow rules for the thermal pad are
      recorded for the board assembly review.
- [ ] Junction temperature and thermal resistance are estimated for the
      target ambient and airflow, including the PHY power from IO-4.
- [ ] The package body and thermal pad keep-outs are recorded for the board
      mechanical review.

---

## 6. Escape routing and board interface checklist

- [ ] The board stackup and layer count support escape routing for all balls
      at the selected pitch: 10-layer plan, 1.6 mm nominal, at least three
      continuous ground/reference planes, 0.8 mm BGA escape. Record the
      estimated layer count and via types.
- [ ] The memory group meets the impedance target from the board
      signal-integrity analysis, with continuous reference planes and
      return-path vias for every layer change.
- [ ] Length matching, skew and crosstalk limits for DQ, DQS, CK, WCK and CA
      are defined or linked to the board signal-integrity report.
- [ ] The 3.3 V board-control group has its own routing rules and does not
      cross the memory pair field without a reference plane.
- [ ] Power delivery from the board regulators to the balls meets the IR-drop
      target, with decoupling placement recorded for all 214 power/ground
      balls.
- [ ] Test points and headers for JTAG, clock, reset, boot, status and I/O
      loopback are reachable on the board without breaking high-speed routes.
- [ ] The board footprint, ball map and pin-1 marking match the package
      drawing and the IO-6 board schematic.
- [ ] The memory device footprints sit close enough to the PHY balls for the
      board signal-integrity budget on the four-channel target and the
      two-channel bring-up.
- [ ] The escape plan is checked with the actual package design rules, not
      only a generic BGA rule of thumb.

---

## 7. Package-owner gate

The IO-5 exit gate is owned by the package owner. Mark each line **Pass**,
**Fail** or **Open**.

- [ ] Pinout and ball map are frozen and signed by the package owner.
- [ ] Power and ground ball budget is signed for every rail: 100 ground,
      36 core, 8 board I/O, 16 PHY control, 12 VDD1, 16 VDD2 and 26 VDDQ
      (214 total).
- [ ] Pad-ring and ESD-ring drawings pass the foundry and package design-rule
      review.
- [ ] ESD and latch-up targets are confirmed for the slow I/O and PHY pads.
- [ ] Thermal path, thermal pad and junction-temperature estimate are signed.
- [ ] Signal-integrity review passes for the memory group, clock and control
      signals.
- [ ] Power-integrity and IR-drop analysis passes for every rail.
- [ ] Escape routing is feasible on the planned 10-layer board stackup and
      layer count.
- [ ] Package option is available on the selected process node, with lead time
      and tooling recorded and no order placed.
- [ ] T0-A QFN-128 package and its unbonded memory boundary are unchanged.
- [ ] IO-1 signal names, IO-4 PHY pad constraints and IO-6 board footprint
      inputs match the frozen pinout.
- [ ] The 150 signal / 214 power-ground / 364 active-ball budget matches
      [G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md).

---

## 8. Evidence and deliverables

Record these items for the IO-5 gate:

1. Pad-ring spec and pad list, including power, ground, corner, fill and test
   pads.
2. ESD ring diagram and clamp list, with the foundry and PHY confirmation.
3. BGA ball map with signal names, ball numbers and revision.
4. Power/ground ball budget and rail current estimate.
5. Thermal path drawing and thermal analysis summary.
6. Signal-integrity, power-integrity and IR-drop reports.
7. Escape routing plan and board stackup assumption.
8. Package mechanical drawing and land pattern.
9. Signed package-owner gate record.
10. Open-item list with an owner and target step for each item.

---

## 9. Open items

1. Die attach confirmation: flip-chip BGA selected for review; confirm pad
   pitch and pad opening.
2. Final clock and board-control retention: single-ended clock baseline, with
   no `clk_n` ball in the 364-ball budget; confirm status/debug pins stay in
   product or are test-only; any spare GPIO added.
3. Core, PHY and LPDDR5 rail current estimates and power sequence.
4. Final ball map, exact ball numbers and package availability for the
   19 x 19 mm, 0.8 mm pitch, 364-active-ball package (150 signal/214
   power-ground allocation fixed in the selection record).
5. Thermal path confirmation: exposed thermal pad/lid over the 6 x 6 center
   depopulation; confirm thermal vias or thermal balls.
6. Board stackup, layer count and impedance targets from board signal
   integrity (10-layer plan).
7. ESD and latch-up class confirmation from the foundry and PHY vendor.
8. PHY pad footprint and package compatibility.
9. Package lead time, tooling and cost, for the commercial review only.
10. Confirmation that T0-A keeps QFN-128 and the memory port unbonded.
