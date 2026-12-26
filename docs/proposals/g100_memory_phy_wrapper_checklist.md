# G100 Memory PHY and Wrapper Boundary Selection Checklist (Draft)

**Status:** Draft for IO-4 review. Planning only. No PHY vendor, DRAM part,
license or purchase is selected by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Provisional PHY supplier selection, package and pin
budget are in [G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
§2 and §3: four-channel target 150 signal/214 power-ground/364 active balls,
two-channel bring-up 82 signal balls. This checklist remains open for node,
quote and vendor signoff.
**Update 2026-12-26:** D-11 selects differential `clk`/`clk_n`; the provisional
budget is 151 signal / 213 power-ground balls and two-channel bring-up is 83
signal balls. D-34 and PI must confirm the one-ground-ball reassignment.
**Scope:** the IO-4 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
a selection checklist for the memory PHY hard IP and the DFI-style wrapper
boundary between the Path B controller and the PHY.
**Related:** [Path B DRAM proposal](dram_path_b.md) §3, §4 and §7;
[Electrical Interface Spec](g100_electrical_interface_spec.md);
[I/O and ESD Library Checklist](g100_io_esd_library_checklist.md);
[Voltage-Domain and Level-Shifting Table](g100_voltage_domain_level_shifting_table.md);
[G100 Production Baseline](g100_production_baseline.md).

Values marked **TBD** need the selected PDK, PHY vendor, DRAM part, package
owner or license review.

---

## 1. Summary

1. **Target: four LPDDR5 x16 channels at 6400 MT/s, with two-channel
   bring-up.** Four channels give a 51.2 GB/s peak ceiling; two channels give
   a 25.6 GB/s peak ceiling and leave channels 2 and 3 unbonded. The PHY is
   supplier hard IP. The controller and the PHY wrapper are Path B work. This
   checklist checks that the selected PHY can meet the Path B boundary and the
   package, rail and ESD rules from IO-1 through IO-3.
2. **Fallback: DDR4 x16 at 3200 MT/s.** Use it only if no LPDDR5 PHY exists
   at the selected node or its pin/power cost breaks the budget. Record the
   trigger before changing the standard.
3. **The boundary is DFI-style, not a fixed DFI version yet.** The wrapper
   must name every command, write-data, read-data, control and status signal
   in our side of the boundary. If the vendor PHY does not match a standard
   DFI version, record the mapping in the wrapper integration spec.
4. **The PHY owns training and the LPDDR5 pin shift.** The wrapper exposes a
   simple start/busy/done/fail handshake, and the controller sends no traffic
   until training and calibration pass.
5. **No purchase is authorized.** The selection record and license check
   close this step; the vendor order stays under the existing commercial hold.

---

## 2. Standard and part constraints

### 2.1 Candidate comparison

| Item | LPDDR5 x16 (preferred) | DDR4 x16 (fallback) |
|---|---|---|
| Data rate | 6400 MT/s | 3200 MT/s |
| Channel width | x16 | x16 |
| Signal pins | 34 per channel (16 DQ, 4 DQS, 7 CA, 2 CK, 2 WCK, CS, RESET, ZQ): 136 four-channel, 68 two-channel, plus 15 board-control signals = 151/83 signal balls | About 50 per channel (DQ, DQS, DM, address, bank/bank-group, control, CK) |
| Peak bandwidth | 51.2 GB/s ceiling (four channels); 25.6 GB/s (two-channel bring-up) | 6.4 GB/s per channel ceiling |
| Capacity (one device) | 2 GB (16 Gb) or 4 GB (32 Gb) per channel | 1-2 GB (8-16 Gb) per channel |
| Clocks | CK 1600 MHz, WCK 3200 MHz; core 400 MHz with a 4:1 gearbox to CK | CK 1600 MHz for DDR4-3200; core 400 MHz with a gearbox to CK |
| Model today | Ramulator LPDDR5, preset `LPDDR5_6400` | Ramulator DDR4; check its timing preset before use |
| Trigger to use | Default choice | No LPDDR5 PHY at the node, or pin/power cost breaks the budget |

### 2.2 Part constraints checklist

- [ ] The DRAM device matches the PHY's supported standard, data width and
      data rate. Confirm x16 organization and the exact speed grade.
- [ ] The device density matches the Path B capacity target: one 16 Gb or
      32 Gb x16 device per populated LPDDR5 channel (two devices for
      two-channel bring-up, four for the four-channel target), or one 8 Gb or
      16 Gb x16 device per channel for DDR4 fallback.
- [ ] The package pin list in [Electrical Interface Spec](g100_electrical_interface_spec.md)
      §4 agrees with the selected device and PHY: 34 memory pins per channel
      (136 four-channel; 68 two-channel), 151 signal balls for four channels,
      83 for two channels, 213 power/ground balls and 364 active balls on the
      common 19 x 19 mm, 0.8 mm pitch flip-chip BGA. For DDR4, redo the pin
      budget because each memory group grows from 34 pins to about 50.
- [ ] The device's nominal rails and tolerances match the board regulator
      plan and ball allocation: LPDDR5 VDD1 1.8 V (12 balls), VDD2 1.05 V (16),
      VDDQ 0.5 V (26); DDR4 VDD 1.2 V and VDDQ 1.2 V.
- [ ] Each populated channel supports the external ZQ calibration resistor
      value and tolerance required by the PHY and DRAM datasheets.
- [ ] The device temperature range covers the target board environment.
- [ ] The device does not rely on a sideband ECC device. Path B stores ECC
      inline in a reserved address region; keep that policy unchanged.
- [ ] The Ramulator model has the matching standard, organization and timing
      preset, or the gap is recorded as a Path B model task.
- [ ] The vendor's PHY signoff DRAM model is available for bring-up and
      training tests.
- [ ] The selected part has a footprint and second-source option, or IO-6
      records the single-source risk.

---

## 3. DFI-style interface checklist

Use the Path B controller clock plan as the reference: core 400 MHz, CK
1600 MHz for LPDDR5-6400, 4:1 gearbox to CK, WCK owned by the PHY, and one
64 B block equal to 2 core cycles at 400 MHz. Confirm the actual ratio with
the PHY datasheet before the wrapper freezes.

### 3.1 Command and address channel

- [ ] The PHY interface lists every command and address signal with direction,
      width and active level: activate, read, write, precharge, refresh,
      mode-register write, self-refresh or power-down if supported.
- [ ] Bank, bank-group and row/column address widths match the selected DRAM
      organization and Path B's bank geometry.
- [ ] Chip select and rank handling match one x16 device; any unused rank
      pins are tied off and recorded.
- [ ] Command timing parameters are listed: command delay, read/write latency,
      write data enable, read data enable, turn-around and refresh timing.
- [ ] The PHY interface states which timing parameters are fixed by the PHY
      and which the controller must program or obey.
- [ ] Initialization and mode-register programming are owned by one block.
      Record whether the PHY or the controller sends the init sequence.
- [ ] The command clock ratio and gearbox behavior are defined, including
      phase alignment and reset state.

### 3.2 Write and read data channels

- [ ] Write data signals are listed with width, phase and enable: write data,
      write data enable, byte or data mask if used, and parity if used.
- [ ] Read data signals are listed with width, phase, valid and enable: read
      data, read data valid, read data enable and any error flag.
- [ ] The data bus width maps cleanly to Path B's 64 B block and the 4:1
      gearbox; any width conversion is stated.
- [ ] Write and read order rules are defined: in-order per channel, no
      reordering inside the PHY, or the allowed reordering with tags.
- [ ] Data mask, DM or write-mask support is stated. Path B partial writes use
      the ECC read-modify-write path; the wrapper must not assume a mask that
      the PHY does not provide.
- [ ] Read data return timing and maximum latency are defined for the Path B
      scheduler and SimX timing model.
- [ ] Every DFI-style signal has a mapping to the vendor PHY pin, or a
      recorded adapter in the wrapper if the vendor uses a different name or
      protocol.

### 3.3 Control, status and reset

- [ ] Control inputs are listed: PHY reset, clock enable, chip select,
      on-die termination and low-power entry if used.
- [ ] Status outputs are listed: PHY ready, calibration done, training done,
      training fail, init done and error flags.
- [ ] Reset domains are defined: core reset, PHY reset and DRAM RESET pin. The
      order of release is stated.
- [ ] The DRAM RESET pin is held low until the PHY and rails are ready, and is
      controlled only by the PHY or the init sequencer as specified.
- [ ] No memory request is accepted by the PHY before init and training pass;
      the wrapper blocks or stalls requests during that time.
- [ ] Error status has a readout path and a defined effect on the controller,
      such as retry, request error or fatal error.

---

## 4. Training handshake checklist

The PHY vendor owns the training engine. The wrapper owns the handshake with
the Path B controller.

- [ ] The training boundary lists the request, busy, done, fail and retry
      signals, with width, clock domain and active level.
- [ ] The trigger is defined: automatic after reset, or a start request from
      the init sequencer.
- [ ] The supported training modes are listed: write leveling or WCK-to-CK
      leveling, read DQ training, write DQ training, command/address training,
      Vref training and any LPDDR5-specific mode. Mark which modes are
      mandatory for 6400 MT/s.
- [ ] Training completion criteria are defined, including timeout and fail
      behavior. A fail must set `train_fail`, block traffic and report a code
      or status bit.
- [ ] Retry and re-training behavior is defined: cold boot, warm reset,
      frequency change if any, and recovery after a training fail.
- [ ] The training status is visible to software or JTAG debug readout for
      bring-up, as required by IC-3.
- [ ] The Path B controller bench can drive a behavioral training model with
      the same handshake, so the controller does not depend on the vendor
      engine for simulation.
- [ ] The vendor provides a training log or test mode that can be captured on
      the first board.
- [ ] The handshake does not depend on the DRAM part's undocumented behavior;
      the vendor confirms it is valid for the selected part.

---

## 5. Rail, ESD and physical match checklist

- [ ] The PHY control rail is named and matches the wrapper level-shifter plan
      in [Voltage-Domain and Level-Shifting Table](g100_voltage_domain_level_shifting_table.md)
      LS-8. If the rail differs from core, the shifter cells and count are
      listed.
- [ ] LPDDR5 or DDR4 rails from the PHY datasheet match the board regulator
      plan PS-3 through PS-6 in the level-shifting table. Record any extra
      rail.
- [ ] Power-up and power-down sequence between core, PHY control and DRAM
      rails is stated, including the reset and clock requirements for each
      step.
- [ ] PHY power estimate fits the 10 W envelope with the rest of the die, or
      the gap is recorded for IO-5 and the thermal review.
- [ ] The PHY ESD class matches the die draft target of HBM 2 kV and CDM
      500 V, or the vendor documents an approved class and clamp path.
- [ ] The PHY pad cells and ESD clamps fit the IO-2 pad-ring rules and the
      IO-5 BGA pad pitch.
- [ ] The PHY's DQ, DQS, CA, CK, WCK, CS, RESET and ZQ pads match each
      34-pin memory channel (136 memory balls for four channels; 68 for
      two-channel bring-up), the 213-ball power/ground allocation (one ground
      ball reassigned to clk_n) and the package escape plan.
- [ ] The PHY and DRAM pinout fits the common 19 x 19 mm, 0.8 mm pitch,
      364-active-ball flip-chip BGA (151 signal balls, 213 power/ground balls)
      and the 6 x 6 center depopulation.
- [ ] The PHY is fail-safe or held in reset while G100 is unpowered, and the
      DRAM pins are not driven into an unpowered device.
- [ ] The PHY's calibration and ZQ resistor require no extra board level
      shifter; only the resistor and rails are board parts.
- [ ] The vendor confirms the PHY is available on the selected process, package
      and metal stack, or the DDR4 fallback trigger is recorded.
- [ ] The vendor reference schematic, decoupling and layout guidance are
      available for IO-6 and IO-5.

---

## 6. Wrapper integration spec contents

The IO-4 output is a selection record plus a short wrapper integration spec.
The spec must contain:

1. **Signal map:** one row per wrapper signal: name, direction, width, clock
   domain, reset value, vendor PHY pin and notes.
2. **Clock and reset map:** core clock, DFI clock, CK, WCK, gearbox ratio,
   reset domains and release order.
3. **Training handshake timing:** request to busy, busy to done or fail,
   timeout, retry and traffic blocking.
4. **Parameter map:** DRAM organization, bank/row/column widths, timing
   parameters and mode-register values, with the owner of each value.
5. **Error and status map:** PHY error flags, training fail codes and their
   effect on the controller and readout path.
6. **Rail and ESD summary:** PHY rails, level-shifter cells, ESD class and
   package pad constraints, linked to IO-3 and IO-5.
7. **Model boundary:** the vendor behavioral model or Path B model adapter
   used in IC-1, and the parts of the PHY that the model does not cover.

---

## 7. Selection record and gate evidence

Record the following for the IO-4 gate:

1. Process node and PDK revision, and PHY IP name and version.
2. Confirmation that the PHY supports the selected standard, x16 width and
   data rate at that node.
3. DFI-style signal map and wrapper integration spec from §6.
4. Training handshake description and supported training modes.
5. Rail table, power estimate and ESD/package compatibility statement for
   the 151 signal/213 power-ground/364-active-ball package.
6. Selected DRAM part family, density, organization, speed grade and ZQ
   resistor value.
7. Model availability for IC-1 and training simulation.
8. License confirmation for prototype, product and volume use.
9. Either confirmation that the vendor allows a separate controller, or a
   recorded change to use the vendor's paired controller. This is open risk
   R4 in the plan and must close before Path B step B2.2 locks the DFI
   boundary.
10. Either the LPDDR5 selection closes, or the DDR4 fallback trigger is
    recorded with the changed pin budget.

The full IO-4 gate needs IO-2 for the pad and ESD cells and IO-5 for the
package pinout. Those two inputs can remain **Open** only with an owner and a
target step.

---

## 8. Open items

1. Process node and PDK, and which LPDDR5 or DDR4 PHY hard IP exists there.
2. PHY vendor and whether it requires its own paired controller.
3. Exact DFI-style protocol, version or vendor mapping, signal widths, clock
   ratio and timing parameters.
4. Supported training modes, handshake timing, timeout and retry policy.
5. PHY control rail, power estimate and ESD class.
6. Selected DRAM part family, density, speed grade and ZQ resistor.
7. Vendor model availability and quality for IC-1 and training tests.
8. License scope and commercial approval for the PHY IP.
9. DDR4 fallback trigger and the changed pin budget if it fires.
10. Final ball map and supplier package availability for the common
    19 x 19 mm, 0.8 mm pitch, 364-active-ball BGA, including the provisional
    151 signal/213 power-ground budget and the `clk_n` ground-ball
    reassignment; channels 2 and 3 stay unbonded in two-channel bring-up.
