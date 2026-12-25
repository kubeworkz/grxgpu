# HBM3e re-open gate record — 2026-12-25

Record for task #8: keep the HBM3e gate separate from the LPDDR5 product
path. This record documents the gate and the source audit. It is a
documentation gate, not a silicon, board or HBM3e validation result.

## 1. Worktree and change set

- Worktree: `/mnt/c/Users/kubew/.freebuff/worktrees/47822b9e/grxgpu`
- Branch: `dxa-credit-fix`
- Base commit: `88df373eb` (`Align remaining physical-interface docs with memory path budget`)
- No RTL, configuration, model, package, board or test changes are in this
  task.

Documents updated for the gate:

```text
docs/proposals/h100_h200_memory_alignment.md
docs/proposals/g100_physical_memory_path_selection.md
docs/designs/dram_ecc_reporting.md
docs/proposals/dram_path_b.md
docs/proposals/g100_hopper_parity.md
docs/proposals/memory_l1_two_channel_lpddr5_plan.md
```

## 2. Gate decision

HBM3e is Track H, a separate stretch path. It is not the next product target.
HBM3e stays closed until the LPDDR5 multi-channel product has all four Track L
re-open prerequisites:

1. **Measured, passing memory fabric.** Four-channel LPDDR5 target (and
   two-channel bring-up where applicable) stream/copy cases report measured
   GB/s with full configuration. Training/init, parity, refresh and ECC gates
   pass. Results state model, board or silicon and include no failing
   memory-fabric gate.
2. **LLC behavior.** Shared-LLC behavior for the LPDDR5 product is measured
   and recorded, or a product decision records that no shared LLC is added.
   Sizing comes from measurement, not from an HBM-class cache target.
3. **Driver/runtime path.** The driver and runtime load and run a stated
   workload through the multi-channel DRAM window on the product build path,
   with status, telemetry and error reporting. JTAG-only or model-only results
   do not count.
4. **Approved area/power budget.** Product decision approves the LPDDR5
   multi-channel area, power, package and thermal budget for the target
   configuration. HBM3e estimates do not substitute for this approval.

After these four prerequisites, the separate H0/H1/H4 supplier and physical
evidence still applies: HBM3e PHY, silicon interposer, package, thermal and
PDK evidence, timing/channel profile, power delivery and SI/PI, and the ECC
policy already recorded in [DRAM ECC Reporting](../../designs/dram_ecc_reporting.md).

Gate links:

- [H100 / H200 Memory Alignment Plan](../../proposals/h100_h200_memory_alignment.md) §4 Track H (H-R, H0-H4)
- [G100 Physical Memory Path Selection](../../proposals/g100_physical_memory_path_selection.md) §6
- [Path B DRAM proposal](../../proposals/dram_path_b.md) §7 Step B4
- [G100 / Hopper Parity](../../proposals/g100_hopper_parity.md) §10 B4
- [Track L1 Two-Channel Plan](../../proposals/memory_l1_two_channel_lpddr5_plan.md) scope gate note

## 3. Source audit

Commands run from the worktree root on 2026-12-25:

```bash
git grep -n -i 'hbm3e' -- VX_config.toml sim/common sim/simx \
  hw/rtl/mem ci/testcases tests/regression
grep -n 'VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD' VX_config.toml
grep -n 'supported:' sim/common/dram_sim.cpp
```

Findings:

- `VX_config.toml` has no HBM3e DRAM standard option. The selectable standard
  list is `HBM2`, `HBM3`, `LPDDR5` and `DDR4`; the default remains `HBM2`.
- The only HBM3e match in the audited code/config/test paths is a future-work
  comment in `VX_config.toml`. There is no HBM3e profile, part tuple,
  multi-stack model or HBM3e RTL target in those paths.
- `sim/common/dram_sim.cpp` reports supported standards as
  `HBM2, HBM3, LPDDR5, DDR4`. Existing HBM2/HBM3 tests and models are not
  changed by this task.

## 4. Checks

- Relative links in the six updated documents and this record resolve.
- Edited documents store LF line endings.
- `git diff --check` passes with no whitespace errors.
- No tests were run because this task changes documentation and gate records
  only.
