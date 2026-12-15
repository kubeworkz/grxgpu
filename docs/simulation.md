# Vortex Simulation Methods 

### RTL Simulation

[Verilator](https://www.veripool.org/projects/verilator/wiki) is a Verilog/SystemVerilog design simulator that converts the Verilog HDL to single- or mult-ithreaded C++/SystemC code to perform the design simulation. An installation guide for Verilator is located [here.](https://www.veripool.org/projects/verilator/wiki/Installing)

### Cycle-Approximate Simulation

SimX is a C++ cycle-level in-house simulator developed for Vortex. The relevant files are located in the `simx` folder. The [readme](README.md) has the most detailed instructions for building and running simX.

- To install on your own system, [follow this document](install_vortex.md).
- For the different Georgia Tech environments Vortex supports, [read this document](environment_setup.md).

### SimX Issue Limits

Two model limits bound the issue rate of a compute-only kernel:

- Each warp has one instruction in the fetch pipe at a time. `Scheduler::schedule` suspends the warp when it fetches the instruction, and `Core::decode` resumes it after decode for non-stalling ops. One round trip (fetch latch 2 cycles + icache about 5 cycles + decode latch 1 cycle) takes about 10 cycles, so a core issues at most about `NUM_WARPS / 10` instructions per cycle. All warps share the one icache request and response port.
- One FPU block holds at most two traces in its output channel (the default channel capacity), and each trace holds the block for the FMA latency. One block therefore sustains about `2 / (FMA_LATENCY + 2)` FMAs per cycle: 0.2 at the default latency of 8. Raise `VX_CFG_NUM_FPU_BLOCKS` to raise the FPU rate; with 4 blocks and 4 warps the fetch round trip binds first.

Measured with `tests/regression/fpufma` (`-n1024`, 1 cluster x 4 cores, `--perf=1`): 4 FPU blocks with 32 or 4 threads and 4 warps retire 74,100 instructions in 177,388 cycles (IPC 0.418 per core, fpu=89%, alu=11%, no scoreboard or FPU stalls). 1 FPU block with 32 threads and 4 warps takes 361,868 cycles (IPC 0.205, fpu stall 20%). 4 FPU blocks with 32 threads and 8 warps retire 148,200 instructions in 181,478 cycles (IPC 0.817 per core, fpu stall 81%, scheduler idle 18%): the work doubles, the cycles stay almost the same, and IPC stops at about the 0.8 per cycle cap. The 0.817 includes the 11% ALU instructions; the FMA rate is about 0.73 per cycle. 4 FPU blocks with 32 threads and 16 warps retire 296,400 instructions in 373,178 to 373,202 cycles (IPC 0.794 per core, fpu stall 77%, scrb 12%): the work doubles again and the cycles double with it, with the fetch limit (`NUM_WARPS / 10` = 1.6) now above the 0.8 cap. The measured 0.73 FMA per cycle per core at 32 threads is 46.7 FP32 FLOP per cycle per core. Scaled to 128 cores at 2 GHz, this is about 12 TFLOPS. H100 and H200 SXM list 67 TFLOPS FP32, so this is about 5.6x below them. This is a projection from 4 cores, not a full-chip measurement.

### FGPA Simulation

The guide to build the fpga with specific configurations is located [here.](fpga_setup.md) You can find instructions for both Xilinx and Altera based FPGAs.

### How to Test (using `blackbox.sh`)

Running tests under specific drivers (rtlsim,simx,fpga) is done using the script named `blackbox.sh` located in the `ci` folder. Running command `./ci/blackbox.sh --help` from the Vortex root directory will display the following command line arguments for `blackbox.sh`:

- *Clusters* - used to specify the number of clusters (collection of processing elements) within a configuration.
- *Cores* - used to specify the number of cores (processing element containing multiple warps) within a configuration.
- *Warps* - used to specify the number of warps (collection of concurrent hardware threads) within a configuration.
- *Threads* - used to specify the number of threads (smallest unit of computation) within a configuration.
- *L2cache* - used to enable the shared l2cache among the Vortex cores.
- *L3cache* - used to enable the shared l3cache among the Vortex clusters.
- *Driver* - used to specify which driver to run the Vortex simulation (either rtlsim, opae, xrt, simx).
- *Debug* - used to enable debug mode for the Vortex simulation.
- *Perf* - used to enable the detailed performance counters within the Vortex simulation.
- *App* - used to specify which test/benchmark to run in the Vortex simulation. The main choices are vecadd, sgemm, basic, demo, and dogfood. Other tests/benchmarks are located in the `/benchmarks/opencl` folder though not all of them work wit the current version of Vortex.
- *Args* - used to pass additional arguments to the application.

### RTL Simulation Memory Footprint

Verilating the design scales with the modeled topology: the `VX_config.toml`
default (8 clusters x 16 cores) needs several GB in a single Verilator process,
which exceeds ordinary machines and even 16 GB CI runners. `blackbox.sh`
therefore bounds RTL drivers (`rtlsim`, `opae`) to 1 cluster x 4 cores unless a
topology is named explicitly, so the command below builds and runs on a
low-memory machine.

| Goal | Invocation |
|------|------------|
| Bounded model (default) | `./ci/blackbox.sh --driver=rtlsim --app=demo` |
| Specific topology | `./ci/blackbox.sh --driver=rtlsim --clusters=2 --cores=2 --app=demo` |
| TOML default model | `RTL_UNBOUND=1 ./ci/blackbox.sh --driver=rtlsim --app=demo` |

Verilator compiles the generated C++ with one job per CPU; on a machine with
many cores but little RAM, `THREADS=<n>` caps that parallelism, e.g.
`THREADS=2 ./ci/blackbox.sh --driver=rtlsim --app=demo`.

Building a simulator directly (`make -C sim/rtlsim`) uses the `VX_config.toml`
topology; pass explicit `CONFIGS` for a smaller model, e.g.
`make -C sim/rtlsim CONFIGS="-DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=4"`.

### Configuring Cache Sizes

By default, Vortex uses fixed cache sizes (L1 = 16KB, L2 = 1MB, L3 = 2MB).  
You can override these values at build time using the `CONFIGS` environment variable with `-D` flags:

| Cache Level |  Parameter | Default size | CONFIGS flag |
|-------------|-----------|---------|----------------|
| L1 Data     | `VX_CFG_DCACHE_SIZE` | 16384 | `-DVX_CFG_DCACHE_SIZE=16384` |
| L1 Instruction | `VX_CFG_ICACHE_SIZE` | 16384 | `-DVX_CFG_ICACHE_SIZE=16384` |
| L2 Cache    | `VX_CFG_L2_CACHE_SIZE` | 1048576 | `-DVX_CFG_L2_CACHE_SIZE=1048576` |
| L3 Cache    | `VX_CFG_L3_CACHE_SIZE` | 2097152 | `-DVX_CFG_L3_CACHE_SIZE=2097152` |

**Note:** All sizes must be specified in **bytes**.

**Example:** Running with custom cache sizes

```bash
$ CONFIGS="-DVX_CFG_DCACHE_SIZE=16384 -DVX_CFG_L2_CACHE_SIZE=1048576 -DVX_CFG_L3_CACHE_SIZE=2097152" \
./ci/blackbox.sh --driver=simx --clusters=1 --cores=4 --warps=4 --threads=4 --args="path-to-test-file"
```
Output from terminal:
```
open device connection
data type: float
matrix size: 32x32
allocate device memory
A_addr=0x10000
B_addr=0x11000
C_addr=0x12000
upload matrix A buffer
upload matrix B buffer
Upload kernel binary
upload kernel argument
start device
wait for completion
Elapsed time: 450 ms
download destination buffer
verify result
cleanup
PERF: core0: instrs=120689, cycles=150340, IPC=0.802774
PERF: core1: instrs=120689, cycles=150338, IPC=0.802784
PERF: core2: instrs=120689, cycles=150337, IPC=0.802790
PERF: core3: instrs=120689, cycles=150339, IPC=0.802779
PERF: instrs=482756, cycles=150340, IPC=3.211095
PASSED!
```

Example use of command line arguments: Run the sgemm benchmark using the opae driver with a Vortex configuration of 1 cluster, 4 cores, 4 warps, and 4 threads.

    $ ./ci/blackbox.sh --clusters=1 --cores=4 --warps=4 --threads=4 --driver=opae --app=sgemm

Output from terminal:
```
Create context
Create program from kernel source
Upload source buffers
Execute the kernel
Elapsed time: 2463 ms
Download destination buffer
Verify result
PASSED!
PERF: core0: instrs=90802, cycles=52776, IPC=1.720517
PERF: core1: instrs=90693, cycles=53108, IPC=1.707709
PERF: core2: instrs=90849, cycles=53107, IPC=1.710678
PERF: core3: instrs=90836, cycles=50347, IPC=1.804199
PERF: instrs=363180, cycles=53108, IPC=6.838518
```

> **Note on the `PERF:` numbers.** The instruction counts, cycle counts, and
> IPC shown above are **illustrative only** — your run will differ. They depend
> on the Vortex configuration (clusters/cores/warps/threads, cache sizes, etc.),
> the benchmark input size, and the simulator/microarchitecture revision, so the
> exact values are expected to change over time. Recent revisions also print a
> single aggregate line, e.g. `PERF: instrs=<N>, cycles=<M>, IPC=<X>`, rather
> than the per-core breakdown shown in these older examples. Use these figures
> to compare configurations relative to one another, not as fixed targets to
> reproduce.

## Additional Quick Start Scenarios

Running Vortex simulators with different configurations and drivers is supported. For example:

- Run basic driver test with rtlsim driver and Vortex config of 2 clusters, 2 cores, 2 warps, 4 threads

    $ ./ci/blackbox.sh --driver=rtlsim --clusters=2 --cores=2 --warps=2 --threads=4  --app=basic

- Run demo driver test with opae driver and Vortex config of 1 clusters, 4 cores, 4 warps, 2 threads

    $ ./ci/blackbox.sh --driver=opae --clusters=1 --cores=4 --warps=4 --threads=2 --app=demo

- Run dogfood driver test with simx driver and Vortex config of 4 cluster, 4 cores, 8 warps, 6 threads

    $ ./ci/blackbox.sh --driver=simx --clusters=4 --cores=4 --warps=8 --threads=6  --app=dogfood