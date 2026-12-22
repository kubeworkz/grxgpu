# G100 Bring-Up and Manufacturing Test Plan (Draft)

**Status:** Draft for IO-7 review. Planning only. No test fixture, probe,
test program or purchase is selected by this document.
**Date:** 2026-12-22.
**Scope:** the IO-7 output of the
[Electrical I/O and Memory Integration Plan](g100_memory_controller_and_io_driver_plan.md):
the die and package test access needed for bring-up, plus the first-article
bring-up and board manufacturing test plan for the bonded-memory package.
**Related:** [Electrical Interface Spec](g100_electrical_interface_spec.md);
[I/O and ESD Library Checklist](g100_io_esd_library_checklist.md);
[Memory PHY and Wrapper Checklist](g100_memory_phy_wrapper_checklist.md);
[Pad-Ring and Package Pinout Checklist](g100_pad_ring_package_checklist.md);
[Board-Level Driver and Support-Parts Checklist](g100_board_driver_checklist.md);
[T0 Interface Contract](g100_t0_interface_contract.md);
[Path B DRAM proposal](dram_path_b.md);
[G100 Production Baseline](g100_production_baseline.md).

Values and limits marked **TBD** need the selected PHY, DRAM part, package,
board fixture or test review.

---

## 1. Summary

1. **Two goals, one access plan.** First-article bring-up proves the board
   and memory channel. Manufacturing test screens assembled boards for
   structural faults and memory-channel health. Both use the same test
   access, so IO-7 defines the access once.
2. **Boundary scan covers the digital I/O group.** The JTAG TAP and
   boundary-scan cells cover the JTAG, clock, reset, boot, test and
   status/debug pins. The memory PHY pins use the PHY's own test and
   training modes, not boundary scan.
3. **I/O loopback proves the slow I/O group and board connections.** A
   fixture or board loopback path drives outputs and reads inputs through
   the JTAG boundary-scan chain or a test mode. It does not test the
   LPDDR5 high-speed pins directly.
4. **Memory training and BIST prove the memory channel.** The PHY runs
   initialization, training, calibration and its BIST or test mode. The Path
   B controller and ECC path add copy, GEMM, and single-bit and double-bit
   error injection tests.
5. **Probe access must not break signal integrity.** Test points are placed
   in IO-6 and signed with the IO-5 escape plan. High-speed memory pins are
   not probed with long stubs.
6. **No test purchase is authorized.** This plan defines tests, pass/fail
   criteria and access needs. It does not order fixtures, probes or test
   services.

---

## 2. Test access by pin group

| Pin group | Count | Test access | Main test | Limits or notes |
|---|---:|---|---|---|
| JTAG | 5 | JTAG header and boundary-scan TAP | IDCODE, chain integrity, boundary scan | TCK rate and header voltage **TBD** from probe and board |
| Clock / reset | 2 | Test points near the die pins; boundary-scan cells | 400 MHz clock quality, reset release order | Clock measured with a short ground return and approved probe method |
| Boot / test | 2 | Test point and strap/jumper | Boot strap default, test-mode isolation | Strap value and test-mode default **TBD** from IO-1 and IO-6 |
| Status / debug | 5 | Test points and boundary-scan cells | State after reset, boot status, error flags | Expected values per boot stage |
| Memory (LPDDR5 x16) | 34 | PHY training, PHY BIST and status readout through JTAG | Init, training, calibration, BIST, copy, ECC injection | No long probe stubs on DQ, DQS, CK or WCK; PHY test modes **TBD** |
| Power / ground | **TBD** | Rail test points, current-measurement points | Rail voltage, sequence, current, ripple | Limits **TBD** from IO-6 and board PI |
| Test-mode pin | 1 (in boot/test) | Test point | Core isolation and safe defaults | Confirm DFT access is complete; extra test ports **TBD** |

---

## 3. Die and package DFT requirements

- [ ] The JTAG TAP follows IEEE 1149.1 with a readable IDCODE and a defined
      instruction set for boundary scan and debug.
- [ ] Boundary-scan cells cover the functional digital I/O pins: clock,
      reset, boot, test and status/debug. Confirm whether TAP pins are
      excluded from the chain.
- [ ] The PHY vendor defines the PHY test, training, calibration and BIST
      access. These functions use the PHY boundary and status readout, not
      boundary scan on the memory pins.
- [ ] `test_mode` isolates the core for scan or MBIST and sets safe defaults
      on outputs. Its default level and effect are defined.
- [ ] The draft pin list has no dedicated scan or MBIST port. If the DFT plan
      needs one, add it to IO-1, the pad ring in IO-5 and the ball map before
      the pinout freezes.
- [ ] A BSDL file and boundary-scan chain description are available for the
      board test fixture.
- [ ] The JTAG debug path can read the training status, error flags and boot
      status on the first board.
- [ ] Test access does not bypass the ESD ring or leave a pad without a
      clamp.
- [ ] Any test pad for ESD, clock or analog characterization has a place in
      the pad ring and package plan.
- [ ] The memory PHY has a defined way to report a training or calibration
      fail code, not only a single pass/fail bit.

---

## 4. First-article bring-up sequence

Run these stages in order. Do not move to the next stage until the current
stage passes or a recorded waiver exists.

### Stage 0 - Visual and power-off checks

- [ ] Inspect the board for shorts, missing parts, wrong orientation and
      solder defects on the BGA and memory device.
- [ ] Check each rail to ground for a short before power is applied.
- [ ] Confirm the board revision, ball map revision and part list match the
      frozen IO-5 and IO-6 records.

### Stage 1 - Power-up and rail checks

- [ ] Apply power with a current limit. Record input current and check for
      a fault or overcurrent.
- [ ] Measure every rail: core **TBD**, 3.3 V, PHY control **TBD**, LPDDR5
      VDD1 1.8 V, VDD2 1.05 V and VDDQ 0.5 V (or the DDR4 rails).
- [ ] Confirm the rail sequence, power-good signals and reset release order.
- [ ] Check ripple, thermal rise and regulator stability. Record any rail
      that is out of limit.

### Stage 2 - Clock, reset and JTAG

- [ ] Confirm the 400 MHz clock at the clock test point. Record frequency,
      level, slew and jitter with the approved probe method.
- [ ] Confirm reset stays asserted until all rails and the clock are valid,
      then releases in the expected order.
- [ ] Connect the JTAG probe. Read IDCODE and verify the boundary-scan chain.
- [ ] Confirm `test_mode` default and the boot strap default.
- [ ] Read the boot status pins and confirm they reach the expected state.

### Stage 3 - I/O loopback and slow I/O

- [ ] Use the loopback fixture or board path to drive the slow outputs and
      read the inputs through the boundary-scan chain.
- [ ] Check every signal in the JTAG, clock, reset, boot, test and
      status/debug group for stuck-at, open and short faults.
- [ ] Confirm outputs go to the expected state while reset is asserted and
      while the die is held in test mode.
- [ ] Confirm the JTAG isolation buffer and pull resistors work with the
      board powered and powered down.

### Stage 4 - Memory initialization, training and calibration

- [ ] Confirm the memory rails and reset are valid before PHY init starts.
- [ ] Start PHY init and training. Record the start time, busy time, done or
      fail state, and any fail code.
- [ ] Confirm training passes at the target rate: LPDDR5 x16 at 6400 MT/s,
      or DDR4 x16 at 3200 MT/s for the fallback.
- [ ] Check calibration status, including ZQ calibration.
- [ ] Confirm that no memory traffic is accepted before training passes.
- [ ] If training fails, record the fail code, retry result and the PHY
      vendor debug procedure before changing the board or parts.

### Stage 5 - Memory BIST, copy and ECC

- [ ] Run the PHY BIST or memory test mode at the target rate. Record the
      pattern, address range, result and run time.
- [ ] Run a write/read copy test through the Path B controller and DRAM
      window. Record the configuration and clock.
- [ ] Run a GEMM test through the DRAM window and record the result.
- [ ] Inject a single-bit error and confirm it is corrected and counted.
- [ ] Inject a double-bit error and confirm it is detected and reported with
      the Path B error policy. The exact per-request signaling is **TBD**
      from Path B.
- [ ] Record memory error counters, training status and fail codes in the
      bring-up log.

### Stage 6 - System smoke and soak

- [ ] Run the software boot path and a stream or GEMM workload through the
      DRAM window.
- [ ] Run a soak test at nominal voltage and temperature while logging
      errors, resets and current.
- [ ] Record power at each rail under idle, copy and GEMM load.
- [ ] Repeat the memory training and copy test at the specified voltage and
      temperature corners.
- [ ] Label every result with board revision, part, memory standard, rate,
      channel width, core clock, ECC policy and whether it is prototype,
      board measurement or simulation.

---

## 5. Manufacturing test plan

### 5.1 Test flow

| Step | Test | Access | Pass criteria | Notes |
|---|---|---|---|---|
| MT-1 | Visual and assembly check | Inspection | No shorts, missing parts or placement faults | First article and production |
| MT-2 | Rail short and voltage check | Rail test points and fixture supply | Every rail in tolerance, no overcurrent | Limits from IO-6 and board PI |
| MT-3 | Boundary-scan structural test | JTAG header and TAP | IDCODE correct, chain intact, no pin open or short | Uses BSDL; first article and production |
| MT-4 | Clock and reset check | Test points or fixture | Clock at 400 MHz, reset release order correct | May be sampled or full test in production |
| MT-5 | I/O loopback | Loopback fixture or board path | Every slow I/O group passes | First article; production coverage **TBD** |
| MT-6 | Memory training and calibration | PHY training, JTAG status readout | Training done at target rate, calibration done, no fail code | First article and production |
| MT-7 | Memory BIST and ECC check | PHY BIST and controller test | BIST pass, copy pass, ECC injection detected | First article full; production depth and time **TBD** |
| MT-8 | Functional smoke | JTAG debug or software load | Boot status and copy test pass | First article; production optional per test time |

### 5.2 Test limits and records

- [ ] Each test has a numeric limit or a pass/fail definition before the
      fixture is built. Limits come from IO-1, IO-4, IO-5, IO-6 and the
      board PI review, not from a single sample.
- [ ] The test log records board serial number, board revision, rail
      voltages, current, training status, fail code and BIST result.
- [ ] A fail stops the flow and records the failing stage. Retest and repair
      rules are defined before production screening starts.
- [ ] First-article test runs all stages. Production test selects the minimum
      set that covers the structural and memory-channel faults, with the
      coverage matrix in §5.3.
- [ ] Test time, fixture count and test cost are recorded for review. No
      fixture or test service is ordered by this plan.
- [ ] Test software and test limits are revision-controlled with the board
      and pinout revisions.

### 5.3 Coverage matrix

| Fault class | Boundary scan | I/O loopback | Memory training/BIST | ECC injection | Power/clock checks |
|---|---|---|---|---|---|
| Slow I/O pin open or short | Yes | Yes | No | No | No |
| JTAG chain or TAP fault | Yes | Partial | No | No | No |
| Power rail short or wrong voltage | No | No | Partial | No | Yes |
| Clock or reset fault | Partial | Partial | No | No | Yes |
| Memory pin or device fault | No | No | Yes | Partial | Partial |
| Memory training or calibration fault | No | No | Yes | No | Partial |
| ECC logic or error path fault | No | No | Partial | Yes | No |

Mark each cell **Yes**, **Partial** or **No** and add the specific test ID
before the IO-7 gate closes. The matrix is the check that no required pin
group is left without a bring-up test.

---

## 6. Probe access and fixture checklist

- [ ] Test points from IO-6 exist for JTAG, clock, reset, boot, test mode,
      status/debug, ground and every power rail.
- [ ] Every test point is labeled with its net name and has a ground return
      point nearby.
- [ ] Current measurement is possible for the main rails without cutting
      traces or disturbing high-speed signals.
- [ ] The JTAG header is accessible with the board in its fixture and does
      not conflict with the memory device or thermal hardware.
- [ ] The loopback fixture or board loopback path reaches every slow I/O
      signal and does not load the clock or reset lines.
- [ ] Probe access avoids long stubs on DQ, DQS, CK and WCK. Eye or timing
      measurements use the PHY test mode, approved test points or a test
      coupon.
- [ ] The fixture keeps the board ground and power connections short and
      does not create a ground loop.
- [ ] Probe and fixture contacts are ESD-safe and do not damage the test
      points or the BGA.
- [ ] The fixture is keyed so the board cannot be inserted backwards.
- [ ] The test fixture placement matches the board keep-outs and mounting
      holes from IO-5 and IO-6.

---

## 7. IO-7 gate checklist and deliverables

Mark each line **Pass**, **Fail** or **Open**.

- [ ] Every pin group in the electrical interface spec has at least one
      bring-up test.
- [ ] Boundary-scan chain and BSDL are defined for the slow digital I/O.
- [ ] I/O loopback method and fixture path are defined for every slow I/O
      signal.
- [ ] PHY training, calibration, BIST and fail-code readout are defined.
- [ ] Memory copy, GEMM and single-bit and double-bit ECC injection tests
      have pass/fail criteria.
- [ ] Test-mode isolation and any extra DFT port needs are recorded.
- [ ] Test points and fixture access are defined and do not break signal
      integrity or the ESD ring.
- [ ] Manufacturing test flow, limits, records and coverage matrix are
      written and reviewed.
- [ ] Every **Open** line has an owner and a target step.
- [ ] No fixture, probe or test purchase is placed by this step.

Deliverables for this step:

1. Bring-up test spec and log template for Stages 0 through 6.
2. Manufacturing test flow with MT-1 through MT-8 and test limits.
3. Coverage matrix with every cell marked.
4. Die and package DFT requirements and BSDL reference.
5. Probe and fixture access list, linked to IO-5 and IO-6.
6. Open-item list with owner and target step.

---

## 8. Open items

1. PHY test, training, calibration, BIST and fail-code access through the
   PHY boundary and JTAG readout.
2. Boundary-scan chain contents and BSDL availability from IO-2.
3. Whether any extra scan or MBIST test port is needed; if yes, update IO-1
   and IO-5.
4. `test_mode` behavior, default level and allowed board control.
5. Loopback fixture type: board links, header and cable, or pogo fixture.
6. Memory BIST pattern, address coverage and production test depth.
7. ECC injection method and the Path B error-reporting policy.
8. Probe access and fixture design, including current-measurement method.
9. Numeric test limits and production test time **TBD** from board PI and
   the first-article results.
10. ESD, clock and analog test pads needed for characterization.
11. Whether first-article bring-up uses the LPDDR5 interface or the DDR4
    fallback, and the changed test limits if it changes.
