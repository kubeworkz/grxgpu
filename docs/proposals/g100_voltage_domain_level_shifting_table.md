# G100 Voltage-Domain and Level-Shifting Table (Draft)

**Status:** Draft for IO-3 review. Planning only. No I/O cell, level shifter,
board part or PDK choice is frozen by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Rail and package counts align with the
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md):
150 signal balls and 214 power/ground balls on the common 364-active-ball
flip-chip BGA, with two-channel and four-channel LPDDR5 population.
**Update 2026-12-26:** D-11 selects the differential `clk`/`clk_n` clock path.
The provisional budget is 151 signal / 213 power-ground balls on the same 364
active balls; one ground ball is proposed for `clk_n`. D-34 and PI must confirm.
**Scope:** the IO-3 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
a voltage-domain and level-shifter table for every mixed-voltage path in the
draft [Electrical Interface Spec](g100_electrical_interface_spec.md) and
[I/O and ESD Library Checklist](g100_io_esd_library_checklist.md).
**Related:** [Path B DRAM proposal](dram_path_b.md) (PHY boundary);
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
(PHY, BGA package, pinout, power/ground and SI selection);
[T0 Interface Contract](g100_t0_interface_contract.md);
[G100 Production Baseline](g100_production_baseline.md).

Values marked **TBD** need the selected PDK, I/O library, PHY, board part or
board review.

---

## 1. Summary and draft choice

1. **Primary choice: on-die I/O cells and on-die level shifters.** This draft
   assumes the selected I/O library has 3.3 V-capable pads for the board
   group. In that case the board-facing pins use 3.3 V on die, and on-die
   level shifters translate between 3.3 V and the core rail.
2. **Fallback: board level shifters.** If the PDK has no 3.3 V I/O cell, the
   board group moves to a lower die I/O voltage and board level-shifter parts
   translate between 3.3 V and that die voltage. IO-2 must record that
   choice before IO-5.
3. **The memory PHY owns the LPDDR5 shift.** Each PHY channel translates the
   controller's DFI-style boundary to LPDDR5 pin levels. The shift is on die
   inside the PHY; no board level shifter sits on DQ, DQS, CA, CK, WCK, CS,
   RESET or ZQ.
4. **No path may drive above its own rail.** Every mixed-voltage path has one
   owner: an on-die cell, a PHY-internal cell or a board part.
5. **Power rails are not signal shifts.** Board regulators supply each rail,
   and on-die power clamps protect the pads. They are listed separately in
   §3.
6. **Package and rail budget:** the common package is a 19 x 19 mm, 0.8 mm
   pitch, 20 x 20 grid flip-chip BGA with a 6 x 6 center depopulation (400
   sites, 364 active balls). It carries 151 signal balls for the four-channel
   target (136 memory plus 15 board-control) or 83 signal balls for the
   two-channel bring-up (68 memory plus 15 board-control, with channels 2 and
   3 unbonded). The package allocation is 213 power/ground balls: 99 ground,
   36 core, 8 board I/O, 16 PHY control, 12 LPDDR5 VDD1, 16 VDD2 and 26 VDDQ.

Draft assumption for the table: core voltage is **TBD**; board group is
3.3 V; PHY control is **TBD** from the PHY datasheet; LPDDR5 rails are
nominal 1.8 V / 1.05 V / 0.5 V. The clock baseline is differential: a 3.3 V
LVDS pair on `clk`/`clk_n`, with one ground ball reassigned to `clk_n` and
the receiver limits **TBD** by D-05.

---

## 2. Voltage domains

| Domain | Draft voltage | Where it is used | Source |
|---|---|---|---|
| Core | **TBD** | Core logic, fabric, DRAM controller, PHY wrapper | PDK and STA |
| Board I/O | 3.3 V | JTAG header and pads, clock source, reset, boot, test, status/debug (15 signals; clock pair is LVDS levels from a 3.3 V oscillator) | [Electrical Interface Spec](g100_electrical_interface_spec.md) §2 |
| PHY control | **TBD** | PHY wrapper control and DFI boundary (16 package balls) | PHY datasheet |
| LPDDR5 VDD1 | 1.8 V nominal | DRAM devices and PHY (12 package balls) | DRAM and PHY datasheets |
| LPDDR5 VDD2 | 1.05 V nominal | DRAM devices and PHY (16 package balls) | DRAM and PHY datasheets |
| LPDDR5 VDDQ | 0.5 V nominal | DRAM DQ, DQS, CA, CK, WCK, CS, RESET (26 package balls) | DRAM and PHY datasheets |
| Ground | 0 V | All domains (99 package balls; one ground ball reassigned to clk_n) | Board reference plane |

---

## 3. Mixed-voltage signal paths

Direction is for the G100 die. "On-die" means an I/O cell, level-shifter
cell or PHY-internal cell inside the G100 die. "Board part" means a discrete
part on the board. Each row names the primary choice and the fallback if the
3.3 V I/O library is not available.

| ID | Path | Signals | Direction | From -> to | Shift location (draft) | Owner / part | Fallback if no 3.3 V die I/O |
|---|---|---|---|---|---|---|---|
| LS-1 | JTAG header to TAP inputs | TCK, TMS, TDI, TRST_N | In | Board 3.3 V -> die 3.3 V pad -> core **TBD** | On-die | 3.3 V input receiver and on-die level shifter to core; board isolation buffer at header is recommended | Board level shifter 3.3 V to die I/O voltage; on-die receiver at that voltage |
| LS-2 | TAP output to JTAG header | TDO | Out | Core **TBD** -> die 3.3 V pad -> board 3.3 V | On-die | On-die level shifter and tri-state 3.3 V driver; TDO is high-Z when not shifting | Board level shifter from die I/O voltage to 3.3 V |
| LS-3 | Clock source to die | clk, clk_n | In | Board LVDS (3.3 V oscillator) -> die differential LVDS receiver -> core **TBD** | On-die | Differential clock receiver and on-die level shifter; clock source part is open under D-42 | Board receiver from LVDS to die I/O voltage; no 400 MHz board receiver is validated |
| LS-4 | Reset supervisor to die | reset | In | Board 3.3 V -> die 3.3 V pad -> core **TBD** | On-die | 3.3 V receiver and on-die level shifter; reset is asynchronous | Board level shifter or open-drain reset buffer from die I/O voltage to 3.3 V |
| LS-5 | Boot strap to die | boot_en | In | Board 3.3 V strap -> die 3.3 V pad -> core **TBD** | On-die | 3.3 V receiver, on-die level shifter and on-die pull-down; strap is sampled at reset | Board strap buffer or level shifter; keep the default-low behavior |
| LS-6 | Test control to die | test_mode | In | Board 3.3 V -> die 3.3 V pad -> core **TBD** | On-die | 3.3 V receiver, on-die level shifter and default-level pull-down | Board level shifter to die I/O voltage; keep the safe default |
| LS-7 | Status and debug to board | boot_busy, boot_done, boot_error, ndmreset, core_reset | Out | Core **TBD** -> die 3.3 V pad -> board test points 3.3 V | On-die | On-die level shifter and 3.3 V output driver per pin | Board level shifter from die I/O voltage to 3.3 V |
| LS-8 | Core to PHY control and DFI | PHY wrapper signals, DFI bus | Bidir | Core **TBD** -> PHY control **TBD** | On-die | Level-shifter cells in the PHY wrapper or inside the PHY macro; location and count **TBD** with the PHY vendor | Not a board shift; DFI and PHY control stay on die |
| LS-9 | PHY to LPDDR5 pins | DQ, DQS, CA, CK, WCK, CS, RESET (per channel; up to four channels) | Bidir, Out | PHY control **TBD** -> LPDDR5 VDD1/VDD2/VDDQ | On-die, inside PHY | PHY hard macro owns the pad cells, level shift, drive, ODT and training | Not applicable; PHY macro is required |
| LS-10 | LPDDR5 calibration | ZQ | Analog | PHY ZQ pin -> external resistor to ground | Board part (resistor) | External ZQ resistor per populated channel (up to four); value and tolerance **TBD** from PHY and DRAM datasheets | Not a logic level shift |

Notes:

- **JTAG isolation.** The JTAG cable can be plugged in while the board is
  off. If the selected 3.3 V I/O cell is not fail-safe, add a board isolation
  buffer or level shifter that blocks drive into an unpowered die. This is a
  board part even when the level shift itself is on die.
- **Clock.** D-11 selects the differential `clk`/`clk_n` path. The pair comes
  from a 3.3 V LVDS oscillator, and the die differential receiver and on-die
  level shifter feed the core. One ground ball is reassigned to `clk_n`,
  giving 151 signal / 213 power-ground balls on the same 364 active balls;
  D-34 and PI must confirm. No clock part is selected; D-42 owns it.
- **Memory channels.** LS-9 and LS-10 repeat for each populated LPDDR5 x16
  channel: channels 0 and 1 in the two-channel bring-up, and all four channels
  in the four-channel target. Channels 2 and 3 are unbonded in the two-channel
  build.
- **Pull resistors.** JTAG pull-ups and pulls on boot and test must connect
  to the same rail as the pad. Do not pull a die pin up to a rail above its
  I/O supply.
- **Status outputs during power-off.** Outputs must not drive the board when
  the die is unpowered. Confirm fail-safe behavior with the I/O library and
  add board isolation if needed.

---

## 4. Supply rails and board regulators

These paths carry power, not signals. They have no level shifter; the board
regulator and the on-die power clamps own them.

| ID | Rail | Source on board | Die load | Note |
|---|---|---|---|---|
| PS-1 | Core **TBD** | Board regulator | Core logic | 36 package balls; voltage and current **TBD** by PDK/STA; sequencing **TBD** |
| PS-2 | 3.3 V board I/O | Board regulator | JTAG, clock, reset, boot, test, status pads | 8 package balls; also feeds board JTAG buffer, clock source and reset supervisor |
| PS-3 | PHY control **TBD** | Board regulator | PHY control and PHY I/O | 16 package balls; confirm whether the PHY shares a rail with core or uses a separate rail |
| PS-4 | LPDDR5 VDD1 1.8 V | Board regulator | DRAM devices and PHY | 12 package balls for up to four x16 channels (two channels in bring-up); nominal, confirm with DRAM/PHY datasheets |
| PS-5 | LPDDR5 VDD2 1.05 V | Board regulator | DRAM devices and PHY | 16 package balls for up to four x16 channels (two channels in bring-up); nominal, confirm with DRAM/PHY datasheets |
| PS-6 | LPDDR5 VDDQ 0.5 V | Board regulator | DRAM I/O and PHY | 26 package balls for up to four x16 channels (two channels in bring-up); nominal, confirm with DRAM/PHY datasheets |
| PS-7 | Ground and thermal pad | Board ground | All blocks | 99 ground package balls in the 213-ball power/ground allocation (one ground ball reassigned to clk_n); thermal pad uses the 6 x 6 center depopulation; final ball map **TBD** at IO-5 |

The 213 power/ground balls (36 + 8 + 16 + 12 + 16 + 26 + 99) and the 151
signal balls make 364 active balls on the common package. The two-channel
bring-up uses the same package and power/ground budget but leaves channels 2
and 3 unbonded.

Board parts that are not level shifters but still sit in the voltage plan:
JTAG isolation buffer, reset supervisor, clock source or buffer, and the
regulators for PS-1 through PS-6. They are selected in IO-6.

---

## 5. Board parts versus on-die cells

| Function | Primary location | Board part needed? | Selected in |
|---|---|---|---|
| JTAG 3.3 V level shift | On-die I/O cell and level shifter | Only for cable isolation, or as fallback if no 3.3 V die I/O | IO-2 and IO-6 |
| JTAG isolation or fail-safe buffer | Board | Yes if the die cell is not fail-safe; recommended at the header | IO-6 |
| Clock level shift | On-die receiver and level shifter | Only for drive, jitter or the lower-voltage fallback | IO-2, IO-6 |
| Reset level shift | On-die receiver and level shifter | Only for the lower-voltage fallback; reset supervisor is on board | IO-6 |
| Boot and test level shift | On-die receiver and level shifter | Only for the lower-voltage fallback; strap parts are on board | IO-6 |
| Status output level shift | On-die level shifter and driver | Only for the lower-voltage fallback; test points are on board | IO-2, IO-6 |
| PHY control and DFI shift | On-die in PHY wrapper or PHY macro | No | IO-4 |
| LPDDR5 pin shift | On-die inside PHY | No; only the ZQ resistor per channel and rails are on board | IO-4, IO-6 |
| Power rail conversion | Board regulator | Yes | IO-6 |

---

## 6. IO-3 gate checklist

Mark each line **Pass**, **Fail** or **Open**.

- [ ] Every signal group in the interface spec has a named voltage domain.
- [ ] Every mixed-voltage signal path has one owner: on-die cell, PHY cell or
      board part (LS-1 through LS-10).
- [ ] Every supply rail has a board regulator owner (PS-1 through PS-7) and
      its package ball allocation matches the 36/8/16/12/16/26/99 budget
      (213 power/ground balls) on the 364-active-ball package.
- [ ] The primary 3.3 V on-die choice is confirmed by IO-2, or the fallback
      board-shifter choice is recorded.
- [ ] The PHY vendor confirms the PHY control rail, DFI voltage and LPDDR5
      shift location for each populated channel.
- [ ] No path drives a pin or block above its own rail.
- [ ] Pull resistors connect to the matching pad rail.
- [ ] Fail-safe and power-off behavior are defined for JTAG, reset and status
      pins; any needed board isolation part is listed.
- [ ] Level-shifter delay, clock jitter and input thresholds are checked
      against the 400 MHz clock and JTAG timing.
- [ ] The board parts list feeds IO-6 with one part type or range per row.

The gate closes when no line is **Fail** and each **Open** line has an owner
and a target step: IO-2 for library choice, IO-4 for PHY data, IO-5 for
package pins and IO-6 for board parts.

---

## 7. Open items

1. PDK and process node, plus the core rail voltage and its tolerance.
2. Whether the I/O library has native 3.3 V pads; if not, which lower die I/O
   voltage and which board shifter part are used.
3. Selected PHY and LPDDR5 part: control rail, DFI voltage, LPDDR5 rail
   tolerances and ZQ resistor value.
4. Clock path confirmation: D-11 selects differential `clk`/`clk_n`. Confirm
   the D-05 differential receiver, the 151 signal/213 power-ground rebudget
   with D-34 and PI, and the board clock source part under D-42.
5. Fail-safe behavior of the 3.3 V I/O cells and whether a JTAG isolation
   buffer is required.
6. Exact pull-up and pull-down values for JTAG, boot and test.
7. Power-up and power-down sequencing between core, 3.3 V I/O, PHY and
   LPDDR5 rails.
8. Board shifter, buffer, supervisor and regulator part selection in IO-6.
9. Package owner confirmation of the 19 x 19 mm, 0.8 mm pitch, 364-active-ball
   BGA, the 213-ball power/ground allocation and the ground-to-clk_n
   reassignment.
