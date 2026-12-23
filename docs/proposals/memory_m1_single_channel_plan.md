# M1 Implementation Plan — Config-Driven Single-Channel Memory Baseline

**Status:** Proposal. Planning only. No RTL, configuration, model or vendor
change is authorized by this document.
**Date:** 2026-12-23.
**Parent:** [H100 / H200 Memory Alignment Plan](h100_h200_memory_alignment.md) §4 M1.
**Scope:** move single-channel DRAM part selection from environment variables
into `VX_config.toml`, pass it through SimX/`DramSim`, and record one measured
single-channel stream baseline. HBM3e/H100/H200 profiles, multi-stack work and
shared LLC work stay behind the product gate.

---

## 1. Milestone goal

One SimX build selects its DRAM part from the generated configuration, prints
the selected part, runs the `copybuf` stream workload on one channel, and prints
a measured byte rate. A mismatched part configuration fails at startup with a
clear error. Existing default configurations keep the current HBM2 part so
existing runs do not move.

Out of scope for M1:

- New HBM3e, H100 or H200 profiles.
- Multi-stack or multi-channel model work.
- Shared LLC sizing or 50 MB cache work.
- RTL controller timing, refresh and ECC changes (M2).
- Changing default SimX cycles or existing perf baselines.

---

## 2. Configuration fields

All fields live in `[platform_memory]` in `VX_config.toml`. Enum fields use the
existing `[[enum]]` mechanism in `ci/gen_config.py`.

### New single-channel part fields

| Field | Type | Default | Allowed values | Consumer |
|---|---|---|---|---|
| `VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD` | string enum | `HBM2` | `HBM2`, `HBM3`, `LPDDR5`, `DDR4` | `DramSim`, log |
| `VX_CFG_PLATFORM_MEMORY_DRAM_ORG` | string enum | `HBM2_8Gb` | `HBM2_8Gb`, `HBM3_8Gb_8hi`, `LPDDR5_16Gb_x16`, `DDR4_8Gb_x16` | `DramSim` validation |
| `VX_CFG_PLATFORM_MEMORY_DRAM_TIMING` | string enum | `HBM2_2000Mbps` | `HBM2_2000Mbps`, `HBM3_6400Mbps`, `LPDDR5_6400`, `DDR4_1600J` | `DramSim` validation |
| `VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH` | integer bits | `128` | `16`, `64`, `128` | `DramSim` validation |
| `VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY` | integer Mb | `8192` | `8192`, `16384` | `DramSim` validation |

`VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH` is the DRAM channel pin width in
bits. It is not `VX_CFG_PLATFORM_MEMORY_DATA_SIZE`, which is the memory-bus block
size in bytes and stays `64`.

The allowed tuple in M1 matches the existing `kDramStandards` table in
`sim/common/dram_sim.cpp`:

| Standard | Org | Timing | Channel width | Density |
|---|---|---|---:|---:|
| `HBM2` | `HBM2_8Gb` | `HBM2_2000Mbps` | 128 | 8192 Mb |
| `HBM3` | `HBM3_8Gb_8hi` | `HBM3_6400Mbps` | 64 | 8192 Mb |
| `LPDDR5` | `LPDDR5_16Gb_x16` | `LPDDR5_6400` | 16 | 16384 Mb |
| `DDR4` | `DDR4_8Gb_x16` | `DDR4_1600J` | 64 | 8192 Mb |

Defaults select `HBM2` with 128-bit width and 8192 Mb density because this is
what `DramSim` selects today when no environment variable is set. This keeps
existing SimX cases on the same timing model.

### Existing fields used by M1

| Field | Current default | M1 use |
|---|---|---|
| `VX_CFG_PLATFORM_MEMORY_NUM_BANKS` | `2` | Number of model channels passed to `DramSim`; the single-channel case sets `1` |
| `VX_CFG_PLATFORM_MEMORY_DATA_SIZE` | `64` | Memory block size in bytes; no change |
| `VX_CFG_PLATFORM_MEMORY_DRAM_ENABLE` | `false` | RTL DRAM attachment switch; no change in M1 |
| `VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS` | `4` | Platform geometry; left unchanged in M1 |
| `VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP` | `4` | Platform geometry; left unchanged in M1 |
| `VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS` | `16` | Platform geometry; left unchanged in M1 |
| `VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS` | `4` | Platform geometry; left unchanged in M1 |
| `VX_CFG_PLATFORM_CLOCK_RATE` | `400` | Used only to convert cycles to GB/s in the stream report |

The LPDDR5 stream case sets the geometry fields explicitly to `4`, `4`, `16`
and `4` so the case does not depend on defaults.

Refresh and ECC mode fields are not added in M1. They have no SimX consumer
until M2. Adding them now would create dead configuration knobs.

### Validation rules

At `DramSim` construction, validate the selected tuple against `kDramStandards`:

1. The standard name must exist.
2. The org must belong to that standard.
3. The timing preset must belong to that standard.
4. The channel width must equal the preset width.
5. The density must equal the preset density.

On any mismatch, fail before simulation starts with one message naming the
field, the configured value and the expected value. Do not fall back to another
part or silently accept a legacy environment variable.

---

## 3. SimX and shared model changes

### `sim/common/dram_sim.cpp`

- Include the generated `VX_config.h`.
- Remove the `VX_DRAM_STD`, `VX_DRAM_ORG`, `VX_DRAM_TIMING`,
  `VX_DRAM_CHANNEL_WIDTH`, and `VX_DRAM_DENSITY` environment-variable reads.
- Convert the enum tokens from `VX_config.h` to strings with small helper
  functions, using the generated `VX_CFG_*_<VALUE>` selection macros.
- Select the existing `kDramStandards` entry from the configured standard.
- Validate the remaining configured fields against that entry as in §2.
- Keep the existing `DRAM: std=... org=... timing=... channel_width=...
  density=...Mb tx=...B channels=...` output line format so existing parsers
  keep working.
- Keep `DRAM_TRACE` as an opt-in debug trace path. It does not select the
  memory part.

### `sim/simx/mem/memory.cpp` and `sim/simx/processor.cpp`

No new public configuration structure is needed. `sim/simx/mem/memory.cpp`
already constructs `DramSim` with:

- `config.num_banks`, which comes from
  `VX_CFG_PLATFORM_MEMORY_NUM_BANKS`;
- `config.block_size`, which comes from `VX_CFG_MEM_BLOCK_SIZE`;
- `config.clock_ratio`, which comes from `MEM_CLOCK_RATIO`.

Keep these values unchanged. Add one startup check in the SimX memory setup
that `num_banks >= 1`, so an invalid channel count fails with a clear message.
The single-channel test case sets `NUM_BANKS=1`.

`DramSim` is shared by SimX, RTLSim, OPAE and XRT simulation. Because the
selected part comes from `VX_config.h`, all callers inherit the same values
without changing their constructor calls. Build-check SimX and at least one
RTL driver after the change to catch include and link errors.

### `ci/dram_stream_case.py`

- Remove all writes to `VX_DRAM_*` environment variables.
- Inherit `CONFIGS` and the rest of the environment and pass it to
  `./ci/blackbox.sh` unchanged.
- Treat `--std`, `--org`, `--timing`, `--channel-width`, `--density` and
  `--channels` as **expected** values for checking the output, not as inputs
  to the model.
- Extend the model-line check to include density and channel count.
- Add `--expect-error` mode. In this mode the command must fail before the
  workload runs, and the error must name the mismatched field and both values.
- Keep the byte-rate calculation: moved bytes divided by SimX cycles, scaled by
  the stated clock. Print the full part configuration and label the result as a
  SimX model whole-run rate.

### Config generation

Add the five new fields and their `[[enum]]` entries to `VX_config.toml`. The
existing `ci/gen_config.py` path generates the C++ and Verilog headers. After
the edit, re-run `../configure` in `build32` so `build32/sw/VX_config.h` is
regenerated before building SimX. Do not inject `-D` overrides to work around a
stale header.

---

## 4. Test cases

All cases run from `build32/`. The stream case runs `copybuf` on SimX with one
channel and `-n65536`.

### Case 1: `dram:stream-lpddr5-x16`

Update the existing case in `ci/testcases/dram.yaml`.

Configuration:

```text
-DVX_CFG_PLATFORM_MEMORY_NUM_BANKS=1
-DVX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_LPDDR5
-DVX_CFG_PLATFORM_MEMORY_DRAM_ORG_LPDDR5_16Gb_x16
-DVX_CFG_PLATFORM_MEMORY_DRAM_TIMING_LPDDR5_6400
-DVX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH=16
-DVX_CFG_PLATFORM_MEMORY_DRAM_DENSITY=16384
-DVX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS=4
-DVX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP=4
-DVX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS=16
-DVX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS=4
```

Run:

```text
VX_DRAM_STD=HBM2 VX_DRAM_ORG=HBM2_8Gb VX_DRAM_TIMING=HBM2_2000Mbps \
VX_DRAM_CHANNEL_WIDTH=128 VX_DRAM_DENSITY=8192 \
python3 ci/dram_stream_case.py \
  --std LPDDR5 --org LPDDR5_16Gb_x16 --timing LPDDR5_6400 \
  --channel-width 16 --density 16384 --channels 1 \
  --clock-mhz 400 --args=-n65536
```

The legacy environment values are deliberately wrong. The case passes only if
the compiled configuration wins and the selected part is LPDDR5.

Checks:

1. `copybuf` prints `PASSED!`.
2. The `DRAM:` line reports `std=LPDDR5 org=LPDDR5_16Gb_x16
   timing=LPDDR5_6400 channel_width=16 density=16384Mb ... channels=1`.
3. `moved` bytes and `cycles` are positive.
4. The case prints the moved bytes, cycles, bytes per cycle and GB/s at 400 MHz.
5. File the result, resolved configuration and command in
   `docs/evidence/memory-m1-lpddr5-stream-<date>/run-record.md`.

### Case 2: `dram:config-mismatch-rejected`

Add one negative case in `ci/testcases/dram.yaml`.

Configuration: use the same single-channel LPDDR5 settings except set
`VX_CFG_PLATFORM_MEMORY_DRAM_ORG_HBM2_8Gb`, which does not belong to `LPDDR5`.

Run:

```text
python3 ci/dram_stream_case.py --expect-error \
  --std LPDDR5 --org HBM2_8Gb --timing LPDDR5_6400 \
  --channel-width 16 --density 16384 --channels 1
```

Checks:

1. The simulation fails before any workload runs.
2. The error names `DramSim`, the configured org `HBM2_8Gb` and the expected
   org for `LPDDR5`.
3. The case does not accept a fallback to HBM2.

### Case 3: existing default regression guard

Run existing SimX smoke and parity cases with the default configuration and no
`VX_DRAM_*` environment variables. The default standard must remain `HBM2`
with channel width 128 and density 8192. Existing cycles and perf baselines
must not move. This is a regression check, not a new test file.

---

## 5. Work order and gate

1. Add the five fields and enum entries to `VX_config.toml`.
2. Re-run `../configure` and confirm the generated `VX_config.h` contains the
   new macros.
3. Change `sim/common/dram_sim.cpp` to select and validate from the config;
   remove legacy selection variables.
4. Update `ci/dram_stream_case.py` and `ci/testcases/dram.yaml`.
5. Build SimX and one RTL driver; run the two DRAM cases and one existing
   default SimX smoke case.
6. File the LPDDR5 stream baseline with its resolved configuration and
   measured GB/s.

**Gate to pass M1:** config selection is the single source of truth; the
LPDDR5 single-channel stream case reports a measured rate; a mismatched part
fails clearly; default HBM2 behavior and existing SimX cycles do not move; no
HBM3e, multi-stack or LLC work is added.
