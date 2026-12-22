#!/usr/bin/env bash
# Prints the resolved shape parameters of the frozen T0 configuration by
# elaborating the package with a probe module. Fast: it parses the RTL packages
# but instantiates nothing, so it costs seconds rather than the full-device
# elaboration.
set -euo pipefail

WORK=${WORK:-/home/ubuntu/vx/head-t0}
TOOLS=${TOOLS:-/home/ubuntu/vx/tools}
export PATH="$TOOLS/verilator-5.054/bin:$PATH"

export CONFIGS="-DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=16 -DVX_CFG_NUM_WARPS=4 -DVX_CFG_NUM_THREADS=4 -DVX_CFG_ISSUE_WIDTH=4 -DVX_CFG_NUM_DXA_CORES=2 -DVX_CFG_EXT_TCU_ENABLE -DVX_CFG_EXT_DXA_ENABLE -DVX_CFG_TCU_WGMMA_ENABLE -DWGMMA_NRC=16 -DVX_CFG_SOCKET_SIZE=1"

verilator --lint-only --language 1800-2012 \
    -DVX_CFG_XLEN=32 -DVX_CFG_XLEN_32 $CONFIGS \
    -I"$WORK/sw" -I"$WORK/hw" -I"$WORK/hw/rtl" -I"$WORK/hw/rtl/libs" -I"$WORK/build/hw" \
    --top-module shape_probe \
    "$WORK/hw/rtl/VX_gpu_pkg.sv" "$(dirname "$0")/probe.sv"
