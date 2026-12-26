# GRXGPU G100

GRXGPU G100 is an open-source RISC-V GPU built on the Vortex architecture. It is a **GPU** — not a GPGPU — with hardware tensor cores, warp-group matrix multiply-accumulate (WGMMA), a data transfer accelerator (DXA), and a graphics fixed-function pipeline.

GRXGPU extends Vortex's RISC-V ISA with GPU-native instructions: WGMMA for dense matrix math, DXA for asynchronous tile fetches from global memory into shared memory, and structured sparsity support. The result is a GPU that can run tensor-core GEMM, ray tracing, and graphics workloads on a configurable RISC-V core mesh.

## Architecture

- **Core mesh**: N independent RISC-V cores, each a full in-order pipeline with hardware threads
- **Tensor cores (TCU)**: per-core WGMMA units supporting fp32, fp16, bf16, tf32, fp8, bf8, and 2:4 structured sparsity
- **DXA**: hardware data transfer accelerator for asynchronous 2D tile fetches (global → shared memory)
- **Graphics pipeline**: rasterizer, texture units, output mergers
- **Ray tracing**: BVH traversal, ray-box and ray-triangle intersection
- **Memory**: per-core LMEM, optional L1/L2/L3 caches, DSMEM for cross-core communication
- **Command Processor**: hardware-accelerated kernel dispatch and management

## Memory Controller and Board Electrical Path

The G100 memory path is planned around LPDDR5 x16 at 6400 MT/s. The four-channel product target has a peak bandwidth of 51.2 GB/s. Two-channel bring-up has a peak of 25.6 GB/s. DDR4 x16 at 3200 MT/s is the fallback. The controller uses the 400 MHz core clock and a 4:1 gearbox to the 1600 MHz command clock (CK). The memory PHY is a supplier block, not part of this RTL. It handles the 3200 MHz write clock (WCK), pin drive, termination and training. See the [Path B memory controller proposal](docs/proposals/dram_path_b.md).

The controller design includes:

- Request queue, per-bank command queues, first-ready first-come-first-served (FR-FCFS) scheduling with open-row policy, read/write turnaround, and a write buffer with a drain threshold
- All-bank refresh, an init and training sequence, and a standard command and data interface to the PHY
- Inline single-error correction and double-error detection (SECDED) ECC on 64 B blocks. Each 64-bit word has 8 check bits. Partial writes first read the block, then write it back.
- Per-channel corrected and uncorrected counters, sticky fault flags and error syndrome status. Software reads and clears this status through top-level control registers. See the [DRAM ECC reporting design](docs/designs/dram_ecc_reporting.md).
- Channel decode with independent channel tags, responses, refresh and ECC state. Two-channel bring-up is the first step. See the [two-channel LPDDR5 plan](docs/proposals/memory_l1_two_channel_lpddr5_plan.md).

The bonded-memory package is planned as a 19 x 19 mm, 0.8 mm pitch flip-chip ball grid array (BGA) with 364 active balls. The provisional budget is 151 signal balls and 213 power/ground balls. Two-channel bring-up leaves channels 2 and 3 unbonded. T0-A keeps its existing JTAG and test-SRAM package, with no memory pins bonded. See [Physical Memory Path Selection](docs/proposals/g100_physical_memory_path_selection.md).

The board electrical path is still a draft for review. It uses a 3.3 V control group and a 400 MHz low-voltage differential signaling (LVDS) clock on `clk`/`clk_n`. The G100 reset pin is active-high. The reset supervisor must hold reset for at least 200 ms after all rails and the clock are valid. The board also needs a JTAG buffer or level shifter, voltage regulators for the core, 3.3 V I/O, PHY control and LPDDR5 rails, decoupling capacitors, and test points. The draft rail order is 3.3 V, core, PHY control, VDD1, VDD2H, optional VDD2L, then VDDQ. See the [Electrical I/O and driver plan](docs/proposals/g100_memory_controller_and_io_driver_plan.md), [electrical interface spec](docs/proposals/g100_electrical_interface_spec.md) and [board driver checklist](docs/proposals/g100_board_driver_checklist.md).

The board driver checklist lists draft example parts and datasheet checks in §13. These parts are examples only. No board driver, regulator, clock source, supervisor or PHY part is selected, approved or ordered. Open board decisions are tracked in the [IO decision register](docs/proposals/g100_io_decision_register.md).

## Supported Formats

| Format | Input | Accumulator | Status |
|--------|-------|-------------|--------|
| fp32   | ✅    | ✅           | Verified |
| fp16   | ✅    | ✅           | Verified |
| bf16   | ✅    | ✅           | Verified |
| tf32   | ✅    | ✅           | Verified |
| fp8    | ✅    | ✅           | Verified |
| bf8    | ✅    | ✅           | Verified |
| int8   | ✅    | ✅           | Verified |

## Performance

| Benchmark | Config | Result |
|-----------|--------|--------|
| SGEMM K=512 (64×64) | fp16 → fp32 | IPC 1.752, 275K cycles |
| SGEMM K=512 (64×64) | bf16 → fp32 | IPC 1.752, 275K cycles |
| TGM FSM K=512 | 67× instruction reduction vs SW K-loop | 7K vs 483K instrs |
| SGEMM 1024³ | G100 config | PASSED, 111M cycles |
| SGEMM 512³ | 8×16 cores, 32 threads, L2, coalesced C stores, fp16 → fp32 | PASSED, 417,852 cycles, 642.42 FLOP/cycle (1,285 GFLOPS at 2 GHz) — [run record](docs/evidence/g100-8x16-t32-l2-coalesced-sgemm-512-2026-12-22/run-record.md) |

Note: the 512³ L2 result has an 84.58% full-chip read hit rate. Coalesced C stores cut full-chip write misses by 33.3%, from 98,304 to 65,536.

| GPU | Dense FP16 Tensor Core | What the number measures |
|-----|-----------------------:|--------------------------|
| G100 (SimX, 512³ GEMM) | 1,285 GFLOPS | Derived from 417,852 SimX cycles at the 2 GHz design clock; not measured on silicon |
| [H100 SXM](https://www.nvidia.com/en-us/data-center/h100/) | 989 TFLOPS | NVIDIA published peak dense FP16 (1,979 TFLOPS with sparsity) |
| [H200 SXM](https://www.nvidia.com/en-us/data-center/h200/) | 989 TFLOPS | NVIDIA published peak dense FP16 (1,979 TFLOPS with sparsity) |

Note: the G100 result is about 770× below the H100 / H200 dense peak. The G100 figure is one 512³ GEMM simulation result; the NVIDIA figures are peak hardware specifications.

## Directory Structure

- `hw/` — RTL hardware sources
- `sw/` — Software: kernel, runtime, drivers
- `sim/` — Simulators (SimX, RTL)
- `tests/` — Regression tests and benchmarks
- `docs/` — Documentation and design proposals
- `ci/` — Continuous integration scripts
- `VX_config.toml` — Hardware configuration (single source of truth)

## Quick Start

### Prerequisites

- Ubuntu 22.04 or compatible
- RISC-V GNU toolchain (installed via `ci/toolchain_install.sh`)

### Build

```sh
git clone --depth=1 --recursive https://github.com/kubeworkz/grxgpu.git
cd grxgpu
sudo ./ci/install_dependencies.sh
mkdir build && cd build
../configure --xlen=32 --tooldir=$HOME/tools
./ci/toolchain_install.sh
make -s
make install
export VORTEX_PATH=$(pwd)/install
export PKG_CONFIG_PATH=$VORTEX_PATH/lib/pkgconfig:$PKG_CONFIG_PATH
```

### Run a test

```sh
# SGEMM with tensor cores (fp16 → fp32)
cd tests/regression/sgemm_tcu_wg_dxa
make
LD_LIBRARY_PATH=$VORTEX_PATH/lib ./sgemm_tcu_wg_dxa -m 64 -n 64 -k 512

# bf16 SGEMM
cd tests/regression/sgemm_tcu_bf16
make
LD_LIBRARY_PATH=$VORTEX_PATH/lib ./sgemm_tcu_bf16 -m 64 -n 64 -k 512
```

### Run on RTL simulator

```sh
./ci/blackbox.sh --cores=1 --app=vecadd --driver=rtlsim
```

## Configuration

Edit `VX_config.toml` to change hardware parameters:

```toml
VX_CFG_NUM_CORES = 128        # Number of RISC-V cores
VX_CFG_NUM_WARPS = 4          # Warps per core
VX_CFG_NUM_THREADS = 4        # Threads per warp
VX_CFG_ISSUE_WIDTH = 4        # Pipeline issue width
VX_CFG_EXT_TCU_ENABLE = true  # Tensor core unit
VX_CFG_EXT_DXA_ENABLE = true  # Data transfer accelerator
VX_CFG_TCU_WGMMA_ENABLE = true # Warp-group MMA
```

After editing, re-run `../configure` from your build directory to propagate changes.

## Compiler Toolchain

GRXGPU uses **[VOLT](https://github.com/vortexgpgpu/Volt)** (Vortex-Optimized Lightweight Toolchain), an LLVM-based SIMT compiler. See the [VOLT repo](https://github.com/vortexgpgpu/Volt) for build instructions.

## Documentation

- [Design proposals](docs/proposals/) — architectural proposals and experiment results
- [Reply to grxcp team](docs/reply_to_grxgpu_team.md) — multi-core bug analysis
- [Debugging guide](docs/debugging.md) — runtime trace and debug options
- [Simulation backends](docs/simulation.md) — SimX, RTL, FPGA

## Citation

If you use GRXGPU in your research, please cite the original Vortex paper:

```
@inproceedings{10.1145/3466752.3480128,
  author = {Tine, Blaise and Yalamarthy, Krishna Praveen and Elsabbagh, Fares and Hyesoon, Kim},
  title = {Vortex: Extending the RISC-V ISA for GPGPU and 3D-Graphics},
  year = {2021},
  publisher = {Association for Computing Machinery},
  doi = {10.1145/3466752.3480128},
}
```

## License

Apache License 2.0
