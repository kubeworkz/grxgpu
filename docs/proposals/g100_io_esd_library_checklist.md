# G100 On-Die I/O and ESD Library Selection Checklist (Draft)

**Status:** Draft for IO-2 review. Planning only. No I/O library, ESD cell,
foundry PDK or purchase is selected by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Signal, power/ground and package counts align with the
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md):
150 signal pads for four channels or 82 for two-channel bring-up, 214
power/ground balls and 364 active balls on the common flip-chip BGA.
**Scope:** the IO-2 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
a selection checklist for the on-die I/O cells and ESD cells needed by the
draft [Electrical Interface Spec](g100_electrical_interface_spec.md).
**Related:** [Path B DRAM proposal](dram_path_b.md) (memory PHY boundary);
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md);
[T0 Interface Contract](g100_t0_interface_contract.md);
[G100 Production Baseline](g100_production_baseline.md).

Values and counts come from the draft interface spec and the physical path
selection record. They may change when IO-1, IO-4, IO-5 or IO-6 closes its
open items.

---

## 1. Summary

1. **The draft interface needs 150 signal pads for the four-channel target, or
   82 for the two-channel bring-up option:** JTAG 5, clock/reset 2, boot 1,
   test 1, status/debug 5, and LPDDR5 x16 memory pads per channel (34 each).
   Four channels use 136 memory pads; two channels use 68 and leave channels 2
   and 3 unbonded. The common package also has 214 power/ground pads, for 364
   active balls. The single-ended clock baseline has no `clk_n` pad in that
   budget.
2. **The memory PHY brings its own I/O and ESD cells.** DQ, DQS, CA, CK, WCK,
   CS, RESET and ZQ are inside the PHY hard macro. Select the PHY cells with
   the PHY vendor and confirm that their ESD class, pad pitch and power
   clamps match the rest of the die, for each populated channel.
3. **The 3.3 V board I/O group is the main library constraint.** JTAG,
   clock, reset, boot, status and test use 3.3 V CMOS in the draft. If the
   chosen PDK does not offer a 3.3 V I/O cell, pick a lower-voltage I/O cell
   and move the 3.3 V interface to board level shifters.
4. **No general-purpose GPIO or bidirectional pad is needed in the draft.**
   The only bidirectional signal pad in this draft is the memory DQ/DQS group,
   owned by the PHY. Add a bidirectional cell only if IO-1 adds spare pins or
   makes status/debug pins bidirectional.
5. **This is a checklist, not a cell list.** The PDK, I/O library, PHY and
   package are not selected for silicon yet; the physical path selection record
   proposes the PHY, package and pin budget. Use this document to compare
   library candidates and to record the gate evidence.

---

## 2. Voltage domains and level shifting

| Domain | Draft voltage | Pins or blocks | Library requirement |
|---|---|---|---|
| Core | **TBD** (PDK/STA) | Core logic, controller | Core logic cells; level shifters to 3.3 V and PHY domains |
| Board I/O | 3.3 V | JTAG 5, clock/reset 2, boot 1, test 1, status/debug 5 = 14 pads | 3.3 V CMOS input and output cells, or lower-voltage cells with board level shifters |
| Memory PHY control | **TBD** (PHY datasheet) | PHY wrapper signals | Follow PHY documentation; add level shifters from core if the PHY control rail differs |
| LPDDR5 | VDD1 1.8 V, VDD2 1.05 V, VDDQ 0.5 V (nominal) | LPDDR5 x16 pins through PHY, up to four channels | PHY macro owns the pad cells, ESD and termination |
| Ground | 0 V | All domains | Ground pads and return path; power clamps between rails |

Required level-shifter paths in the draft:

| Path | Direction | Count | Note |
|---|---|---:|---|
| JTAG inputs (TCK, TMS, TDI, TRST_N) | 3.3 V to core | 4 | Receiver threshold and failsafe behavior must match the 3.3 V JTAG spec |
| JTAG output (TDO) | Core to 3.3 V | 1 | Must be high-Z when not shifting |
| Clock input (`clk`) | 3.3 V to core | 1 | 400 MHz target; confirm input buffer delay and jitter |
| Reset, boot, test inputs | 3.3 V to core | 3 | Reset is asynchronous; boot is sampled at reset; test mode has a default level |
| Status/debug outputs | Core to 3.3 V | 5 | Driven after reset; exact state during power-off must be defined |
| PHY control, if its rail differs from core | Core to PHY | **TBD** | Confirm against the PHY datasheet |
| LPDDR5 pins (per channel) | PHY control to LPDDR5 rail | Up to 4 channels | Inside PHY macro; no board level shifter on DQ/DQS/CA/CK/WCK/CS/RESET/ZQ |

If the PDK has no 3.3 V cells, the board group moves to board level shifters
and the required die-side cells change to the lower I/O voltage. Record that
choice in the selection record before IO-5.

---

## 3. Required cells by pin group

Direction is for the G100 die. "Count" is the number of pads in the draft
interface. Power and ground pad counts come from the 214-ball package
allocation.

| Pin group | Pads | Required cells | Pull and special cells | ESD cells |
|---|---:|---|---|---|
| JTAG | 5 | 4 input receivers, 1 tri-state output driver, TAP/boundary-scan cells | Pull-ups on TMS, TDI, TRST_N; pull-down on TCK if required by the debug spec; TDO high-Z when not selected | Primary clamp per pad; rail clamp to 3.3 V and ground |
| Clock / reset | 2 | 1 clock input receiver, 1 reset input receiver | Clock receiver must meet 400 MHz input slew and jitter targets; reset is asynchronous | Primary clamp per pad; rail clamp |
| Boot | 1 | 1 input receiver with strap hold | Pull-down on `boot_en` so an open pin holds reset | Primary clamp; rail clamp |
| Test | 1 | 1 input receiver with default level | Pull-down or pull-up so normal mode is the safe default; confirm with DFT | Primary clamp; rail clamp |
| Status / debug | 5 | 5 output drivers (4 mA initial target) | Output state during reset and power-off; no drive above rail | Primary clamp per pad; rail clamp |
| Memory (LPDDR5 x16) | 34 per channel (136 four-channel; 68 two-channel) | Supplied inside the PHY macro: DQ, DQS, CA, CK, WCK, CS, RESET, ZQ cells per channel | PHY-owned drive, ODT, calibration and reset behavior | PHY-owned ESD; confirm class, clamp path and pad rules |
| Power / ground | 214 | Core 36, 3.3 V or selected I/O 8, PHY control 16, LPDDR5 VDD1 12 / VDD2 16 / VDDQ 26, ground 100 | Decoupling pads, rail clamps, ESD bus clamps between rails, corners | Rail-to-rail clamps and power-rail ESD cells |
| Optional bidirectional pad | 0 | Bidirectional I/O cell only if IO-1 adds spares or bidirectional status pins | Tristate and pull behavior must be defined | Primary clamp; rail clamp |

Signal pads total 150 for the four-channel target (136 memory + 14
board-control) or 82 for the two-channel bring-up (68 memory + 14
board-control, channels 2 and 3 unbonded). Together with the 214
power/ground pads, the common 19 x 19 mm, 0.8 mm pitch flip-chip BGA has 364
active balls (400 grid sites minus a 6 x 6 center depopulation).

Boundary-scan cells are required on the functional digital I/O pins. Confirm
whether the JTAG TAP pins are excluded from the chain and whether the PHY
pins use PHY test/training modes instead of boundary scan.

---

## 4. Library selection checklist

Mark each line **Pass**, **Fail** or **Open**. A valid selection has no
**Fail** lines and no **Open** lines in the voltage, ESD, cell list or models
groups.

### 4.1 Process and voltage fit

- [ ] The library is qualified for the selected foundry and process node.
- [ ] It supports the core voltage chosen by PDK/STA.
- [ ] It supports the 3.3 V board I/O group, or the project records the
      lower-voltage plus board-level-shifter fallback.
- [ ] It supports the PHY control rail, or level shifters are listed for that
      crossing.
- [ ] Every mixed-voltage path has an owned level shifter or a defined board
      part; no pin drives above its own rail.
- [ ] Clock input cells support the 400 MHz target and the needed slew and
      jitter limits over all specified corners.

### 4.2 Required cell list

- [ ] Input receivers are available for JTAG, clock, reset, boot and test.
- [ ] Tri-state output drivers are available for TDO.
- [ ] Output drivers are available for the five status/debug pins.
- [ ] Pull-up and pull-down cells exist for the straps, JTAG defaults and
      TDO control.
- [ ] Boundary-scan cells and TAP cells exist for the JTAG chain.
- [ ] Power, ground, decoupling and thermal pads exist and fit the package,
      including the 150 signal/214 power-ground/364-active-ball budget.
- [ ] Cells are available for every I/O standard in the selected package.
- [ ] Optional bidirectional cells are available if IO-1 adds them.

### 4.3 ESD, latch-up and fail-safe

- [ ] Pad cells meet the draft ESD target: HBM 2 kV and CDM 500 V, or the
      foundry and PHY vendor confirm a different class.
- [ ] The library meets the draft latch-up target: ±100 mA per JEDEC JESD78,
      or the foundry confirms a different target.
- [ ] ESD clamp cells exist for every rail and between every pair of rails
      that share a pad ring.
- [ ] The ESD ring and pad-to-pad spacing rules fit the selected 0.8 mm BGA
      pad pitch.
- [ ] The PHY ESD cells match the pad-ring class and clamp path, or the PHY
      vendor documents an approved difference.
- [ ] Fail-safe behavior is defined for outputs when G100 is unpowered and
      the board drives the pin.
- [ ] Outputs are high-Z during reset where the spec requires it, and memory
      pins stay in reset until PHY training starts.

### 4.4 Models and DFT support

- [ ] The library supplies SPICE models for I/O and ESD cells at all
      specified corners.
- [ ] The library supplies IBIS or equivalent models for board signal-integrity
      analysis.
- [ ] The library supplies Verilog or functional models for RTL simulation.
- [ ] Boundary-scan cell models and BSDL generation support exist.
- [ ] Pull-up, pull-down and tri-state behavior can be simulated with the
      core and board models.
- [ ] DFT and test-mode access are documented for the selected cells.

### 4.5 Licensing, documentation and support

- [ ] The license covers the intended prototype, product and volume use.
- [ ] Foundry qualification reports and ESD test reports are available.
- [ ] Cell datasheets list voltage, drive, slew, capacitance and timing over
      corners.
- [ ] Pad-ring design rules, cell abutment rules and power-pad requirements
      are available.
- [ ] Vendor support is available for package and ESD review through IO-5.

---

## 5. Evidence to record for the IO-2 gate

1. Selected library and PDK revision, with cell names or datasheet IDs.
2. Cell coverage table mapping each pin group and count in §3 to a real cell.
3. Voltage-domain and level-shifter table with the chosen rail for every path.
4. ESD and latch-up test reports or foundry qualification statements.
5. SPICE, IBIS and functional model list, with corner coverage.
6. Boundary-scan and DFT cell list.
7. License confirmation for the planned use.
8. If the 3.3 V group uses board shifters, the change record for IO-1 and the
   updated pin budget.
9. Confirmation that the pad cells fit the 19 x 19 mm, 0.8 mm pitch,
   364-active-ball flip-chip BGA and its 214-ball power/ground allocation.

The full gate still depends on the PHY vendor for the memory pin group and on
the package owner for final ball-map and supplier confirmation. Those two
items can stay **Open** only if they are tracked as inputs to IO-4 and IO-5.

---

## 6. Open items

1. PDK and process node, and whether the core rail is fixed yet.
2. Availability of a 3.3 V native I/O library; if absent, which lower I/O
   voltage and board shifter parts are used.
3. Selected PHY vendor, its control rail, its pad cells and its ESD class.
4. Final ball map, exact ball numbers and package availability for the
   19 x 19 mm, 0.8 mm pitch, 364-active-ball BGA (150 signal/214 power-ground
   allocation fixed in the selection record; two-channel bring-up leaves
   channels 2 and 3 unbonded).
5. Whether status/debug pins remain outputs or become bidirectional, and
   whether any spare GPIO is added.
6. Confirmed ESD and latch-up targets with the foundry and PHY vendor.
7. Confirmed clock input cell jitter and slew limits for 400 MHz; single-ended
   clock baseline has no `clk_n` pad in the 364-ball budget.
8. License scope for prototype, product and volume use.
