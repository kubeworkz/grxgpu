# G100 Electrical I/O, Driver Chips and Memory Integration Plan

**Status:** Proposal. Planning only. No RTL, model change, package choice,
supplier selection or purchase is authorized by this document.
**Date:** 2026-12-22.
**Update 2026-12-25:** The physical path selection started in
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md),
with provisional PHY supplier, BGA package (19 x 19 mm, 0.8 mm pitch, 364
active balls: 150 signal/214 power-ground), pinout and SI plan.
**Update 2026-12-26:** D-11 selects the differential `clk`/`clk_n` clock path.
The provisional budget is 151 signal / 213 power-ground balls on the same 364
active balls; one ground ball is proposed for `clk_n`. D-34 and PI must confirm.
**Scope:** the electrical I/O path, driver chips, pad ring, package, board
support, integration and gates needed to bond real memory to G100 after T0-A.
**Related:** [Path B DRAM proposal](dram_path_b.md) owns the memory standard,
controller RTL, ECC, model support and controller verification;
[T0 Interface Contract](g100_t0_interface_contract.md) defines the frozen T0
boundary and the TBD memory/package items;
[G100 Production Baseline](g100_production_baseline.md) records gaps P07, P08
and P11; [G100 / Hopper Parity](g100_hopper_parity.md) records F5, F6 and B2;
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md)
records the LPDDR5 PHY, package, pinout and SI selection;
[GRXGPU Engineering Task List](../grxgpu_engineering_task_list.md) and
[GRX930 Evidence Manifest](../grx930_evidence_manifest.md) list IP and PDK
dependencies.

---

## 1. Summary

1. **The electrical path is missing.** The tree has no pad ring, no I/O driver
   or receiver cells, no ESD cells, no level shifters and no memory PHY. T0-A
   is JTAG plus a 256 KB test SRAM on a QFN-128 package with the memory port
   unbonded (`docs/proposals/g100_t0_interface_contract.md`, §1 and §10).
2. **Path B owns the controller.** The DRAM standard, controller RTL, ECC,
   model support, controller bench and SimX/RTLSim parity are planned in
   [Path B](dram_path_b.md). This document does not repeat them. It covers the
   electrical and physical work around that controller.
3. **Electrical driver cells and board drivers are hard IP or parts.** On-die
   I/O drivers and receivers, ESD clamps, level shifters, the pad ring and the
   memory PHY are foundry or vendor hard macros. Board-level driver chips
   (JTAG buffer/level shifter, clock buffer, reset supervisor, regulators) are
   selected parts with a schematic and layout, not RTL.
4. **Product target is four LPDDR5 x16 channels, with two-channel bring-up.**
   Four channels at 6400 MT/s give a 51.2 GB/s peak ceiling; two channels
   give 25.6 GB/s and leave channels 2 and 3 unbonded. Path B defined the first
   single channel; the Physical Memory Path Selection record covers the
   four-channel PHY, BGA, provisional 151 signal/213 power-ground budget and
   SI plan. DDR4 x16 at 3200 MT/s remains the fallback. This is a product-path start,
   not an HBM-class result.
5. **First silicon is not T0-A.** Bonding memory and adding an I/O pad ring
   moves the package from QFN-128 to the common 19 x 19 mm, 0.8 mm pitch,
   364-active-ball flip-chip BGA and changes the T0-A v1 boundary. Treat it
   as T0-B or the first product revision with its own approval.

---

## 2. Split of ownership with Path B

| Item | Owner |
|---|---|
| Memory standard, pin budget and clock gearing | [Path B](dram_path_b.md) §3 |
| DRAM controller, ECC, PHY wrapper RTL, address map, model selection and parity | [Path B](dram_path_b.md) §4-§7 |
| Electrical interface spec, voltage domains, level shifting | This plan |
| On-die I/O and ESD cells, pad ring, package and pinout | This plan |
| Memory PHY supplier selection and training bring-up | This plan, against the Path B DFI boundary |
| Board-level driver and support chips, board bring-up | This plan |
| Integrated top, prototype check, gates and evidence | This plan |

Path B's steps B2.1-B2.5 and their gates stay owned by Path B. This plan's
gates take the Path B controller and PHY boundary as inputs.

---

## 3. State of the tree

| Area | What exists | What is missing |
|---|---|---|
| Memory adapter RTL | AXI adapters, bus switches, arbiters, crossbar, coalescer, bank/data adapters, MMU | Controller and PHY are covered by [Path B](dram_path_b.md); no I/O wrapper |
| Memory PHY | None | Supplier PHY hard IP and its electrical boundary |
| I/O cells | None | Pad ring, GPIO/JTAG/clock/reset driver and receiver cells, ESD, boundary scan |
| Level shifting | None on die; JTAG level shifting is a board note only | On-die level shifters where rails differ; board shifter/buffer parts |
| Package | QFN-128 planning assumption, memory unbonded; pin numbers TBD | Bonded memory package: common 19 x 19 mm, 0.8 mm pitch flip-chip BGA, 364 active balls (provisional 151 signal + 213 power/ground after D-11; one ground ball to `clk_n`); supplier confirmation, final ball map and two-channel/four-channel population |
| Board support | No board schematic in tree | Clock source/buffer, reset supervisor, regulators, JTAG header/buffer, memory devices |
| T0-A boundary | JTAG, 256 KB test SRAM, 400 MHz, 10 W | Product host, DRAM/HBM, package/PDK, signal integrity (contract §12) |

---

## 4. What "electrical driver chips" means here

Use one term per item so the gate for each item is clear:

- **On-die I/O cell:** a hard macro that drives or receives one pad. It
  contains the output driver, input receiver, input buffer, pull-up/pull-down
  and ESD protection. Examples: JTAG pins, clock input, reset, boot strap,
  status pins.
- **Level shifter:** translates between voltage domains (for example the
  3.3 V JTAG/board domain and the core or memory I/O rail). It can be an
  on-die cell or a discrete board part.
- **Memory PHY:** the DDR hard macro that converts the controller's DFI-style
  command/data stream into LPDDR5 or DDR4 pin signalling. It owns CK/WCK
  generation, write/read leveling, ZQ calibration and training. It is
  supplier IP and is not written in this tree.
- **Board electrical driver/support chips:** discrete parts on the bring-up or
  product board: JTAG buffer/level shifter, clock generator or buffer, reset
  supervisor, power regulators and any required termination. They are
  selected parts with a schematic and layout, not RTL.

No part of this plan treats a synthesizable RTL module as a substitute for an
electrical driver cell, PHY or ESD structure.

---

## 5. Electrical I/O and board driver path

This track defines the die boundary and board interface. It cannot start its
hard-IP and layout steps until the process and package are approved.

| Step | Work | Output | Exit gate |
|---|---|---|---|
| IO-1 | Write the electrical interface spec: every pin group, voltage, I/O standard, drive strength, slew, pull-up/down, ESD target (HBM/CDM), fail-safe behavior, clock input requirements, boundary-scan cells and test modes | Interface spec and pin list ([draft](g100_electrical_interface_spec.md)) | All groups have voltage, drive, ESD and test requirements; memory signals agree with the Path B PHY boundary |
| IO-2 | Select the on-die I/O library: pad cells for JTAG, clock, reset, boot, status and memory side; ESD cells; decoupling and power/ground pads; boundary-scan cells | Selected cell list and datasheet IDs; [selection checklist](g100_io_esd_library_checklist.md) | Foundry/library supports every required voltage domain and ESD level; cells have simulation models (SPICE/IBIS) |
| IO-3 | Define voltage domains and level shifting: core rail, 3.3 V JTAG, memory PHY rails, reset/boot/status rails; decide which shifts are on die and which are board parts | Power-domain and level-shift table ([draft](g100_voltage_domain_level_shifting_table.md)) | Every mixed-voltage path has an owned cell or board part; no signal drives a domain above its limit |
| IO-4 | Select the memory PHY hard IP: LPDDR5-6400 x16 preferred, DDR4-3200 x16 fallback; confirm the DFI-style boundary and training/reset interface against [Path B](dram_path_b.md) §4 | PHY selection record and wrapper integration spec; [selection checklist](g100_memory_phy_wrapper_checklist.md) | PHY vendor and package/process are compatible; wrap-around model and training handshake are defined; licensed use is approved |
| IO-5 | Build the pad ring and package: signal/power/ground pads, ESD ring, corners, thermal pad, BGA pinout, power/ground count and escape routing | Pad-ring spec and frozen package pinout; [checklist](g100_pad_ring_package_checklist.md) | Package owner signs pinout and power/ground budget; signal-integrity and IR-drop checks pass; thermal path is defined |
| IO-6 | Define board-level driver/support chips: JTAG header with buffer/level shifter, clock source/buffer, reset supervisor, regulators for core and memory rails, decoupling, memory device footprint and test points | Board schematic/floorplan and selected part list; [checklist](g100_board_driver_checklist.md) | Every board driver part has a source, voltage/ESD rating and placement; schematic review passes |
| IO-7 | Add manufacturing and bring-up test: boundary scan, I/O loopback, memory training/BIST, ESD/test pads, probe access | Test plan and DFT requirements ([draft](g100_bringup_manufacturing_test_plan.md)) | Every pin group has a bring-up test; memory training and error injection have pass/fail criteria |

---

## 6. Integration and bring-up

| Step | Work | Output | Exit gate |
|---|---|---|---|
| IC-1 | Integrate the controller and PHY wrapper from Path B with the selected PHY, pad ring and top level; connect reset, clock, DFI, memory window and debug readout | Integrated RTL with behavioral models | Full-chip simulation boots, trains the model memory and runs a copy and GEMM through the DRAM window; T0-A test-SRAM path is unchanged |
| IC-2 | Run an FPGA or prototype check of the fabric, L2 and DXA against real board memory before silicon, as [Hopper Parity](g100_hopper_parity.md) describes | Prototype result | Copy and GEMM pass at a stated configuration; the result is labeled as prototype, not silicon |
| IC-3 | First-article board bring-up: power-up sequence, clock and reset, JTAG, I/O loopback, memory init/training, ECC injection, copy and GEMM | Bring-up log and measurements | All pins and rails are measured; memory training passes at the specified rate; ECC injection is detected; copy and GEMM pass |
| IC-4 | Silicon validation and compliance: voltage/temperature corners, memory eye and signal integrity, long soak, power measurement | Validation report with part, rate, configuration and units | Results state what is measured versus simulated; no datasheet number is reported as achieved bandwidth |

---

## 7. Gates and evidence

| Phase | Steps | Gate before the next phase | Owner roles |
|---|---|---|---|
| P1 - Requirements and choices | IO-1, IO-2, IO-3, package feasibility | Interface spec and pin budget agreed; candidate PHY, I/O library and package identified; no purchase yet | System/SoC, Board, Verification |
| P2 - Boundary and integration RTL | IO-4 boundary, IC-1 integration with Path B models, IO-7 DFT plan | Bonded top elaborates with behavioral models; T0-A path unchanged; Path B controller gates are on track | Digital design, Verification |
| P3 - Hard IP and physical | IO-2 final, IO-4 selection, IO-5, IO-6 | PHY and I/O cells licensed/approved; pinout and package frozen; SI/PI/ESD review passes | Physical design, Board, Verification, Product |
| P4 - Prototype and silicon | IC-2 through IC-4 | Prototype copy/GEMM passes; board bring-up passes; measured result is archived with configuration | Verification, Board, Product |

Required evidence for this plan:

1. **I/O and ESD:** cell-level simulation with vendor models, latch-up and ESD
   checks, boundary-scan and loopback coverage, and voltage-domain checks for
   every pin.
2. **Package and board:** pinout, provisional 151 signal/213 power-ground
   ball budget, final ball map, IR-drop and signal-integrity analysis, memory
   training and eye measurements, power-up and reset tests.
3. **Prototype and silicon results:** state the memory standard, device, rate,
   channel width, core clock, ECC policy and whether the number is model,
   simulation, prototype or measured silicon. A stream rate is a result only
   when measured on the stated system.

All TBDs and open items from IO-1 through IO-7 are collected in the
[IO decision register](g100_io_decision_register.md).

Controller bench, model parity and controller verification evidence stay in
[Path B](dram_path_b.md) §6 and are not repeated here.

The commercial hold and G4 approval rules in the
[Production Baseline](g100_production_baseline.md) and the
[Engineering Task List](../grxgpu_engineering_task_list.md) still apply. No
supplier order, NRE, PDK access or tapeout is implied by this plan.

---

## 8. Risks and open decisions

| ID | Risk or decision | Needed before |
|---|---|---|
| R1 | Process/PDK node decides which LPDDR5 or DDR4 PHY hard IP exists | IO-4 selection |
| R2 | Package change from QFN-128 to BGA changes board, pin budget and T0-A scope | Package approval |
| R3 | Final ball map, package supplier confirmation, LPDDR5 rail count and escape routing for the provisional 151 signal/213 power-ground/364-active-ball BGA, including the ground-to-clk_n reassignment | IO-5 freeze |
| R4 | PHY vendor may require its own paired controller; confirm before Path B controller work locks the DFI boundary | IO-4 and Path B B2.2 |
| R5 | I/O library availability for all voltage domains; level-shifter delay and clock jitter | IO-2, IO-3 |
| R6 | Signal integrity, crosstalk and IR drop at LPDDR5-6400 on the chosen package | IO-5 and board review |
| R7 | Power: 10 W envelope with PHY and I/O rails; no activity-based estimate exists yet | Thermal/power review |
| R8 | Board driver parts need availability and second sources; some may add board area and cost | IO-6 review |
| R9 | Legal/IP rights for PDK, SRAM, I/O, ESD, PHY and package are not yet verified | Any purchase or tapeout |

---

## 9. Non-goals

- Memory standard choice, controller RTL, ECC, model support and controller
  verification; these belong to [Path B](dram_path_b.md).
- HBM3e stacks, silicon interposer, 128 GB capacity or HBM-class bandwidth.
- The product host link (PCIe/CXL/NVLink), chip-to-chip links and the PTA
  port.
- Choosing a PHY vendor, I/O vendor, DRAM part number or price in this
  document.
- Changing the frozen T0-A v1 interface or the QFN-128 package.
- Analog/mixed-signal circuit design of PHY, pad or ESD cells in this tree;
  those are supplier hard IP with defined boundaries and checks.

---

## 10. What this plan changes

- No RTL, config, test case, package or board file changes with this document.
- The first executable in-tree steps after approval are IO-1 (interface spec)
  and the integration boundary work in IC-1, using behavioral models from
  [Path B](dram_path_b.md).
- The first external step is supplier and package discovery under the existing
  commercial approval process, with the outputs of IO-1, the Physical Memory
  Path Selection record and the Path B pin budget as the input.
