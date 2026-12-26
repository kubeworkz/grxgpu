# DRAM ECC Reporting and HBM3e ECC Policy

**Status:** Decision record. LPDDR5 per-channel reporting is implemented. The
HBM3e policy below is decided before any HBM3e profile or RTL path is written;
HBM3e implementation remains gated by Track H H0/H1 in
[H100 / H200 Memory Alignment Plan](../proposals/h100_h200_memory_alignment.md).
**Date:** 2026-12-24.
**Scope:** per-channel ECC counters and fault reporting for the existing DRAM
path, and the on-die/stack ECC forwarding and software-visible fault policy for
a future HBM3e path.

---

## 1. Existing SECDED path

The controller keeps the existing inline SECDED path unchanged:

- Each 64-bit data word uses a 64+8 Hsiao SECDED codeword. A 64 B block holds
  eight words; the eight check bytes for a block are stored in the reserved
  check-byte column (physical column 8), outside the dense logical block map.
- Reads fetch the data column and the inline check column, then check and
  optionally correct the block. Partial writes use the existing
  read-modify-write path; an uncorrectable read aborts the write and leaves the
  stored block unchanged.
- The controller reports corrected and uncorrected error flags per response.
  It increments the corrected or uncorrected counter once per response, not
  once per word. A single-bit error returns corrected data; a double-bit error
  is not silently corrected.
- The 32-bit counters are free-running and count on each response. Reset clears
  them. The per-channel fault-clear input clears sticky flags and the last
  syndrome but does not clear either counter.

## 2. Per-channel reporting decision

ECC state is independent per DRAM controller channel. No counter, sticky flag,
uncorrected flag or syndrome is summed or ORed across channels in hardware.

| Status | Shape | Meaning |
|---|---|---|
| `dram_ecc_corrected_count` | `VX_DRAM_CHANNELS * 32` bits | per-channel corrected response count; channel 0 is the low 32 bits |
| `dram_ecc_uncorrected_count` | `VX_DRAM_CHANNELS * 32` bits | per-channel uncorrected response count; channel 0 is the low 32 bits |
| `dram_ecc_fault_sticky` | `VX_DRAM_CHANNELS` bits | sticky any-fault flag per channel |
| `dram_ecc_fault_uncorrected` | `VX_DRAM_CHANNELS` bits | sticky uncorrected-fault flag per channel |
| `dram_ecc_last_syndrome` | `VX_DRAM_CHANNELS * 8` bits | last error syndrome per channel; channel 0 is the low 8 bits |

Simulation error injection has the same packed per-channel shape:
`ecc_inject_valid`, `ecc_inject_word`, `ecc_inject_lane`,
`ecc_inject_double` and `ecc_fault_clear`. Injection is gated by `SIMULATION`
and `ECC_INJECT_ENABLE`; the product top-level instance ties the injection
inputs low. Injection and clear on one channel must not change another
channel.

For `VX_DRAM_CHANNELS == 1`, the packed widths equal the original scalar
status widths, so the single-channel path and behavior are unchanged.

RTLSim reports one `DRAM_PHY` line per channel with that channel's counters,
sticky flags and syndrome, and prints the same per-channel ECC fields on
`DRAM_BW_CH` when channel counts exceed one. The summed `DRAM_BW` line remains
a bandwidth summary only; ECC status is never merged into it. A channel-level
report is valid only when every channel has its own line.

Software-visible fault behavior on the LPDDR5 path is the same contract as the
single-channel path:

- A correctable error returns corrected data, increments that channel's
  corrected counter, sets its sticky flag and records its syndrome. It does
  not raise a bus error or exception.
- An uncorrectable error increments that channel's uncorrected counter, sets
  its sticky and uncorrected flags, records its syndrome, and is never
  presented as corrected data. A partial-write read-modify-write is aborted.
- Sticky flags and syndrome clear only on reset or that channel's explicit
  clear. Counters clear only on reset. Clearing one channel does not affect
  any other channel.
- The baseline has no interrupt, trap, bus error, scrubber or automatic retry
  for ECC faults. Software observes per-channel status through the DCR status
  readout in §2.1; a per-request fault or interrupt path needs a separate
  decision.

### 2.1 DCR status readout

Software reads and clears per-channel status through the top-level DCR port.
The register map is in `VX_types.toml` `[dcr_dram]`. For channel `ch`, the base
address is `VX_DCR_DRAM_STATE_BEGIN + ch * VX_DCR_DRAM_CH_STRIDE`:

| Offset | Register | Access | Meaning |
|---|---|---|---|
| `VX_DCR_DRAM_CORRECTED_OFF` | corrected count | RO | free-running corrected response counter; cleared only by reset |
| `VX_DCR_DRAM_UNCORRECTED_OFF` | uncorrected count | RO | free-running uncorrected response counter; cleared only by reset |
| `VX_DCR_DRAM_FAULT_OFF` | fault status | RO | bit 0 sticky fault, bit 1 uncorrected fault, bits 15:8 last syndrome; other bits zero |
| `VX_DCR_DRAM_CLEAR_OFF` | fault clear | WO | write bit 0 = 1 to clear that channel's sticky flags and syndrome; counters unchanged |

Reads to a channel index at or above `VX_DRAM_CHANNELS` return zero. A clear
write affects only the addressed channel, and writing 0 does nothing. In
`Vortex.sv`, `VX_dram_status` snoops DCR requests, drives the attach
`ecc_fault_clear` inputs, and shares the DCR response path with the cluster
arbiter. SimX accepts this DCR range and returns zero because its memory model
has no inline ECC fault source.

## 3. HBM3e on-die and stack ECC policy

This policy is decided now. It does not authorize an HBM3e profile, timing
model or RTL path; those stay behind Track H H0/H1.

### 3.1 On-die ECC

HBM3e on-die ECC belongs to the DRAM die/stack and is opaque to the
controller. The baseline assumes the selected part's on-die ECC is enabled as
provided by the vendor; the controller does not configure, disable or replace
it. On-die corrected errors are not forwarded into the controller's corrected
counter, sticky flag or syndrome register. They must not be double-counted with
controller SECDED events.

If a selected HBM3e part exposes an optional error sideband pin or mode
register, it is not wired in the baseline. Adding visibility for it requires a
separate H1 addendum for that part, with its own status source so it cannot be
confused with the controller SECDED counters.

### 3.2 Stack and interface ECC

Each HBM3e channel/pseudo-channel keeps the existing controller 64+8 SECDED
path and independent per-channel state: corrected/uncorrected counters, sticky
and uncorrected flags, last syndrome and simulation injection. The controller
counts only errors detected by its own SECDED check on the data it receives.
On-die ECC events remain invisible; an error that escapes on-die ECC and is
observed by the controller SECDED check follows the same corrected or
uncorrected rule as LPDDR5.

A future multi-stack HBM3e path maps every channel/pseudo-channel to its own
status lane. Hardware never merges counters, ORs sticky flags or shares a
syndrome register across channels, pseudo-channels or stacks. Software may sum
per-channel counters when it needs a stack or device total.

### 3.3 Forwarding rules

1. On-die ECC corrections stay inside the HBM3e stack and are not forwarded.
2. Controller SECDED corrected/uncorrected events stay with the responding
   channel; the per-response flags remain internal to the attach/controller
   boundary and update that channel's status.
3. No channel-to-channel, pseudo-channel-to-pseudo-channel or
   stack-to-stack forwarding is allowed. A channel's clear input affects only
   that channel.
4. HBM3e simulation injection is per channel at the PHY read return, using the
   existing gated injection inputs. Product builds tie injection low. Physical
   on-die injection or vendor test modes are outside this baseline.

### 3.4 Software-visible fault behavior

The software-visible contract is the same per-channel contract as §2:

- A corrected error returns corrected data, increments that channel's
  corrected counter, sets its sticky flag and records its syndrome. No bus
  error or exception is raised.
- An uncorrectable error is not presented as corrected data. It increments
  that channel's uncorrected counter, sets its sticky and uncorrected flags,
  records its syndrome, and aborts a partial-write read-modify-write. The
  uncorrectable response flag stays internal in the baseline; software must
  treat data associated with an uncorrectable channel fault as invalid and
  must not rely on it.
- Fault clear is per channel and clears sticky flags and syndrome only.
  Counters clear only on reset. A software total across channels is a software
  sum of independent channel values.
- The baseline HBM3e path adds no interrupt, trap, bus error, poison encoding,
  scrubber or automatic retry. A future poison or precise fault mechanism must
  be decided separately before HBM3e product integration.

## 4. Open gate

Track H1 still needs the HBM3e profiles and a reviewed part/channel map. There
is no HBM3e part tuple, HBM multi-stack fabric, or HBM3e ECC RTL in this
change. Track L LPDDR5 remains the next product target. HBM3e stays closed
until the LPDDR5 multi-channel product has measured, passing memory fabric,
LLC behavior, a driver/runtime path and an approved area/power budget, plus
the Track H H-R/H0 evidence in the [H100 / H200 Memory Alignment Plan](../proposals/h100_h200_memory_alignment.md) §4 and [Physical Memory Path Selection](../proposals/g100_physical_memory_path_selection.md) §6. This decision does not
authorize HBM3e work.
