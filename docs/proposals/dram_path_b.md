# G100 Path B — One DRAM-Class Channel (LPDDR5 x16) and the PHY Boundary

**Status:** Proposal. Planning only. No RTL, model change, package choice or
purchase is authorized by this document.
**Date:** 2026-12-15.
**Update 2026-12-25:** Physical path selection started in
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md):
provisional LPDDR5 PHY supplier, flip-chip BGA package (364 active balls: 150
signal/214 power-ground), two-channel/four-channel population, pinout and
signal-integrity plan are recorded there. No order or package freeze is
authorized.
**Update 2026-12-26:** D-11 selects differential `clk`/`clk_n`; the provisional
budget is 151 signal / 213 power-ground balls, with one ground ball proposed
for `clk_n`. D-34 and PI must confirm.
**Scope:** the device-memory path of G100-T0 and the first product SKU: the
standard, the controller, the PHY boundary, the address map, the model support
and the verification gates.
**Related:** [G100 / Hopper Parity](g100_hopper_parity.md) §7 (F5) and §10
(step B2); [G100 Production Baseline](g100_production_baseline.md) §6–§7
(rows P08 and P11); [T0 Interface Contract](g100_t0_interface_contract.md)
§1, §2 and §12; [T0 ECC Closure Plan](g100_t0_ecc_closure_plan.md);
[G100 Physical Memory Path Selection](g100_physical_memory_path_selection.md).

---

## 1. Summary

1. **The gap is real and empty.** No DRAM or HBM controller exists in RTL, no
   PHY or memory pin exists, and the T0 package leaves the memory ports
   unbonded (`docs/proposals/g100_t0_interface_contract.md:33-34`). SimX links
   ramulator, but its part is hard-coded: HBM2, 8 Gb, 2 Gbps
   (`sim/common/dram_sim.cpp:90`, `sim/common/dram_sim.cpp:93`).
2. **Take Path B first.** Path B defines one LPDDR5 x16 channel as the
   per-channel building block: at 6400 MT/s it peaks at 12.8 GB/s, with 2 GB
   from a 16 Gb x16 device or 4 GB from a 32 Gb x16 device. The Track L product
   path targets four channels (51.2 GB/s peak), with two-channel bring-up
   (25.6 GB/s peak) on the same package. That is far below H100's 3.35 TB/s and
   H200's 4.8 TB/s. It is not meant to match them. It is the first real memory
   path, and it is the controller, address map, ECC and software path that
   HBM3e later reuses.
3. **The PHY is not ours to write.** A DDR PHY is hard IP from a supplier; the
   proposal names its boundary (a DFI-style command/data interface), its
   training responsibilities and the signals it must bond out. It does not name
   a vendor or a price.
4. **What can be built in-tree:** the controller RTL and its bench, the ECC
   path, the top-level attachment and memory window, the SimX standard
   selection, and the parity case.
5. **Decision proposed:** LPDDR5 x16, 6400 MT/s, one device, controller on the
   400 MHz core clock with a 4:1 gearbox to CK. Fallback if no LPDDR5 PHY is
   available at the selected node: DDR4 x16.

---

## 2. State of the tree

| Area | What exists | Consequence |
|---|---|---|
| Controller RTL | None. `hw/rtl/mem/` holds interconnects, arbiters and AXI bridges. `hw/rtl/libs/VX_mem_bank_adapter.sv:17` maps word to byte addresses, selects a bank and re-tags reads | A controller is new logic, not a mode of the bank adapter |
| Memory-side seam | AXI master per bank through `Vortex_axi.sv` and `VX_mem_to_axi`; top-level `mem_req`/`mem_rsp` arrays sized `VX_MEM_PORTS` (`hw/rtl/Vortex.sv:24-36`) | The seam stays; the controller sits behind it |
| Top-level port | With L3 disabled, `VX_MEM_PORTS` resolves to 0, so no memory-side port is attached (production baseline §6). The T0 test SRAM is a separate block at `0x8000_0000`–`0x8003_FFFF` | Attaching a memory port is new wiring and an address-map decision |
| SimX / RTLSim memory | `DramSim` wraps ramulator; SimX constructs it with `num_banks`, `block_size`, `clock_ratio` (`sim/simx/mem/memory.cpp:54`). `MEM_CLOCK_RATIO` is 1 | Timing for an LPDDR5 part can be modelled once the preset is selectable |
| Ramulator models | The vendored tree has DDR3, DDR4, DDR5, GDDR6, HBM, HBM2, HBM3 and LPDDR5 models. LPDDR5 has org presets `LPDDR5_8Gb_x16` and `LPDDR5_16Gb_x16` (`third_party/ramulator/python/ramulator/dram/lpddr5.py:267-270`) and timing preset `LPDDR5_6400` (`third_party/ramulator/python/ramulator/dram/lpddr5.py:292`) | No new DRAM model is needed to start |
| Platform config | `[platform_memory]` has 2 banks, 64-bit data, interleave on, `VX_CFG_PLATFORM_MEMORY_PEAK_BW = 460000 # 460 GB/s`, clock 400 MHz (`VX_config.toml:103-109`) | The 460 GB/s figure is not a model of any real part and is not read by RTL or SimX. Set it from the selected part |
| Package and clock | T0-A keeps QFN-128 with memory unbonded (`docs/proposals/g100_t0_interface_contract.md:111`, `:420`, `:435`). The bonded-memory revision selects a common 19 x 19 mm, 0.8 mm pitch, 364-active-ball flip-chip BGA (provisional 151 signal/213 power-ground after D-11), with two-channel bring-up and four-channel target population ([selection record](g100_physical_memory_path_selection.md) §3). 400 MHz differential clock on clk/clk_n, 800 MHz stretch; 10 W envelope (production baseline §6) | Final ball map, package-owner confirmation and power are the first-silicon constraints on the standard |

---

## 3. Standard and pin budget

This answers open question 6 of the Hopper parity document ("Which memory
generation fits the first silicon").

| Candidate | Signal pins (approx.) | Peak bandwidth | Capacity (one device) | Model today | Verdict |
|---|---|---|---|---|---|
| **LPDDR5 x16, 6400 MT/s** | 34 per channel (16 DQ, 4 DQS, 7 CA, 2 CK, 2 WCK, CS, RESET, ZQ) | 12.8 GB/s per channel; 51.2 GB/s four-channel target | 2 GB (16 Gb) or 4 GB (32 Gb) per channel | Ramulator LPDDR5, `LPDDR5_6400` | **Proposed** |
| DDR4 x16, 3200 MT/s | ~50 per channel (DQ, DQS, DM, 17 address, bank/bank-group, control, CK) | 6.4 GB/s per channel | 1–2 GB (8–16 Gb) per channel | Ramulator DDR4 (check its timing presets before use) | Fallback |
| LPDDR5 x32 device | ~56 per x32 device | 25.6 GB/s per device | 4–8 GB | Same | Not selected: four x16 channels give more peak bandwidth and channel granularity |
| HBM3e stack | 1024 per stack plus interposer | 3.35–4.8 TB/s class | 16–24 GB per stack | Ramulator HBM3 | Path A, not this proposal |

**Pin budget on the bonded BGA.** LPDDR5 x16 uses 34 memory signal balls per
channel. Four channels use 136 memory balls plus 15 board-control balls (151
signal balls); two-channel bring-up uses 68 memory balls plus 15 board-control
balls (83 signal balls) and leaves channels 2 and 3 unbonded. The common
package adds 213 power/ground balls (99 ground, 36 core, 8 board I/O, 16 PHY
control, 12 VDD1, 16 VDD2, 26 VDDQ), for 364 active balls on a 19 x 19 mm,
0.8 mm pitch flip-chip BGA. One ground ball is reassigned to `clk_n`; D-34
and PI must confirm. T0-A keeps its QFN-128 package with the memory port
unbonded; the package owner must confirm the final ball map.

**Clock and gearing.** LPDDR5-6400 runs CK at 1600 MHz and WCK at 3200 MHz;
the core clock is 400 MHz. The controller runs on the core clock with a 4:1
gearbox to CK; the PHY owns the WCK and the training. One 64 B block is 32
transfers on a x16 channel: 5 ns, or 2 core cycles at 400 MHz. The peak rate is
32 B per core cycle, which is 12.8 GB/s. That is the ceiling, not a result.

**Why LPDDR5 x16 and not DDR4 x16 first.** Fewer pins on the same package, the
model preset already exists, and the low-power signalling suits a 10 W part.
DDR4 x16 is the fallback if the selected node has no LPDDR5 PHY. The choice of
node and supplier is open (§8).

---

## 4. What Path B builds

| Block | Work |
|---|---|
| **DRAM controller** (new `hw/rtl/mem/VX_dram_ctrl.sv`) | Request queue, per-bank command queues, FR-FCFS scheduler with open-row policy, read/write turnaround, write buffer with drain threshold, all-bank refresh first, init/train sequencer, and the command/DFI interface to the PHY |
| **ECC** (new, beside the controller) | SECDED over the 64 B block, using the Hsiao codec policy of the ECC closure plan (64+8 for 64-bit words). Check bytes stored inline in a reserved address region: 12.5% capacity and write-traffic cost. Corrected and uncorrected counters. Partial writes take the closure plan's read-modify-write path |
| **PHY wrapper** (new, `hw/rtl/mem/`) | Our side of the DFI-style boundary: command, write data, read data, training handshake. The PHY itself is supplier IP and lives outside the tree |
| **Attachment and address map** | Wire the top-level memory port to the controller (the same attachment point the T0 test SRAM needs), give DRAM its own window beside `0x8000_0000`–`0x8003_FFFF`, and take the bank count from the part's bank/bank-group geometry rather than the generic adapter |
| **Model** | Make the ramulator standard and presets config values in `DramSim` instead of the HBM2 constants, defaulting to today's HBM2 part so existing runs do not move. Set `VX_CFG_PLATFORM_MEMORY_PEAK_BW` from the selected part. Mirror the RTL controller's scheduling, refresh and ECC cost in SimX before the parity case runs |
| **Software** | The runtime already uploads and downloads through device memory; the kernel path uses the DRAM window once the map exists. Error counters need a readout path; any SBA window change goes through the debug security review |

The PHY boundary carries the signals the package must bond out: DQ, DQS, CA,
CK, WCK, CS, RESET and ZQ. The PHY vendor supplies the training engine and the
DRAM model used in its own signoff. The controller does not own either.

---

## 5. Touch points

| File or block | Change |
|---|---|
| new `hw/rtl/mem/VX_dram_ctrl.sv` | Scheduler, bank/row state, refresh, write buffer, init/train sequence |
| new ECC module | SECDED 64+8 encode/decode and counters; follows the closure plan's codeword policy |
| new PHY wrapper | DFI-style interface and training handshake |
| `hw/rtl/Vortex.sv`, `hw/rtl/VX_gpu_pkg.sv` | Attach the memory port, DRAM address window, `VX_MEM_PORTS` for a T0 build |
| `hw/rtl/libs/VX_mem_bank_adapter.sv`, `VX_mem_to_axi.sv` | The AXI seam stays; bank/row/rank decode moves behind the controller |
| `VX_config.toml` `[platform_memory]` | A standard/preset option, part-derived peak bandwidth, channel width; default builds keep the HBM2 preset |
| `sim/common/dram_sim.cpp` | Select standard, org, timing, channel width and density from `VX_DRAM_*` env vars instead of the constants at lines 90 and 93; HBM2 stays the default |
| `sim/simx/mem/memory.cpp`, `sim/rtlsim/processor.cpp`, `sim/xrtsim/xrt_sim.cpp` | Pass the config through; model controller timing |
| `hw/unittest/dram_ctrl/` | Bench with a DRAM behavioural model and a protocol checker |
| `tests/regression/` and `ci/testcases/model_parity.yaml` | Stream/copy model case, parity case, perf gate |

---

## 6. What it would prove and how it is checked

The claim is a measured stream rate at a stated configuration, not a datasheet
number. A capacity figure is not a result.

1. **Model case.** A copy and a stream kernel on SimX with the LPDDR5 x16
   preset, rate computed from moved bytes and cycles, with the config named
   (`ci/testcases/dram.yaml`, case `stream-lpddr5-x16`). This proves the model
   reaches a rate; it does not prove the RTL path.
2. **Controller bench** (`hw/unittest/dram_ctrl/`). A DRAM behavioural model
   behind the controller and a protocol checker on the command bus. Cases:
   init/training, open and closed row transitions, bank conflict,
   write-after-read to the same row, timing rules, write-buffer drain, write
   backpressure, refresh collision, ECC single-bit correct, ECC double-bit
   detect, partial-write read-modify-write (including correction of an ECC
   error in the old block) and rejection of reserved or out-of-range data
   columns. Each case must fail when the checker is weakened, so the bench is a
   check, not a demo.
3. **Model parity.** The same kernel on SimX and RTLSim with the controller
   RTL. Exact retired-instruction match and cycle agreement within the case
   tolerance. The controller timing must be in SimX first; a tolerance is never
   widened to hide a divergence.
4. **FPGA path.** The Hopper parity proposal names the U55C board's HBM as the
   prototype stand-in for the missing memory PHY
   (`docs/proposals/g100_hopper_parity.md` §7.6 item 3). Running the L2 and the
   DXA against real board HBM is the only pre-silicon check of a real memory
   system.

Silicon correlation waits for a PHY, a package and a board. Say so in any
result that quotes a bandwidth figure.

---

## 7. Sequence and gates

| Step | Work | Gate to pass before the next |
|---|---|---|
| B2.1 | Selectable DRAM standard in `DramSim`; LPDDR5 x16 preset; stream model case | Model case reports GB/s; existing HBM2-default cases do not move |
| B2.2 | Controller RTL, ECC, PHY wrapper, `hw/unittest/dram_ctrl/` | Controller bench passes every case in §6.2 |
| B2.3 | Top-level attachment, DRAM window, bank geometry | T0 configuration elaborates; the test-SRAM path is unchanged |
| B2.4 | Mirror controller timing in SimX; parity case; perf gate | Exact instruction match; cycles within tolerance |
| B2.5 | PHY supplier, package pin list, training bring-up | Selection started in [Physical Memory Path Selection](g100_physical_memory_path_selection.md); quote and pin list signed by the package owner; this step is not in-tree |

**B2.2 data and ECC layout.** The B2.2 controller, ECC path and bench use a
64 B data block (eight 64-bit words) per request. Each 64-bit word has an
8-bit SECDED check byte. The eight check bytes of a block are stored inline in
a reserved check-byte region: data blocks use columns 0..7 of each row and
column 8 holds the check entries for that row (12.5% capacity overhead).
Every write updates the data block and the check entry, so write traffic also
pays the check-byte write. Partial writes use the closure plan's
read-modify-write path. The behavioural DRAM model stores data blocks and the
inline check bytes in the same physical address space and applies write byte
enables.

Step B4 (HBM3e) starts only after B2 has a measured stream rate and a working
controller, and after the LPDDR5 multi-channel product passes the Track H
re-open gate in [H100 / H200 Memory Alignment Plan](h100_h200_memory_alignment.md) §4 and [Physical Memory Path Selection](g100_physical_memory_path_selection.md) §6
(measured, passing memory fabric, LLC behavior, driver/runtime path and
approved area/power budget, plus supplier H0 evidence). Until then, HBM3e is
not the next product target.

---

## 8. Open questions

1. **Node and PDK.** Which process carries the die decides which LPDDR5 PHY IP
   exists. The G0 commercial hold is unchanged; this proposal authorizes no
   purchase. The provisional supplier path is in [Physical Memory Path Selection](g100_physical_memory_path_selection.md) §2.
2. **Final ball map and supplier confirmation on the bonded BGA.** The
   34-pin LPDDR5 x16 channel group, provisional 151 signal/213 power-ground
   split (one ground ball to `clk_n`) and 364-active-ball package are recorded
   in [Physical Memory Path Selection](g100_physical_memory_path_selection.md) §3.
   The package owner must confirm the final ball map and package availability;
   T0-A keeps the QFN-128 unbonded package (`docs/proposals/g100_t0_interface_contract.md:111`).
3. **DDR4 fallback condition.** Agree the trigger now: no LPDDR5 PHY available
   at the chosen node, or its pin/power cost breaks the budget.
4. **ECC policy on DRAM.** Inline 64+8 costs 12.5% capacity and write
   bandwidth. A sideband device costs pins. Unprotected bring-up DRAM is not
   recommended. What an uncorrectable error does (bus error or poison) is open;
   the T0 closure plan leaves precise per-request signalling to T0-B.
5. **Write-back L2 and coherency.** Same question as F6 open question 7: probe
   the L2 or bypass it on a memory-side write.
6. **Who owns the controller.** This proposal writes the controller here against
   the vendor PHY's DFI interface. Confirm that the PHY vendor does not require
   its own paired controller before B2.2 starts.

---

## 9. Non-goals

- HBM3e stacks, silicon interposer, 128 GB capacity or the 6.4 TB/s target
  (Path A, step B4).
- Choosing a PHY vendor, a DRAM part number or a price.
- The product host link (F6) and chip-to-chip links.
- DRAM compliance and signal-integrity signoff; that belongs to the PHY vendor
  and the board.
- Presenting 12.8 GB/s as an achieved bandwidth.

---

## 10. What this proposal does not change

- No RTL, no test case and no config file changes with this document.
- `VX_config.toml` stays as it is until B2.1 lands the standard option.
- T0-A remains JTAG and test SRAM only. The first bonded memory channel belongs
  to a later package revision or T0-B.
