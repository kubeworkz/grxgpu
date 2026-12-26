# G100 IO-1 to IO-7 Decision Register (Draft)

**Status:** Tracking register. All rows start **Open**. No item is started,
closed, ordered or authorized by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Nine rows are **In progress** per the [G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md). No row is closed.
**Update 2026-12-26:** Fifteen rows are **In progress**. D-42 points to the [IO-6 candidate part table](g100_board_driver_checklist.md) §13. D-11 is **Closed** for the differential clock path choice in §14; the clock part remains under D-42. D-05 points to the [D-05 receiver requirements](g100_io_esd_library_checklist.md) §6; D-12 points to the [total clock jitter budget](g100_board_driver_checklist.md) §15; D-16 points to the [reset supervisor requirements](g100_board_driver_checklist.md) §16 and vendor request §17; D-39 points to the [rail sequence and power-good order](g100_board_driver_checklist.md) §18, the [PHY/DRAM vendor request](g100_board_driver_checklist.md) §19 and the [regulator/supervisor timing request](g100_board_driver_checklist.md) §20; D-38 points to the [rail current budget](g100_board_driver_checklist.md) §21, the [power confirmation request](g100_board_driver_checklist.md) §22 and the [board input power tree](g100_board_driver_checklist.md) §23; D-42 points to the [regulator and supervisor criteria](g100_board_driver_checklist.md) §24. No I/O cell, clock part, reset supervisor or regulator is selected.
**Scope:** all TBDs and open items from the IO-1 through IO-7 drafts of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md).
**Sources:**

- IO-1: [Electrical Interface Spec](g100_electrical_interface_spec.md)
- IO-2: [I/O and ESD Library Checklist](g100_io_esd_library_checklist.md)
- IO-3: [Voltage-Domain and Level-Shifting Table](g100_voltage_domain_level_shifting_table.md)
- IO-4: [Memory PHY and Wrapper Checklist](g100_memory_phy_wrapper_checklist.md)
- IO-5: [Pad-Ring and Package Pinout Checklist](g100_pad_ring_package_checklist.md)
- IO-6: [Board-Level Driver and Support-Parts Checklist](g100_board_driver_checklist.md)
- IO-7: [Bring-Up and Manufacturing Test Plan](g100_bringup_manufacturing_test_plan.md)

Items repeated across drafts are merged into one row. The source column keeps
the trace to the draft open item or body TBD.

---

## 1. How to read and update the register

- **Source notation:** `IO-n.k` is open item k in the IO-n draft's Open items
  section. `TBD` marks a body TBD in that draft that is not repeated in its
  open-items list.
- **Owner codes:**

| Code | Role |
|---|---|
| SoC | System/SoC lead; owns architecture, pin list and cross-block choices |
| Foundry | PDK and foundry interface owner |
| I/O | I/O library and physical design owner |
| PHY | Internal memory PHY lead; works with the PHY vendor |
| Vendor | Selected PHY vendor, or DRAM vendor where named |
| DRAM | DRAM part owner |
| PKG | Package owner |
| BRD | Board lead |
| SI/PI | Signal integrity, power integrity and thermal lead |
| DFT | DFT and test lead |
| VER | Verification lead |
| CTRL | Path B controller owner |
| COM | Commercial and product owner |

- **Target step:** the step where the decision must close or where its
  result is needed. "Before IO-5 freeze" means the item must close before
  the package owner signs the ball map. "Before Path B B2.2" means the item
  must close before the Path B controller work locks the DFI boundary.

### Status values

Use these exact strings in the **Status** column:

- **Open:** no work has started. This is the default for every row.
- **In progress:** the owner has started work. Write a short note, task link
  or next check in **Evidence and date**.
- **Closed:** the decision is recorded and the evidence exists. Write the
  evidence in **Evidence and date**.

### Update rules

1. The row owner, or a named delegate, changes the row. A reviewer at the
   target step confirms a **Closed** row.
2. Set **In progress** when work starts. Put the owner name or working record
   in **Evidence and date**.
3. Before setting **Closed**, update the affected IO draft if the decision
   changes a pin, voltage, timing, test limit, level-shifter path or pin
   budget. Do not close a row only in this register.
4. **Evidence and date** must name the record and the date. Examples: a draft
   path and section, a review record, a test log or a commit ID. A bare "done"
   is not evidence.
5. If a closed decision becomes invalid, set the row back to **In progress**
   or **Open** and write the reason and date in **Evidence and date**.
6. Update the summary counts in §7 with every status change.
7. This register does not override the commercial hold. Package, PHY, I/O
   cell, board and license decisions still need the existing approval flow.

---

## 2. Foundry, I/O library and voltage domains

| ID | TBD or open item | Source | Owner | Target step | Status | Evidence and date |
|---|---|---|---|---|---|---|
| D-01 | Select the process node and PDK revision | IO-1.1, IO-2.1, IO-3.1, IO-4.1 | Foundry + SoC | P1 exit, before IO-2 | Open | — |
| D-02 | Fix the core rail voltage and tolerance, and confirm it by STA | IO-1.3, IO-2.1, IO-3.1, IO-5.3, IO-6.2, IO-7 TBD (rail measurement) | Foundry + SoC | P1 exit, before IO-2 | Open | — |
| D-03 | Confirm a native 3.3 V I/O library and fix level-shifter placement for every mixed-voltage path; if absent, choose the lower die I/O voltage and board level-shifter fallback | IO-1.1, IO-1.3, IO-2.2, IO-3.2, IO-6.6 | I/O + BRD | IO-2 and IO-3 | Open | — |
| D-04 | Fix the I/O limits: output drive strength, slew and input thresholds | IO-1.1, IO-1 TBD (output drive, input thresholds), IO-2.1 | I/O + SI/PI | IO-2 | Open | — |
| D-05 | Confirm the 400 MHz LVDS clock input cell limits: threshold, common-mode range, jitter, slew and termination | IO-2.7, IO-1 TBD (clock input) | I/O + SI/PI | IO-2 and IO-3 | In progress | [IO-2 D-05 receiver requirements](g100_io_esd_library_checklist.md) §6 and [I/O library owner request](g100_io_esd_library_checklist.md) §7 (2026-12-26): draft threshold, common-mode, slew, jitter, termination and power-off checks; no I/O cell or clock part selected; owner response, D-12 jitter budget and cell confirmation pending |
| D-06 | Confirm ESD and latch-up targets for the slow I/O and PHY pads (HBM 2 kV, CDM 500 V, ±100 mA, or approved class) | IO-1.6, IO-2.3, IO-2.6, IO-4.5, IO-5.7 | Foundry + PHY + Vendor | IO-2 and IO-5 | Open | — |
| D-07 | Confirm the I/O and ESD library license scope for prototype, product and volume use | IO-2.8 | COM + Foundry | IO-2 and P3 | Open | — |
| D-08 | Confirm the PHY control rail, whether it shares the core rail or is separate, the DFI voltage and the LPDDR5 rail tolerances | IO-1.2, IO-2.3, IO-3.3, IO-3 TBD (PS-3 rail), IO-4.5, IO-5.3, IO-6.2, IO-7 TBD (rail) | PHY + Vendor + DRAM | IO-4 and IO-3 update | Open | — |
| D-09 | Fix the ZQ calibration resistor value and tolerance | IO-3.3, IO-4.6 | PHY + DRAM | IO-4 and IO-6 | Open | — |
| D-10 | Confirm the level-shifter location and count between core and PHY control or DFI (in PHY wrapper or PHY macro) | IO-3.3, IO-3 TBD (LS-8) | PHY + Vendor + SoC | IO-4 and IO-3 update | Open | — |

---

## 3. Clock, reset, JTAG and slow I/O

| ID | TBD or open item | Source | Owner | Target step | Status | Evidence and date |
|---|---|---|---|---|---|---|
| D-11 | Choose a single-ended or differential clock (`clk_n`); the board clock source or buffer part is selected under D-42 | IO-1.2, IO-3.4, IO-5.2, IO-6.4 | BRD + SoC | Before IO-5 freeze; close in IO-6 | Closed | [IO-6 clock path decision](g100_board_driver_checklist.md) §14 (2026-12-26): differential `clk`/`clk_n` LVDS path selected; clock part not selected, remains D-42; conditional on D-05 receiver and D-34 151/213 rebudget |
| D-12 | Set the clock source frequency tolerance and jitter budget with board signal integrity | IO-1 TBD (clock source jitter), IO-3.4, IO-6.4 | BRD + SI/PI | IO-6 | In progress | [IO-6 clock jitter budget](g100_board_driver_checklist.md) §15 (2026-12-26): draft total ≤ 1.2 ps RMS (12 kHz to 20 MHz), oscillator ≤ 1.0 ps, board 0.1 ps, D-05 receiver 0.1 ps; frequency tolerance, source part, cell and SI/PI confirmation pending |
| D-13 | Decide whether status/debug pins stay in the product or are test-only, and whether they stay outputs or become bidirectional; decide whether to add spare GPIO | IO-1.5, IO-2.5, IO-5.2 | SoC + COM | Before IO-5 freeze | Open | — |
| D-14 | Confirm 3.3 V I/O cell fail-safe behavior and whether the board needs a JTAG isolation buffer and which part | IO-3.5, IO-6.3 | I/O + BRD | IO-2 and IO-6 | Open | — |
| D-15 | Fix the JTAG, boot and test pull-up/pull-down values and the boot strap default | IO-3.6, IO-7 TBD (strap and test-mode default) | SoC + BRD | IO-1 update and IO-6 | Open | — |
| D-16 | Confirm the reset supervisor requirements and polarity: active-high die reset, manual reset, release delay and power-off behavior; the part is selected under D-42 | IO-6.5 | BRD | IO-6 | In progress | [IO-6 reset supervisor requirements](g100_board_driver_checklist.md) §16 and [vendor request](g100_board_driver_checklist.md) §17 (2026-12-26): active-high die reset, manual reset, at least 200 ms release delay and power-off checks drafted; hold/release checks in [D-39 sequence](g100_board_driver_checklist.md) §18 and supervisor timing request §20; no part selected; D-39 vendor sequence and vendor response pending |
| D-17 | Confirm the JTAG header voltage, TCK rate and probe compatibility | IO-7 TBD (TCK rate and header voltage) | BRD + DFT | IO-6 and IO-7 | Open | — |
| D-18 | Define the boundary-scan chain and BSDL, including whether TAP pins are excluded, and confirm whether PHY pins use PHY test/training modes instead of boundary scan | IO-1 TBD (boundary scan), IO-7.2 | DFT + PHY + Vendor | IO-2 and IO-7 | Open | — |
| D-19 | Decide whether any extra scan or MBIST test port is needed; if yes, update IO-1, IO-5 and the ball map | IO-7.3 | DFT + SoC | IO-7; before IO-5 freeze | Open | — |
| D-20 | Define `test_mode` behavior, default level and allowed board control | IO-7.4, IO-7 TBD (test-mode default) | DFT + BRD | IO-1 update, IO-6 and IO-7 | Open | — |
| D-21 | Decide which ESD, clock and analog test pads are needed for characterization | IO-7.10 | DFT + BRD | IO-5 and IO-7 | Open | — |

---

## 4. PHY, DRAM part, DFI and controller boundary

| ID | TBD or open item | Source | Owner | Target step | Status | Evidence and date |
|---|---|---|---|---|---|---|
| D-22 | Confirm which LPDDR5 or DDR4 PHY hard IP exists at the selected node | IO-4.1 | Foundry + PHY + Vendor | P1 exit and IO-4 | In progress | [Selection record](g100_physical_memory_path_selection.md) §2 (2026-12-25); node availability pending |
| D-23 | Select the PHY vendor and confirm whether the vendor requires its own paired controller (risk R4) | IO-4.2, IO-2.3, plan R4 | PHY + Vendor + CTRL | IO-4; before Path B B2.2 | In progress | [Selection record](g100_physical_memory_path_selection.md) §2.2 (2026-12-25); quote and paired-controller confirmation pending |
| D-24 | Set the DDR4 fallback trigger; if it fires, record the changed pin budget and bring-up test limits | IO-4.9, IO-7.11 | SoC + PKG + DFT | IO-4 and IO-7 | Open | — |
| D-25 | Define the exact DFI-style protocol or vendor mapping, signal widths, clock ratio and timing parameters | IO-4.3 | PHY + Vendor + CTRL | IO-4; before Path B B2.2 and IC-1 | Open | — |
| D-26 | Define training modes, handshake timing, timeout and retry policy | IO-4.4 | PHY + Vendor + CTRL | IO-4 and IC-1 | Open | — |
| D-27 | Define PHY test, training, calibration, BIST and fail-code access through the PHY boundary and JTAG readout, including PHY test modes | IO-7.1, IO-7 TBD (PHY test modes), IO-4.4 | PHY + Vendor + DFT | IO-4 and IO-7 | Open | — |
| D-28 | Select the DRAM part family, density, organization, speed grade, temperature range and second source, and confirm its pin list | IO-1.2, IO-4.6, IO-6.7 | DRAM + SoC | IO-4 and IO-6 | Open | — |
| D-29 | Confirm vendor PHY and DRAM model availability and quality for IC-1 and training tests | IO-4.7 | PHY + Vendor + VER | IO-4 and IC-1 | Open | — |
| D-30 | Confirm the PHY IP license scope and commercial approval | IO-4.8 | COM + PHY | IO-4 and G4 commercial review | Open | — |
| D-31 | Confirm the PHY power estimate, PHY pin list and pad cells, and pad footprint compatibility with the package | IO-1.2, IO-2.3, IO-4.5, IO-5.8 | PHY + Vendor + PKG | IO-4 and IO-5 | Open | — |

---

## 5. Package, thermal and board integrity

| ID | TBD or open item | Source | Owner | Target step | Status | Evidence and date |
|---|---|---|---|---|---|---|
| D-32 | Choose the BGA package option: ball count, body size, pitch, availability at the node, lead time, tooling and cost | IO-1.4, IO-5.4, IO-5.9 | PKG + COM | IO-5 and commercial review | In progress | [Selection record](g100_physical_memory_path_selection.md) §3.1 (2026-12-25); package-owner confirmation pending |
| D-33 | Choose die attach: wire-bond BGA or flip-chip BGA, and the pad pitch | IO-5.1, IO-2.4 | PKG + Foundry | IO-5 | In progress | [Selection record](g100_physical_memory_path_selection.md) §3.1 (2026-12-25); flip-chip BGA selected for review |
| D-34 | Freeze the final signal count, ball map, power/ground ball and pad count, and pad-ring area | IO-1.4, IO-2.4, IO-3 TBD (PS-7 pin count), IO-5.3, IO-5.4, IO-5 TBD (ball map), IO-7 TBD (power/ground access count) | PKG | IO-5 | In progress | [Selection record](g100_physical_memory_path_selection.md) §3.2-§3.4 (2026-12-25); original 150 signal / 214 power-ground allocation, final ball map pending. D-11 differential clock adds `clk_n`: [IO-6 decision](g100_board_driver_checklist.md) §14 (2026-12-26) gives provisional 151 signal / 213 power-ground (one ground ball proposed); PI and package-owner confirmation pending; package-owner request in [IO-5 checklist](g100_pad_ring_package_checklist.md) §10 (2026-12-26) |
| D-35 | Choose the thermal path: exposed thermal pad, thermal balls or both, plus thermal resistance and placement | IO-5.5 | SI/PI + PKG | IO-5 and IO-6 | In progress | [Selection record](g100_physical_memory_path_selection.md) §3.1 (2026-12-25); exposed thermal pad/lid selected for review |
| D-36 | Define the board stackup, layer count, impedance targets and escape routing feasibility | IO-5.6, IO-6.10 | SI/PI + BRD + PKG | IO-5 and IO-6 | In progress | [Selection record](g100_physical_memory_path_selection.md) §4 (2026-12-25); 10-layer plan and escape study pending |
| D-37 | Complete board signal-integrity and power-integrity results for the 400 MHz clock and LPDDR5-6400 interface, including IR drop and crosstalk | IO-1.7, IO-5.6, IO-6.10, IO-7.9 | SI/PI | IO-5 and IO-6 | In progress | [Selection record](g100_physical_memory_path_selection.md) §4 (2026-12-25); pre/post-layout SI/PI and IR-drop reports pending |
| D-38 | Confirm rail current estimates for core, PHY and LPDDR5, and that total die power fits the 10 W envelope | IO-3 TBD (PS-1 current), IO-4.5, IO-5.3, IO-6.2 | SoC + SI/PI + BRD | IO-4, IO-5 and IO-6 | In progress | [IO-6 draft rail current budget](g100_board_driver_checklist.md) §21, [power confirmation request](g100_board_driver_checklist.md) §22 and [board input power tree](g100_board_driver_checklist.md) §23 (2026-12-26): four-channel base rail power 12.42 W with G100 die share 7.96 W inside 10 W, 25% sizing currents, two-channel option and draft input tree (about 18.26 W input sizing at 85% planning efficiency); request not sent; core/PHY/DRAM/board loads, activity-based power data, input voltage and efficiency pending D-02, D-08, D-28, D-31 and D-41; no part selected |
| D-39 | Define power-up and power-down sequencing between core, 3.3 V, PHY and LPDDR5 rails | IO-3.7, IO-3 TBD (PS-1 sequencing), IO-5.3, IO-6.2 | BRD + PHY + Vendor | IO-3 update and IO-6 | In progress | [IO-6 rail sequence and power-good order](g100_board_driver_checklist.md) §18, [PHY/DRAM vendor request](g100_board_driver_checklist.md) §19 and [regulator/supervisor timing request](g100_board_driver_checklist.md) §20 (2026-12-26): draft order and timing for 3.3 V, core, PHY control, VDD1, VDD2H and VDDQ, with optional VDD2L, plus D-16 hold/release checks and D-38 load data in §21; requests not sent; PHY/DRAM answers, PGOOD thresholds, soft-start, 5 ms spacing, 100 ms all-good, 200 ms delay and vendor current confirmation pending |
| D-40 | Confirm that T0-A keeps the QFN-128 package and the unbonded memory boundary | IO-5.10 | SoC + PKG | P1 exit and IO-5 | In progress | [Selection record](g100_physical_memory_path_selection.md) §5 (2026-12-25); T0-A boundary unchanged, signoff pending |

---

## 6. Board parts, test access and manufacturing limits

| ID | TBD or open item | Source | Owner | Target step | Status | Evidence and date |
|---|---|---|---|---|---|---|
| D-41 | Fix the board input supply voltage, connector, form factor, size, mounting and input protection | IO-6.1, IO-6 TBD (board input supply) | BRD + COM | IO-6 | Open | [IO-6 draft board input power tree](g100_board_driver_checklist.md) §23 (2026-12-26); input power and current examples for 12 V and 5 V, no voltage or connector selected |
| D-42 | Select board shifter, buffer, supervisor and regulator parts, second sources and thermal placement; specific parts also depend on D-03, D-11, D-14, D-16, D-38 and D-39 | IO-3.8, IO-6.8 | BRD + COM | IO-6 | In progress | [IO-6 candidate table](g100_board_driver_checklist.md) §13, [clock path decision](g100_board_driver_checklist.md) §14 and [regulator/supervisor selection criteria](g100_board_driver_checklist.md) §24 and [blank scoring matrix](g100_board_driver_checklist.md) §25 and [criterion traceability and cell evidence](g100_board_driver_checklist.md) §26 (2026-12-26); criteria drafted from §21 loads and §18/§20 timing; blank Pass/Fail/Open matrix ready, not filled; traceability maps REG-1 to REG-10 and SUP-1 to SUP-11 to §17/§19/§20/§22 items; differential 400 MHz clock path selected under D-11; no clock, regulator or supervisor part selected; vendor answers, preferred parts, second sources and thermal placement pending |
| D-43 | Fix the memory device footprint, second-source option and thermal/mechanical keep-outs | IO-6.7 | DRAM + BRD | IO-6 | Open | — |
| D-44 | Define the test-point and header list, probe and fixture access, and current-measurement method | IO-6.9, IO-7.8 | DFT + BRD | IO-6 and IO-7 | Open | — |
| D-45 | Choose the loopback fixture type: board links, header and cable, or pogo fixture | IO-7.5 | DFT + BRD | IO-7 | Open | — |
| D-46 | Define memory BIST pattern, address coverage, production test depth and production coverage for MT-5 and MT-7 | IO-7.6, IO-7 TBD (production coverage and depth) | DFT + PHY + Vendor | IO-7 and IC-3 | Open | — |
| D-47 | Define ECC injection method and the Path B per-request error-reporting policy | IO-7.7, IO-7 TBD (ECC signaling) | VER + CTRL | IO-7; before Path B B2.2 and IC-3 | Open | — |
| D-48 | Set numeric test limits and production test time from board PI and first-article results | IO-7.9, IO-7 TBD (limits and production time) | DFT + SI/PI | IO-7, IC-3 and IC-4 | Open | — |

---

## 7. Status summary

Update this table with every status change.

| Status | Rows |
|---|---:|
| Open | 32 |
| In progress | 15 |
| Closed | 1 |
| **Total** | **48** |

- D-11 is closed for the differential clock path choice; its clock source part
  remains under D-42. D-05, D-12, D-16, D-38 and D-39 are in progress with draft
  receiver, jitter, reset, rail-current and rail-sequence requirements. Other
  in-progress rows point to the physical path selection record or the IO-6
  candidate part table.
- Rows marked "before IO-5 freeze" block the package-owner signoff until they
  close. Rows marked "before Path B B2.2" block the DFI boundary until they
  close.
