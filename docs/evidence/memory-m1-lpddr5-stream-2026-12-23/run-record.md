# M1 DRAM stream — LPDDR5 and default HBM2, SimX, 2026-12-23

Runs for the M1 single-channel DRAM configuration change. Both runs use the
SimX timing model in `build32` with `--xlen=32`. They are model results, not
silicon or RTL measurements.

## Case 1: LPDDR5 single-channel stream

### Command

Run from `build32`:

```bash
VX_XLEN=32 python3 -m pytest ci/test_runner.py -m dram -q --strict-markers -s
```

The LPDDR5 case ran this command from `ci/testcases/dram.yaml`:

```bash
VX_DRAM_STD=HBM2 VX_DRAM_ORG=HBM2_8Gb VX_DRAM_TIMING=HBM2_2000Mbps \
VX_DRAM_CHANNEL_WIDTH=128 VX_DRAM_DENSITY=8192 \
python3 ci/dram_stream_case.py \
  --std LPDDR5 --org LPDDR5_16Gb_x16 --timing LPDDR5_6400 \
  --channel-width 16 --density 16384 --channels 1 \
  --clock-mhz 400 --args=-n65536
```

The legacy `VX_DRAM_*` values are wrong on purpose. The run proves the
compiled `VX_config` values select the part.

### Resolved config

```text
VX_CFG_XLEN=32
VX_CFG_NUM_CLUSTERS=1
VX_CFG_NUM_CORES=4
VX_CFG_NUM_WARPS=8
VX_CFG_NUM_THREADS=32
VX_CFG_PLATFORM_CLOCK_RATE=400
VX_CFG_PLATFORM_MEMORY_NUM_BANKS=1
VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD=LPDDR5
VX_CFG_PLATFORM_MEMORY_DRAM_ORG=LPDDR5_16Gb_x16
VX_CFG_PLATFORM_MEMORY_DRAM_TIMING=LPDDR5_6400
VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH=16
VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY=16384
VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS=4
VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP=4
VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS=16
VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS=4
```

Blackbox shape: `--clusters=1 --cores=4 --warps=8 --threads=32`.

### Result

```text
copybuf vortex2: n=65536 buf=262144B moved=524288B
DRAM: std=LPDDR5 org=LPDDR5_16Gb_x16 timing=LPDDR5_6400 channel_width=16 density=16384Mb tx=32B channels=1
PERF: instrs=41088, cycles=44885, IPC=0.915
PASSED!
DRAM-STREAM: std=LPDDR5 org=LPDDR5_16Gb_x16 timing=LPDDR5_6400 width=16 density=16384Mb channels=1 moved=524288B cycles=44885 bytes_per_cycle=11.681 GBps=4.672 at 400 MHz (SimX model, whole-run rate)
```

Summary:

| Part | Channels | Moved bytes | Cycles | Bytes/cycle | GB/s at 400 MHz |
|---|---|---|---|---|---|
| LPDDR5 x16, 16 Gb, LPDDR5_6400 | 1 | 524288 | 44885 | 11.681 | 4.672 |

The DRAM case suite reported `2 passed, 591 deselected` (the LPDDR5 case and
the config-mismatch rejection case).

## Case 2: default HBM2 SimX regression

This run uses an existing default SimX case (`regression:copybuf-1`) with no
DRAM overrides and no `VX_DRAM_*` environment variables.

### Command

Run from `build32`:

```bash
VX_XLEN=32 python3 -m pytest ci/test_runner.py -k "copybuf-1" -q --strict-markers -s
```

The case runs `copybuf` with `-n4096` through `./ci/blackbox.sh --driver=simx`
using the default `VX_config.toml` settings.

### Resolved config

`CONFIGS=""` (default configuration). Relevant resolved values:

```text
VX_CFG_XLEN=32
VX_CFG_NUM_CLUSTERS=8
VX_CFG_NUM_CORES=16
VX_CFG_NUM_WARPS=4
VX_CFG_NUM_THREADS=4
VX_CFG_PLATFORM_CLOCK_RATE=400
VX_CFG_PLATFORM_MEMORY_NUM_BANKS=2
VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD=HBM2
VX_CFG_PLATFORM_MEMORY_DRAM_ORG=HBM2_8Gb
VX_CFG_PLATFORM_MEMORY_DRAM_TIMING=HBM2_2000Mbps
VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH=128
VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY=8192
VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS=4
VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP=4
VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS=16
VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS=4
```

### Result

```text
copybuf vortex2: n=4096 buf=16384B moved=32768B
DRAM: std=HBM2 org=HBM2_8Gb timing=HBM2_2000Mbps channel_width=128 density=8192Mb tx=32B channels=2
PERF: instrs=22528, cycles=5636, IPC=3.997
PASSED!
```

Summary:

| Part | Channels | Moved bytes | Cycles | IPC |
|---|---|---|---|---|
| HBM2 8 Gb, HBM2_2000Mbps, 128-bit | 2 | 32768 | 5636 | 3.997 |

The run reported `1 passed, 592 deselected`. The default selection remains HBM2
with 128-bit channel width, 8192 Mb density, and two channels. No earlier stored
cycle baseline for `copybuf-1` was found in the tree for a direct cycle diff.
