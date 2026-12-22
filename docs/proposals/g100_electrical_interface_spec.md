# G100 Electrical Interface Spec and Pin Group Table (Draft)

**Status:** Draft for IO-1 review. Planning only. No pinout, package, PHY,
I/O library or purchase is frozen by this document.
**Date:** 2026-12-22.
**Scope:** the draft electrical interface and pin group table for the first
G100 package with bonded memory. This is the IO-1 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md).
**Related:** [Path B DRAM proposal](dram_path_b.md) (LPDDR5 x16 signal groups
and clock gearing); [T0 Interface Contract](g100_t0_interface_contract.md)
(frozen T0-A signal groups and QFN-128 boundary);
[G100 Production Baseline](g100_production_baseline.md).

Values marked **TBD** need confirmation from the selected PDK, I/O library,
PHY, DRAM device, package owner or board signal-integrity analysis.

---

## 1. Summary

1. **This draft is for the bonded-memory package, not T0-A.** T0-A keeps its
   QFN-128 package with memory unbonded and only the signals in the
   [T0 Interface Contract](g100_t0_interface_contract.md) §10.
2. **Signal count is about 48 pins, plus power and ground.** It adds 34
   LPDDR5 x16 memory pins to the T0-A JTAG, clock/reset, boot, test and
   status groups. If the clock is differential, add one pin.
3. **Voltage domains are split.** JTAG and board control use 3.3 V CMOS for
   first bring-up. Memory pins use the PHY and LPDDR5 rails. The core rail is
   **TBD** from the PDK. Mixed-voltage paths need an on-die level shifter or
   a board shifter.
4. **Memory pins are owned by the PHY.** The controller connects through the
   Path B DFI-style boundary; the PHY drives and receives DQ, DQS, CA, CK,
   WCK, CS, RESET and ZQ.
5. **Final pin numbers and power/ground count wait for IO-5.** The package
   owner must confirm the BGA pinout, power/ground budget, ESD class and
   escape routing.

---

## 2. Voltage domains

| Domain | Nominal voltage | Used by | Source |
|---|---|---|---|
| Core | **TBD** | Core logic, fabric, controller | PDK and STA |
| Board I/O | 3.3 V | JTAG, clock, reset, boot, status, test | Interface contract §10 for JTAG; proposed for the other slow signals |
| Memory PHY | **TBD** | PHY I/O and PHY control | PHY datasheet |
| LPDDR5 | VDD1 1.8 V, VDD2 1.05 V, VDDQ 0.5 V (nominal) | LPDDR5 x16 device and PHY | Selected DRAM and PHY datasheets |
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
| Clock / reset | clk, reset | 2 | In, In | 3.3 V CMOS | 400 MHz target; asynchronous reset; add clk_n if a differential clock is selected |
| Boot | boot_en | 1 | In | 3.3 V CMOS | Strap sampled at reset; 0 holds core in reset |
| Test | test_mode | 1 | In | 3.3 V CMOS | DFT isolation; required at the die |
| Status / debug | boot_busy, boot_done, boot_error, ndmreset, core_reset | 5 | Out | 3.3 V CMOS | Bring-up observability; exact retention in product is TBD |
| Memory (LPDDR5 x16) | DQ[15:0], DQS[1:0]_t/c, CA[6:0], CK_t/c, WCK_t/c, CS, RESET, ZQ | 34 | Bidir, Bidir | LPDDR5, PHY-owned rails | See §4; PHY hard IP owns drive, termination and training |
| Power / ground | Core, 3.3 V I/O, PHY/LPDDR5 rails, ground, thermal pad | **TBD** | Supply | Per domain | Count and pin assignment fixed at IO-5 |

Signal total: **48** with a single-ended clock; **49** with a differential
clock. Power and ground pins are in addition. The QFN-128 T0-A package does
not have this pin budget; this interface assumes a BGA package.

---

## 4. Memory pin group detail (LPDDR5 x16)

These 34 pins match the Path B pin estimate.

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
| Clock input | 400 MHz target, 3.3 V CMOS, controlled slew, low jitter; receiver meets clock input threshold over corners | **TBD** by IO library and board SI |
| Reset | Asynchronous reset input, 3.3 V CMOS; all outputs go to their reset state while asserted | Proposed |
| Output drive | JTAG, clock, reset, boot, status and test pins start at 4 mA drive strength with controlled slew | **TBD** by IO library and board SI |
| Input thresholds | Standard CMOS thresholds for the 3.3 V I/O group | **TBD** by IO library |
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
| Clock source / buffer | Provide the 400 MHz reference clock to `clk` | 3.3 V CMOS compatible; jitter budget **TBD** with board SI |
| Reset supervisor | Hold `reset` and `boot_en` in the correct state during power-up | 3.3 V CMOS; power-good sequencing with the core and I/O rails |
| Power regulators | Supply core, 3.3 V I/O, PHY and LPDDR5 rails | Sequence per PHY and DRAM requirements; decoupling per board PI analysis |
| Memory device | One LPDDR5 x16 device (2-4 GB) | Footprint and ZQ resistor per selected part; fallback DDR4 x16 changes the memory pin group |
| Test points / headers | JTAG, boot, reset, status, clock and I/O loopback access | Accessible on the first board; placement reviewed with DFx |

---

## 7. Open items for IO-2 through IO-6

1. Selected PDK and I/O library, including available drive strengths, slew
   rates, ESD classes and 3.3 V support.
2. Selected PHY and LPDDR5 part, their exact rails and pin list, and whether
   the clock is single-ended or differential.
3. Core rail voltage and the level-shifter placement for every mixed-voltage
   path.
4. Final BGA package, signal/power/ground pin count, thermal pad and escape
   routing.
5. Whether status/debug pins stay on the product SKU or are test-only.
6. ESD and latch-up targets confirmed by the foundry and PHY vendor.
7. Board signal-integrity and power-integrity results for the 400 MHz clock
   and LPDDR5-6400 memory interface.
