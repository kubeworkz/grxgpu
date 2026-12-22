# SimX vs RTL load_lat cycle breakdown

This note records the completed cycle breakdown for `load_lat` on `sgemv -m16 -n64`
against the baseline `build32` configuration. The measurements trace the same
representative first-miss and last-hit loads in SimX and RTL:

- First miss: `LW x14,x10,0x0`, PC `0x8000002c`, address `0x12000`
- Last hit: `FLW f2,x13,0x4`, PC `0x800000b4`, address `0x110fc`

The RTL trace used temporary instrumentation in `sim/rtlsim/processor.cpp` and
the baseline generated Verilator objects. The temporary files were removed, and
the baseline `librtlsim.so` and `libsimx.so` were not modified.

RTL trace timestamps advance by 2 per clock cycle. Cycle offsets below are
`Δts / 2`, relative to the LSU request.

## First-miss load

| Stage | RTL `ts` | RTL offset (cycles) | SimX offset (cycles) |
|---|---:|---:|---:|
| LSU request fire | 459 | 0 | 0 |
| Lmem switch output | 461 | +1 | +4 |
| Coalescer accept | 463 | +2 | +5 |
| Adapter/cache request port1 | 465 | +3 | — |
| Adapter/cache request port0 via `dcr_flush` | 467 | +4 | — |
| Bank0 `core_req_fire` | 465, 467 | +3, +4 | +8, +9 |
| Bank0 S0 lookup / MSHR allocate | 467, 469 | +4, +5 | +10, +11 |
| Bank0 S1 commit / MSHR finalize; `mreq_queue.push` | 469, 471 | +5, +6 | +10 |
| Bank0 `mreq_queue.pop` | 471 | +6 | — |
| Top-level DRAM read request (`MEM0`, line `0x240`, tag `0x32`) | 481 | +11 | +16 |
| Top-level DRAM response (`MEM0`, tag `0x32`) | 573 | +57 | +71 |
| Cache return path → bank0 fill (`mem_rsp_fire`, `fill_enable`, `fwd_stage`) | 585 | +63 | +76 |
| Bank0 fill-forward (`fwd_active_r`, `fwd_head`, `fwd_fire`) | 587 | +64 | +78/+79 |
| Core response port response | 591, 593 | +66, +67 | +79, +80 |
| LSU response / pending clear | 597, 599 | +69, +70 | +80, +81 |

Corrected finding: the first-miss load uses **one bank0 fill**. Both coalesced
8-byte cache requests target the same cache line in bank0. The first request
misses and fills the line; the second request sees the pending MSHR and uses the
same fill-forward chain. The fill-forward path returns two forwarded responses
from that single fill.

## Last-hit load

| Stage | RTL `ts` | RTL offset (cycles) | SimX offset (cycles) |
|---|---:|---:|---:|
| LSU request fire | 8561 | 0 | 0 |
| Lmem switch output | 8563 | +1 | +2 |
| Coalescer accept | 8565 | +2 | +3 |
| Adapter/cache request port1 / port0 | 8567, 8569 | +3, +4 | +6, +7 |
| Bank1 `core_req_fire` | 8567, 8569 | +3, +4 | +6, +7 |
| Bank1 S0 lookup | 8569, 8571 | +4, +5 | — |
| Bank1 S1 hit (`eff_hit_stc=1`) | 8571, 8573 | +5, +6 | +9, +10 |
| Bank1 core-response queue enqueue | 8571, 8573 | +5, +6 | — |
| Cache core port response | 8575, 8577 | +7, +8 | +9, +10 |
| LSU response / pending clear | 8581, 8583 | +10, +11 | +12, +14 |

Corrected finding: the last-hit load uses **two bank1 hits**. Both coalesced
8-byte requests target the same cache line in bank1. Neither request allocates
an MSHR miss, issues a memory request, or performs a fill.

## Module comparison

| Path segment | First miss: RTL | First miss: SimX | Last hit: RTL | Last hit: SimX |
|---|---:|---:|---:|---:|
| Front-end LSU → cache bank accept | 3–4 cycles | 8–9 cycles | 3–4 cycles | 6–7 cycles |
| Bank lookup/MSHR to fill request | 2–3 cycles | ~2 cycles | 2 cycles | 3 cycles (accept → core response) |
| Bank accept → top-level DRAM request | 8 cycles | 7–8 cycles | none | none |
| DRAM latency | 46 cycles | 55 cycles | none | none |
| DRAM response → bank fill | 6 cycles | 5 cycles | none | none |
| Fill → core response | 3–4 cycles | 3–4 cycles | none | none |
| Core response → LSU return | 3 cycles | 1 cycle | 3 cycles | 3–4 cycles |
| Total LSU request → LSU response | 69–70 cycles | 80–81 cycles | 10–11 cycles | 12–14 cycles |

The RTL first-miss path is shorter mainly in the request front-end, bank request
path, and DRAM latency. The fill-forward and core-response stages match SimX
closely. The last-hit path is shorter mainly in the LSU-to-bank request path,
while the RTL bank-hit response path adds one cycle. These measured differences
are consistent with SimX reporting the higher aggregate `load_lat`.
