# G100 On-Die I/O and ESD Library Selection Checklist (Draft)

**Status:** Draft for IO-2 review. Planning only. No I/O library, ESD cell,
foundry PDK or purchase is selected by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Signal, power/ground and package counts align with the
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md):
150 signal pads for four channels or 82 for two-channel bring-up, 214
power/ground balls and 364 active balls on the common flip-chip BGA.
**Update 2026-12-26:** D-11 selects the differential `clk`/`clk_n` clock path.
The provisional budget is 151 signal / 213 power-ground pads on the same 364
active balls; one ground ball is proposed for `clk_n`. D-34 and PI must confirm.
**Update 2026-12-26 (D-05):** Added draft 400 MHz LVDS clock receiver
requirements in §6 and a draft request to the I/O library owner in §7. No I/O
cell or clock source part is selected.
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

1. **The draft interface needs 151 signal pads for the four-channel target, or
   83 for the two-channel bring-up option:** JTAG 5, clock/reset 3 (clk,
   clk_n, reset), boot 1, test 1, status/debug 5, and LPDDR5 x16 memory pads
   per channel (34 each). Four channels use 136 memory pads; two channels use
   68 and leave channels 2 and 3 unbonded. The common package also has 213
   power/ground pads, for 364 active balls. One ground pad is reassigned to
   `clk_n`.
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
| Board I/O | 3.3 V | JTAG 5, clock/reset 3, boot 1, test 1, status/debug 5 = 15 pads; clock pair is LVDS | 3.3 V CMOS cells plus a differential LVDS clock receiver, or lower-voltage cells with board level shifters |
| Memory PHY control | **TBD** (PHY datasheet) | PHY wrapper signals | Follow PHY documentation; add level shifters from core if the PHY control rail differs |
| LPDDR5 | VDD1 1.8 V, VDD2 1.05 V, VDDQ 0.5 V (nominal) | LPDDR5 x16 pins through PHY, up to four channels | PHY macro owns the pad cells, ESD and termination |
| Ground | 0 V | All domains | Ground pads and return path; power clamps between rails |

Required level-shifter paths in the draft:

| Path | Direction | Count | Note |
|---|---|---:|---|
| JTAG inputs (TCK, TMS, TDI, TRST_N) | 3.3 V to core | 4 | Receiver threshold and failsafe behavior must match the 3.3 V JTAG spec |
| JTAG output (TDO) | Core to 3.3 V | 1 | Must be high-Z when not shifting |
| Clock input (`clk`/`clk_n`) | LVDS to core | 2 pads, 1 pair | 400 MHz differential target; confirm receiver threshold, common-mode range, delay and jitter (D-05) |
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
interface. Power and ground pad counts come from the 213-ball package
allocation; one ground pad is reassigned to `clk_n`.

| Pin group | Pads | Required cells | Pull and special cells | ESD cells |
|---|---:|---|---|---|
| JTAG | 5 | 4 input receivers, 1 tri-state output driver, TAP/boundary-scan cells | Pull-ups on TMS, TDI, TRST_N; pull-down on TCK if required by the debug spec; TDO high-Z when not selected | Primary clamp per pad; rail clamp to 3.3 V and ground |
| Clock / reset | 3 | 1 differential clock receiver pair (`clk`/`clk_n`), 1 reset input receiver | Differential receiver must meet 400 MHz LVDS input threshold, common-mode, slew and jitter targets; reset is asynchronous | Primary clamp per pad; rail clamp |
| Boot | 1 | 1 input receiver with strap hold | Pull-down on `boot_en` so an open pin holds reset | Primary clamp; rail clamp |
| Test | 1 | 1 input receiver with default level | Pull-down or pull-up so normal mode is the safe default; confirm with DFT | Primary clamp; rail clamp |
| Status / debug | 5 | 5 output drivers (4 mA initial target) | Output state during reset and power-off; no drive above rail | Primary clamp per pad; rail clamp |
| Memory (LPDDR5 x16) | 34 per channel (136 four-channel; 68 two-channel) | Supplied inside the PHY macro: DQ, DQS, CA, CK, WCK, CS, RESET, ZQ cells per channel | PHY-owned drive, ODT, calibration and reset behavior | PHY-owned ESD; confirm class, clamp path and pad rules |
| Power / ground | 213 | Core 36, 3.3 V or selected I/O 8, PHY control 16, LPDDR5 VDD1 12 / VDD2 16 / VDDQ 26, ground 99; one ground pad reassigned to clk_n | Decoupling pads, rail clamps, ESD bus clamps between rails, corners | Rail-to-rail clamps and power-rail ESD cells |
| Optional bidirectional pad | 0 | Bidirectional I/O cell only if IO-1 adds spares or bidirectional status pins | Tristate and pull behavior must be defined | Primary clamp; rail clamp |

Signal pads total 151 for the four-channel target (136 memory + 15
board-control) or 83 for the two-channel bring-up (68 memory + 15
board-control, channels 2 and 3 unbonded). Together with the 213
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
- [ ] Clock input cells meet the D-05 LVDS receiver requirements in §6:
      100 mV threshold, 0.05 V to 2.35 V common-mode range, 400 ps transition
      time, jitter, slew and termination limits over all specified corners.

### 4.2 Required cell list

- [ ] Input receivers are available for JTAG, differential clock (`clk`/`clk_n`), reset, boot and test.
- [ ] Tri-state output drivers are available for TDO.
- [ ] Output drivers are available for the five status/debug pins.
- [ ] Pull-up and pull-down cells exist for the straps, JTAG defaults and
      TDO control.
- [ ] Boundary-scan cells and TAP cells exist for the JTAG chain.
- [ ] Power, ground, decoupling and thermal pads exist and fit the package,
      including the 151 signal/213 power-ground/364-active-ball budget.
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
   364-active-ball flip-chip BGA, its 213-ball power/ground allocation and
   the ground-to-clk_n reassignment.

The full gate still depends on the PHY vendor for the memory pin group and on
the package owner for final ball-map and supplier confirmation. Those two
items can stay **Open** only if they are tracked as inputs to IO-4 and IO-5.

---

## 6. D-05 draft requirements: 400 MHz LVDS clock receiver (2026-12-26)

**Status:** Draft requirements for cell screening and board SI. No I/O cell,
input buffer or clock source part is selected. D-05 stays **In progress**.
D-12 must set the final total clock jitter budget. Values below apply to the
on-die differential receiver on `clk`/`clk_n`, from a 3.3 V LVDS oscillator,
with DC coupling and no board clock receiver.

| ID | Item | Draft D-05 requirement | Source or basis |
|---|---|---|---|
| R1 | Interface and rate | Differential LVDS receiver on `clk`/`clk_n`, DC-coupled, at 400 MHz (2.5 ns period), with 45% to 55% input duty cycle and no inversion. The cell must not double-clock or add a cycle when the clock source is disabled or ramps. | D-11 clock path; Epson SG3225VAN symmetry 45% to 55% and 73.5 MHz to 700 MHz range [S1]. |
| R2 | Differential threshold | Positive threshold VIT+ ≤ +100 mV and negative threshold VIT- ≥ -100 mV over the full common-mode range. Decode correctly for differential input magnitude 100 mV to 600 mV. Each input must stay within 0 V to 2.4 V; differential input up to 2.4 V must not damage the cell. | TIA/EIA-644-A receiver sensitivity, as summarized in TI SLLA038B [S2] and TI LVDS Owner's Manual [S3]. |
| R3 | Common-mode range | Receiver common-mode range 0.05 V to 2.35 V over all corners. This covers the Epson VOS range 1.15 V to 1.35 V with margin for ground shift and common-mode noise; the cell must tolerate at least ±1 V ground shift within the 0 V to 2.4 V input limit. | TI SLLA038B [S2] and TI SNLA165 [S4]; Epson VOS 1.15 V to 1.35 V [S1]. |
| R4 | Slew and transition time | At 400 MHz, meet threshold, timing and jitter with differential input transition time up to 400 ps (20% to 80% of differential swing), corresponding to about 0.74 V/ns at the 247 mV minimum LVDS swing. Require operation from 0.5 V/ns to 2.0 V/ns; board SI must keep the received slew at or above 0.5 V/ns and below the cell upper limit. Test at 0.5, 1.0 and 2.0 V/ns. | Epson tr/tf 300 ps max [S1]; Renesas XL tr/tf 400 ps max and 100 Ω LVDS load [S5]; 247 mV LVDS minimum and transition definition [S2], [S3]. The 0.5 V/ns lower bound is draft board margin below the ~0.74 V/ns worst source case. |
| R5 | Jitter | Receiver additive RMS phase jitter ≤ 0.1 ps (100 fs), integrated from 12 kHz to 20 MHz at 400 MHz. Total clock RMS phase jitter at the receiver output (core clock input) ≤ 1.2 ps over the same band: up to 0.1 ps for the receiver and 0.1 ps for the board, with the rest for the oscillator. The D-12 draft budget is in [IO-6 checklist](g100_board_driver_checklist.md) §15. | Epson SG3225VAN phase jitter tPJ 0.6 ps max, or 0.9 ps max at 243 to 250 MHz and 486 to 500 MHz [S1]; Renesas XL phase jitter 750 fs to 890 fs typical, 1 ps max RMS [S6]; receiver and board allocations are draft values for D-12, not a vendor cell limit. |
| R6 | Termination and coupling | Use one 100 Ω differential termination between `clk` and `clk_n` at the receiver, ±5% or better, rated at least 1/20 W, placed within 2 cm of the die balls. The pair is a 100 Ω controlled differential line. If the selected receiver integrates 100 Ω differential termination, omit the external resistor; do not fit both. DC-couple the pair; no external common-mode bias is required when the driver VOS and receiver common-mode ranges overlap. | TI SLLA038B: 100 Ω ±5%, 1/20 W, within 2 cm, 90 Ω to 132 Ω line range [S2]; TI SLAA840: 100 Ω at receiver, external or integrated but not both [S7]; Epson LVDS load 100 Ω between OUT and OUT-bar [S1]. |
| R7 | Input loading | Receiver input current, leakage and capacitance must not pull the driver VOS outside 1.15 V to 1.35 V or reduce the 100 Ω termination load below the driver specification. Any on-die termination must meet R6 and stay within the receiver input voltage range in R2 and R3 when unpowered. | Epson load and VOS limits [S1]; TIA/EIA-644-A receiver input impedance 90 Ω to 132 Ω as summarized in TI LVDS Owner's Manual [S3]. |

**Sources (checked 2026-12-26):**

- [S1] Epson SG3225VAN LVDS oscillator brief: <https://download.epsondevice.com/td/pdf/brief/SG3225VAN_en.pdf>.
- [S2] TI, *Interface Circuits for TIA/EIA-644 (LVDS)*, SLLA038B: <https://www.ti.com/lit/an/slla038b/slla038b.pdf>.
- [S3] TI, *LVDS Owner's Manual Design Guide*, 4th Edition, SNLA187: <https://www.ti.com/lit/ug/snla187/snla187.pdf>.
- [S4] TI, *An Overview of LVDS Technology*, SNLA165: <https://www.ti.com/lit/an/snla165/snla165.pdf>.
- [S5] Renesas XL family datasheet: <https://www.renesas.com/en/document/dst/xl-family-low-phase-noise-quartz-based-pll-oscillators-datasheet>.
- [S6] Renesas XL product page: <https://www.renesas.com/en/products/xl>.
- [S7] TI, *How to Terminate LVDS Connections with DC and AC Coupling*, SLAA840: <https://www.ti.com/lit/ab/slaa840/slaa840.pdf>.

**Open D-05 items:** confirm a receiver cell against R1 to R7 using the
owner request in §7; confirm the final D-12 total jitter budget (draft in
[IO-6 checklist](g100_board_driver_checklist.md) §15); confirm whether the
cell integrates 100 Ω termination; confirm the fail-safe and power-off state
with D-03 and D-14; and confirm the final board SI and package model. No cell
is selected here.

---

## 7. Draft request to the I/O library owner: confirm a 400 MHz LVDS receiver cell (2026-12-26)

**Status:** Draft request text. It is not sent by this document. No I/O cell
is selected, approved or waived by this request.

**To:** I/O library owner (Foundry + I/O)
**Clock path:** On-die differential LVDS receiver on `clk`/`clk_n`, driven by
a 3.3 V LVDS oscillator, DC-coupled, 400 MHz (2.5 ns period), no board clock
receiver (D-11).
**Needed before:** D-05 closure and IO-5 ball-map freeze.

**Request:** Please identify any LVDS receiver cell in the selected I/O library
that can meet D-05 R1 to R7 in §6, answer each item below, and attach the
requested evidence. This is a cell-capability check, not a cell selection.

| Ref | Item to confirm | Evidence requested |
|---|---|---|
| R1 | LVDS differential receiver on `clk`/`clk_n`, DC-coupled, 400 MHz, 45% to 55% input duty cycle, no inversion. It must not double-clock or add a cycle when the clock source is disabled, stopped or ramping. | Cell name and revision, datasheet, simulation or measured data over supply and temperature corners. State the behavior for static, slow and stopped input and for output-enable changes. |
| R2 | Positive threshold VIT+ ≤ +100 mV and negative threshold VIT- ≥ -100 mV over the full common-mode range; correct decode for differential input 100 mV to 600 mV; each input within 0 V to 2.4 V; differential input up to 2.4 V without damage. | Threshold limits and characterization data over corners; input current versus input voltage; absolute maximum ratings and ESD/latch-up class. |
| R3 | Common-mode range 0.05 V to 2.35 V over all corners, including at least ±1 V ground shift within the 0 V to 2.4 V input limit; compatible with driver VOS 1.15 V to 1.35 V. | Common-mode range and threshold versus common-mode voltage; corner data; input common-mode rejection or offset data. |
| R4 | Differential transition time up to 400 ps (20% to 80% of differential swing) and differential slew 0.5 V/ns to 2.0 V/ns at 400 MHz. Test at 0.5, 1.0 and 2.0 V/ns. Report output duty cycle and phase error, and confirm no oscillation on a slow or static input. | Threshold, propagation delay, duty cycle and phase error versus input slew and transition time over corners; test setup. |
| R5 | Receiver additive RMS phase jitter ≤ 0.1 ps (100 fs), integrated from 12 kHz to 20 MHz at 400 MHz, over supply and temperature corners. The D-12 draft total budget is 1.2 ps RMS at the receiver output. | Phase-noise or jitter data, measurement setup, output load, supply-noise condition and corner coverage. State how additive jitter was separated from the source. |
| R6 | State whether the cell has integrated 100 Ω differential termination. If yes, give its tolerance, power rating, common-mode behavior and unpowered impedance. If no, confirm high impedance and that an external 100 Ω ±5%, at least 1/20 W resistor within 2 cm of the die balls is supported. Confirm DC coupling and that external and on-die termination are not used together. | Input equivalent circuit, termination specification, IBIS/SPICE model and recommended application circuit. Confirm the 100 Ω controlled differential line requirement. |
| R7 | Input leakage and capacitance must not pull driver VOS outside 1.15 V to 1.35 V or overload the 100 Ω termination. Confirm **power-off behavior**: with VDD and core at 0 V and the oscillator driving 0 V to 2.4 V on `clk`/`clk_n`, state input leakage, whether current can flow back into any rail, whether the cell can be damaged, the receiver output state and whether a false or double clock edge can occur during power ramp. | Unpowered input leakage and back-drive data or guarantee, output truth table for VDD = 0 and during ramp, power-up and power-down test data, and any restriction on driving the pair before VDD is valid. Confirm fail-safe state with D-03 and D-14. |

**Power-off and ramp questions to answer explicitly:**

1. What is the input current on `clk` and `clk_n` when VDD = 0 V and each
   input is swept from 0 V to 2.4 V?
2. Can current flow from `clk`/`clk_n` into the 3.3 V rail, core rail or ground
   when the die is unpowered? Does any ESD clamp path conduct?
3. What is the receiver output state when VDD = 0 V and during VDD ramp?
   Can the output generate a false edge or double clock while the core is held
   in reset?
4. Does the cell require the board clock source to be held disabled until the
   die rail is valid, or can the pair be driven during power-off? State the
   recommended power sequence and any current limit.

**Response format requested:**

1. Cell name, revision, PDK/library revision, datasheet and available IBIS,
   SPICE, ESD and latch-up data.
2. **Pass**, **Fail** or **Open** for each item R1 to R7, with the evidence
   reference and the exact test condition.
3. For each **Fail** or **Open**, state the missing data or limit, the risk,
   and the date when the data can be provided.
4. Confirm integrated versus external 100 Ω termination, receiver additive
   jitter, and power-off/ramp behavior.
5. State any pad, rail, level-shifter, power-sequence or package constraint.

This request does not approve a cell or any deviation. D-05 remains **In
progress** until the owner response is reviewed and D-12/SI confirm the jitter
and board model. D-05 open items remain in §8.

---

## 8. Open items

1. PDK and process node, and whether the core rail is fixed yet.
2. Availability of a 3.3 V native I/O library; if absent, which lower I/O
   voltage and board shifter parts are used.
3. Selected PHY vendor, its control rail, its pad cells and its ESD class.
4. Final ball map, exact ball numbers and package availability for the
   19 x 19 mm, 0.8 mm pitch, 364-active-ball BGA (provisional 151
   signal/213 power-ground allocation after D-11; ground-to-clk_n
   reassignment pending; two-channel bring-up leaves channels 2 and 3
   unbonded).
5. Whether status/debug pins remain outputs or become bidirectional, and
   whether any spare GPIO is added.
6. Confirmed ESD and latch-up targets with the foundry and PHY vendor.
7. D-05 draft receiver requirements are in §6. Confirm a cell against R1 to
   R7 through the owner request in §7, the final D-12 jitter budget (draft in
   [IO-6 checklist](g100_board_driver_checklist.md) §15), the 100 Ω termination
   choice (external or on-die) and the fail-safe state; D-11 selects
   `clk`/`clk_n` and one ground pad is reassigned to `clk_n` (D-34 pending).
8. License scope for prototype, product and volume use.
