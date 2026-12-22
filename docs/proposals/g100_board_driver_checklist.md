# G100 Board-Level Driver and Support-Parts Checklist (Draft)

**Status:** Draft for IO-6 review. Planning only. No board part, regulator,
connector or board order is selected by this document.
**Date:** 2026-12-22.
**Scope:** the IO-6 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
a checklist for the board-level driver and support parts around the first
bonded-memory G100 package.
**Related:** [Electrical Interface Spec](g100_electrical_interface_spec.md);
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
   bring-up board: JTAG access, clock, reset, power rails, memory device,
   decoupling and test points.
2. **Primary voltage plan:** a 3.3 V board-control group, on-die 3.3 V I/O
   cells and on-die level shifters to core. If IO-2 finds no 3.3 V die I/O
   cell, this checklist adds the board level-shifter parts from the IO-3
   fallback.
3. **T0-A is not this board.** T0-A keeps its JTAG and test-SRAM setup. This
   checklist is for the first board with bonded memory and a BGA package.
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
| BD-2 | Clock source | 3.3 V oscillator or clock buffer; differential driver only if `clk_n` is used | `clk` (and `clk_n` if selected) | IO-6 |
| BD-3 | Reset and boot | Reset supervisor, boot strap resistor or buffer, test-mode strap | `reset`, `boot_en`, `test_mode` | IO-6 |
| BD-4 | Power regulators | Regulators for core, 3.3 V I/O, PHY and LPDDR5 rails; power-good and sequencing | Board input supply **TBD** | IO-6 |
| BD-5 | Memory device | One LPDDR5 x16 device (or DDR4 x16 fallback), ZQ resistor, decoupling | 34 memory pins, memory rails | IO-4, IO-6 |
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
- [ ] The JTAG header is reachable without removing the memory device, heat
      sink or other mechanical parts.
- [ ] Boundary-scan and JTAG debug are usable with the board power rail on;
      the plan states whether the probe can power the board or not.

---

## 4. Clock source checklist

- [ ] The clock source provides the 400 MHz target with 3.3 V CMOS output, or
      a clock buffer converts the source to the required level.
- [ ] The selected oscillator or clock generator meets the phase-jitter and
      slew limits needed by the clock input cell and the 400 MHz core clock.
- [ ] If the clock is differential (`clk` and `clk_n`), the board adds the
      differential driver or buffer, the pair is routed with a ground return,
      and the package pinout includes `clk_n`.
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
- [ ] The reset polarity and release timing match the electrical interface
      spec and the T0 interface contract.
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

- [ ] Every rail has a named regulator: core **TBD**, 3.3 V board I/O, PHY
      control **TBD**, LPDDR5 VDD1 1.8 V, VDD2 1.05 V and VDDQ 0.5 V (or the
      DDR4 fallback rails).
- [ ] Each regulator is sized for the current of the die, PHY, DRAM and board
      parts, with margin. The 10 W die envelope is included in the budget.
- [ ] The power-up and power-down sequence is defined, including which rail
      must come first and which rails must track or stay off until another
      rail is valid.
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

- [ ] The memory footprint matches the selected LPDDR5 x16 device, or the
      DDR4 x16 fallback. It includes the ball map, pin-1 mark and keep-out.
- [ ] The device is placed close to the memory balls, with the shortest
      practical routes for DQ, DQS, CK and WCK pairs and a continuous ground
      return.
- [ ] The ZQ calibration resistor is placed close to the ZQ pin with a short
      ground return. Its value and tolerance come from IO-4.
- [ ] The memory rails have local decoupling at the device and at the PHY
      side, with the capacitor values and placement from the vendor guidance.
- [ ] The memory device has a second-source option, or the single-source risk
      is recorded for the commercial review.
- [ ] A memory footprint change from the LPDDR5 to the DDR4 fallback is
      recorded as a board revision, not an unrecorded layout change.
- [ ] Memory test points are available for bring-up without adding stubs that
      break the 6400 MT/s signal integrity.
- [ ] The memory device's thermal and mechanical keep-outs are recorded.
- [ ] The board schematic and footprint use the same signal names as the
      electrical interface spec and the frozen package pinout.

---

## 8. Decoupling, level-shifter fallback and protection checklist

- [ ] Each rail has bulk and local decoupling sized for the regulator,
      package and memory vendor guidance.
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
- [ ] Power rail test points exist for core, 3.3 V, PHY and LPDDR5 rails, with
      at least one ground point close to each group.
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
2. Core, PHY and DRAM rail voltages, current budgets and sequence order.
3. Whether the board needs a JTAG isolation buffer, and the buffer part.
4. Clock source type, frequency tolerance, jitter and whether `clk_n` is used.
5. Reset supervisor part, reset polarity and manual reset option.
6. Whether the board level-shifter fallback is needed after IO-2 closes.
7. Memory device part family, density and second source.
8. Regulator part choices, second sources and thermal placement.
9. Test-point and header list from IO-7.
10. Board layer count and stackup from IO-5 and board signal integrity.
