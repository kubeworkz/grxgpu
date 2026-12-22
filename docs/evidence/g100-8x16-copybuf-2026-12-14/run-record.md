# Copy-buffer bandwidth — 8×16, SimX, 2026-12-14

A cold-buffer device copy, used to get a measured memory rate instead of the
declared peak. Run on SimX at 8 clusters × 16 cores with the parity CONFIGS of
the graphics parity cases.

## Configuration

Resolved from the driver build line: 128 cores (8 clusters × 16),
4 warps per core, 4 threads per warp, `ISSUE_WIDTH` 4, `SOCKET_SIZE` 1,
L2 and L3 off, 16 KB dcache (write-through, 8 B word, 64 B blocks),
`VX_CFG_PLATFORM_CLOCK_RATE` 400.

## Command

```
cd ~/perfgate-mcast/build_mcast
CONFIGS="-DVX_CFG_EXT_TEX_ENABLE -DVX_CFG_EXT_RASTER_ENABLE -DVX_CFG_EXT_OM_ENABLE" \
  ./ci/blackbox.sh --driver=simx --app=copybuf --args="-n 1048576" \
                   --clusters=8 --cores=16
```

The app is `tests/regression/copybuf`. Each thread copies one word
(`dst[i] = src[i]`), so the kernel moves `2 × n × 4` bytes. Both runs verified
every word and printed `PASSED!`.

## Result

| Run | Bytes moved | Cycles | Bytes/cycle | GB/s at 400 MHz | GB/s at 2 GHz |
|---|---|---|---|---|---|
| n = 262,144 (1 MiB) | 2,097,152 | 868,088 | 2.42 | **0.97** | **4.83** |
| n = 1,048,576 (4 MiB) | 8,388,608 | 3,448,044 | 2.43 | **0.97** | **4.87** |

Derivation: `GB/s = bytes / (cycles / clock)`.

- 4 MiB: 8,388,608 / 3,448,044 = 2.433 B/cycle; × 400e6 = 0.97 GB/s;
  × 2e9 = 4.87 GB/s.
- 1 MiB: 2,097,152 / 868,088 = 2.416 B/cycle; × 400e6 = 0.97 GB/s;
  × 2e9 = 4.83 GB/s.

The two sizes agree within 0.7%, so the larger run is at a steady rate; the
1 MiB run is not a warm-cache outlier.

## What the figure says

- It is **1.1% of the 460 GB/s peak** that `VX_CFG_PLATFORM_MEMORY_PEAK_BW`
  declares (4.87 / 460). The declared peak is 1,150 B/cycle at the 400 MHz
  clock; the copy reaches 2.43 B/cycle.
- The copy issues 131,072 block transactions (8,388,608 / 64 B) over 3,448,044
  cycles: one transaction every 26 cycles for the whole chip, 0.02 B/cycle per
  core. The limit is the wait for data, not the bus width.
- The rate is the same at both sizes because both are cold streams: each core
  reads its own slice once and never reads it again, and the write-through
  dcache sends every store to memory.

## Caveats

- This is the SimX timing model, not silicon and not the RTL. No rtlsim run was
  made for this record.
- One launch per size. The host upload and readback sit outside the reported
  cycles; only device cycles are counted.
- The clock is the 400 MHz model clock. The 2 GHz column applies the design
  clock to the same cycle count, so it says what the same rate would be at that
  clock, not what the model measured.
- The device driver was rebuilt by the same command, so the 8×16 model and the
  runtime carry the same CONFIGS.

## Logs

`copybuf-1mib-simx.log` and `copybuf-4mib-simx.log` hold the app echo and the
`PERF` summary line of each run. The rest of each run log is the driver compile
and is not copied here.
