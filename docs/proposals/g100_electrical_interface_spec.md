# G100 Electrical Interface Spec and Pin Group Table (Draft)

**Status:** Draft for IO-1 review. Planning only. No pinout, package, PHY,
I/O library or purchase is frozen by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** Pin and power/ground budgets updated to the
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md):
150 signal balls and 214 power/ground balls for the four-channel target, and
82 signal balls for the two-channel bring-up option on the same 364-active-ball
BGA package.
**Update 2026-12-26:** D-11 selects the differential `clk`/`clk_n` clock path.
The provisional budget is 151 signal / 213 power-ground balls on the same 364
active balls; one ground ball is proposed for `clk_n`. D-34 and PI must confirm.
**Scope:** the draft electrical interface and pin group table for the first
G100 package with bonded memory. This is the IO-1 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md).
**Related:** [Path B DRAM proposal](dram_path_b.md) (LPDDR5 x16 signal groups
and clock gearing);
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
(PHY, BGA package, pin budget, pinout and SI selection);
[T0 Interface Contract](g100_t0_interface_contract.md)
(frozen T0-A signal groups and QFN-128 boundary);
[G100 Production Baseline](g100_production_baseline.md).

Values marked **TBD** need confirmation from the selected PDK, I/O library,
PHY, DRAM device, package owner or board signal-integrity analysis.

---

## 1. Summary

1. **This draft is for the bonded-memory package, not T0-A.** T0-A keeps its
   QFN-128 package with memory unbonded and only the signals in the
   [T0 Interface Contract](g100_t0_interface_contract.md) §10.
2. **Signal count is 151 balls for the four-channel target or 83 balls for the
   two-channel bring-up option.** The board-control group is 15 signals.
   Memory is four LPDDR5 x16 channels (136 memory signals) for the target, or
   two channels (68 memory signals) for bring-up; channels 2 and 3 are
   unbonded in the two-channel option. The baseline clock is differential on
   `clk` and `clk_n`; one power/ground ball is reassigned to add `clk_n`.
3. **Power and ground use 213 balls, for 364 active balls total.** The
   common package is a 19 x 19 mm, 0.8 mm pitch, 20 x 20 grid flip-chip BGA
   with a 6 x 6 center depopulation (400 sites, 364 active balls). The
   breakdown is in §3.1 and matches the [Physical Memory Path Selection](g100_physical_memory_path_selection.md) §3.
4. **Voltage domains are split.** JTAG, reset, boot, test and status use
   3.3 V CMOS for first bring-up. The 400 MHz clock uses an LVDS pair
   (`clk`/`clk_n`) from a 3.3 V oscillator; D-05 must confirm the differential
   receiver. Memory pins use the PHY and LPDDR5 rails. The core rail is
   **TBD** from the PDK. Mixed-voltage paths need an on-die level shifter or
   a board shifter.
5. **Memory pins are owned by the PHY.** The controller connects through the
   Path B DFI-style boundary; the PHY drives and receives DQ, DQS, CA, CK,
   WCK, CS, RESET and ZQ for each channel.
6. **Exact ball numbers and final signoff wait for IO-5.** The package owner
   must confirm the ball map, power/ground budget, ESD class and escape
   routing. The 151/213 split is provisional after the D-11 differential
   clock change; D-34 must confirm reassigning one ground ball to `clk_n`.

---

## 2. Voltage domains

| Domain | Nominal voltage | Used by | Source |
|---|---|---|---|
| Core | **TBD** | Core logic, fabric, controller | PDK and STA |
| Board I/O | 3.3 V | JTAG, clock, reset, boot, status, test | Interface contract §10 for JTAG; proposed for the other slow signals |
| Memory PHY | **TBD** | PHY I/O and PHY control | PHY datasheet |
| LPDDR5 | VDD1 1.8 V, VDD2 1.05 V, VDDQ 0.5 V (nominal) | Four or two LPDDR5 x16 devices and PHY channels | Selected DRAM and PHY datasheets |
| Ground | 0 V | All domains | Board reference plane |

The LPDDR5 rail values are nominal. Confirm them with the selected part and
PHY. No pin may be driven above its own rail or above the rail of the block
it connects to.

---

## 3. Pin group table

Direction is for the G100 die: **In** means the board drives the pin, **Out**
means G100 drives it, **Bidir** means both sides may drive at different
times.

| Group | Signals | Count | Direction | Proposed standard / voltage | Notes |
|---|---|---:|---|---|---|
| JTAG | TCK, TMS, TDI, TDO, TRST_N | 5 | In, In, In, Out, In | 3.3 V CMOS | IEEE 1149.1 TAP and boundary scan; TDO high-Z when not shifting |
| Clock / reset | clk, clk_n, reset | 3 | In, In, In | LVDS clock; 3.3 V CMOS reset | 400 MHz differential LVDS clock on clk/clk_n; asynchronous reset. One ground ball reassigned to clk_n; D-05 receiver and D-34 map pending |
| Boot | boot_en | 1 | In | 3.3 V CMOS | Strap sampled at reset; 0 holds core in reset |
| Test | test_mode | 1 | In | 3.3 V CMOS | DFT isolation; required at the die |
| Status / debug | boot_busy, boot_done, boot_error, ndmreset, core_reset | 5 | Out | 3.3 V CMOS | Bring-up observability; exact retention in product is TBD |
| Memory (LPDDR5 x16), channel 0 | DQ[15:0], DQS[1:0]_t/c, CA[6:0], CK_t/c, WCK_t/c, CS, RESET, ZQ | 34 | Bidir, Bidir | LPDDR5, PHY-owned rails | See §4; PHY hard IP owns drive, termination and training |
| Memory (LPDDR5 x16), channel 1 | Same group as channel 0 | 34 | Bidir, Bidir | LPDDR5, PHY-owned rails | Second bring-up channel |
| Memory (LPDDR5 x16), channel 2 | Same group as channel 0 | 34 | Bidir, Bidir | LPDDR5, PHY-owned rails | Four-channel target only; unbonded in two-channel bring-up |
| Memory (LPDDR5 x16), channel 3 | Same group as channel 0 | 34 | Bidir, Bidir | LPDDR5, PHY-owned rails | Four-channel target only; unbonded in two-channel bring-up |

Signal totals:

| Configuration | Board control | Memory | Signal total |
|---|---:|---:|---:|
| Two-channel bring-up | 15 | 68 | **83** |
| Four-channel target | 15 | 136 | **151** |

The two-channel option leaves the 68 channel 2/3 memory balls unbonded. The
151/213 split assumes one of the 214 original power/ground balls moves to
`clk_n`; D-34 and PI must confirm. The QFN-128 T0-A package does not have this
pin budget; this interface assumes the common flip-chip BGA package.

### 3.1 Power and ground ball budget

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

The 213 power/ground balls apply to the common package and its 364-active-ball
ball map in both configurations; the two-channel bring-up leaves the channel
2/3 signal balls unbonded. These counts are a first allocation for package and
PI review, not a frozen ball map. Confirm the ground-to-clk_n reassignment,
the rail list, current estimates and voltage tolerances with the package
owner, PHY and DRAM datasheets (D-08, D-34, D-38).

---

## 4. Memory pin group detail (LPDDR5 x16)

Each of the four LPDDR5 x16 channel groups has these 34 pins. The two-channel
bring-up uses channel 0 and channel 1; the four-channel target uses all four.

| Signal | Width | Direction (die) | Function |
|---|---:|---|---|
| DQ | 16 | Bidir | Data bus |
| DQS_t/c | 2 pairs (4 pins) | Bidir | Data strobes |
| CA | 7 | Out | Command and address |
| CK_t/c | 1 pair (2 pins) | Out | Command clock |
| WCK_t/c | 1 pair (2 pins) | Out | Data clock |
| CS | 1 | Out | Chip select |
| RESET | 1 | Out | DRAM reset |
| ZQ | 1 | Analog | External calibration resistor |

- Per-channel pin count: 34. Four-channel total: 136 memory pins. Two-channel
  bring-up: 68 memory pins.
- Drive strength, slew, on-die termination, read/write leveling, ZQ
  calibration and CK/WCK timing are PHY responsibilities.
- The PHY macro owns these pins. G100 RTL touches them only through the PHY
  wrapper defined in [Path B](dram_path_b.md) §4.
- ESD cells for these pins must be chosen with the PHY and package. Their
  target is the same as the rest of the die unless the PHY vendor specifies a
  different class.

---

## 5. Electrical requirements

| Item | Requirement | Status |
|---|---|---|
| JTAG interface | IEEE 1149.1 TAP with boundary-scan cells on digital I/O pins | Proposed; boundary-scan cells on memory PHY pins depend on PHY test mode |
| JTAG pull resistors | TMS, TDI and TRST_N have pull-ups; TCK has a pull-down if required by the debug spec | Proposed; confirm against [T0 JTAG spec](g100_t0_jtag_debug.md) |
| Boot strap | `boot_en` has a pull-down on the die so an unconnected pin holds the core in reset | Proposed; confirm against interface contract |
| Clock input | 400 MHz target, LVDS differential pair clk/clk_n, controlled slew; receiver meets differential threshold and common-mode range over corners; D-12 draft total jitter ≤ 1.2 ps RMS (12 kHz to 20 MHz) at receiver output | **TBD** by IO library (D-05), D-42 source part and board SI (D-12 draft in [IO-6 checklist](g100_board_driver_checklist.md) §15) |
| Reset | Asynchronous reset input, active-high at the die pin (high asserts, low releases), 3.3 V CMOS; all outputs go to their reset state while asserted | Draft D-16 requirements in [IO-6 checklist](g100_board_driver_checklist.md) §16; supervisor part not selected |
| Output drive | JTAG, reset, boot, status and test output pins start at 4 mA drive strength with controlled slew | **TBD** by IO library and board SI |
| Input thresholds | Standard CMOS thresholds for the 3.3 V I/O group; LVDS receiver thresholds for clk/clk_n | **TBD** by IO library |
| Fail-safe | Outputs do not drive a rail above their supply; TDO is high-Z when not selected; memory pins stay in reset until PHY training starts | Required |
| Power-off behavior | Board drivers must not drive a rail into an unpowered G100 pin; use a fail-safe buffer or a series/level-shift part where needed | Required on board |
| ESD target | HBM 2 kV, CDM 500 V on all pins | Draft target; confirm with foundry I/O library and PHY vendor |
| Latch-up | ±100 mA per JEDEC JESD78 | Draft target; confirm with foundry |
| Boundary scan | Digital I/O pins in the boundary-scan chain; PHY pins may use PHY test/training modes instead | **TBD** with PHY vendor |
| Test modes | `test_mode` isolates the core for scan/MBIST; I/O loopback and memory training have board test points | Proposed; DFT plan is IO-7 |

---

## 6. Board-side electrical drivers and support parts

The pin table assumes these board parts sit outside the die. They are inputs
to IO-6.

| Part | Purpose | Proposed requirement |
|---|---|---|
| JTAG buffer / level shifter | Connect the 3.3 V JTAG header to the die JTAG group with drive and isolation | 5 signals plus ground; fail-safe or powered from the same rail as the header; ESD-rated |
| Clock source / buffer | Provide the 400 MHz reference clock to `clk`/`clk_n` | 3.3 V LVDS oscillator; source allocation ≤ 1.0 ps RMS (12 kHz to 20 MHz) under [D-12 budget](g100_board_driver_checklist.md) §15; part selected in D-42, not yet selected |
| Reset supervisor | Hold `reset` high (asserted) until rails and clock are valid, then release it low after the D-16 delay | Active-high at die; active-low supervisor output needs a polarity stage; manual reset and power-off behavior in [D-16 requirements](g100_board_driver_checklist.md) §16 |
| Power regulators | Supply core, 3.3 V I/O, PHY and LPDDR5 rails | Sequence per PHY and DRAM requirements; decoupling per board PI analysis; support four-channel or two-channel population |
| Memory device | Four LPDDR5 x16 devices (8-16 GB) on the four-channel target; two devices (4-8 GB) on the two-channel bring-up | Footprint and ZQ resistor per selected part; fallback DDR4 x16 changes the memory pin group |
| Test points / headers | JTAG, boot, reset, status, clock and I/O loopback access | Accessible on the first board; placement reviewed with DFx |

---

## 7. Open items for IO-2 through IO-6

1. Selected PDK and I/O library, including available drive strengths, slew
   rates, ESD classes and 3.3 V support.
2. Selected PHY and LPDDR5 part, their exact rails and pin list, and
   confirmation of the D-11 differential 400 MHz clock path.
3. Core rail voltage and the level-shifter placement for every mixed-voltage
   path.
4. Final ball map and exact ball numbers for the 19 x 19 mm, 0.8 mm pitch,
   364-active-ball BGA (provisional 151 signal/213 power-ground allocation
   after D-11; package owner must confirm the ground-to-clk_n reassignment,
   availability, lead time, tooling and cost).
5. Whether status/debug pins stay on the product SKU or are test-only.
6. ESD and latch-up targets confirmed by the foundry and PHY vendor.
7. Board signal-integrity and power-integrity results for the 400 MHz clock
   and four-channel LPDDR5-6400 interface, including the 213-ball power/ground
   allocation and escape routing.
