#!/usr/bin/env bash
# T-G-5a as it was run on 2026-11-30: clean export of HEAD, configured at the
# frozen T0 shape, linted through the driver's own verilator argument vector.
# The lint itself is derived by lint.py; nothing here writes to the source tree.
set -euo pipefail

REV=${REV:-416a361ef8db94a0de83eb3f2db782e3eaab4a65}
TOOLS=${TOOLS:-/home/ubuntu/vx/tools}
WORK=${WORK:-/home/ubuntu/vx/head-t0}
export CONFIGS='-DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=16 -DVX_CFG_NUM_WARPS=4 -DVX_CFG_NUM_THREADS=4 -DVX_CFG_ISSUE_WIDTH=4 -DVX_CFG_NUM_DXA_CORES=2 -DVX_CFG_EXT_TCU_ENABLE -DVX_CFG_EXT_DXA_ENABLE -DVX_CFG_TCU_WGMMA_ENABLE -DWGMMA_NRC=16'

git archive --format=tar.gz -o "$WORK.tgz" "$REV"
rm -rf "$WORK" && mkdir -p "$WORK"
tar xzf "$WORK.tgz" -C "$WORK"
# Submodules are not in a git archive; the tools tree carries the same ones the
# build host used.
ln -sfn "$(dirname "$WORK")/repo/third_party" "$WORK/third_party"

mkdir -p "$WORK/build"
cd "$WORK/build"
../configure --xlen=32 --tooldir="$TOOLS" --osversion=ubuntu/focal

BUILD_DIR="$WORK/build" LOG_PATH="${LOG_PATH:-$PWD/t-g-5a-lint.log}" \
  python3 "$(dirname "$0")/lint.py"
