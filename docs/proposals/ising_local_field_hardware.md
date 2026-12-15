# GRX-G100 hardware for the batched Ising local-field kernel

**Status:** Proposal. No RTL, SimX, driver, or sysroot change is built.
**Scope:** TCU/DXA operand path, build configuration, and command-processor
concurrency for the GRXCP batched Ising local-field kernel.
**Related:** [GRXCP software plan](https://github.com/kubeworkz/grxcp/blob/main/docs/designs/ising_local_field_kernel.md),
[command processor design](../designs/command_processor.md),
[TCU and WGMMA design](../designs/tensor_core_wgmma_engine.md),
[DXA async copy and multicast design](../designs/dxa_async_copy_multicast.md).

## 1. Workload and current state

The GRXCP kernel computes local fields and energies for `B` Ising spin states.
`J` is a symmetric `N x N` int8 coupling matrix, `h` is an `N` int8 field
vector, and `S` is an `N x B` int8 spin matrix with entries `-1` or `+1`.
Local fields `F = J * S` accumulate in exact int32. Energies accumulate in
exact int64.

The hot step is a GEMM with the same coupling matrix `J` across many sweeps
and spin-update batches. When `B` is small, the reuse of `J` per byte is low,
and each call stages `J` and `S` through DXA descriptors again.

GRXCP uses `grxblasGemmEx` int8 to int32 for the tensor path. That path needs
a TCU built with int8. In [VX_config.toml](../../VX_config.toml) today,
`VX_CFG_TCU_FP16_ENABLE` is true, while `VX_CFG_TCU_INT8_ENABLE` and
`VX_CFG_TCU_INT4_ENABLE` are false. GRXCP consumes an installed sysroot and
cannot change these build choices itself.

No new RTL is required for v0 if the existing int8 TCU path passes the gate.

## 2. Requests to grxgpu

| Item | Kind | Needed for v0? |
|---|---|---|
| INT8 TCU sysroot validation | Build configuration and verification | Yes |
| INT4 coupling path | TCU configuration and RTL/SimX validation | No; follow-on |
| Reusable A operand descriptor or staging | DXA/TCU change | No; optimization |
| QMD atomic launch and multi-queue concurrency | CP and driver change | No; optimization |

### 2.1 Validate an INT8 TCU sysroot (v0 precondition)

Build and install a sysroot with `VX_CFG_TCU_INT8_ENABLE` enabled. Run the
int8-times-int8-to-int32 GEMM path end to end on `simx` and `rtlsim`. Fix any
TCU, DXA, RTL, or SimX defect found on that path in grxgpu. On that sysroot,
`grxblasGetTensorTypes` must report `GRXBLAS_TENSOR_INT8`.

This is configuration and verification if the existing path is correct. It is
a hardware or driver fix only if the gate finds a defect. The default build
may stay unchanged; GRXCP checks the reported type mask and refuses the tensor
path when the bit is absent.

**Gate:** bitwise match against the GRXCP CPU reference, and `simx` and
`rtlsim` parity for instruction and cycle behavior under the repository's
model-parity rule.

### 2.2 Validate the INT4 coupling path (follow-on)

`VX_CFG_TCU_INT4_ENABLE` exists and is off. No end-to-end int4 GEMM gate
exists yet. Validate or complete the int4-input, int32-accumulate TCU path on
`simx` and `rtlsim`, document the packing and input range, and provide a
sysroot build option. Fix RTL or SimX gaps in grxgpu.

An int4 coupling element uses half the storage of int8, so `J` traffic halves.
This is a bandwidth optimization, not a v0 dependency. GRXCP would add the
packing and GEMM type support in its own software work.

**Gate:** bitwise match against an exact integer reference, type mask reports
INT4 only when enabled, and `simx` and `rtlsim` parity.

### 2.3 Reuse the A operand across repeated GEMMs (optimization)

Today `grxblasGemmEx` programs the DXA descriptor slots and stages `J` on every
call. A repeated sweep with the same `J` pays for that again. Add a mode that
keeps the A descriptor and staged `J` reused when base address, shape, type,
and slots are unchanged. Invalidate the kept state on unmap, free, slot move,
or any descriptor reprogram.

**Gate:** the reused path returns the same bits as a fresh descriptor path.
An invalidation test must prove changed state is not reused. Keep `simx` and
`rtlsim` parity.

### 2.4 Real stream concurrency (optimization)

The command processor currently serializes launches. The existing roadmap
items in [the command processor design](../designs/command_processor.md) call
for a QMD-style atomic `CMD_LAUNCH` and multi-queue support. Landing those
items lets the Ising loop overlap the next batch's field GEMM with the current
batch's energy kernel on a second stream.

This is a shared command-processor change, not an Ising-only instruction.
**Gate:** a two-stream run overlaps work and matches the serial result, with
`simx` and `rtlsim` parity.

## 3. Not requested for v0

- No custom spin-dot-product silicon and no new datapath.
- No analog or PTA GEMM for exact integer fields. An analog path would need
  its own flag and gate.
- No hardware PRNG, no FP64 path, and no global-atomic requirement. The
  GRXCP energy kernel writes one value per candidate without atomics.

## 4. Split with GRXCP

GRXCP owns quantization, packing, capability checks, the CPU reference, the
SIMT path, the energy kernel, API mapping, and all conformance gates. It sends
this proposal and does not patch grxgpu source.

grxgpu owns the sysroot configuration, any TCU, DXA, or CP changes, and the
`simx` and `rtlsim` parity evidence for those changes. A missing flag stays a
reported missing capability; GRXCP refuses the tensor path rather than hiding
a fallback.
