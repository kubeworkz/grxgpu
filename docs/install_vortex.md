# Installing and Setting Up the Vortex Environment

## Ubuntu 22.04

1. Install the following dependencies:

   ```
   sudo apt-get update
   sudo apt-get install build-essential cmake ccache zlib1g-dev libtinfo-dev libncurses-dev uuid-dev libboost-serialization-dev libpng-dev libhwloc-dev
   ```

   (Optional) for roofline/perf plotting:

   ```
   sudo apt-get install python3-numpy python3-matplotlib
   ```

2. Download the Vortex codebase:

   ```
   git clone --depth=1 --recursive https://github.com/vortexgpgpu/vortex.git
   ```

3. Build and install Vortex:

   ```
   $ cd vortex
   $ mkdir -p build
   $ cd build
   $ ../configure --xlen=32 --tooldir=$HOME/tools
   $ ./ci/toolchain_install.sh
   $ make -s
   $ make install
   $ export VORTEX_PATH=$(pwd)/install
   $ export PKG_CONFIG_PATH=$VORTEX_PATH/lib/pkgconfig:$PKG_CONFIG_PATH
   ```

   `../configure` writes the full toolchain layout (paths, XCONFIGS,
   tool binaries) into the build dir's Makefiles, so no shell env
   sourcing is required and multiple Vortex trees can coexist on one
   machine without a global `~/.bashrc` clobber.

   `make install` lays out the Vortex SDK under `$VORTEX_PATH` (default
   `<build>/install`, override with `../configure --prefix=...`):

   ```
   $VORTEX_PATH/
   ├── kernel/include/        public device-side headers (vx_*.h)
   ├── kernel/lib<XLEN>/      libvortex2.a + libvortex.a
   ├── runtime/include/       public host-side headers (graphics.h,
   │                           vortex2.h, vortex.h, tensor.h, dxa.h)
   ├── runtime/lib/           libvortex.so + libvortex-{simx,xrt,
   │                           rtlsim,opae}.so
   └── lib/pkgconfig/         vortex-runtime.pc + vortex-kernel.pc
   ```

   Downstream tools (mesa, pocl, chipstar) consume Vortex through
   `$VORTEX_PATH` and `pkg-config` — same shape as the CUDA, ROCm
   and oneAPI SDKs. Source-tree paths (`$VORTEX_HOME`) and build-tree
   paths (`$VORTEX_BUILD_DIR`) are not exposed to those consumers.

## aarch64 build host (SimX only)

Verified on an Ubuntu 26.04 aarch64 host (16 vCPU Neoverse-N1, 30 GB) whose
tool dir was populated by hand: `~/tools` holds `riscv32-gnu-toolchain`,
`llvm-vortex`, `libc32` and `libcrt32`, so `ci/toolchain_install.sh` is not
needed. A SimX-only build of this tree takes under 500 MB.

Build `llvm-vortex` from the [aarch64 build record in
building_toolchain §3](building_toolchain.md#aarch64-build-record-2026-12-11).
That record gives the pinned commit `4c836512a6`, the static library
build and the exact cmake line, so you do not have to work them out
from the generic shared-library recipe.

1. Carry the tree over as a tar. A Windows checkout has no rsync path to the
   host, and `build/` dirs plus `.git` only add size:

   ```
   tar czf - --exclude=./build --exclude=./build32 --exclude=./build64 \
     --exclude=./scratchpad --exclude=./.git . \
     | ssh <host> 'mkdir -p ~/vx && tar xzf - -C ~/vx'
   ```

2. Configure with an OS version the script accepts:

   ```
   cd ~/vx && mkdir -p build32 && cd build32
   ../configure --xlen=32 --tooldir=$HOME/tools --osversion=ubuntu/focal
   ```

   `detect_osversion` maps the `/etc/os-release` codename through a table that
   knows bionic, focal, jammy and noble only; anything newer resolves to
   `unsupported` and configure exits with `Error: Unsupported OS.` before it
   copies a file. `--osversion` is otherwise just a path component for the
   prebuilt toolchain bundles (`<repo>/<tool>/$OSVERSION/...` in
   `ci/toolchain_install.sh.in`), so any accepted value works when the tool dir
   is populated by hand.

3. Rebuild the native libraries. `third_party` ships prebuilt x86-64 archives,
   so an aarch64 link fails with `Relocations in generic ELF (EM: 62)` for
   softfloat, or `skipping incompatible .../libramulator.so` for ramulator:

   ```
   cd ~/vx/third_party
   make softfloat
   rm -rf ramulator/build ramulator/libramulator.so
   mkdir -p ramulator/build && cd ramulator/build && cmake -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ..
   cd ~/vx/third_party && make ramulator
   rm -f cocogfx/libcocogfx.a && make cocogfx
   ```

   The softfloat archive keeps its `Linux-x86_64-GCC` output directory name; that
   is a fixed path in the Makefile, not a statement about the architecture, and
   the host compiler fills it with aarch64 objects. CMake 4.x drops compatibility
   with `cmake_minimum_required(VERSION <3.5)`, which ramulator's bundled
   yaml-cpp still declares; the policy flag lands in the CMake cache, so later
   `make ramulator` runs keep working.

4. Build only what a SimX run loads. The default `make` also elaborates the
   Verilator rtlsim model, several minutes and about 1.4 GB that SimX never
   opens:

   ```
   cd ~/vx/build32
   for t in sim/simx sw/kernel sw/runtime/stub sw/runtime/simx \
            tests/regression/sgemm_tcu_wg_dxa; do
     make -s -C $t || break
   done
   ```

   Disk, measured on that host:

   | Part | Size |
   |---|---|
   | Source tree, no build dirs | 414 MB |
   | `build32`, SimX only | 19 MB |
   | `third_party/ramulator/build` | 64 MB |
   | Whole tree after this build | 439 MB |
   | Verilator rtlsim model, if built | about 1.4 GB |

5. Run an app:

   ```
   cd ~/vx/build32/tests/regression/sgemm_tcu_wg_dxa
   LD_LIBRARY_PATH=$PWD/../../sw/runtime:$PWD/../../sw/runtime/simx \
     VORTEX_DRIVER=simx ./sgemm_tcu_wg_dxa -m 512 -n 512 -k 512
   ```

   A simulated cycle count also depends on the device compiler, and that compiler
   is clang from `llvm-vortex`, not the GNU toolchain: `tests/kernel/common.mk`
   sets `CC = $(LLVM_PATH)/bin/clang`, and `riscv32-unknown-elf-gcc` only provides
   the sysroot. Two hosts whose clang revisions differ (here `4c836512a6` against
   `f44a6bb2af`) link different `kernel.vxbin` files, and the cycle count moves
   with them: the same 128³ run gave 304,168 cycles / 512,768 instrs on one host
   and 282,608 / 511,232 on the other, a 7.1% gap. Copying the first host's
   `kernel.vxbin` to the second and rerunning reproduced 304,168 cycles and
   512,768 instrs exactly, so the SimX model is identical on both hosts and only
   the device binary differs. Match the `llvm-vortex` clang revision, and then
   rebuild the device code from scratch: `make` does not treat the compiler as a
   dependency, so objects built by the old clang stay linked and hide the change.
   On the aarch64 host, a run after the compiler install but before `make clean`
   still reported 282,608 cycles; after cleaning `sw/kernel`, `sw/runtime/stub`
   and `tests/regression/sgemm_tcu_wg_dxa` and rebuilding them, it reported
   304,168 with a `kernel.vxbin` equal to the first host's. Compare `kernel.vxbin`
   hashes before you compare cycles. The filed run is the
   [aarch64 record](evidence/g100-8x16-aarch64-sgemm-128-2026-12-11/run-record.md).

## RHEL 8
Note: depending on the system, some of the toolchain may need to be recompiled for non-Ubuntu Linux. The source for the tools can be found [here](https://github.com/vortexgpgpu/).

1. Install the following dependencies:

   ```
   sudo yum install libpng-devel boost boost-devel boost-serialization libuuid-devel opencl-headers hwloc hwloc-devel gmp-devel compat-hwloc1
   ```

   (Optional) for roofline/perf plotting:

   ```
   sudo yum install python3-numpy python3-matplotlib
   ```

2. Upgrade GCC to 11:

   ```
   sudo yum install gcc-toolset-11
   ```

   Multiple gcc versions on Red Hat can be managed with scl

3. Install MPFR 4.2.0:

   Download [the source](https://ftp.gnu.org/gnu/mpfr/) and follow [the installation documentation](https://www.mpfr.org/mpfr-current/mpfr.html#How-to-Install).

4. Download the Vortex codebase:

   ```
   git clone --depth=1 --recursive https://github.com/vortexgpgpu/vortex.git
   ```

5. Build and install Vortex

   ```
   $ cd vortex
   $ mkdir -p build
   $ cd build
   $ ../configure --xlen=32 --tooldir=$HOME/tools
   $ ./ci/toolchain_install.sh
   $ make -s
   $ make install
   $ export VORTEX_PATH=$(pwd)/install
   $ export PKG_CONFIG_PATH=$VORTEX_PATH/lib/pkgconfig:$PKG_CONFIG_PATH
   ```

   See the Ubuntu section above for the install-tree layout.
