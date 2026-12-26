# G100 Pad-Ring and Package Pinout Checklist (Draft)

**Status:** Draft for IO-5 review. Planning only. No package, ball map,
foundry pad ring or purchase is frozen by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Provisional BGA package, pin budget, pinout and SI plan
are in [G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
§3-§4; this checklist remains open for package-owner signoff.
**Update 2026-12-26:** D-11 selects the differential `clk`/`clk_n` clock path.
The provisional budget is 151 signal / 213 power-ground balls on the same 364
active balls; one ground ball is proposed for `clk_n`. D-34 and PI must confirm.
**Update 2026-12-26 (D-34 request):** Added the draft package-owner request in
§10 to confirm the 151/213 rebudget, the ground-to-`clk_n` move and the
return-path impact. No package or ball map is frozen.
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
   depopulation: 400 sites, 364 active balls. It bonds 151 signal balls for
   the four-channel target (136 memory plus 15 board-control signals) and uses
   83 signal balls for the two-channel bring-up (68 memory plus 15
   board-control signals), with channels 2 and 3 unbonded. It needs 213 power
   and ground balls; one ground ball is reassigned to `clk_n`. T0-A keeps its
   QFN-128 package with memory unbonded.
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
| Clock / reset | clk, clk_n, reset | 3 | Input (LVDS clock pair; reset CMOS) | LVDS clock; 3.3 V CMOS reset | Differential 400 MHz clock on clk/clk_n; one ground ball reassigned to clk_n; D-05 receiver and D-34 map pending |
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
| Two-channel bring-up | 15 | 68 | **83** |
| Four-channel target | 15 | 136 | **151** |

The baseline uses a differential clock on `clk` and `clk_n`. One power/ground
ball is reassigned to add `clk_n`, giving 151 signal / 213 power-ground balls
on the same 364 active balls. `clk` and `clk_n` need adjacent balls with a
ground reference. The two-channel option leaves the 68 channel 2/3 memory
balls unbonded.

### 2.1 Power and ground ball budget

| Rail / group | Balls | Notes |
|---|---:|---|
| Ground | 99 | Return paths, high-speed pair reference, thermal/ground field and distributed ground; one ball moved to clk_n |
| Core supply | 36 | Core logic, fabric, controller, shared cache if enabled |
| 3.3 V board I/O | 8 | JTAG, clock, reset, boot, test and status groups |
| PHY control | 16 | PHY control and DFI-side rail per PHY datasheet (D-08) |
| LPDDR5 VDD1 1.8 V | 12 | 3 balls per x16 channel |
| LPDDR5 VDD2 1.05 V | 16 | 4 balls per x16 channel |
| LPDDR5 VDDQ 0.5 V | 26 | Per-channel I/O supply, 6 balls per channel plus 2 common |
| **Power/ground total** | **213** | **151 signal + 213 power/ground = 364 active balls** |

The common package has 400 grid sites, 36 depopulated center sites and 364
active balls. The 213-ball power/ground allocation applies to both
configurations; the two-channel bring-up leaves the channel 2/3 signal balls
unbonded. Package and PI review must confirm the rail counts and the
ground-to-clk_n reassignment before freeze.

---

## 3. Pad-ring checklist

### 3.1 Die attach and pad arrangement

- [ ] Die attach is chosen: wire-bond BGA or flip-chip BGA. The task #7
      selection is flip-chip BGA; confirm pad pitch, pad opening, signal
      inductance and the 6400 MT/s memory interface.
- [ ] The pad ring has places for all 151 signal pads (four-channel) or 83
      signal pads (two-channel bring-up), the 213 power and ground pads, corner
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
      (151 signal and 213 power/ground).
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
- [ ] The 15-signal board-control group (JTAG, clk/clk_n, reset, boot, test,
      status) is placed for connector and test-point access, away from the
      high-speed memory pairs.
- [ ] Differential pairs (DQS_t/c, CK_t/c, WCK_t/c, and clk/clk_n) are
      assigned to adjacent balls with a ground reference; clk/clk_n share a
      reference in the board-control zone.
- [ ] Power and ground balls are distributed across the array, not only at
      the edge: 99 ground, 36 core, 8 board I/O, 16 PHY control, 12 VDD1,
      16 VDD2 and 26 VDDQ. Every high-speed pair has nearby ground return
      balls; one ground ball is reserved for clk_n.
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
      target, with decoupling placement recorded for all 213 power/ground
      balls and the ground-to-clk_n reassignment checked.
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
- [ ] Power and ground ball budget is signed for every rail: 99 ground,
      36 core, 8 board I/O, 16 PHY control, 12 VDD1, 16 VDD2 and 26 VDDQ
      (213 total), with one ground ball reassigned to clk_n.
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
- [ ] The 151 signal / 213 power-ground / 364 active-ball budget matches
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
2. Final clock and board-control retention: D-11 selects differential
   `clk`/`clk_n`; confirm the 151 signal/213 power-ground rebudget, the
   `clk_n` ball and its adjacent ground reference through the owner request in
   §10; confirm status/debug pins stay in product or are test-only; any spare
   GPIO added.
3. Core, PHY and LPDDR5 rail current estimates and power sequence.
4. Final ball map, exact ball numbers and package availability for the
   19 x 19 mm, 0.8 mm pitch, 364-active-ball package (provisional 151
   signal/213 power-ground allocation after D-11; ground-to-clk_n
   reassignment and package-owner response to §10 pending).
5. Thermal path confirmation: exposed thermal pad/lid over the 6 x 6 center
   depopulation; confirm thermal vias or thermal balls.
6. Board stackup, layer count and impedance targets from board signal
   integrity (10-layer plan).
7. ESD and latch-up class confirmation from the foundry and PHY vendor.
8. PHY pad footprint and package compatibility.
9. Package lead time, tooling and cost, for the commercial review only.
10. Confirmation that T0-A keeps QFN-128 and the memory port unbonded.

---

## 10. Draft request to the package owner: confirm D-34 ball-map change (2026-12-26)

**Status:** Draft request text. It is not sent by this document. No package,
ball map, pad ring or order is frozen or selected by this request.

**To:** Package owner (PKG)
**Supporting review:** SI/PI, SoC and board lead
**Needed before:** IO-5 ball-map freeze and D-34 closure.

**Change under review:** D-11 selects a differential `clk`/`clk_n` clock. The
provisional D-34 budget changes from **150 signal / 214 power-ground** to
**151 signal / 213 power-ground** on the same 364 active balls. Add `clk_n`
and move one ground ball to `clk_n`:

| Group | Before | After |
|---|---:|---:|
| Board-control signals | 14 | 15 (`clk`, `clk_n`, reset, JTAG, boot, test, status) |
| Memory signals (four channels) | 136 | 136 |
| Signal balls total | 150 | 151 |
| Ground balls | 100 | 99 |
| Core / 3.3 V I/O / PHY / VDD1 / VDD2 / VDDQ | 36 / 8 / 16 / 12 / 16 / 26 | unchanged |
| Power and ground balls total | 214 | 213 |
| Active balls total | 364 | 364 |

Two-channel bring-up becomes **83 signal balls** (68 memory plus 15
board-control); channels 2 and 3 remain unbonded. The package geometry remains
the 19 x 19 mm, 0.8 mm pitch, 20 x 20 grid with the 6 x 6 center depopulation
and 364 active ball sites.

**Request:** Please confirm the change and answer each item below. If a ground
ball cannot move, state the package or grid change required and its impact on
D-32 and D-34.

| Ref | Item to confirm | Evidence requested |
|---|---|---|
| P1 | Can the same 364-active-ball package support 151 signal / 213 power-ground balls by converting one ground ball to `clk_n`? | Written pass, fail or condition. If fail, state the required ball count, grid/depopulation change, package change and lead-time or tooling effect. |
| P2 | Which ground ball can move to `clk_n`? It must be in the board-control clock zone, next to the existing `clk` ball, with a remaining ground ball adjacent to the `clk`/`clk_n` pair for return current. | Before/after ball coordinates; candidate ball numbers; the adjacent remaining ground ball; confirmation that the ball is not needed for a memory pair, thermal field or another mandatory return. |
| P3 | Return-path impact of removing one ground ball from the 100-ground allocation. Confirm the clock pair has a short, continuous return path and that its reference does not cross a split, detour or switching current path. Confirm nearby board-control signals and high-speed memory pairs keep their ground reference. | Package/board return-path analysis or SI check: loop inductance, reference continuity, crosstalk and any change to `clk`/`clk_n` skew or common-mode return. State whether an adjacent ground ball is mandatory and which one. |
| P4 | Power and ground integrity with 99 ground balls and 213 power/ground balls total. Confirm the remaining ground allocation still meets IR drop, ground bounce, return current and thermal/ground-field needs. | PI/IR-drop result or conditions for the 213-ball allocation; state whether the ball must come from a different rail instead of ground and the effect if so. D-37/D-38 must agree. |
| P5 | Ball placement and escape: assign `clk` and `clk_n` to adjacent balls with a ground reference in the board-control corner/edge zone, away from the memory pairs. Confirm escape routing and pair skew/length matching are feasible on the 10-layer plan. | Revised ball coordinates and escape sketch or routing check; confirmation of no pair crossing or trapped inner-row ball. |
| P6 | Pad ring, ESD ring and package pad count: add the `clk_n` pad for 151 signal pads total plus 213 power/ground pads. Confirm pad-ring space, flip-chip pad pitch, ESD clamp per pad, ESD-ring continuity and thermal-pad clearance. | Pad-ring/ESD check; updated pad list and ball-map revision; confirmation of 151 signal + 213 power/ground pads. |
| P7 | Count and mapping confirmation: board control 15, memory 136, signal total 151; ground 99, other rails unchanged, power/ground total 213; active balls 364; two-channel bring-up 83 signal balls with channels 2 and 3 unbonded. | Signed count table and revised ball map with net names that match IO-1; mark each item **Pass**, **Fail** or **Open**. |

**Response format requested:**

1. **Pass**, **Fail** or **Open** for P1 to P7, with the ball numbers and the
   evidence reference.
2. The exact ground ball to move, the remaining ground ball next to the
   `clk`/`clk_n` pair, and the return-path/PI result.
3. If the ground ball cannot move, the alternate ball source or package change,
   with the effect on D-32/D-34.
4. A revised ball-map revision, count table and net names for package-owner
   signoff.

This request does not freeze the ball map, approve a package or authorize an
order. D-34 remains **In progress** until the package owner, SI/PI and D-37
confirm the change. Open items are in §9.