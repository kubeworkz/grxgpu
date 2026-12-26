# G100 Board-Level Driver and Support-Parts Checklist (Draft)

**Status:** Draft for IO-6 review. Planning only. No board part, regulator,
connector or board order is selected by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Pin, rail and package details align with the
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md):
150 signal balls and 214 power/ground balls on the common 364-active-ball
flip-chip BGA, with two-channel bring-up and four-channel target population.
**Update 2026-12-26:** Added the draft IO-6 candidate part table in §13 and
checked the examples against current vendor datasheets. The parts are examples
for review only. No part is selected or committed.
**Update 2026-12-26 (D-11):** D-11 selects the differential `clk`/`clk_n`
clock path in §14. The provisional pin budget becomes 151 signal / 213
power-ground balls on the same 364 active balls. One power/ground ball is
reassigned, proposed as one ground ball. D-34 and PI must confirm.
**Update 2026-12-26 (D-12):** Added the draft total clock jitter budget in §15.
The draft ceiling is 1.2 ps RMS from 12 kHz to 20 MHz, using the D-05 receiver
allocation and checked LVDS oscillator values. No part is selected.
**Update 2026-12-26 (D-16):** Added reset supervisor requirements in §16 and a
draft vendor confirmation request in §17. Die `reset` is active-high. No
supervisor part is selected.
**Update 2026-12-26 (D-39):** Added the draft rail sequence, power-good order,
timing and D-16 check table in §18, the PHY/DRAM vendor confirmation request
in §19, and the regulator and reset supervisor timing request in §20.
**Update 2026-12-26 (D-38):** Added the draft rail current budget in §21 for
core, 3.3 V, PHY control and LPDDR5 rails, the vendor/PDK power confirmation
request in §22, and the draft board input power tree in §23.
**Update 2026-12-26 (D-42):** Added draft regulator and supervisor selection
criteria in §24 from §21 loads and §18/§20 timing, the blank D-42
Pass/Fail/Open scoring matrix in §25, and the §26 criterion traceability and
cell evidence. No rail voltage, input supply, regulator, supervisor, PHY or
DRAM is selected.
**Scope:** the IO-6 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
a checklist for the board-level driver and support parts around the first
bonded-memory G100 package.
**Related:** [Electrical Interface Spec](g100_electrical_interface_spec.md);
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md);
[Voltage-Domain and Level-Shifting Table](g100_voltage_domain_level_shifting_table.md);
[Memory PHY and Wrapper Checklist](g100_memory_phy_wrapper_checklist.md);
[Pad-Ring and Package Pinout Checklist](g100_pad_ring_package_checklist.md);
[T0 Interface Contract](g100_t0_interface_contract.md);
[G100 Production Baseline](g100_production_baseline.md).

Values marked **TBD** need the board schematic, package pinout, PHY or DRAM
datasheet, thermal review or part selection.

---

## 1. Summary

1. **This checklist covers the parts around the die, not the G100 RTL.**
   Board-level driver and support parts turn the package pins into a usable
   bring-up board: JTAG access, clock, reset, power rails, memory devices,
   decoupling and test points.
2. **Primary voltage plan:** a 3.3 V board-control group, on-die 3.3 V I/O
   cells and on-die level shifters to core. If IO-2 finds no 3.3 V die I/O
   cell, this checklist adds the board level-shifter parts from the IO-3
   fallback.
3. **T0-A is not this board.** T0-A keeps its JTAG and test-SRAM setup. This
   checklist is for the first board with bonded memory on the common 19 x
   19 mm, 0.8 mm pitch, 364-active-ball flip-chip BGA. The provisional budget
   has 151 signal balls and 213 power/ground balls. Two-channel bring-up uses
   83 signal balls and leaves channels 2 and 3 unbonded; the four-channel
   target uses 151 signal balls. The extra signal ball is `clk_n`; one
   power/ground ball is reassigned under D-11 and needs D-34/PI confirmation.
4. **The board part list must match the frozen pinout and rails.** Do not
   freeze a schematic before IO-5 signs the ball map and IO-4 confirms the
   PHY and DRAM rails.
5. **No board order is authorized.** This step produces the schematic inputs,
   selected part list and placement rules for review.

---

## 2. Board block and part summary

| ID | Block | Main parts | Main inputs | Owner step |
|---|---|---|---|---|
| BD-1 | JTAG access | JTAG header, isolation buffer, pull resistors, ESD part | 5 JTAG pins, 3.3 V rail | IO-6 |
| BD-2 | Clock source | 400 MHz LVDS oscillator into differential `clk`/`clk_n`; no part selected; one power/ground ball reassigned to add `clk_n` | `clk`, `clk_n` (differential baseline) | IO-6 |
| BD-3 | Reset and boot | Reset supervisor, boot strap resistor or buffer, test-mode strap | `reset`, `boot_en`, `test_mode` | IO-6 |
| BD-4 | Power regulators | Regulators for core (36 balls), 3.3 V I/O (8), PHY control (16) and LPDDR5 VDD1/VDD2/VDDQ (12/16/26); ground 100; power-good and sequencing | Board input supply **TBD** | IO-6 |
| BD-5 | Memory devices | Two LPDDR5 x16 devices for two-channel bring-up or four for four-channel target (or DDR4 x16 fallback), one ZQ resistor per channel, decoupling | 68 memory pins (two-channel) or 136 (four-channel), memory rails | IO-4, IO-6 |
| BD-6 | Decoupling and protection | Decoupling capacitors, rail test points, ESD parts on accessible connectors | All rails and external connectors | IO-6 |
| BD-7 | Test points and headers | Test points for clock, reset, boot, JTAG, status/debug, I/O loopback, memory training and rails | Package pins and test plan | IO-6, IO-7 |
| BD-8 | Level-shifter fallback | Board level shifters for the 3.3 V group only if IO-2 has no 3.3 V die I/O | Board group pins | IO-2, IO-6 |

---

## 3. JTAG buffer and header checklist

- [ ] The JTAG header carries TCK, TMS, TDI, TDO, TRST_N and ground. Record
      the connector type, pin order and keying.
- [ ] The header is 3.3 V. If the debug probe can drive another voltage, the
      board marks the allowed voltage or adds a buffer that sets it.
- [ ] A board isolation buffer sits between the header and the die if the
      selected 3.3 V I/O cell is not fail-safe, or if cable drive or ESD
      protection needs it.
- [ ] The buffer does not drive the die when G100 is unpowered.
- [ ] The buffer passes the JTAG timing for the planned TCK rate and adds no
      unwanted inversion or latch on TDO.
- [ ] Pull-ups on TMS, TDI and TRST_N, and a pull-down on TCK if required, sit
      on the correct rail. Use on-die pulls if IO-2 provides them; otherwise
      place board resistors.
- [ ] The header has ESD protection and a short, low-inductance return to the
      board ground.
- [ ] The JTAG header is reachable without removing the memory devices, heat
      sink or other mechanical parts.
- [ ] Boundary-scan and JTAG debug are usable with the board power rail on;
      the plan states whether the probe can power the board or not.

---

## 4. Clock source checklist

- [ ] The clock source provides the 400 MHz target as a differential LVDS
      pair to `clk` and `clk_n`; no single-ended 3.3 V LVCMOS source is
      validated. The clock source part is still open under D-42.
- [ ] The selected LVDS oscillator meets the phase-jitter, voltage and
      common-mode limits of the D-05 differential clock input cell and the
      D-12 total jitter budget in §15.
- [ ] The baseline clock uses two balls, `clk` and `clk_n`. D-11 selects this
      path; D-34 must confirm the provisional 151 signal / 213 power-ground
      split and reassign one power/ground ball to `clk_n`.
- [ ] `clk` and `clk_n` use adjacent balls with a ground reference in the
      board-control zone, and keep pair routing and skew rules.
- [ ] The clock source has a stable startup time shorter than the reset
      supervisor delay to first memory access.
- [ ] The clock output is enabled only when the 3.3 V rail is valid, or the
      clock input is safe while the rail ramps.
- [ ] A clock test point is present near the die pin, with a short ground
      return and a probe method that does not break signal integrity.
- [ ] The clock source placement is close to the clock pin, away from the
      high-speed memory group and switching regulators.
- [ ] The board records the clock source part, frequency tolerance, output
      level, jitter and supply current.

---

## 5. Reset supervisor and boot checklist

- [ ] A reset supervisor monitors the board rails and holds `reset` asserted
      until every required rail and the clock are valid.
- [ ] The die `reset` input is active-high: logic high asserts reset and logic
      low releases it. The board delivers that polarity, with a defined
      polarity stage if the supervisor output is active-low.
- [ ] The reset release timing matches the D-16 requirements in §16 and the
      T0 interface contract.
- [ ] The supervisor release order matches the rail sequence: power rails,
      clock, reset release, then PHY init and memory training.
- [ ] The supervisor drives `reset` with a defined level while the board is
      powered down, and does not back-drive an unpowered G100 pin.
- [ ] The boot strap resistor sets `boot_en` to a known level at reset. An
      unconnected or open strap must hold the core in reset.
- [ ] A board option or jumper can change the boot strap for bring-up, with
      the default position clearly marked.
- [ ] `test_mode` has a pull resistor to the safe default, and the board can
      drive it only through a test point or header intended for that use.
- [ ] Reset, `boot_en` and `test_mode` have test points. Reset has a manual
      reset button if bring-up needs one.
- [ ] The supervisor and strap parts have voltage, temperature and ESD ratings
      that match the board environment.

---

## 6. Power regulator checklist

- [ ] Every rail has a named regulator and matches the 213-ball
      power/ground allocation: core **TBD** (36 balls), 3.3 V board I/O (8),
      PHY control **TBD** (16), LPDDR5 VDD1 1.8 V (12), VDD2 1.05 V (16),
      VDDQ 0.5 V (26) and ground (99); one ground ball is reassigned to
      `clk_n`. Use the DDR4 fallback rails if that path is selected.
- [ ] Each regulator is sized for the current of the die, PHY, DRAM and board
      parts, with margin. The 10 W die envelope is included in the budget. The
      draft D-38 rail current budget is in §21; vendor load confirmation is
      pending.
- [ ] The power-up and power-down sequence is defined, including which rail
      must come first and which rails must track or stay off until another
      rail is valid. See the D-39 draft sequence and power-good order in §18;
      rail voltages, currents and vendor timing remain open.
- [ ] The board input supply voltage and connector are stated; **TBD** until
      the board form factor is chosen.
- [ ] Each rail has a power-good signal or a supervisor input for the sequence.
- [ ] Regulators have output capacitance, decoupling and inrush control that
      meet the die and DRAM rail requirements.
- [ ] The board has rail test points, and current-measurement points or shunts
      where the bring-up plan needs them.
- [ ] The regulator placement keeps the high-current loops short and away
      from the clock source, JTAG header and memory pairs.
- [ ] The board has input protection for the chosen power input, including
      fuse or current limit and reverse-polarity protection where needed.
- [ ] Any regulator that drives the LPDDR5 or PHY rail follows the PHY
      vendor's sequencing and decoupling guidance.
- [ ] Regulator parts have second sources, or single-source risk is recorded.

---

## 7. Memory device and local support checklist

- [ ] The memory footprints match the selected LPDDR5 x16 devices: two for
      two-channel bring-up or four for the four-channel target, or the DDR4
      x16 fallback. They include the ball map, pin-1 marks and keep-outs.
- [ ] Each device is placed close to its channel's memory balls, with the
      shortest practical routes for DQ, DQS, CK and WCK pairs and a continuous
      ground return.
- [ ] Each populated channel has its ZQ calibration resistor placed close to
      the ZQ pin with a short ground return. Value and tolerance come from
      IO-4.
- [ ] The memory rails have local decoupling at each device and at the PHY
      side, with the capacitor values and placement from the vendor guidance.
- [ ] The memory devices have a second-source option, or the single-source
      risk is recorded for the commercial review.
- [ ] A memory footprint or population change (two-channel to four-channel, or
      LPDDR5 to DDR4 fallback) is recorded as a board revision, not an
      unrecorded layout change.
- [ ] Memory test points are available for bring-up without adding stubs that
      break the 6400 MT/s signal integrity.
- [ ] Each memory device's thermal and mechanical keep-outs are recorded.
- [ ] The board schematic and footprints use the same signal names as the
      electrical interface spec and the frozen package pinout.
- [ ] Channels 2 and 3 memory balls are left unbonded and unconnected for the
      two-channel bring-up option, or fully populated for the four-channel
      target.

---

## 8. Decoupling, level-shifter fallback and protection checklist

- [ ] Each rail and each populated memory channel has bulk and local
      decoupling sized for the regulator, package and memory vendor guidance.
- [ ] If IO-2 finds no 3.3 V die I/O cell, the board level-shifter parts for
      LS-1 through LS-7 are selected and placed for the JTAG, clock, reset,
      boot, test and status groups.
- [ ] Any level-shifter part has the right direction, voltage range, drive
      strength, propagation delay and output enable for its signal.
- [ ] The board does not drive a G100 pin before the die rail is valid. Use
      an isolation buffer, fail-safe part or power-sequence rule.
- [ ] External connectors and exposed test points have ESD protection parts
      that match the board ESD plan.
- [ ] ESD parts on high-speed memory signals do not add capacitance that
      breaks the signal-integrity budget.
- [ ] Pull resistors for open-drain, reset, boot and debug signals are placed
      on the correct rail and have a recorded value.
- [ ] Board support parts have a source, second source or recorded single
      source, and a voltage/temperature rating that matches the board.

---

## 9. Test points and bring-up access checklist

- [ ] Test points exist for the clock, `reset`, `boot_en`, `test_mode`,
      JTAG header, status/debug pins and board ground.
- [ ] Power rail test points exist for core, 3.3 V, PHY and each populated
      LPDDR5 channel rail, with at least one ground point close to each group.
- [ ] Current measurement is possible for the main rails, either by a shunt,
      a test point pair or a removable link.
- [ ] I/O loopback test points or a header are available for the slow I/O
      group without conflicting with normal JTAG use.
- [ ] Memory training and BIST status are readable through JTAG or a debug
      header, and a status LED or test point is present where useful.
- [ ] Test points are labeled with the net name and are accessible with the
      board installed in its fixture.
- [ ] Probe access does not require long stubs or disturb the memory pairs,
      clock or reset lines.
- [ ] The test-point list matches the IO-7 bring-up test plan and IC-3
      first-article bring-up steps.

---

## 10. Placement, schematic and review output

The IO-6 output is a board schematic/floorplan input and a selected part list.
It must include:

1. **Part list:** one row per board driver or support part: block, part
   family or value, voltage/current rating, package, source and placement.
2. **Schematic blocks:** JTAG, clock, reset/boot, regulators, memory, decoupling
   and test points, with net names that match the interface spec.
3. **Power block diagram:** input supply, each regulator, rail current budget,
   power-good and sequence order.
4. **Placement rules:** clock near its pin, memory near the PHY balls,
   regulators near their loads, JTAG and test access at the board edge.
5. **Board-to-package map:** ball map and land pattern from IO-5, with the
   memory footprint and keep-outs.
6. **Review record:** schematic review result and open items with owner and
   target step.

---

## 11. IO-6 gate checklist

Mark each line **Pass**, **Fail** or **Open**.

- [ ] Every board driver and support block BD-1 through BD-8 has a selected
      part or value and a source.
- [ ] Every part has a voltage, current, temperature and ESD rating that fits
      its net and environment.
- [ ] Placement is defined for every part and does not conflict with the
      package escape plan or thermal path.
- [ ] The schematic uses the frozen IO-5 pinout and the IO-1 net names.
- [ ] The rail budget and sequence cover core, 3.3 V, PHY and DRAM rails.
- [ ] JTAG, clock, reset, boot and test access are usable on the first board.
- [ ] Memory footprint, ZQ resistor, decoupling and keep-outs match IO-4.
- [ ] The IO-3 level-shifter fallback is either not needed or fully designed.
- [ ] The test-point list covers the IO-7 bring-up plan.
- [ ] Schematic review passes, and every **Open** line has an owner and a
      target step.
- [ ] No board order, tooling or purchase is placed by this step.

---

## 12. Open items

1. Board input supply voltage and connector; board form factor, size and
   mounting.
2. Core, PHY and DRAM rail voltages, current budgets and sequence details;
   the 36/8/16/12/16/26/99 power/ground split is provisional. D-38 has a draft
   rail current budget in §21. D-39 has a draft sequence, power-good order and
   D-16 check table in §18; rail voltages, regulator timing and PHY/DRAM vendor
   confirmation remain open.
3. Whether the board needs a JTAG isolation buffer, and the buffer part.
4. Clock source part, frequency tolerance and jitter; D-11 selects the
   differential `clk`/`clk_n` path. D-34 must confirm the 151 signal / 213
   power-ground split, D-05 the differential receiver and D-12 the draft
   jitter budget in §15. No clock part is selected yet.
5. Reset supervisor requirements are drafted in §16, with the vendor request
   in §17; D-16 is in progress. No supervisor part is selected yet.
6. Whether the board level-shifter fallback is needed after IO-2 closes.
7. Memory device part family, density, count for two-channel or four-channel
   population, and second source.
8. Regulator part choices, second sources and thermal placement.
9. Test-point and header list from IO-7.
10. Board layer count and stackup from IO-5 and board signal integrity.

---

## 13. Draft candidate part table (no commitment)

**Status:** Draft for review, 2026-12-26. The examples below are starting
points from public vendor data. They are not selected, approved, ordered or
committed. Verify the exact order code, latest datasheet, availability, second
source, thermal rating and cost before any selection. This table does not
close D-42 or any other decision-register row. The D-42 selection criteria are
in §24; no part is selected there.

| Ref | Block and requirement | Candidate examples (evaluate only) | Open dependencies | Sources (checked 2026-12-26) |
|---|---|---|---|---|
| BD-1 | **JTAG isolation buffer.** Five signals: TCK, TMS, TDI and TRST_N to the die, TDO to the header. 3.3 V compatible, fail-safe or outputs disabled while G100 is unpowered, no inversion or latch on TDO, propagation and skew fit the planned TCK rate, ESD protection at the header. | TI SN74AXC4T774 + SN74AXC1T45; TI SN74AXC4T245 + SN74AXC1T45; Nexperia 74AVC4T774 + 74AVC1T45. TI parts support 0.65 V to 3.6 V supplies, Ioff and high-Z outputs when either supply is below 100 mV. Nexperia parts support 0.8 V to 3.6 V supplies, Ioff and high-Z outputs when either supply is at GND. | D-03 and D-14 (3.3 V I/O, fail-safe and buffer need); D-11 and D-17 (header and TCK rate); D-41 (connector); D-42 (selection). | S1-S9 |
| BD-2 | **400 MHz clock source, single-ended option (not selected by D-11).** Single-ended 3.3 V LVCMOS output at 400.000 MHz, start-up before reset release, safe output enable during rail ramp, jitter and slew within D-12 and D-05 limits, one clock load. | **No validated candidate found.** Renesas XU LVCMOS is rated to 167 MHz. Skyworks Si560/Si567/Si549 CMOS is rated to 250 MHz. Microchip DSC400 LVCMOS is rated to 170 MHz. Epson SG3225VAN at 400 MHz is LVDS, not CMOS. The checked single-ended sources and buffers top out below 400 MHz (see §14). | D-11 (closed to the differential path; reopen only if a vendor-rated 400 MHz single-ended part is found); D-05; D-12; D-41 (supply); D-42. | S10-S16 |
| BD-2 | **Optional 400 MHz clock buffer or fanout, single-ended.** Only needed if a single-ended source is shared or cannot drive the load directly. Must pass 400 MHz LVCMOS, add jitter within D-12, have a safe output enable and avoid a second clock domain. | **No validated candidate found.** TI LMK00334/LMK00338 LVCMOS output is rated to 250 MHz. Skyworks Si5330x LVCMOS output is rated to 200 MHz. TI CDCUN1208LP LVCMOS output is rated to 250 MHz (400 MHz only in differential mode). TI LMK00804B is rated to 350 MHz. Diodes PI6C49CB01 is rated to 360 MHz. | D-05; D-11 (closed to the differential path; single-ended buffer not needed unless D-11 reopens); D-12; D-42. | S17-S22 |
| BD-2 | **Differential 400 MHz source, selected clock path under D-11.** LVDS oscillator drives `clk` and `clk_n` into the die differential receiver. Needs one extra signal ball, an adjacent ground reference and a differential receiver confirmed by D-05. No part is selected. | Epson SG3225VAN 400.000 MHz LVDS oscillator (73.5 MHz to 700 MHz, 2.5 V or 3.3 V supply, output enable; check exact order code). Renesas XL/XLL family 400 MHz LVDS oscillator (factory-configured; check exact order code and lifecycle status). A board differential-to-LVCMOS stage is not selected; no 400 MHz part is validated. | D-05 (differential receiver limits); D-11 (closed to this path); D-12 (draft total jitter budget in §15); D-34 (151 signal/213 power-ground rebudget; one PG ball to `clk_n`); D-42 (source part). | S10-S11, S23-S24 |
| BD-3 | **3.3 V reset supervisor.** D-16 draft: die `reset` is active-high (high asserts, low releases). Active-low supervisor output needs a defined polarity stage. Manual reset, release delay of at least 200 ms after rails and clock are valid, defined power-off behavior and no back-drive into G100. | TI TPS3836 (active-low push-pull) or TPS3838 (active-low open-drain), 3.3 V option, 1.6 V to 6.0 V supply, manual reset, selectable 10 ms or 200 ms delay. TI TLV803 (open-drain) or TLV809 (push-pull), 3.3 V option, fixed 200 ms delay, no manual reset. All are active-low outputs and need a polarity stage for the active-high die pin. | D-15 (pull-ups and straps); D-16 (requirements and vendor request in §16-§17); D-39 (sequence); D-42 (selection). | S25-S31 |
| BD-3 | **Multi-rail reset and sequence monitor.** Holds reset until core, 3.3 V, PHY and DRAM power-good signals are valid in the D-39 order. One 3.3 V supervisor alone cannot do this. | One TI TPS3838 per monitored rail with an open-drain wired-AND reset node; onsemi NCP308 (3.3 V option, active-low open-drain, adjustable delay) as an alternative. A small sequencer or CPLD is a fallback if the rail count or timing needs it. | D-08 (PHY and DRAM rails); D-38 (rail currents); D-39 (sequence); D-16; D-42. | S25-S27, S32-S33 |
| BD-4 | **LPDDR5 VDD1, VDD2 and VDDQ, integrated option.** Nominal VDD1 1.8 V, VDD2H 1.05 V and VDDQ 0.5 V with the DRAM vendor's power-up and power-down sequence, overcurrent protection, power-good and thermal margin. | TI TPS51488 (TI product page: ACTIVE). VDD2 buck: PVIN 4.5 V to 24 V, fixed 1.065 V, 8 A. VDD1 buck: PVIN_VDD1 3 V to 5.5 V, fixed 1.8 V, 1 A. VDDQ LDO: fixed 0.5 V, 1.5 A; VLDOIN is normally tied to VDD2. Needs 5 V bias on VCC_5V. PGOOD covers VDD1 and VDD2 only; VDDQ has a separate enable, and VDDQ monitoring must be checked. It has no VDD2L 0.9 V rail. Silergy SY70501TDQ (Silergy status: Production). VDD2H_IN 3.15 V to 22 V, VDD2H fixed 1.065 V up to 12 A; VDD2L fixed 0.91 V, 3 A; VDDQ fixed 0.515 V or 0.31 V by VDDQ_VID, 3 A; VDD1 1.8 V up to 1 A through a load switch; VDD2L/VDDQ inputs are 1.7 V to 3.5 V. Check which supply feeds the VDD1 load switch and the 1.7 V to 3.5 V inputs. | D-28 (DRAM part, single vs dual VDD2, density); D-08 (rail tolerances; 1.065 V and 0.515 V); D-31 (PHY power); D-38; D-39; D-41; D-42. | S37-S40 |
| BD-4 | **LPDDR5 rails, discrete option.** Separate regulators per rail if the integrated PMIC does not fit the current, sequence, second-source or thermal plan. | TI TPS62932 (3.8 V to 30 V input, 0.8 V to 22 V output, 2 A; TPS62933 is 3 A) for VDD1 1.8 V; TI TPS51386 (4.5 V to 24 V input, 0.6 V to 5.5 V output, 8 A) for VDD2H 1.05 V; TI TPS543320 (4 V to 18 V input, 0.5 V to 7 V output, 3 A) or TPS62868 0.2 V to 0.8375 V option (2.4 V to 5.5 V input, 4 A) for VDDQ 0.5 V. If D-28 selects dual-VDD2 DRAM, add a 0.9 V VDD2L regulator; these three do not supply it. | D-28; D-08; D-38; D-39; D-41; D-42. | S41-S44 |
| BD-4 | **3.3 V I/O and board-control rail.** Feeds the 8 I/O power balls, clock source, JTAG buffer, reset supervisor and board logic. Current budget TBD, clean supply for the clock and I/O, input supply TBD. | TI TPS62932/TPS62933 buck (3.8 V to 30 V input, 0.8 V to 22 V output, 2 A/3 A); TI TPS62868 0.8 V to 3.35 V option (2.4 V to 5.5 V input, 4 A) if the input is 5 V; TI TPS7A91 (1 A, 1.4 V to 6.5 V input, 0.8 V to 5.2 V output) or TPS7A20 (0.3 A, 1.6 V to 6.0 V input, 0.8 V to 5.5 V output) LDO if headroom and thermal budget fit. | D-03 and D-04 (I/O voltage and drive); D-38 (current budget); D-41 (input supply); D-42. | S41, S44-S46 |
| BD-4 | **Core rail (TBD).** 36 power balls within the 10 W die envelope. Voltage, tolerance, load step and remote-sense need are not yet fixed. At 10 W, a core rail of 1.25 V or less needs more than 8 A. | TI TPS543820 (4 V to 18 V input, 0.5 V to 7 V output, 8 A) or TPS543A22 (same input/output range, 12 A, differential remote sense), or a multi-phase PMIC if the final current is higher. No fixed-output part can be chosen yet. | D-01 and D-02 (node and core voltage); D-38 (current and 10 W budget); D-39 (sequence); D-42. | S48-S49 |
| BD-4 | **PHY control rail (TBD).** May share the core rail or stay separate. Voltage, current and noise limit come from the PHY vendor and D-08. | TI TPS7A91 (1 A) or TPS7A84A (3 A, 0.8 V to 5.15 V output) low-noise LDO if current and headroom fit; TI TPS62932 or TPS62868 buck with output filtering. Follow the PHY vendor guidance first. | D-08 (rail and DFI voltage); D-31 (PHY power); D-38; D-39; D-42. | S41, S44, S45, S47 |
| BD-4 | **Power-good and sequencing logic.** Combines rail power-good signals and enforces the D-39 order; drives the reset supervisor release. | Open-drain power-good wired-AND plus the reset supervisor; small board sequencer or CPLD only if the rail order and delays need it. No part selected. | D-08, D-38, D-39, D-16, D-42. | - |

**Sources (all links checked 2026-12-26):**

- **JTAG:** [S1 TI SN74AXC4T774 datasheet](https://www.ti.com/lit/ds/symlink/sn74axc4t774.pdf); [S2 TI SN74AXC4T774 product page (ACTIVE)](https://www.ti.com/product/SN74AXC4T774); [S3 TI SN74AXC1T45 datasheet](https://www.ti.com/lit/ds/symlink/sn74axc1t45.pdf); [S4 TI SN74AXC1T45 product page (ACTIVE)](https://www.ti.com/product/SN74AXC1T45); [S5 TI SN74AXC4T245 datasheet](https://www.ti.com/lit/ds/symlink/sn74axc4t245.pdf); [S6 TI SN74AXC4T245 product page (ACTIVE)](https://www.ti.com/product/SN74AXC4T245); [S7 Nexperia 74AVC4T774 datasheet](https://assets.nexperia.com/documents/data-sheet/74AVC4T774.pdf); [S8 Nexperia 74AVC1T45 datasheet](https://assets.nexperia.com/documents/data-sheet/74AVC1T45.pdf); [S9 Nexperia voltage translator list](https://www.nexperia.com/products/analog-logic-ics/voltage-translators-level-shifters).
- **Clock:** [S10 Epson SG3225VAN product page](https://www.epsondevice.com/crystal/en/products/crystal-oscillator/sg3225van.html); [S11 Epson SG3225VAN brief sheet](https://download.epsondevice.com/td/pdf/brief/SG3225VAN_en.pdf); [S12 Renesas XU datasheet](https://www.renesas.com/en/document/dst/xu-family-low-phase-noise-quartz-based-pll-oscillators-datasheet); [S13 Skyworks Si560 datasheet](https://www.skyworksinc.com/-/media/Skyworks/SL/documents/public/data-sheets/si560-datasheet.pdf); [S14 Skyworks Si567 datasheet](https://www.skyworksinc.com/-/media/Skyworks/SL/documents/public/data-sheets/si567-datasheet.pdf); [S15 Skyworks Si549 datasheet](https://www.skyworksinc.com/-/media/Skyworks/SL/documents/public/data-sheets/si549-datasheet.pdf); [S16 Microchip DSC400 datasheet](https://ww1.microchip.com/downloads/aemDocuments/documents/TCG/ProductDocuments/DataSheets/DSC400-Configurable-Four-Output-Low-Jitter-Crystal-less-Clock-Generator-DS20005612.pdf); [S17 TI LMK00334 datasheet](https://www.ti.com/lit/ds/symlink/lmk00334.pdf); [S18 TI LMK00338 datasheet](https://www.ti.com/lit/ds/symlink/lmk00338.pdf); [S19 Skyworks Si5330x datasheet](https://www.skyworksinc.com/-/media/SkyWorks/SL/documents/public/data-sheets/si5330x-datasheet.pdf); [S20 TI CDCUN1208LP datasheet](https://www.ti.com/lit/ds/symlink/cdcun1208lp.pdf); [S21 TI LMK00804B datasheet](https://www.ti.com/lit/ds/symlink/lmk00804b.pdf); [S22 Diodes PI6C49CB01J datasheet](https://www.diodes.com/datasheet/download/PI6C49CB01J.pdf); [S23 Renesas XL datasheet](https://www.renesas.com/en/document/dst/xl-family-low-phase-noise-quartz-based-pll-oscillators-datasheet); [S24 Renesas XL product page (ACTIVE)](https://www.renesas.com/en/products/xl).
- **Reset:** [S25 TI TPS383x datasheet (TPS3836/TPS3837/TPS3838)](https://www.ti.com/lit/ds/symlink/tps3838.pdf); [S26 TI TPS3836 product page (ACTIVE)](https://www.ti.com/product/TPS3836); [S27 TI TPS3838 product page (ACTIVE)](https://www.ti.com/product/TPS3838); [S28 TI TLV803 datasheet](https://www.ti.com/lit/ds/symlink/tlv803.pdf); [S29 TI TLV803 product page (ACTIVE)](https://www.ti.com/product/TLV803); [S30 TI TLV809 datasheet](https://www.ti.com/lit/ds/symlink/tlv809.pdf); [S31 TI TLV809 product page (ACTIVE)](https://www.ti.com/product/TLV809); [S32 onsemi NCP308 datasheet](https://www.onsemi.com/download/data-sheet/pdf/ncp308-d.pdf); [S33 onsemi NCP308 product page (ACTIVE)](https://www.onsemi.com/products/power-management/voltage-references-supervisors/voltage-supervisors/ncp308); [S34 onsemi CAT803 datasheet](https://www.onsemi.com/download/data-sheet/pdf/cat803-d.pdf); [S35 onsemi CAT803 product page](https://www.onsemi.com/products/power-management/voltage-references-supervisors/voltage-supervisors/cat803); [S36 onsemi CAT809 product page (some 3.3 V order codes Last Shipments or Obsolete)](https://www.onsemi.com/products/power-management/voltage-references-supervisors/voltage-supervisors/cat809).
- **Power:** [S37 TI TPS51488 datasheet](https://www.ti.com/lit/ds/symlink/tps51488.pdf); [S38 TI TPS51488 product page (ACTIVE)](https://www.ti.com/product/TPS51488); [S39 Silergy SY70501TDQ datasheet](https://silergy.com/download/downloadFile?id=6561&type=product&ftype=note); [S40 Silergy SY70501TDQ product page (Production)](https://www.silergy.com/productsview/SY70501TDQ); [S41 TI TPS62932/TPS62933 datasheet](https://www.ti.com/lit/ds/symlink/tps62932.pdf); [S42 TI TPS51386 datasheet](https://www.ti.com/lit/ds/symlink/tps51386.pdf); [S43 TI TPS543320 datasheet](https://www.ti.com/lit/ds/symlink/tps543320.pdf); [S44 TI TPS62868 datasheet](https://www.ti.com/lit/ds/symlink/tps62868.pdf); [S45 TI TPS7A91 datasheet](https://www.ti.com/lit/ds/symlink/tps7a91.pdf); [S46 TI TPS7A20 datasheet](https://www.ti.com/lit/ds/symlink/tps7a20.pdf); [S47 TI TPS7A84A datasheet](https://www.ti.com/lit/ds/symlink/tps7a84a.pdf); [S48 TI TPS543820 datasheet](https://www.ti.com/lit/ds/symlink/tps543820.pdf); [S49 TI TPS543A22 datasheet](https://www.ti.com/lit/ds/symlink/tps543a22.pdf).

**Datasheet check record (2026-12-26):**

- **Clock:** The earlier examples were wrong for the single-ended baseline. Epson
  SG3225VAN is LVDS, not CMOS. Renesas XU LVCMOS is rated to 167 MHz. TI
  LMK00334/LMK00338 LVCMOS output and TI CDCUN1208LP LVCMOS mode are rated to
  250 MHz. Skyworks Si5330x LVCMOS output is rated to 200 MHz. No 400 MHz
  single-ended 3.3 V LVCMOS source or buffer is confirmed. D-11 selects the
  differential `clk`/`clk_n` path in §14; no clock part is selected.
- **JTAG:** Nexperia does not list 74AXC4T774 or 74AXC1T45; the listed parts are
  74AVC4T774 and 74AVC1T45, with 0.8 V to 3.6 V supplies. TI SN74AXC4T774,
  SN74AXC4T245 and SN74AXC1T45 are active, with 0.65 V to 3.6 V supplies, Ioff
  and VCC isolation.
- **Reset:** onsemi shows some CAT803/CAT809 3.3 V order codes as Last Shipments
  or Obsolete, so they were removed from the candidate list. TPS3836/TPS3838,
  TLV803/TLV809 and NCP308 are active.
- **Power:** TPS51488 is active. Its VDD2 input is 4.5 V to 24 V, its VDD1
  input is 3 V to 5.5 V, its VDDQ LDO is fixed at 0.5 V, 1.5 A, and PGOOD covers
  VDD1 and VDD2 only. It has no VDD2L rail. SY70501TDQ is in Production; its
  outputs are 1.065 V, 0.91 V, 0.515 V or 0.31 V, and 1.8 V through a load
  switch. TPS62932/TPS62933 output minimum is 0.8 V, so they cannot make 0.5 V
  VDDQ. TPS51386 outputs 0.6 V to 5.5 V at 8 A; TPS543320 outputs 0.5 V to 7 V
  at 3 A. TPS62868 output depends on the order option: 0.2 V to 0.8375 V for
  VDDQ or 0.8 V to 3.35 V for 3.3 V. TPS543820 is rated 8 A, below the >8 A
  needed for 10 W at a core rail of 1.25 V or less; TPS543A22 is rated 12 A with
  remote sense.
- **Still open:** exact order codes, packages, stock, second sources and thermal
  placement are not selected. Check the current datasheet again before any part
  is committed.

---

## 14. D-11 clock path decision (2026-12-26)

**Decision:** D-11 selects the differential `clk`/`clk_n` path at 400 MHz. A
3.3 V LVDS oscillator drives the pair, and the die differential receiver owns
the input threshold and level shift. No clock part is selected; the source
part remains open under D-42. D-34 remains in progress for the ball-map
change.

The decision closes D-11 for the path choice. If D-05 finds no differential
receiver, or D-34 cannot reassign one power/ground ball, set D-11 back to In
progress. If a vendor-rated 400 MHz single-ended part is found later, set D-11
back to In progress and compare it against this path.

| Option | Board path | Evidence for and against | D-34 ball-map effect |
|---|---|---|---|
| A - Find a vendor-rated single-ended source | 400 MHz, 3.3 V LVCMOS oscillator or buffer drives `clk` only | No vendor-rated 400 MHz single-ended source or buffer was found. Checked CMOS sources are rated to 167 MHz (Renesas XU), 250 MHz (Skyworks Si560/Si567/Si549) or 170 MHz (Microchip DSC400). Checked LVCMOS buffers are rated to 250 MHz (TI LMK00334/LMK00338 and CDCUN1208LP), 350 MHz (TI LMK00804B) or 360 MHz (Diodes PI6C49CB01J). This option keeps the pin budget but has no known part. | None: 14 board-control signals, 150 signal balls total, 214 power/ground balls and 364 active balls. Two-channel bring-up uses 82 signal balls. There is no `clk_n` ball. |
| B - Differential to die (selected) | 400 MHz LVDS oscillator drives `clk` and `clk_n`; the die differential receiver owns input thresholds and level shift | Epson SG3225VAN and Renesas XL/XLL LVDS families are rated at 400 MHz. This gives a source path rated at the target frequency. The die differential receiver (D-05), jitter budget (D-12) and source part (D-42) are still open. | One extra signal ball: board-control 14 to 15, four-channel signal 150 to 151, two-channel bring-up 82 to 83. On the fixed 364-active-ball package, one of the 214 power/ground balls becomes a signal ball: 151 signal / 213 power-ground. The plan takes one ground ball (100 to 99) near the board-control corner; PI and the return-path check must confirm it. `clk`/`clk_n` use adjacent balls with a ground reference. If no power/ground ball can be reassigned, a package or grid change reopens D-32. |
| C - Board receiver to single-ended `clk` | LVDS source plus a board differential-to-3.3 V LVCMOS receiver drives `clk` only | Avoids the `clk_n` ball but still needs a 400 MHz receiver to 3.3 V LVCMOS. No validated part was found: TI LMK00334/LMK00338 accept a 400 MHz input but their LVCMOS output is rated to 250 MHz; TI LMK00804B is rated to 350 MHz; Diodes PI6C49CB01J is rated to 360 MHz. Not viable today. | None: 14 board-control signals, 150 signal balls total, 214 power/ground balls and 364 active balls. Two-channel bring-up uses 82 signal balls. There is no `clk_n` ball. |

---

## 15. D-12 draft total clock jitter budget (2026-12-26)

**Status:** Draft budget for the 400 MHz LVDS clock path. No oscillator, I/O
cell or board part is selected. D-12 stays **In progress** until D-42 selects
the oscillator, D-05 confirms the receiver cell and D-37/D-12 confirm the
board SI/PI values. The metric is RMS phase jitter integrated from 12 kHz to
20 MHz at 400 MHz. Frequency tolerance in ppm is separate and is not set here.

| Line item | Draft allocation, RMS | Basis and status |
|---|---:|---|
| LVDS oscillator source | ≤ 1.0 ps | Cap from the checked 400 MHz LVDS sources. Renesas XL family: 750 fs to 890 fs typical, 1 ps maximum RMS [S23], [S24]. Epson SG3225VAN: 0.6 ps maximum at 400 MHz; 0.9 ps maximum applies only at 243 to 250 MHz and 486 to 500 MHz [S10], [S11]. The exact source part is not selected (D-42). |
| Board interconnect and supply noise | ≤ 0.1 ps | D-05 board allocation [D-05 requirements](g100_io_esd_library_checklist.md) §6 R5. Covers board loss, reflections, crosstalk and supply-induced clock noise. D-37 and SI/PI must confirm it. |
| Receiver additive jitter | ≤ 0.1 ps | D-05 receiver allocation, [D-05 requirements](g100_io_esd_library_checklist.md) §6 R5. No I/O cell is selected. |
| **Total at receiver output (core clock input)** | **≤ 1.2 ps** | Arithmetic sum of the three worst-case lines: 1.0 + 0.1 + 0.1 = 1.2 ps RMS. There is no unallocated reserve at the ceiling. |

**Check points and rules:**

- At the receiver input pins, source plus board must be ≤ 1.1 ps RMS.
- The receiver may add ≤ 0.1 ps RMS, so total jitter at the receiver output
  must be ≤ 1.2 ps RMS over 12 kHz to 20 MHz.
- With the Epson 0.6 ps maximum, the same allocations give ≤ 0.8 ps RMS total.
  With a Renesas XL source at its 1.0 ps maximum, the allocations give
  ≤ 1.2 ps RMS total.
- The budget uses an arithmetic sum for conservative signoff. The RSS estimate
  is about 1.01 ps RMS for the worst-case lines; do not use RSS as the pass
  limit unless D-12 and SI/PI agree and record it.
- The source datasheet value must apply to the exact 400 MHz order code and the
  full supply and temperature range. A part with no 400 MHz jitter limit, or a
  limit above 1.0 ps RMS, does not fit this budget.
- D-12 closes only after the selected source, receiver cell and board SI/PI
  model show the three line items meet this budget at the die clock input.
  If any line item grows, D-12 must approve a reallocation; no part is selected
  here.

**Sources (checked 2026-12-26):**

- [S10 Epson SG3225VAN product page](https://www.epsondevice.com/crystal/en/products/crystal-oscillator/sg3225van.html); [S11 Epson SG3225VAN brief sheet](https://download.epsondevice.com/td/pdf/brief/SG3225VAN_en.pdf): LVDS output and phase jitter tPJ limits.
- [S23 Renesas XL datasheet](https://www.renesas.com/en/document/dst/xl-family-low-phase-noise-quartz-based-pll-oscillators-datasheet); [S24 Renesas XL product page](https://www.renesas.com/en/products/xl): 400 MHz LVDS family and phase jitter limits.
- [D-05 receiver requirements](g100_io_esd_library_checklist.md) §6: receiver and board jitter allocations.

---

## 16. D-16 draft reset supervisor requirements (2026-12-26)

**Status:** Draft requirements for board and vendor review. No reset supervisor
part is selected. D-16 stays **In progress** until the vendor response and the
D-39 rail/sequence and D-15 boot-strap inputs are confirmed. Candidate families
in §13 are examples only.

| ID | Item | Draft D-16 requirement | Basis or open input |
|---|---|---|---|
| R1 | Reset polarity | The die `reset` pin is **active-high**: logic high asserts reset and logic low releases it. The board path must deliver active-high at the die pin. If the supervisor output is active-low, add a defined polarity stage and verify that it does not invert a fault or power ramp into a false release. | [T0 interface contract](g100_t0_interface_contract.md) §8.1: `core_reset` is the OR of `reset`, `ndmreset` and `~boot_en`; `VX_t0_boot.sv` holds boot while any of `reset`, `ndmreset` or `!boot_en` is true. |
| R2 | Assertion and hold conditions | Once the 3.3 V board I/O rail is valid, hold reset asserted while any required rail is invalid or in brownout, while the 400 MHz clock is not stable or enabled, while manual reset is active, and during power-up and power-down. Before the 3.3 V rail is valid, do not drive reset high; keep the reset path high-Z or low and do not back-power any rail. Release only after all required rails are valid in the D-39 order in §18, the clock is stable, `boot_en=1` is set, manual reset is released, and the D-39 release condition has held for R3. | [T0 interface contract](g100_t0_interface_contract.md) §8.2; board checklist §5; D-08, D-15 and D-39 draft in §18. |
| R3 | Release delay | Hold reset asserted for **at least 200 ms** over all voltage, load and temperature corners after the D-39 `ALL_GOOD` condition: all required rails are valid, the 400 MHz clock is stable, `boot_en=1`, manual reset is released and no sequence fault is latched. The target is 200 ms nominal. The vendor must give the guaranteed minimum and maximum; a 10 ms option does not meet this draft unless D-16 and D-39 explicitly change it. | Candidate families in §13 include 200 ms options; Epson SG3225VAN start-up is 3 ms maximum [S11]. D-39 draft rail timing is in §18; vendor confirmation is pending. |
| R4 | Manual reset | Provide a debounced manual reset button or header for bring-up. Pressing or holding it must assert reset at the die; it must stay asserted while held and start the R3 delay after release. Use hardware debounce or a supervisor manual-reset input. Protect an accessible button or header for ESD. State whether it is populated in the product or bring-up only. | D-16; candidate families with a manual-reset input in §13; D-14/D-15 for test access and straps. |
| R5 | Power-off and brownout behavior | Once the 3.3 V board I/O rail is valid, the reset path must keep the die in reset during power-up, power-down and brownout and must not send a false release pulse while rails ramp. Before 3.3 V is valid, the reset path stays high-Z or low. With G100 unpowered or the supervisor supply at 0 V, the supervisor or its polarity stage must not drive the reset pin above the G100 rail or back-power any rail. State output state, leakage and pull-up path for VDD = 0 V and during slow ramps. | Board checklist §5; electrical interface spec fail-safe and power-off requirements; D-03 and D-14. Sequence checks are in §18; vendor data is requested in §17. |
| R6 | Threshold and transient behavior | The supervisor must monitor the 3.3 V rail and accept the D-39 `RAILS_GOOD` signals (PG_CORE, PG_PHY, PG_VDD1, PG_VDD2H, optional PG_VDD2L, PG_VDDQ and CLK_OK) so that a fault on any required rail or loss of clock asserts reset. Confirm threshold accuracy, hysteresis and immunity to short transients over temperature and supply corners; no false release or chatter during a rail dip. The 3.3 V board tolerance is TBD with D-03/D-41. | D-03, D-08, D-38, D-39; candidate data in §13 is not a selection. |
| R7 | Electrical and board fit | Supply from the 3.3 V board rail; output type (push-pull or open-drain), output high/low levels, leakage, reset propagation delay and reset pulse width must fit the G100 3.3 V CMOS reset input and the board pull-up. Provide reset and manual-reset test points, and confirm temperature, package, ESD and latch-up ratings. | Electrical interface spec §5; board checklist §5 and §9; D-15 and D-17. |

**D-16 open items:** confirm the D-39 rail list and order in §18; confirm the
D-15 boot-strap circuit; choose active-high direct or active-low plus polarity
stage; confirm manual reset is populated in the product; and obtain vendor
answers to §17 and timing answers to §20. No part is selected here.

---

## 17. Draft vendor confirmation request: reset supervisor (2026-12-26)

**Status:** Draft request text. It is not sent by this document. It covers the
candidate supervisor families in §13 for comparison only; no part is selected.

**To:** Reset supervisor vendor or field applications engineer
**Supporting review:** Board lead, SoC and SI/PI
**Needed before:** D-16 closure, D-42 part selection and IO-6 schematic review.

**Request:** Please confirm whether a supervisor family can meet D-16 R1 to R7
in §16 for a 3.3 V board with an **active-high** die reset input. Answer each
item below with datasheet section or test evidence. Do not treat this as a
part approval or order.

| Ref | Item to confirm | Evidence requested |
|---|---|---|
| V1 | Output polarity and type: active-high or active-low; push-pull or open-drain; output high/low levels and leakage at 3.3 V; recommended polarity stage and pull-up if the output is active-low. | Datasheet output table, absolute maximum output current and voltage, recommended external circuit. Confirm the active-high state at the die pin during assert and release. |
| V2 | Release delay and gate start: guaranteed minimum and maximum for the 200 ms option over supply, load and temperature corners; delay tolerance and how the delay starts only after the §18 `ALL_GOOD` condition (all power-good signals, CLK_OK, `boot_en=1`, manual reset released and no fault). State what the 10 ms option does and whether it can meet a 200 ms minimum. | Timing table, tolerance, test conditions and start-up behavior. Confirm the timer starts only after the §18 `ALL_GOOD` condition, not when VDD is valid alone. |
| V3 | Manual reset: input threshold, internal pull-up or pull-down, debounce or glitch filter, response time, behavior if the input is open or held low, and behavior during power ramp. Recommend switch/RC/ESD circuit and state whether the input may be left unused. | Manual-reset electrical table, timing diagram, pin behavior, recommended external circuit and ESD rating. |
| V4 | Power-off and ramp behavior: output state and leakage with VDD = 0 V, during slow VDD ramp, brownout and power-down. Can the reset line be driven externally while VDD = 0 V without back-powering the device? State maximum current into the output and whether a false release or chatter can occur. | Power-off/brownout data, output equivalent circuit, truth table for VDD = 0 V and ramp, maximum pin current and any restriction on the reset pull-up rail. |
| V5 | Threshold and monitoring: available 3.3 V threshold options, accuracy and hysteresis over temperature and supply; transient immunity; how to combine the §18 `RAILS_GOOD` signals and how to gate the timer with CLK_OK, `boot_en` and manual reset (see §20 T8). | Threshold table, accuracy, hysteresis, transient response and application guidance for wired-AND, multi-rail monitoring and timer gating. |
| V6 | Timing and pulse behavior: assert propagation delay (must be 1 ms or less at the die pin, including any polarity stage), output rise/fall time, minimum reset pulse width, behavior on a short VDD dip and behavior if the rail recovers before the delay ends. Confirm the clock is not monitored by the supervisor unless an explicit clock-valid input exists. | Timing table and timing diagram; state what external clock-valid gating is required. |
| V7 | Ratings and fit: supply range, supply current, operating temperature, package and pin count, ESD and latch-up class; availability and lifecycle status for the exact 3.3 V option. | Datasheet, package drawing, ESD/latch-up statement and product lifecycle page. Confirm exact order codes and any second-source option. |

**Response format requested:**

1. **Pass**, **Fail** or **Open** for each item V1 to V7, with the datasheet
   section or test evidence.
2. For each **Fail** or **Open**, state the gap, the risk, and what change or
   data would close it.
3. State the exact active-low or active-high output, release delay range,
   manual-reset behavior and VDD = 0 V behavior.
4. Provide a recommended external circuit for active-high reset at the die,
   with pull-up rail, polarity stage and manual reset/ESD parts.

This request selects no part and approves no deviation. D-16 remains **In
progress** until the owner response, D-39 rail sequence and D-42 selection are
reviewed.

---

## 18. D-39 draft rail sequence and power-good order (2026-12-26)

**Status:** Draft planning order for D-39 and the D-16 check. No rail voltage,
regulator, PHY or DRAM part is selected. All times below are draft targets;
confirm them with the selected PHY and DRAM vendors, the regulator data and
board PI. The PHY/DRAM vendor request is in §19 and the regulator/supervisor
timing request is in §20. D-39 stays **In progress** until those confirmations
close.

### 18.1 Rails and power-good nodes

| Code | Rail | Nominal | Package balls | Rail power-good | Use and note |
|---|---|---:|---:|---|---|
| PG_3V3 | 3.3 V board I/O (PS-2) | 3.3 V | 8 | PG_3V3 | Powers the pad ring, clock source, reset supervisor and JTAG buffer. First rail up and last rail down. |
| PG_CORE | Core (PS-1) | TBD | 36 | PG_CORE | Core logic, fabric and controller. Voltage and tolerance remain open. |
| PG_PHY | PHY control (PS-3) | TBD | 16 | PG_PHY | PHY control and DFI-side rail. If D-08 selects a shared core rail, PG_CORE and PG_PHY may be the same net; both conditions still apply. |
| PG_VDD1 | LPDDR5 VDD1 (PS-4) | 1.8 V | 12 | PG_VDD1 | DRAM and PHY VDD1. |
| PG_VDD2H | LPDDR5 VDD2H (PS-5; listed as VDD2 in the ball budget) | 1.05 V | 16 | PG_VDD2H | DRAM and PHY VDD2H. If D-28 selects dual-VDD2 DRAM, add a VDD2L rail after VDD2H and confirm the package ball split under D-34. |
| PG_VDD2L | LPDDR5 VDD2L (optional) | 0.9 V | TBD if used | PG_VDD2L | Only if D-28 selects dual-VDD2 DRAM. This rail comes after VDD2H and before VDDQ. If VDD2H and VDD2L share one regulator, confirm whether one power-good covers both. |
| PG_VDDQ | LPDDR5 VDDQ (PS-6) | 0.5 V | 26 | PG_VDDQ | DRAM I/O and PHY VDDQ. |
| CLK_OK | 400 MHz differential clock | 400 MHz | 2 signal balls | Not a power-good | Board clock-valid or lock signal from the selected source. Source part is not selected; Epson SG3225VAN start-up is 3 ms maximum as a reference only [S11]. |

`DRAM RESET` means the LPDDR5 RESET_n signal. The board or PHY holds it low
during rail ramp, and the PHY controls it during init.

`RAILS_GOOD` means all of these are true: PG_3V3, PG_CORE, PG_PHY, PG_VDD1,
PG_VDD2H, PG_VDDQ and CLK_OK, plus PG_VDD2L when VDD2L is used.
`ALL_GOOD` means `RAILS_GOOD` is true, `boot_en=1`, manual reset is released
and no sequence fault is latched. Reset is not released until `ALL_GOOD` has
stayed true for the D-16 delay.

### 18.2 Power-up order and timing

Let `t0` be the time PG_3V3 goes high. Before `t0`, all rails are off, the
reset path is high-Z or low, `boot_en=0`, the clock is disabled and DRAM
RESET is held low.

| Step | Action | Must be true before the next enable | Draft timing target | Check |
|---|---|---|---|---|
| 1 | Apply input and enable 3.3 V board I/O. Enable clock source and reset supervisor. | PG_3V3 high. Supervisor drives the die `reset` pin high within 1 ms. | `t0` = PG_3V3 high. Clock target stable by `t0` + 10 ms; wait for CLK_OK, do not assume it. | Reset pin high at the die, not only at the supervisor output. Clock source enabled while reset is high. |
| 2 | Enable core rail. | PG_3V3 high and reset high. | Enable at `t0` + 5 ms or later; PG_CORE high by `t0` + 20 ms. | Reset stays high during core ramp. |
| 3 | Enable PHY control rail. | PG_CORE high. If core and PHY share a rail, skip this step and keep both conditions. | Enable at PG_CORE + 5 ms or later (latest target `t0` + 25 ms); PG_PHY high by `t0` + 35 ms. | Reset stays high; no PHY output drives unpowered DRAM. |
| 4 | Enable LPDDR5 VDD1 1.8 V. | PG_PHY high. | Enable at PG_PHY + 5 ms or later (latest target `t0` + 40 ms); PG_VDD1 high by `t0` + 50 ms. | DRAM RESET remains low. |
| 5 | Enable LPDDR5 VDD2H 1.05 V. | PG_VDD1 high. | Enable at PG_VDD1 + 5 ms or later (latest target `t0` + 55 ms); PG_VDD2H high by `t0` + 65 ms. | DRAM RESET remains low. |
| 5a | Enable LPDDR5 VDD2L 0.9 V only if D-28 selects dual-VDD2 DRAM. Skip this step if VDD2L is not used. | PG_VDD2H high. | Enable at PG_VDD2H + 5 ms or later (latest target `t0` + 70 ms); PG_VDD2L high by `t0` + 80 ms. | DRAM RESET remains low. |
| 6 | Enable LPDDR5 VDDQ 0.5 V. | The last VDD2 rail in use is high: PG_VDD2H if only VDD2H is used, or PG_VDD2L if VDD2L is used. | Enable at the previous power-good + 5 ms or later (latest target `t0` + 70 ms without VDD2L, or `t0` + 85 ms with VDD2L). PG_VDDQ high by `t0` + 80 ms without VDD2L, or `t0` + 95 ms with VDD2L. | DRAM RESET remains low. |
| 7 | Set `boot_en=1` for boot, and release manual reset. Wait for `ALL_GOOD`. | All power-good signals and CLK_OK are high (`RAILS_GOOD`). | `RAILS_GOOD` must be stable by `t0` + 100 ms. If not, latch a sequence fault and hold reset. If manual reset is held or `boot_en=0`, hold reset and do not start the timer; this is not a sequence fault. | If any power-good drops before release, assert reset and restart the 200 ms timer. |
| 8 | Release G100 `reset` low after the D-16 delay. Start PHY init and memory training. | `ALL_GOOD` continuously true for at least 200 ms. | Release no earlier than `ALL_GOOD` + 200 ms. If `ALL_GOOD` is true by `t0` + 100 ms, release is no later than `t0` + 300 ms. | PHY keeps DRAM RESET low until PHY init and DRAM conditions allow release. Exact DRAM/PHY delay is TBD. |

Each enable starts at least 5 ms after the previous rail's power-good goes high.
The 5 ms spacing is measured from the prior power-good rise to the next enable
start. This means the latest absolute enable targets above depend on the
previous rail reaching its power-good target. Overlapping soft-start is not
allowed in the draft.

### 18.3 Power-good order and reset release equation

Power-good rise order is fixed for the draft:

`PG_3V3 -> PG_CORE -> PG_PHY -> PG_VDD1 -> PG_VDD2H -> optional PG_VDD2L -> PG_VDDQ`

CLK_OK is independent and may rise before or after any rail. It must be high
before `ALL_GOOD`. The reset hold and release check is:

- `reset_high` is required while PG_3V3 is high and any of PG_CORE, PG_PHY,
  PG_VDD1, PG_VDD2H, PG_VDD2L (if used) or PG_VDDQ is low, CLK_OK is low,
  manual reset is active, `boot_en=0`, or a sequence fault is latched.
- Before PG_3V3 is high, the reset path is high-Z or low; it must not drive the
  reset pin above the 3.3 V rail or back-power any rail.
- `reset_low` is allowed only when `ALL_GOOD` is true and has stayed true for
  at least 200 ms. Any false condition asserts reset high and resets the timer
  to zero.
- A power-good drop in normal operation, clock loss, or an out-of-order
  power-good during power-up or power-down is a sequence fault. Assert reset
  high within 1 ms, latch the fault and do not release until the sequence
  restarts or manual reset clears the fault after all conditions are good. A
  commanded power-down drop in the §18.4 order is expected and is not a fault.

### 18.4 Power-down and brownout order

Power-down is the reverse of power-up, with reset asserted first:

| Step | Action | Hold condition | Draft minimum wait | Result |
|---|---|---|---|---|
| 1 | Request power-down. Assert `reset` high. Stop clock only after reset is high. Hold DRAM RESET low through PHY reset. | 3.3 V rail still valid. | Hold clock at least 1 ms after reset high, then disable it. | G100 is in reset before any rail falls. |
| 2 | Disable LPDDR5 VDDQ. | Reset high. | Wait until PG_VDDQ is low, then at least 1 ms. | VDDQ falls first. |
| 3 | Disable LPDDR5 VDD2L if used. | Reset high. | Wait until PG_VDD2L is low, then at least 1 ms. | VDD2L falls after VDDQ. |
| 4 | Disable LPDDR5 VDD2H. | Reset high. | Wait until PG_VDD2H is low, then at least 1 ms. | VDD2H falls after VDD2L (or after VDDQ when VDD2L is not used). |
| 5 | Disable LPDDR5 VDD1. | Reset high. | Wait until PG_VDD1 is low, then at least 1 ms. | VDD1 falls after VDD2H. |
| 6 | Disable PHY control rail. | Reset high. | Wait until PG_PHY is low, then at least 1 ms. | PHY off before core. |
| 7 | Disable core rail. | Reset high. | Wait until PG_CORE is low, then at least 1 ms. | Core off before 3.3 V. |
| 8 | Disable 3.3 V board I/O last. | Reset high while 3.3 V remains valid. | Let the rail fall below its valid range. | Reset path goes high-Z or low and must not back-drive G100. |

If a rail falls out of order, or a power-good drops before its commanded
disable step during power-up, normal use or power-down, treat it as a sequence
fault: assert reset high while the 3.3 V rail permits, stop the remaining
enables, and do not release reset until a full restart meets the conditions in
§18.2 and §18.3. The 20 ms timeout applies to each disabled rail showing its
power-good low; if it expires, log the rail fault and hold reset.

### 18.5 D-16 check against the D-39 draft

| D-16 item | D-39 concrete check | Status or open point |
|---|---|---|
| R1 polarity | Probe `reset` at the G100 pin from PG_3V3 high through 3.3 V fall. It must be high to assert and low only after the release condition. An active-low supervisor output needs a polarity stage with the same polarity at the pin before and after power loss. | Check with §17 vendor answers V1 and V4; supervisor part not selected. |
| R2 hold and assertion | Reset is high while PG_3V3 is valid and any of PG_CORE, PG_PHY, PG_VDD1, PG_VDD2H, PG_VDD2L (if used) or PG_VDDQ is low, CLK_OK is low, manual reset is active, `boot_en=0`, or a fault is latched. Before PG_3V3 is valid, reset is high-Z or low and does not back-drive. | Check with D-39 §18.2-§18.3; confirm D-03/D-14 pin behavior when core is off and 3.3 V is on. |
| R3 release delay | Start the 200 ms timer only when `ALL_GOOD` is true. Release at `ALL_GOOD` + 200 ms or later, after manual reset release and with `boot_en=1`. Any drop resets the timer to zero. | Verify guaranteed minimum and maximum with §17 V2 and §20 T7-T10. Release is `ALL_GOOD` + 200 ms; latest is `t0` + 300 ms when `ALL_GOOD` is true by `t0` + 100 ms. |
| R4 manual reset | Pressing manual reset clears `ALL_GOOD`, asserts reset high within 1 ms after PG_3V3 is valid, holds it while pressed and restarts the 200 ms timer after release. | Check button/header ESD and debounce with §17 V3; population is TBD. |
| R5 power-off and brownout | Remove rails in the §18.4 order with reset high. Check reset and leakage at VDD_3V3 = 0 V, slow ramp and supervisor VDD = 0 V. No false release pulse or back-drive. | Check with §17 V4; board fail-safe/polarity stage must be verified on the first board. |
| R6 threshold and transient | Any rail PG drop or clock loss asserts reset within 1 ms and clears the 200 ms timer. No release during a rail dip. | Threshold accuracy, deglitch and transient immunity need regulator and supervisor confirmation in §20 T3, T9 and T11. |
| R7 fit and test | Provide test points for PG_3V3, PG_CORE, PG_PHY, PG_VDD1, PG_VDD2H, PG_VDD2L (if used), PG_VDDQ, CLK_OK, reset, manual reset, `boot_en` and DRAM RESET. Verify reset propagation is 1 ms or less. | D-17 test points; parts remain under D-42. |

### 18.6 D-39 open items before closure

1. Selected PHY and DRAM vendor power-up and power-down requirements,
   including VDD2L need, DRAM RESET timing and PHY init order (D-08, D-28, D-31).
   Request drafted in §19 Q1-Q11.
2. Regulator soft-start, power-good threshold and delay, and whether the core
   rail can meet the draft 20 ms valid target; confirm the 100 ms total limit.
   Vendor maximum rail-to-init timing is requested in §19 Q6 and Q8; regulator
   timing, thresholds and the 5 ms/100 ms targets are requested in §20 T1-T6.
3. Whether core and PHY control share a rail, and whether the 3.3 V rail can
   drive reset while core is off without back-drive (D-03, D-14). Requested in
   §19 Q4 and Q9.
4. Supervisor response time, active-high polarity stage and power-off output
   state from the §17 vendor request; the reset path must meet the 1 ms and
   200 ms checks over corners. Supervisor timer gating and the 200 ms/100 ms
   targets are requested in §20 T7-T11.
5. Power-good AND/sequencer implementation, the CLK_OK/`boot_en`/manual-reset
   timer gate, optional PG_VDD2L handling and fault latch; no part is selected.
6. Test-point access and first-board sequence measurement for items 1-5 above;
   the DDR4 fallback requires a new sequence review.

D-39 closes only when the PHY, DRAM, regulator and supervisor data confirm this
order and timing, and the board schematic and test plan match it.

---

## 19. Draft PHY and DRAM vendor confirmation request: D-39 rail sequence (2026-12-26)

**Status:** Draft request text. It is not sent by this document. It covers the
§18 draft sequence for comparison only. No PHY, DRAM, regulator or supervisor
part is selected.

**To:** LPDDR5 PHY vendor (primary and alternate candidates) and LPDDR5 DRAM
vendor (candidate families)
**Supporting review:** Board lead, SoC memory lead and SI/PI
**Needed before:** D-39 closure, D-16 hold/release confirmation, D-08/D-28/D-31
inputs and IO-6 schematic review.

**Request:** Please confirm whether the §18 draft rail sequence, power-good
order and timing meet your PHY and DRAM requirements. Answer each item below
with a datasheet section, table or test evidence. State any required change to
§18. This request does not select, approve or order any part.

| Ref | To | Item to confirm | Evidence requested |
|---|---|---|---|
| Q1 | PHY + DRAM | Exact rail list and tolerances: VDD1 1.8 V, VDD2H 1.05 V, VDD2L 0.9 V (if needed) and VDDQ 0.5 V. Confirm whether the candidate DRAM family and density need VDD2L, how VDD2L relates to VDD2H, and whether VDD2L must rise after VDD2H or may rise with it. Confirm the allowed voltage difference and whether VDD2H and VDD2L can share a regulator. If a separate VDD2L rail is needed, state the package ball split for D-34 and whether it needs a separate power-good from PG_VDD2H. | Datasheet power supply table, recommended operating conditions, VDD2H/VDD2L sequencing rules, application schematic and pin list. |
| Q2 | PHY + DRAM | Power-up order against §18: 3.3 V board I/O, core, PHY control, VDD1, VDD2H, optional VDD2L, then VDDQ. State the mandatory rail order, whether any rails must rise together or may overlap, allowed time between rails, ramp-rate and monotonicity limits, and whether PHY control must be valid before VDD1. | Power-up sequence table and timing diagram with minimum and maximum times; state if any part of the §18 order is not allowed. |
| Q3 | PHY + DRAM | Power-down and brownout: is the reverse order (VDDQ, optional VDD2L, VDD2H, VDD1, PHY control, core, 3.3 V last) allowed? State minimum wait between rail drops, required reset and clock state, brownout thresholds, minimum off time before a new power-up and any ramp-down limit. | Power-down sequence table, brownout data, timing diagram and off-time requirement. |
| Q4 | PHY | PHY control rail and PHY init start: confirm the PHY control and DFI voltage, whether the PHY control rail can share the core rail, and the PHY power-good or reset output. Confirm what the PHY needs before init: reference clock, DRAM CK/WCK stable, PHY reset release and rail power-good. State PLL lock and PHY start-up time. | PHY datasheet or integration guide sections for power, reset, clock, PLL lock and power-good; state the required board connections. |
| Q5 | PHY + DRAM | DRAM RESET behavior: must DRAM RESET (LPDDR5 RESET_n) stay low during all rail ramps? State the release condition after rails, CK and CKE are stable, the minimum and maximum time from rails valid to DRAM RESET release, maximum low time and whether DRAM RESET may stay low for more than 200 ms while G100 reset is held. Confirm who drives DRAM RESET, the board pull-down value, and its state and leakage when the DRAM or PHY rail is unpowered. | DRAM RESET timing table and power-up diagram; PHY drive and fail-safe specification; pull-down and unpowered leakage data. |
| Q6 | PHY + DRAM | PHY init and training timing: from G100 reset release, PHY reset release and CLK_OK to DRAM RESET release, CKE, mode-register writes, ZQ calibration, training start and training complete. State minimum, typical and maximum times, what the board must hold or provide during init, and the training status, timeout and retry signals. Confirm whether the draft 200 ms G100 reset hold before init is allowed. | PHY init flow and timing diagram, training handshake and timeout table, DRAM initialization timing table and reference firmware/configuration steps. |
| Q7 | PHY + DRAM | Clock behavior: confirm the 400 MHz differential clock requirement at the PHY/controller boundary and the DRAM CK/WCK start condition. Must DRAM clock be stable before DRAM RESET release? May the clock stop during reset, power-down or between init steps? State any clock frequency or start-up limit during ramp. | Clock requirements, power-up/down timing diagrams, PLL lock data and allowed clock states while RESET is low. |
| Q8 | PHY + DRAM | Power-good, brownout and deadlines: which rails need direct monitoring versus regulator power-good; required threshold and glitch filter; internal PHY or DRAM power-good outputs. Confirm whether the §18 targets meet your maximum time from rails valid to DRAM RESET release or init: 5 ms enable spacing, all power-good and CLK_OK high by 3.3 V + 100 ms (`RAILS_GOOD`), then a 200 ms timer started only at `ALL_GOOD` before PHY init. State any hard deadline. | Power-good requirements, brownout thresholds, timing table and application note; state if 5 ms, 100 ms or 200 ms must change. |
| Q9 | PHY + DRAM | Power-off, fail-safe and back-drive: state DRAM RESET, CS, CA and CK states while DRAM rails are off, PHY output states while PHY or core is off but DRAM rails are on, and behavior with 3.3 V board I/O on while core or PHY is off. Confirm maximum leakage and whether isolation or clamps are needed on reset, clock, CS, CA or data pins. | Absolute maximum ratings, unpowered pin current, fail-safe table, power-off timing diagram and recommended isolation circuit. |
| Q10 | PHY + DRAM | Variants and board guidance: confirm differences for two-channel bring-up versus four-channel target, unbonded channels 2 and 3, the DDR4 fallback, and any required regulator, decoupling, PMIC or reference schematic. List the controlling documents, revision and known errata that affect power sequence, reset or init. | Datasheet and errata list, reference schematic, layout and decoupling guidance, PHY configuration notes and document revision numbers. |
| Q11 | PHY + DRAM | Timing data and exceptions: provide a single table of all §18 events with minimum, typical and maximum over voltage and temperature corners and test conditions. Mark each §18 draft target as allowed, required change or not supported. State whether VDD2L is required for the family, whether it needs a separate power-good, and give any second-source difference. | Corner timing table, test conditions, datasheet section references and a marked copy of §18 with answers to Q1-Q11; no part selection is requested. |

**Response format requested:**

1. **Pass**, **Fail** or **Open** for each item Q1 to Q11, with datasheet section,
   table or test evidence.
2. Exact rail order and min/max timing for power-up, power-down, DRAM RESET,
   PHY reset, PLL lock, init and training.
3. State clearly whether **VDD2L is needed**, and if so its voltage, order,
   tolerance and package ball need. State whether DRAM RESET may stay low while
   the 200 ms G100 reset delay runs.
4. List every required change to §18, including the 100 ms all-good limit, the
   200 ms reset delay, the 5 ms enable spacing and the power-down order.
5. Provide the recommended board circuit for DRAM RESET pull-down, clock,
   power-good and any isolation needed for unpowered operation.

This request selects no part and approves no deviation. D-39 remains **In
progress** until the PHY, DRAM, regulator and supervisor data confirm the
sequence and timing.

---

## 20. Draft regulator and reset supervisor timing confirmation request: D-39 (2026-12-26)

**Status:** Draft request text. It is not sent by this document. It covers the
§18 draft timing for comparison only. No regulator, PMIC or supervisor part is
selected.

**To:** Board regulator/PMIC vendor and reset supervisor vendor (candidate
families in §13, plus any part that can meet the §18 draft)
**Supporting review:** Board lead, SoC power lead and SI/PI
**Needed before:** D-39 closure, D-16 timing confirmation, D-42 part selection
and IO-6 schematic review.

**Request:** Please confirm whether your regulator, PMIC or supervisor can meet
the §18 draft timing and carry the §21 draft rail load with 25% current margin.
Answer each item below with datasheet section, table or test evidence. State
any required change to §18 or §21. This request does not select, approve or
order any part.

| Ref | To | Item to confirm | Evidence requested |
|---|---|---|---|
| T1 | Regulator | Enable chain, rail grouping and load rating: can each rail be enabled after the previous rail power-good is high? Confirm whether core and PHY control can share one regulator, whether VDD2H and VDD2L can share or need separate regulators, and whether an integrated PMIC can support the §18 order. Confirm rated output current covers the §21 rail budget plus 25% margin at the final rail voltage, including optional VDD2L. State the enable polarity, default state with enable floating, and any bias or input dependency before a rail can start. | Enable truth table, internal sequencing diagram, rated output current and thermal derating, bias/input dependency table, recommended schematic and pin list. |
| T2 | Regulator | Soft-start: give enable-to-output start delay, soft-start or ramp time, monotonicity, inrush control and behavior with pre-bias or the §21 full load. Confirm when output is in regulation and when power-good asserts relative to output valid. State minimum, typical and maximum over voltage, load and temperature corners. | Soft-start timing table and graphs, enable-to-output delay, inrush data, PGOOD timing relative to Vout, corner limits and test conditions. |
| T3 | Regulator | Power-good thresholds and output: state rising and falling threshold as a percent of nominal, accuracy and hysteresis over temperature and supply, deglitch or filter delay, output type (open-drain or push-pull), pull-up rail and maximum sink current. Confirm whether PGOOD covers VDDQ and whether PG_VDD2H and PG_VDD2L are separate power-good channels when both rails are used, or whether an external monitor is needed. State PGOOD behavior during ramp, brownout and disable. | PGOOD electrical table, threshold and hysteresis limits, filter time, output type, pull-up requirement, brownout data and state when disabled. |
| T4 | Regulator | 5 ms spacing and 100 ms all-good limit: can each rail meet the §18 targets at its §21 load from `t0` = time PG_3V3 goes high? PG_CORE by 20 ms, PG_PHY by 35 ms, PG_VDD1 by 50 ms, PG_VDD2H by 65 ms, optional PG_VDD2L by 80 ms, PG_VDDQ by 80 ms without VDD2L or 95 ms with VDD2L, and all power-good signals plus CLK_OK by 100 ms. Each enable starts at least 5 ms after the prior power-good goes high. State whether 5 ms is enough, whether the 100 ms limit is achievable over corners, and the recommended spacing. If not achievable, give the minimum achievable time and the required change. | Complete enable-to-PGOOD timing budget for every rail, including optional VDD2L, at the §21 load, minimum and maximum over corners, and a worked timing chain for the §18 sequence. Mark 5 ms spacing and 100 ms limit as Pass, Fail or Open. |
| T5 | Regulator | Power-down and restart: state output discharge or fall time after disable, PGOOD fall delay, minimum wait before the next rail disable and minimum off time before restart. Confirm the §18 reverse order can be met: VDDQ, optional VDD2L, VDD2H, VDD1, PHY control, core, then 3.3 V last. The draft waits for each PGOOD low plus at least 1 ms and uses a 20 ms per-rail timeout if PGOOD does not go low. State whether active discharge is present and how it behaves with a shared rail or a shared VDD2H/VDD2L regulator. | Disable-to-PGOOD and disable-to-Vout fall timing, discharge circuit, off-time requirement, restart timing and any shared-rail caveat. |
| T6 | Regulator | Multi-rail PMIC and sequencing: if an integrated PMIC is offered, state which rails are generated, which are monitored by PGOOD, which have separate enables, and how VDD2H, VDD2L, VDDQ and PHY control are handled. State whether each channel can carry the §21 budget plus 25% current margin and whether the PMIC has a fault latch, retry or watchdog. State whether enable pins can be chained from PGOOD. Confirm the 3.3 V rail can power the clock and supervisor before other rails start. | PMIC block diagram, rail current rating and PGOOD coverage table, enable/sequence table, fault and retry behavior, reference schematic and any application note for the §18 order. |
| T7 | Supervisor | 200 ms release delay: give the guaranteed minimum and maximum delay over supply, temperature and load corners for the 200 ms option. State the delay tolerance, how supply ramp affects it, and whether any reset output delay or rise time adds to it. Confirm the 10 ms option cannot meet the 200 ms minimum and is not used in this draft. Confirm the reset output stays asserted indefinitely while the timer is held. | Delay table with minimum, typical and maximum, test conditions, tolerance, start-up behavior and timing diagram. Mark the 200 ms minimum as Pass, Fail or Open. |
| T8 | Supervisor | Timer start gating: the §18 draft starts the 200 ms timer only when `RAILS_GOOD` is true (PG_3V3, PG_CORE, PG_PHY, PG_VDD1, PG_VDD2H, PG_VDDQ, optional PG_VDD2L and CLK_OK), `boot_en=1`, manual reset is released and no fault is latched (`ALL_GOOD`). Confirm how to gate the timer start: manual-reset input, a separate enable input, a power-good input or an external logic stage. State input threshold, type, internal pull-up or pull-down, glitch filter and response time. If manual reset is held or `boot_en=0`, confirm reset stays asserted and the timer does not start, with no sequence fault. If a gated input is released early or a power-good drops during the delay, confirm the output asserts reset and the timer restarts from zero. | Input electrical table, truth table for reset and timer start, timing diagram for gate release and re-assertion, recommended circuit combining open-drain power-good and CLK_OK, and behavior with an open or floating input. |
| T9 | Supervisor | Reset assertion and propagation timing: state propagation time from any rail power-good drop, clock-valid drop or manual reset to reset output asserted. The draft requires assertion within 1 ms, including any active-low output polarity stage. State minimum reset pulse width, output rise and fall time, deglitch or delay, and behavior on a short brownout or glitch. Confirm no false release pulse occurs during ramp or power-down. | Propagation delay table, minimum pulse width, output timing, brownout response, glitch behavior and timing diagrams. |
| T10 | Supervisor | 100 ms and 200 ms system check: can a supervisor meet the draft sequence where all rails and CLK_OK are valid by `t0` + 100 ms, then reset stays asserted for a full 200 ms after `ALL_GOOD` before release, with release no earlier than `ALL_GOOD` + 200 ms and no later than `t0` + 300 ms when `ALL_GOOD` is true by `t0` + 100 ms? State any maximum delay before the supervisor must see a reset release or power-good, any minimum supply on-time, and whether the 200 ms timer can be held or restarted without limit. Mark the 100 ms and 200 ms checks as Pass, Fail or Open, with the achievable numbers if they fail. | Worked timing budget with your supervisor, table of timer start and restart behavior, limits on holding reset, and a clear Pass/Fail/Open answer for the 100 ms all-good and 200 ms reset-delay targets. |
| T11 | Regulator + Supervisor | Fault and brownout interaction: state how fast a regulator PGOOD falls when a rail drops, and how fast the supervisor asserts reset. Confirm what happens if a rail drops and recovers during the 200 ms delay, if clock stops during delay, and if a regulator retries after a fault. State whether the board needs a fault latch and how to clear it after all rails are good. | Brownout timing, PGOOD fall delay, supervisor response, regulator retry/latch behavior and recommended fault-latch circuit. |
| T12 | Regulator + Supervisor | Evidence and deviations: provide exact order codes or options, timing tables over voltage, load and temperature corners, test conditions, reference schematics for the enable chain, PGOOD AND, timer gate, polarity stage and manual reset. List any erratum or application note that affects the §18 targets. State every required change to 5 ms spacing, 100 ms all-good, 200 ms reset delay or power-down timing. | Datasheet revisions, corner timing tables, reference schematics, application notes, errata list and a marked copy of the §18 timing table; no part selection is requested. |

**Response format requested:**

1. **Pass**, **Fail** or **Open** for each item T1 to T12, with datasheet section,
   table or test evidence.
2. State directly whether the **5 ms enable spacing**, **100 ms all-good limit**
   and **200 ms reset delay** can be met over corners. If not, give achievable
   minimum and maximum numbers and the required §18 change.
3. Give the complete enable-to-PGOOD timing chain for each rail, the PGOOD
   thresholds and filter delay, and the supervisor delay start/restart behavior.
4. Recommend the circuit that starts the 200 ms timer only after all power-good
   signals (including PG_VDD2L if used), CLK_OK, `boot_en=1` and manual reset
   release are valid, including open-drain combining, supervisor gate input,
   polarity stage and fault latch.
5. State every limitation that affects D-16 assertion within 1 ms, reset release
   at or after `ALL_GOOD` + 200 ms, or power-off behavior.
6. Confirm rated load current against the §21 rail budget, and state the actual
   current at which soft-start, PGOOD and reset timing were measured.

This request selects no part and approves no deviation. D-39 remains **In
progress** until the regulator, supervisor, PHY and DRAM timing data confirm the
sequence.

---

## 21. D-38 draft rail current budget (2026-12-26)

**Status:** Draft planning budget for the board power tree and the §20 regulator
timing request. It is not a measured value and no part is selected. The 10 W
design case is the G100 die envelope; board DRAM, board parts and regulator
losses are outside that die envelope.

**Planning assumptions:**

- Core voltage is not selected (D-02). The draft uses **1.0 V** as a planning
  value and allocates **5.50 W** to the core. Current is 5.50 W divided by the
  final core voltage; at 0.8 V it is 6.88 A before margin. The final regulator
  check must use the D-02 voltage.
- PHY control voltage is not selected (D-08). The draft uses **1.0 V** as a
  planning value and allocates **1.20 W** to PHY control. Current is 1.20 W
  divided by the final PHY control voltage.
- LPDDR5 values cover four x16 devices at 6400 MT/s plus the PHY load for the
  four-channel target, or two devices plus one dual-channel macro for bring-up.
  DRAM and PHY shares are planning allowances only; confirm them under D-28 and
  D-31.
- VDD2L is optional and appears only if D-28 selects dual-VDD2 DRAM. Its
  package ball split is not fixed (D-34).
- The 3.3 V rail includes board parts as well as the 8 G100 I/O balls. Board
  load is 50 mA for the clock source, 20 mA for the JTAG buffer, 5 mA for the
  supervisor, 50 mA for pull-ups, status and test header, and 55 mA margin:
  **0.18 A total**.

### 21.1 Four-channel target rail budget

| Rail | Nominal | G100 die share (A / W) | DRAM or board share (A / W) | Rail budget (A / W) | Sizing current, 25% margin (A) | Note |
|---|---:|---:|---:|---:|---:|---|
| Core | TBD (planning 1.0 V) | 5.50 A / 5.50 W | 0 A / 0 W | 5.50 A / 5.50 W | 6.88 A | D-02 must fix Vcore. At 0.8 V the load is 6.88 A before margin and 8.59 A after 25% margin; use the final voltage for regulator sizing. |
| 3.3 V board I/O | 3.30 V | 0.12 A / 0.40 W | 0.18 A / 0.59 W | 0.30 A / 0.99 W | 0.38 A | Board share breakdown is in the assumptions above. Die share covers the 8 board I/O balls. |
| PHY control | TBD (planning 1.0 V) | 1.20 A / 1.20 W | 0 A / 0 W | 1.20 A / 1.20 W | 1.50 A | D-08 must fix the rail and D-31 must confirm the PHY power. |
| LPDDR5 VDD1 | 1.80 V | 0.15 A / 0.27 W | 0.85 A / 1.53 W | 1.00 A / 1.80 W | 1.25 A | Four x16 DRAM plus PHY VDD1. Confirm device and PHY shares with D-28 and D-31. |
| LPDDR5 VDD2H | 1.05 V | 0.35 A / 0.37 W | 1.25 A / 1.31 W | 1.60 A / 1.68 W | 2.00 A | Four x16 DRAM plus PHY VDD2H. Confirm with D-28 and D-31. |
| LPDDR5 VDD2L (optional) | 0.90 V | TBD; not in base total | 0.50 A / 0.45 W | 0.50 A / 0.45 W | 0.63 A | Only if D-28 selects dual-VDD2 DRAM. Not in the base total. Add PHY share if D-08 requires it. |
| LPDDR5 VDDQ | 0.50 V | 0.45 A / 0.225 W | 2.05 A / 1.025 W | 2.50 A / 1.25 W | 3.13 A | DRAM and PHY I/O supply. Confirm with D-28 and D-31. |

Power values are rounded to 0.01 W except the two VDDQ shares. The G100 die
total uses unrounded values: **7.9585 W**, reported as **7.96 W**.

**Base totals (four-channel target, without VDD2L):**

| Check | Value | Limit or note |
|---|---:|---|
| G100 die power | **7.96 W** | 10 W die envelope; **2.04 W margin** |
| Base rail power, G100 plus DRAM and board parts | **12.42 W** | Board input power must add regulator losses; input supply TBD under D-41 |
| Base rail power with optional VDD2L | **12.87 W** | Add 0.45 W only when VDD2L is used |
| Sum of 25% sizing currents | Not summed | Size each rail separately; each regulator has its own load |

### 21.2 Two-channel bring-up budget

Two-channel bring-up uses the same core and 3.3 V rails. The PHY and LPDDR5
rails use the reduced budgets below.

| Rail | Four-channel budget (A / W) | Two-channel budget (A / W) | Note |
|---|---:|---:|---|
| Core | 5.50 A / 5.50 W | 5.50 A / 5.50 W | Same core die; no change. |
| 3.3 V board I/O | 0.30 A / 0.99 W | 0.30 A / 0.99 W | Board and pad load unchanged. |
| PHY control | 1.20 A / 1.20 W | 0.80 A / 0.80 W | One dual-channel macro; confirm with D-31. |
| LPDDR5 VDD1 | 1.00 A / 1.80 W | 0.65 A / 1.17 W | Two x16 DRAM plus PHY VDD1. |
| LPDDR5 VDD2H | 1.60 A / 1.68 W | 0.90 A / 0.95 W | Two x16 DRAM plus PHY VDD2H. |
| LPDDR5 VDD2L (optional) | 0.50 A / 0.45 W | 0.30 A / 0.27 W | Only if dual-VDD2 DRAM is used. |
| LPDDR5 VDDQ | 2.50 A / 1.25 W | 1.40 A / 0.70 W | Two x16 DRAM plus PHY I/O. |

Planning two-channel PHY and DRAM shares: VDD1 is 0.10 A PHY plus 0.55 A DRAM;
VDD2H is 0.25 A PHY plus 0.65 A DRAM; VDDQ is 0.25 A PHY plus 1.15 A DRAM;
optional VDD2L is 0 A PHY plus 0.30 A DRAM. PHY control is 0.80 A. Confirm these
shares with D-28 and D-31.

**Two-channel check:** base rail power is **10.11 W** including DRAM and board
parts, or **10.38 W** with optional VDD2L. The G100 die share is **7.26 W**,
leaving **2.74 W** margin inside the 10 W die envelope. The four-channel budget
is the sizing case for the common board power tree.

### 21.3 Use by the regulator and board power tree

- Use the **four-channel rail budget plus 25% current margin** as the default
  regulator load. Use the two-channel column only for a bring-up build that
  cannot be populated for four channels. D-42 regulator selection criteria are
  in §24.
- The board input power must cover 12.42 W at the rail loads plus regulator
  losses, or 12.87 W with VDD2L. The draft input power tree, input power and
  input current examples are in §23. Input voltage, connector, protection and
  efficiency are still open under D-41 and D-42.
- Confirm the 3.3 V load breakdown with the selected clock source, JTAG buffer
  and supervisor. The clock and buffer parts are not selected.
- Keep the 25% margin separate from the 10 W die margin. The 25% is current
  headroom for each regulator; the 2.04 W is headroom against the die power
  envelope.
- Use the §21 load values when answering §20 T1, T2, T4 and T6. The vendor
  confirmation request for these loads is in §22. If a vendor gives a lower
  current limit or a load-dependent timing change, reopen §18 and the D-38
  budget.

### 21.4 D-38 open items before closure

1. Core voltage and core power split from D-02, PDK and activity-based power
   data; the 5.50 W core allocation is a planning allowance. Requested in
   §22 L1, L2 and L7.
2. PHY control rail, PHY power and LPDDR5 PHY share from D-08 and D-31.
   Requested in §22 L3 and L4.
3. DRAM part, density, VDD2L need and per-rail DRAM load from D-28. Requested
   in §22 L5 and L6.
4. Board 3.3 V load from the selected clock source, JTAG buffer, supervisor and
   test header (D-42, D-44). Requested in §22 L11.
5. Regulator efficiency, input voltage, connector and thermal limits (D-41,
   D-42, D-37). The draft input power tree is in §23.
6. First-article rail current and power measurement to replace these planning
   values; no measured value exists yet.

D-38 closes only when the core, PHY, DRAM, board-load and regulator data confirm
these rail budgets and the total G100 die power stays within 10 W.

---

## 22. Draft vendor and PDK power confirmation request: D-38 rail loads (2026-12-26)

**Status:** Draft request text. It is not sent by this document. It covers the
§21 rail budget for comparison only. No core voltage, PDK choice, PHY, DRAM or
board part is selected.

**To:** Foundry/PDK power characterisation team, PHY vendor, LPDDR5 DRAM vendor,
and board clock/buffer/supervisor vendors
**Supporting review:** SoC power lead, SI/PI and board lead
**Needed before:** D-38 closure, D-02/D-08/D-28/D-31 inputs, D-42 regulator
selection and §20 regulator timing confirmation.

**Request:** Please confirm the rail current and power loads for the §21 budget,
and provide activity-based power data for core, PHY and LPDDR5 rails. The §21
loads drive the §23 board input power tree. Answer each item with a report,
datasheet section, table or model. State every required change to §21 or §23.
This request does not select, approve or order any part.

| Ref | To | Item to confirm | Evidence requested |
|---|---|---|---|
| L1 | Foundry/PDK + SoC | Core power and voltage: confirm the core voltage, static power and dynamic power at the target node, temperature and corners for 400 MHz. Compare with the §21 allocation of 5.50 W and 1.0 V planning voltage. State current at the final voltage and whether 5.50 W is sufficient or too high. | Power analysis report, characterised library data, corner table, voltage and frequency assumptions, and a clear Pass/Fail/Open answer against 5.50 W and the 10 W die envelope. |
| L2 | SoC + PDK | Activity-based power data: provide switching activity and power for stated workloads (idle, copy, GEMM and memory training), including core, SRAM/ECC, fabric, controller and PHY interface. State the tool, version, libraries, corners and workload assumptions. If no activity-based estimate exists yet, state the owner, method and date to produce one. | VCD or SAIF activity files, power report, workload description, tool and corner settings, and a breakdown of static versus dynamic power. |
| L3 | PHY vendor | PHY control rail: confirm voltage, tolerance and current or power for one dual-channel macro and two macros at 6400 MT/s. Compare with the §21 planning values: 1.20 A and 1.20 W at 1.0 V for four channels, and 0.80 A and 0.80 W for two channels. State current during init, training, active traffic and idle, and whether this rail can share the core regulator. | PHY power table, per-rail current and power report, activity assumptions, rail tolerance and decoupling guidance, and a clear answer against the §21 budget. |
| L4 | PHY vendor | PHY share of LPDDR5 rails: provide PHY VDD1, VDD2H, VDD2L (if used) and VDDQ current and power for one and two dual-channel macros. Split static and dynamic load and state peak current during training, read, write and idle. Compare with the four-channel PHY shares in §21: VDD1 0.15 A, VDD2H 0.35 A, VDDQ 0.45 A, and any VDD2L share, and with the two-channel shares in §21.2: VDD1 0.10 A, VDD2H 0.25 A, VDDQ 0.25 A. | Per-rail PHY current and power table for 2 and 4 channels, peak and average values, test or model conditions, and a marked copy of the §21 rail table. |
| L5 | DRAM vendor | LPDDR5 rail currents: provide per-device and per-channel current for VDD1, VDD2H, VDD2L (if needed) and VDDQ for x16 devices at 6400 MT/s. Cover idle, self-refresh, refresh, read, write and training, and the two-channel and four-channel cases. Compare with the four-channel DRAM shares in §21: VDD1 0.85 A, VDD2H 1.25 A, VDD2L 0.50 A if used, and VDDQ 2.05 A; and with the two-channel shares in §21.2: VDD1 0.55 A, VDD2H 0.65 A, VDD2L 0.30 A if used, and VDDQ 1.15 A. | Datasheet current tables, IDD values with test conditions, per-rail current report, corner and temperature assumptions, and a clear answer against the §21 DRAM shares. |
| L6 | PHY + DRAM | Rail load split and peak current: confirm the PHY versus DRAM current split on VDD1, VDD2H, VDD2L and VDDQ. State peak current when all four channels are active together, including write bursts, ODT, refresh and training, and whether the 25% margin in §21 is enough. | Joint rail load table, peak and average current data, concurrency assumptions, and recommended extra margin or decoupling if the split differs. |
| L7 | Foundry/PDK + PHY | Corners and voltage scaling: provide core and PHY current at maximum voltage, temperature and frequency corners and at the minimum corner. State how current changes with the final core and PHY control voltages, and whether the 10 W design case is met at the worst corner. | Corner power and current tables, voltage-scaling data, temperature assumptions, and worst-case die power summary against 10 W. |
| L8 | SoC + PHY + DRAM | Activity-based power for the whole board: state how the core, PHY and DRAM workloads combine in the 10 W design case and the board-level rail total. Provide the activity data that supports the 12.42 W four-channel rail total in §21 and the two-channel 10.11 W total. State what is measured, simulated or estimated. | Workload-to-activity mapping, combined power report, per-rail total table, and a clear statement of model, simulation or measurement scope. |
| L9 | PHY + DRAM | Transients and load steps: provide peak load step, current slew rate, pulse width and repetition for core, PHY control and LPDDR5 rails. State the allowed voltage ripple and decoupling requirement, and the current drawn during PHY init and training. | Load-step and transient data, peak and duration values, ripple limits, decoupling guidance and startup/training current profiles. |
| L10 | SoC + SI/PI | Thermal and envelope check: confirm the die power allocation against the 10 W envelope, including margin and the highest-power workload. State the junction temperature, ambient and cooling assumptions. Confirm whether any power or thermal limit needs throttling; the T0 contract has no throttle or shutdown. | Power and thermal summary, corner table, thermal assumptions and a Pass/Fail/Open answer against the 10 W ambient and junction conditions. |
| L11 | Board part vendors | 3.3 V board load: confirm current for the clock source, JTAG buffer, reset supervisor and pull-ups, status and test header. Compare with the §21 board share of 0.18 A (clock 50 mA, JTAG buffer 20 mA, supervisor 5 mA, pull-ups/status/test 50 mA, margin 55 mA). | Datasheet supply current for each family, test conditions, startup and idle current, and a marked answer against the 0.18 A board share. |
| L12 | All | Evidence and changes to D-38: provide exact part or IP options, document revisions, power models, test conditions and every change needed to the §21 current, power or 25% margin values, or to the §23 input sizing. Mark each rail as Pass, Fail or Open. State whether VDD2L is required and how the two-channel and four-channel budgets differ. | Power reports, datasheet and model revisions, marked copy of §21 and §23 if input sizing changes with Pass/Fail/Open per rail, and a list of any changes needed to D-02, D-38, D-08, D-28, D-31, D-41 or D-42. |

**Response format requested:**

1. **Pass**, **Fail** or **Open** for each item L1 to L12, with the report,
   datasheet section, table or model evidence.
2. Exact current and power for core, PHY control, VDD1, VDD2H, VDD2L and VDDQ
   at the final voltage, for two and four channels, with static and dynamic
   values separated.
3. Activity-based power data: list the workloads, activity files, tool,
   libraries, corners and assumptions. If not available, give an owner, method
   and date.
4. State whether the §21 rail budget and 25% current margin pass over corners,
   and whether the total G100 die power stays within 10 W. List every required
   change to §21 and any resulting change to §23.
5. State clearly whether VDD2L is needed and the PHY versus DRAM split for every
   LPDDR5 rail.

This request selects no part and approves no deviation. D-38 remains **In
progress** until the core, PHY, DRAM, board-load and activity-based evidence
confirms the rail budget.

---

## 23. D-38 draft board input power tree (2026-12-26)

**Status:** Draft planning tree for the board power input, regulator branches
and input sizing. It uses the §21 rail budget and the 25% regulator current
margin. It is not a schematic and selects no part. Input voltage, connector,
protection, filtering, regulator topology and efficiency remain open under
D-41 and D-42.

### 23.1 Functional tree

```text
VIN input connector
  -> input protection and filter (fuse or current limit, reverse-polarity,
     transient and ESD protection; exact items TBD in D-41)
  -> VIN_BUS
       |-- 3.3 V regulator  --> G100 3.3 V I/O + clock source + JTAG buffer
       |                        + reset supervisor + pull-ups/status/test
       |                        (0.30 A load, 0.99 W; 0.38 A sizing)
       |-- core regulator   --> G100 core
       |                        (5.50 A load, 5.50 W at 1.0 V planning;
       |                         6.88 A sizing)
       |-- PHY control      --> G100 PHY control and DFI
       |                        (1.20 A load, 1.20 W at 1.0 V planning;
       |                         1.50 A sizing)
       |-- LPDDR5 VDD1      --> DRAM and PHY VDD1
       |                        (1.00 A load, 1.80 W; 1.25 A sizing)
       |-- LPDDR5 VDD2H     --> DRAM and PHY VDD2H
       |                        (1.60 A load, 1.68 W; 2.00 A sizing)
       |-- LPDDR5 VDD2L     --> optional DRAM VDD2L if D-28 selects dual-VDD2
       |                        (0.50 A load, 0.45 W; 0.63 A sizing)
       `-- LPDDR5 VDDQ      --> DRAM and PHY VDDQ I/O
                                (2.50 A load, 1.25 W; 3.13 A sizing)
```

All branches except the optional VDD2L branch exist in the four-channel
baseline. The 3.3 V branch powers the supervisor, clock source and control
logic that run the §18 enable and power-good sequence. The other regulators
are enabled only in the §18 order. Each branch has its own local decoupling
and test point; regulator topology (switching, linear or integrated PMIC) is
not chosen here.

The core and PHY control branches may be combined into one regulator if D-08
confirms that the two rails can share a supply. At the 1.0 V planning voltage,
the combined load is 6.70 A and 6.70 W, and the 25% sizing current is 8.38 A.
At a 0.8 V core voltage, the core alone needs 8.59 A after 25% margin; recheck
the combined sizing current at the final D-02 and D-08 voltages. The total rail
power and input power do not change. If D-42 chooses an
integrated PMIC for LPDDR5 rails, the rail loads and sizing currents stay the
same; the PMIC input becomes one branch from VIN_BUS. Any 5 V bias input needed
by a PMIC is a separate branch and is not included in the numbers below.

### 23.2 Branch load and regulator sizing

| Branch | Rail budget (V / A / W) | 25% sizing current (A) | Input power at 85% planning efficiency (W) | Note |
|---|---|---:|---:|---|
| 3.3 V board I/O | 3.30 V / 0.30 A / 0.99 W | 0.38 A | 1.16 W | Die I/O, clock, JTAG buffer, supervisor and board pull-ups/test. |
| Core | 1.0 V planning / 5.50 A / 5.50 W | 6.88 A | 6.47 W | D-02 must fix the core voltage; current scales as 5.50 W divided by Vcore. At 0.8 V the load is 6.88 A and the 25% sizing current is 8.59 A. |
| PHY control | 1.0 V planning / 1.20 A / 1.20 W | 1.50 A | 1.41 W | D-08 and D-31 must confirm the rail voltage and PHY load. |
| LPDDR5 VDD1 | 1.80 V / 1.00 A / 1.80 W | 1.25 A | 2.12 W | Four x16 DRAM plus PHY VDD1. |
| LPDDR5 VDD2H | 1.05 V / 1.60 A / 1.68 W | 2.00 A | 1.98 W | Four x16 DRAM plus PHY VDD2H. |
| LPDDR5 VDD2L (optional) | 0.90 V / 0.50 A / 0.45 W | 0.63 A | 0.53 W | Only if D-28 selects dual-VDD2 DRAM. Not in the base total. |
| LPDDR5 VDDQ | 0.50 V / 2.50 A / 1.25 W | 3.13 A | 1.47 W | Four x16 DRAM plus PHY I/O. |
| Base total without VDD2L | 12.42 W rail load | Size each branch separately | 14.61 W | About 18.26 W after 25% input sizing margin. |
| Total with optional VDD2L | 12.87 W rail load | VDD2L branch adds 0.63 A | 15.14 W | About 18.93 W after 25% input sizing margin. |

The 25% column is the output-current rating target for each regulator branch.
It is not summed across rails. The input power column uses the rail load power
at the 85% planning efficiency: `input power = sum(rail power / efficiency)`.
The 85% value is a planning assumption only; confirm it under D-42. If an
efficiency is lower, input power rises in inverse proportion. At 80%
efficiency, the base input power is about 15.53 W and the input sizing value is
about 19.41 W; with VDD2L they are about 16.09 W and 20.11 W. The 25% input
sizing margin in §23.3 is applied once to input power; do not apply the branch
25% output margin again before dividing by efficiency.

### 23.3 Input current and protection sizing

| Input item | Base without VDD2L | With optional VDD2L | Note |
|---|---:|---:|---|
| Rail load power | 12.42 W | 12.87 W | §21 budget, G100 plus DRAM and board loads. |
| Input power at 85% planning efficiency | 14.61 W | 15.14 W | Sum of branch input power; regulator losses included. |
| Input sizing power, 25% margin | 18.26 W | 18.93 W | Use for connector, fuse and protection planning; confirm D-41 and D-42. |
| Input current at 12 V nominal, sizing | 1.52 A | 1.58 A | Example only; 12 V is not selected. |
| Input current at 5 V nominal, sizing | 3.65 A | 3.79 A | Example only; 5 V is not selected. |
| Input current at 12 V - 10% (10.8 V), sizing | 1.69 A | 1.75 A | Use minimum input voltage for worst-case current. |
| Input current at 5 V - 5% (4.75 V), sizing | 3.85 A | 3.98 A | Use minimum input voltage for worst-case current. |

Input power and input current are planning values. The final input voltage,
connector, fuse or current limit, reverse-polarity protection, filter,
efficiency, inrush control and thermal limits must be confirmed under D-41 and
D-42. Do not use the 12 V or 5 V rows as a voltage selection.

### 23.4 Sequence, power-good and protection links

- The 3.3 V branch must come up first and power the clock, supervisor and
  control logic. The core, PHY control, VDD1, VDD2H, optional VDD2L and VDDQ
  branches follow the §18 order.
- Each branch needs a power-good signal that matches the §18 `RAILS_GOOD` list,
  including PG_VDD2L if that rail is used. Enable and timer-gating timing is in
  §18 and §20.
- The input protection must limit inrush and fault current from all branch
  output capacitors. Local decoupling and input capacitor values are TBD under
  D-37 and D-42.
- If a branch is disabled or a rail faults, the §18 power-good and reset logic
  must hold reset and stop the remaining enables. The input protection must not
  reset the 3.3 V housekeeping rail while the 3.3 V rail is still valid unless
  the whole board is power-cycling.
- Keep the input filter and high-current loops away from the 400 MHz clock and
  memory signal pairs. Placement and return-path checks are D-36 and D-37.

### 23.5 Open items before the tree is fixed

1. Input voltage, connector, fuse or current limit, reverse-polarity
   protection, transient protection, filter and inrush limit under D-41.
2. Final rail voltages and loads from D-02, D-08, D-28, D-31 and §22 vendor
   answers.
3. Regulator topology, efficiency, PMIC bias needs, thermal placement and
   second sources under D-42. Selection criteria are in §24.
4. Whether core and PHY control share one regulator (D-08) and whether an
   integrated PMIC supplies the LPDDR5 rails (D-42). Criteria are in §24.
5. Input and branch capacitor selection, decoupling and IR-drop analysis under
   D-37 and D-42.
6. First-board measurement of input current, branch current and efficiency to
   replace these planning values.

D-38 closes only when the §22 load data and §23 input values are confirmed and
the resulting tree fits the 10 W die envelope and board input limits. No part
is selected by this tree.

---

## 24. D-42 draft regulator and supervisor selection criteria (2026-12-26)

**Status:** Draft selection criteria for D-42 evaluation only. No regulator,
PMIC or supervisor part is selected, approved, ordered or committed. These
criteria use the §21 rail load budget, the §23 input power tree, the §18 rail
sequence and the §16/§20 reset and timing requirements. Candidate families in
§13 are reference examples only.

### 24.1 Regulator rail targets

Each regulator branch must meet its load and timing target in this table before
it can be preferred for D-42.

| Rail or branch | Rail budget (A / W) | 25% sizing current (A) | Voltage input | Required sequence and power-good target | Specific selection checks | Open input |
|---|---:|---:|---|---|---|---|
| 3.3 V board I/O | 0.30 A / 0.99 W | 0.38 A | 3.3 V | First rail up; PG_3V3 is `t0`; last rail down | Low-noise supply for clock, JTAG buffer, supervisor and pad ring; board share 0.18 A; supplies supervisor and control logic | D-41 input, D-42 parts |
| Core | 5.50 A / 5.50 W | 6.88 A at 1.0 V; 8.59 A at 0.8 V | TBD (planning 1.0 V) | PG_CORE by `t0` + 20 ms | High-current load step and remote sense check; output current at final D-02 voltage; can share regulator with PHY control only if D-08 allows | D-02 core voltage, D-37 IR drop |
| PHY control | 1.20 A / 1.20 W | 1.50 A | TBD (planning 1.0 V) | PG_PHY by `t0` + 35 ms | Low-noise PHY supply; confirm PHY power and control rail; two-channel budget 0.80 A | D-08, D-31 |
| LPDDR5 VDD1 | 1.00 A / 1.80 W | 1.25 A | 1.8 V nominal | PG_VDD1 by `t0` + 50 ms | DRAM plus PHY load; tight voltage tolerance; transient check at 6400 MT/s | D-28, D-31 |
| LPDDR5 VDD2H | 1.60 A / 1.68 W | 2.00 A | 1.05 V nominal | PG_VDD2H by `t0` + 65 ms | DRAM plus PHY load; if VDD2L is used, VDDQ waits for PG_VDD2L; tight tolerance | D-28, D-31 |
| LPDDR5 VDD2L (optional) | 0.50 A / 0.45 W | 0.63 A | 0.9 V nominal | PG_VDD2L by `t0` + 80 ms when used | Only if D-28 selects dual-VDD2 DRAM; separate or combined PGOOD with VDD2H must still gate VDDQ release | D-28, D-34 |
| LPDDR5 VDDQ | 2.50 A / 1.25 W | 3.13 A | 0.5 V nominal | PG_VDDQ by `t0` + 80 ms without VDD2L, or `t0` + 95 ms with VDD2L | DRAM and PHY I/O load; fast load step and tight tolerance; supports 6400 MT/s bursts | D-28, D-31, D-37 |

All power-good signals and `CLK_OK` must be high by `t0` + 100 ms, then the
200 ms timer starts only at `ALL_GOOD`. The 5 ms spacing is measured from the
prior power-good rise to the next enable. These timing rules are in §18 and
§20.

### 24.2 Common regulator selection criteria

| ID | Criterion | Pass condition | Evidence requested |
|---|---|---|---|
| REG-1 | Input voltage and bias | Rated input range covers the final D-41 `VIN` minimum, maximum, tolerance, ripple and transients. Input power planning is 18.26 W base and 18.93 W with VDD2L at 85% efficiency; input current examples are 1.52 A at 12 V or 3.65 A at 5 V base, and 1.58 A at 12 V or 3.79 A at 5 V with VDD2L. Check 1.69 A at 10.8 V and 3.85 A at 4.75 V for low-line current. Any PMIC bias or 5 V branch must be listed and included in the §23 tree. | Correct operation and thermal data at minimum and maximum input; inrush and UVLO data; bias current and recommended circuit. |
| REG-2 | Output current and margin | Rated output current is at least the 25% sizing current for the rail in §21.1 at maximum temperature and worst input. For core, use the final D-02 voltage: 6.88 A at 1.0 V or 8.59 A at 0.8 V. If core and PHY control share a regulator, check the combined load (8.38 A at 1.0 V planning) and recheck at the final voltages. | Datasheet current rating, thermal derating curve, current limit and test conditions; calculation at the final rail voltage. |
| REG-3 | Output voltage, tolerance and sense | Supports the final rail voltage and tolerance from D-02, D-08 and D-28. If fixed-output parts are considered, the exact option must match the final voltage. Check remote sense and IR-drop margin for core and DRAM rails under D-37. | Output voltage table, tolerance over temperature and load, line/load regulation, remote-sense guidance and layout requirement. |
| REG-4 | Power-good threshold and behavior | Rising and falling thresholds, accuracy, hysteresis, deglitch delay and propagation meet §20 T3. PGOOD asserts only when the rail is in regulation. PG_VDDQ is covered, and PG_VDD2L is separate when VDD2L is used or combined only if the combined signal still causes reset on a VDD2L fault. State output type, pull-up rail and brownout/disable behavior. | PGOOD electrical table, threshold and hysteresis data, filter time, state at VDD = 0 V and during ramp, and behavior when disabled or overloaded. |
| REG-5 | Enable, sequence and timing | Enable polarity and floating state are safe. Enables follow the §18 order and 5 ms spacing. PGOOD targets meet §18.2 and §24.1 over corners at the §21 load, all power-good and `CLK_OK` meet `t0` + 100 ms, and the supervisor can hold reset for 200 ms from `ALL_GOOD`. Power-down follows the §18.4 reverse order with discharge and 20 ms PGOOD-low timeout. | Enable/PGOOD timing table at full load, soft-start data, min/max over temperature and input, discharge timing, fault/retry behavior and reference sequence circuit. |
| REG-6 | Soft-start, inrush and transient response | Soft-start is monotonic, limits inrush into the §23 input protection, and works with pre-bias. Load-step, ripple, overshoot and loop stability meet the D-37 target and §22 L9 data. The rail stays within the G100 or DRAM voltage limit during startup, load step and fault recovery. | Soft-start and inrush data, load-step and ripple graphs, loop stability over the recommended output capacitor range, and startup current profile. |
| REG-7 | Thermal, fault and board fit | Thermal dissipation at full load and maximum ambient fits the board thermal budget. Check package, height, footprint, thermal pad, overcurrent, short-circuit, thermal shutdown, reverse-current protection and output discharge. Disabled or unpowered branches must not back-feed another rail or drive a G100 pin above its rail. | Thermal resistance and derating data, efficiency curve, protection table, pin leakage and back-feed data, package drawing and placement guidance. |
| REG-8 | Rail grouping and PMIC options | A shared core/PHY regulator is allowed only if D-08 confirms it. An integrated PMIC is allowed only if each rail still has its own power-good or an equivalent fault path, optional VDD2L is handled, input bias is in §23, and the §18 order and 100 ms/200 ms timing still pass. | PMIC block diagram, rail/PGOOD table, enable sequence, fault latch/retry behavior, input bias current and vendor timing data. |
| REG-9 | Evidence and vendor confirmation | Vendor answers §20 T1-T12 and §22 L1-L12. Timing, current rating and thresholds are guaranteed over voltage, load and temperature corners. Every critical criterion is Pass or has a named owner and closure plan. | Datasheet revision, corner tables, reference schematic, errata list and vendor response; no critical item left unowned. |
| REG-10 | Lifecycle, second source and commercial | Part is active or has a documented lifecycle plan. Record second source or single-source risk, package availability, lead time and cost before selection. This criterion does not place an order. | Product lifecycle page, availability statement, second-source comparison and commercial record. |

### 24.3 Supervisor selection criteria

| ID | Criterion | Pass condition | Evidence requested |
|---|---|---|---|
| SUP-1 | Reset polarity and output | The G100 `reset` pin is active-high. The supervisor output or its polarity stage must drive high to assert and low to release. Active-low supervisor output is allowed only with a defined, fail-safe polarity stage. State output type, drive strength, high/low levels, leakage and pull-up rail. | Output table, external polarity stage schematic if needed, and probe plan at the G100 pin. |
| SUP-2 | Supply, threshold and monitoring | Powered from the 3.3 V board rail over the D-41 tolerance. Confirm threshold accuracy, hysteresis and transient immunity. Must accept the §18 `RAILS_GOOD` condition: PG_CORE, PG_PHY, PG_VDD1, PG_VDD2H, optional PG_VDD2L, PG_VDDQ and CLK_OK, or provide inputs to gate them. | Threshold table, supply range, input thresholds, hysteresis, transient data and recommended gate circuit. |
| SUP-3 | Release delay | Guaranteed minimum delay is **200 ms or more** from `ALL_GOOD` over supply, temperature and load corners. The 10 ms option is not acceptable. Delay starts only when `RAILS_GOOD`, `boot_en=1`, manual reset is released and no fault is latched. Any drop restarts the timer from zero. Reset must stay asserted indefinitely while the timer is held. | Delay min/typ/max table, tolerance, timer restart data, start condition truth table and test evidence. |
| SUP-4 | Assertion and propagation | Once PG_3V3 is valid, reset asserts high within **1 ms** when any required PG is low, CLK_OK is low, `boot_en=0`, manual reset is active or a fault is latched. Any runtime PG or clock drop asserts reset within 1 ms at the die pin, including polarity-stage delay. State minimum pulse width and brownout/glitch behavior; no false release or chatter. | Propagation delay table at final load, output rise/fall, minimum pulse width, brownout response, glitch data and timing diagram. |
| SUP-5 | Manual reset | Provides a debounced button or header input for bring-up. Press and hold asserts reset high within 1 ms after PG_3V3 is valid and holds it while pressed. Release starts the 200 ms timer. State input threshold, internal pull-up or pull-down, filter time, open-input behavior and ESD protection. | Manual-reset electrical table, timing diagram, recommended RC/switch/ESD circuit and pin behavior. |
| SUP-6 | Power-off, ramp and back-drive | Before 3.3 V is valid, reset path is high-Z or low and must not back-drive G100. With supervisor VDD at 0 V, slow ramp, brownout or power-down, output leakage must not drive reset above the 3.3 V rail or back-power any rail. No false release pulse while rails ramp. The polarity stage must fail safe. | VDD = 0 V truth table, output leakage and maximum pin current, slow-ramp behavior, power-off timing diagram and polarity-stage schematic. |
| SUP-7 | Timer gate and fault latch | Confirm how the timer starts only at `ALL_GOOD` using open-drain AND of power-good signals, CLK_OK, `boot_en=1`, manual reset release and fault state. Holding manual reset or `boot_en=0` must hold reset and must not latch a sequence fault. A real PG drop or clock loss must latch a fault and restart the timer. State how the fault is cleared. | Gate truth table, timer start/restart diagram, fault latch diagram, recommended external logic and open-input behavior. |
| SUP-8 | Sequence and boot interaction | Supervisor is powered from the 3.3 V rail that comes first and stays up last. It holds reset high while other rails ramp, through optional VDD2L if used, and during the commanded power-down order. It must not release reset before `ALL_GOOD` has held for 200 ms. | Timing check against §18.2-§18.4 and §20 T8-T10, including optional VDD2L and commanded power-down. |
| SUP-9 | Board load, I/O and test access | Supervisor plus polarity stage supply current must fit the §21 3.3 V board allowance (5 mA supervisor share). If it is higher, update the §21 board load and §23 input tree before selection. Output drive and input thresholds must match the G100 3.3 V CMOS reset input. Provide reset and manual-reset test points. Confirm temperature, package, ESD and latch-up ratings. | Supply current, output drive, input thresholds, package/thermal data, ESD/latch-up statement and test-point plan. |
| SUP-10 | Timing evidence and vendor confirmation | Vendor answers §17 V1-V7 and §20 T7-T11. Delay, propagation, threshold and leakage limits are guaranteed over voltage, temperature and load corners. List exact order codes/options, reference circuits and errata. No critical criterion may be Fail or unowned Open. | Datasheet revision, corner timing tables, reference schematic, errata list and vendor response. |
| SUP-11 | Lifecycle, second source and commercial | Part is active or has a documented lifecycle plan. Record second source or single-source risk, package availability, lead time and cost before selection. This criterion does not place an order. | Lifecycle page, availability statement, second-source comparison and commercial record. |

### 24.4 Selection rule and D-42 evidence

- **Pass/Fail/Open:** score each regulator rail and the supervisor against
  REG-1 to REG-10 and SUP-1 to SUP-11. A **Fail** removes that candidate for that
  role. An **Open** is allowed only with an owner, evidence plan and date. All
  critical criteria must pass before a preferred candidate is proposed; no part
  is selected by this section.
- **Load and timing evidence:** use §21 four-channel budget plus 25% current
  margin as the default load; confirm two-channel loads if the candidate is
  only for bring-up. Use §18 timing and §20 timing answers as the pass target.
  Use §22 answers for activity-based power and final rail currents.
- **Input evidence:** use §23 input power and current examples and the final
  D-41 input voltage. Apply 25% input sizing margin once. Confirm inrush,
  connector/fuse and protection limits before selection.
- **Conditional choices:** core/PHY shared regulator (D-08), integrated LPDDR5
  PMIC (D-08/D-28), and optional VDD2L (D-28/D-34) are evaluation options only.
  They must pass the same load, PGOOD, sequence and timing criteria.
- **D-42 closure record:** the choice must include one filled §25 scoring
  matrix per rail and supervisor, the §26 traceability and cell evidence,
  vendor responses to §17, §19, §20 and §22, second-source and lifecycle
  status, thermal placement, and updated §21/§23 values if the evidence changes
  any load. No order is placed by D-42.

**D-42 open inputs before selection:** final core voltage and power (D-02), PHY
control rail and PHY loads (D-08, D-31), DRAM part and VDD2L need (D-28), input
voltage and connector (D-41), ripple/IR-drop targets (D-37), supply current for
the clock/JTAG/supervisor board load (D-44), and vendor answers in §17, §19,
§20 and §22. No part is selected here.

---

## 25. D-42 blank Pass/Fail/Open scoring matrix (2026-12-26)

**Status:** Blank scoring template tied to §24. No candidate is named or
selected. No part is approved, ordered or committed.

### 25.1 How to fill the matrix

Use one set of tables for each candidate set. Record one candidate ID per role
in §25.2. Copy the set if two or more candidates are compared for the same role.
For each criterion, write one mark in the blank cell:

- **P = Pass:** the candidate meets the §24 criterion, with evidence in the
  evidence log.
- **F = Fail:** the candidate does not meet the §24 criterion.
- **O = Open:** evidence is missing or a dependency is not closed. Record an
  owner, action and due date.
- **N/A = Not applicable:** use only when the criterion does not apply to that
  role, and write the reason in the evidence log. Do not use N/A to skip a
  must-pass criterion.

A **Fail** excludes the candidate for that role. A candidate can be preferred
only when every critical criterion is **Pass** and no required **Open** item
remains. Blank cells are not allowed at D-42 closure. Use the loads in §21,
the input tree in §23, the timing in §18 and §20, the supervisor requirements
in §16 and §17, and the vendor requests in §17, §19, §20 and §22.

### 25.2 Candidate header (one row per role, blank)

| Role | Candidate ID or order option | Vendor evidence (document and revision) | Reviewer and date | Overall result (P / F / O) |
|---|---|---|---|---|
| 3.3 V regulator |  |  |  |  |
| Core regulator |  |  |  |  |
| PHY control regulator |  |  |  |  |
| LPDDR5 VDD1 regulator |  |  |  |  |
| LPDDR5 VDD2H regulator |  |  |  |  |
| LPDDR5 VDD2L regulator (optional) |  |  |  |  |
| LPDDR5 VDDQ regulator |  |  |  |  |
| Reset supervisor |  |  |  |  |

### 25.3 Regulator rail scoring matrix (blank)

Write P, F, O or N/A in each rail cell. Each criterion is defined in §24.2.

| Criterion | Criterion name | 3.3 V | Core | PHY control | VDD1 | VDD2H | VDD2L (optional) | VDDQ |
|---|---|---|---|---|---|---|---|---|
| REG-1 | Input voltage and bias |  |  |  |  |  |  |  |
| REG-2 | Output current and 25% margin |  |  |  |  |  |  |  |
| REG-3 | Output voltage, tolerance and sense |  |  |  |  |  |  |  |
| REG-4 | PGOOD threshold and behavior |  |  |  |  |  |  |  |
| REG-5 | Enable, sequence and timing |  |  |  |  |  |  |  |
| REG-6 | Soft-start, inrush and transient response |  |  |  |  |  |  |  |
| REG-7 | Thermal, fault and board fit |  |  |  |  |  |  |  |
| REG-8 | Rail grouping and PMIC options |  |  |  |  |  |  |  |
| REG-9 | Evidence and vendor confirmation |  |  |  |  |  |  |  |
| REG-10 | Lifecycle, second source and commercial |  |  |  |  |  |  |  |

### 25.4 Supervisor scoring matrix (blank)

Write P, F, O or N/A in the status column. Each criterion is defined in §24.3.

| Criterion | Criterion name | Status (P / F / O / N/A) | Evidence reference | Note |
|---|---|---|---|---|
| SUP-1 | Reset polarity and output |  |  |  |
| SUP-2 | Supply, threshold and monitoring |  |  |  |
| SUP-3 | Release delay |  |  |  |
| SUP-4 | Assertion and propagation |  |  |  |
| SUP-5 | Manual reset |  |  |  |
| SUP-6 | Power-off, ramp and back-drive |  |  |  |
| SUP-7 | Timer gate and fault latch |  |  |  |
| SUP-8 | Sequence and boot interaction |  |  |  |
| SUP-9 | Board load, I/O and test access |  |  |  |
| SUP-10 | Timing evidence and vendor confirmation |  |  |  |
| SUP-11 | Lifecycle, second source and commercial |  |  |  |

### 25.5 Evidence log and result summary (blank)

Add one row per filled cell in §25.3 and §25.4. The five blank rows below
show the format. Add more rows as needed.

| Role | Criterion ID | Evidence source (datasheet table, vendor answer, test or analysis) | Mark (P / F / O / N/A) | Reviewer and date | Owner | Action | Due date | Reason or note |
|---|---|---|---|---|---|---|---|---|
|  |  |  |  |  |  |  |  |  |
|  |  |  |  |  |  |  |  |  |
|  |  |  |  |  |  |  |  |  |
|  |  |  |  |  |  |  |  |  |
|  |  |  |  |  |  |  |  |  |

| Role | Pass count | Fail count | Open count | N/A count | Blocking item | Overall result (Pass / Hold / Reject) |
|---|---:|---:|---:|---:|---|---|
| 3.3 V regulator |  |  |  |  |  |  |
| Core regulator |  |  |  |  |  |  |
| PHY control regulator |  |  |  |  |  |  |
| LPDDR5 VDD1 regulator |  |  |  |  |  |  |
| LPDDR5 VDD2H regulator |  |  |  |  |  |  |
| LPDDR5 VDD2L regulator (optional) |  |  |  |  |  |  |
| LPDDR5 VDDQ regulator |  |  |  |  |  |  |
| Reset supervisor |  |  |  |  |  |  |

For each regulator rail, P + F + O + N/A counts must total 10. For the
supervisor, they must total 11.

This matrix is blank and selects no part. D-42 remains **In progress** until a
filled matrix, vendor evidence and the open inputs in §24.4 close the decision.

---

## 26. D-42 criterion traceability and §25 cell evidence (2026-12-26)

**Status:** Draft traceability only. It maps each §24 criterion to the vendor
request items in §17, §19, §20 and §22 and lists the evidence needed for each
filled §25 cell. No part is selected, approved, ordered or committed.

### 26.1 Traceability to vendor request items

A dash (`—`) means that the request has no direct item for that criterion. One
item can support more than one criterion. The §25 evidence log must name the
exact answer ID, document section, revision and date.

Lifecycle, lead-time, cost and second-source evidence for REG-10 and SUP-11
comes from the part lifecycle page and the board sourcing record. It is not
tied to one vendor request item, except where §17 V7, §20 T12 or §22 L12 asks
for order codes or options.

| Criterion | §17 reset supervisor V1-V7 | §19 PHY and DRAM Q1-Q11 | §20 regulator and supervisor T1-T12 | §22 power and loads L1-L12 |
|---|---|---|---|---|
| REG-1 Input voltage and bias | — | — | T1, T6, T12 | L11, L12 |
| REG-2 Output current and margin | — | Q1 | T1, T6, T12 | L1-L8, L11, L12 |
| REG-3 Output voltage, tolerance and sense | — | Q1, Q11 | T1, T2, T12 | L1, L3, L4, L5, L7, L12 |
| REG-4 PGOOD threshold and behavior | — | Q1, Q8, Q11 | T2, T3, T4, T11, T12 | L12 |
| REG-5 Enable, sequence and timing | V2, V5, V6 | Q2, Q3, Q8, Q11 | T1-T12 | L9, L12 |
| REG-6 Soft-start, inrush and transient response | — | Q2, Q11 | T2, T5, T11, T12 | L6, L7, L9, L12 |
| REG-7 Thermal, fault and board fit | — | Q9, Q10 | T1, T3, T5, T6, T11, T12 | L7, L10, L12 |
| REG-8 Rail grouping and PMIC options | — | Q1, Q4, Q10, Q11 | T1, T4, T6, T10, T12 | L11, L12 |
| REG-9 Evidence and vendor confirmation | V2, V5, V6 | Q1-Q11 | T1-T12 | L1-L12 |
| REG-10 Lifecycle, second source and commercial | — | Q11 | T12 | L12 |
| SUP-1 Reset polarity and output | V1, V6 | — | T8, T9, T12 | L12 |
| SUP-2 Supply, threshold and monitoring | V5, V7 | Q1, Q7, Q8 | T8, T10, T11, T12 | L12 |
| SUP-3 Release delay | V2, V6 | Q5, Q6, Q8, Q11 | T7, T8, T10, T11, T12 | — |
| SUP-4 Assertion and propagation | V2, V5, V6 | Q8, Q11 | T8-T12 | — |
| SUP-5 Manual reset | V2, V3, V6 | — | T8-T10, T12 | — |
| SUP-6 Power-off, ramp and back-drive | V1, V4, V6, V7 | Q3, Q5, Q9 | T8, T9, T11, T12 | — |
| SUP-7 Timer gate and fault latch | V2, V5 | Q8 | T8, T10, T11, T12 | — |
| SUP-8 Sequence and boot interaction | V2, V5, V6 | Q1-Q8, Q11 | T7-T12 | L12 |
| SUP-9 Board load, I/O and test access | V1, V3, V7 | — | T8, T9, T12 | L11, L12 |
| SUP-10 Timing evidence and vendor confirmation | V1-V7 | Q5-Q8, Q11 | T7-T12 | L11, L12 |
| SUP-11 Lifecycle, second source and commercial | V7 | — | T12 | L12 |

### 26.2 Evidence needed for each filled §25 cell

Each filled §25.3 regulator rail cell and §25.4 supervisor cell needs the
evidence below. Check the evidence for the exact rail or role, not for a sister
rail. Record the source in §25.5. For an **Open** cell, fill the owner, action
and due date, and put the missing evidence or risk in Reason or note. For an
**N/A** cell, put the reason in Reason or note. For a **Fail** cell, record
which pass condition failed. For a **Pass** cell, record the source location
and date.

| Criterion | Regulator rail cell evidence (§25.3) | Supervisor cell evidence (§25.4) |
|---|---|---|
| REG-1 | Input range covers final D-41 `VIN` minimum, maximum, tolerance, ripple and transients; UVLO and inrush data; bias current and any 5 V branch; thermal data at minimum and maximum `VIN`; §23 input current check at 85% efficiency, including the 12 V, 5 V, 10.8 V and 4.75 V examples and the VDD2L case; operation within connector and protection limits. | — |
| REG-2 | Datasheet current rating, thermal derating, current limit and test conditions; calculation at final voltage against §21.1 budget plus 25%; core 6.88 A at 1.0 V or 8.59 A at 0.8 V; shared core/PHY check at 8.38 A planning; PHY control 1.50 A; 3.3 V 0.38 A; VDD1 1.25 A; VDD2H 2.00 A; optional VDD2L 0.63 A; VDDQ 3.13 A; if the rail is for bring-up only, check the §21.2 two-channel budget plus 25%. | — |
| REG-3 | Output voltage table; tolerance over temperature and load; line and load regulation; remote-sense guidance and layout rule; D-37 IR-drop and ripple check; fixed-output option must match final D-02, D-08 or D-28 voltage; rail tolerance from §19 Q1 and §22 L1, L3, L4 and L5. | — |
| REG-4 | PGOOD electrical table; rising and falling threshold, accuracy, hysteresis, deglitch and propagation; output type, pull-up rail and sink current; state at VDD = 0 V, ramp, brownout, overload and disable; PG_VDDQ coverage; separate PG_VDD2L when used, or proof that a combined signal still causes reset on a VDD2L fault. | — |
| REG-5 | Enable truth table, polarity, floating state and bias dependency; soft-start and PGOOD minimum and maximum timing over corners at §21 load, including optional VDD2L; worked chain for 5 ms spacing, per-rail deadlines and `t0` + 100 ms; power-down discharge, reverse order and 20 ms PGOOD-low timeout; 200 ms reset hold check and 100 ms/200 ms system check; assertion and no false release during ramp or power-down; brownout, fault and retry behavior plus reference sequence circuit. | — |
| REG-6 | Soft-start and ramp graphs; monotonicity with pre-bias and at §21 full load; inrush against §23 input protection; load-step, ripple, overshoot and loop stability over the output capacitor range; D-37 ripple and IR-drop target; §22 L9 load-step and startup profile; discharge and restart behavior with pre-bias or a shared rail; brownout or fault recovery within the voltage limit, including retry or latch behavior. | — |
| REG-7 | Thermal resistance, derating and efficiency at full load and maximum ambient; worst-corner load from §22 L7 and L10; board thermal budget calculation; overcurrent, short-circuit, thermal shutdown, reverse-current and discharge protection table; package, height, footprint, thermal pad and placement guidance; disabled and unpowered pin leakage and back-feed data; no back-feed to another rail or a G100 pin above its rail; errata that affects power or thermal behavior. | — |
| REG-8 | PMIC block diagram; rail and PGOOD table; separate enables and sequence table; handling of VDD2H, VDD2L, VDDQ and PHY control; each channel at §21 budget plus 25%; fault latch, retry or watchdog; PGOOD chaining; 3.3 V board share from §22 L11 in the power budget; 3.3 V powers clock and supervisor first; D-08 and D-28 confirmation; bias in §23; §18 and 100 ms/200 ms timing still pass. | — |
| REG-9 | Datasheet revision and date; guaranteed corner tables for timing, current rating and thresholds; reference schematic; errata list; vendor answers to §20 T1-T12 and §22 L1-L12; §19 pass targets and §17 V2, V5 and V6 timing constraints checked against the answer; answer covers each rail and optional VDD2L; every critical Open has an owner, action and due date. | — |
| REG-10 | Product lifecycle page and board sourcing record; availability, lead time and cost record; second-source or single-source risk statement; package availability; commercial record; exact order codes; any memory second-source change to the rail set or optional VDD2L noted; no order placed by this criterion. | — |
| SUP-1 | — | Output table; output type, drive strength, high and low levels, leakage and pull-up rail; active-low polarity stage schematic, delay and fail-safe proof if used; probe plan at the G100 reset pin; rise and fall timing; confirmation that high asserts and low releases. |
| SUP-2 | — | Threshold table; supply range over D-41 tolerance; gate input thresholds, hysteresis, pull-up or pull-down, filter, response time and transient immunity; recommended gate circuit; proof that §18 `RAILS_GOOD` includes PG_CORE, PG_PHY, PG_VDD1, PG_VDD2H, optional PG_VDD2L, PG_VDDQ and CLK_OK; §19 Q8 threshold, filter and deadline data; §19 Q7 clock requirement. |
| SUP-3 | — | Guaranteed minimum, typical and maximum delay over supply, temperature and load; 200 ms minimum check; delay tolerance and supply ramp effect; output delay and rise time added to the delay; start condition truth table for `ALL_GOOD`; timer restart from zero on any drop; reset held indefinitely while the timer is held; proof that the 10 ms option is not used; test evidence. |
| SUP-4 | — | Propagation delay table at final load and at the die pin, including the polarity stage; assertion high within 1 ms after PG_3V3 is valid when any PG is low, CLK_OK is low, `boot_en=0`, manual reset is active or a fault is latched; runtime PG or clock drop asserts high within 1 ms at the die pin; minimum pulse width, rise and fall time, brownout and glitch behavior; no false release or chatter; timing diagram. |
| SUP-5 | — | Manual-reset electrical table; input threshold, internal pull-up or pull-down, debounce or filter and response time; open-input, held-low and power-ramp behavior; ESD rating; RC, switch and ESD circuit; timing diagram; assertion high within 1 ms after PG_3V3 is valid; hold while pressed; release starts the 200 ms timer. |
| SUP-6 | — | VDD = 0 V truth table; output leakage and maximum pin current; slow-ramp, brownout and power-down behavior; no back-drive to G100 or any rail; polarity stage fail-safe proof; no false release during ramp; power-off timing diagram; unpowered pin state and leakage data. |
| SUP-7 | — | Gate truth table for open-drain AND of power-good signals, CLK_OK, `boot_en=1`, manual reset release and fault state; timer start and restart diagram; fault latch diagram and clear method; external logic and open-input behavior; manual reset held or `boot_en=0` holds reset and does not latch a sequence fault; a real PG or clock drop latches a fault and restarts the timer. |
| SUP-8 | — | Timing check against §18.2 to §18.4 and §20 T7 to T10; supervisor powered from 3.3 V first and up last; reset held while rails ramp, through optional VDD2L and during commanded power-down; no release before `ALL_GOOD` has held for 200 ms; PHY power-good, PHY reset and PLL lock relation from §19 Q4; DRAM RESET and PHY init from §19 Q5, Q6 and Q8; clock state from §19 Q7; no false release. |
| SUP-9 | — | Supervisor and polarity stage startup, idle and active supply current against the 5 mA §21 board share; if higher, update §21 board load and §23 input tree before selection; output drive and input thresholds against the G100 3.3 V CMOS reset input; reset and manual-reset test points; temperature, package, thermal, ESD and latch-up data. |
| SUP-10 | — | Datasheet revision and date; exact order codes and options; guaranteed corner tables for delay, propagation, threshold and leakage; reference schematic; errata list; vendor answers to §17 V1-V7 and §20 T7-T11, plus T12; §19 Q5-Q8 and Q11 pass targets addressed; §22 L11 and L12 board load and changes checked; no critical Fail or unowned Open. |
| SUP-11 | — | Product lifecycle page and board sourcing record; availability, lead time and cost record; second-source or single-source risk statement; package availability; commercial record; exact order codes; no order placed by this criterion. |

### 26.3 Evidence log rule

Every filled cell in §25.3 and §25.4 must link to one row in §25.5. Use the
same role and criterion ID. Give the exact source: answer ID, datasheet table or
section, revision and date, or test or analysis report. For **Open**, record the
owner, action and due date, and put the missing evidence or risk in Reason or
note. For **N/A**, put the reason in Reason or note. For **Fail**, record which
pass condition failed. For **Pass**, record the source and review date. Update
the §25.5 summary counts after each row; P + F + O + N/A must equal 10 for each
regulator rail and 11 for the supervisor. If the evidence changes any §21 load,
§23 input value or §18 timing, update those sections before D-42 closure. No
part is selected by this section.
