# T-G-5b-shape — the harness note's shape facts, read from an elaboration

**Test ID:** none. This is not a G3 row and it is not T-G-5b. It checks three
facts the [16-core harness note](../../../../proposals/g100_t0_g3_16core_harness_note.md)
stated from `VX_config.toml` expressions, so that the note can rest on an
elaboration instead.
**Result:** **CONFIRMED (observation).** No PASS is claimed for any contract
row, and no status changes.
**Run date:** 2026-11-30.
**Prepared by:** engineering agent; not an approver and not a signatory.

## What was checked

| Fact in the note | Value claimed | Where it came from before |
|---|---|---|
| Sockets in one 16-core cluster | 16 | `NUM_SOCKETS = VX_CFG_NUM_CORES / VX_CFG_SOCKET_SIZE` in `VX_gpu_pkg.sv` |
| Cluster memory ports | 2 | `VX_CFG_L2_MEM_PORTS = min(L2_NUM_REQS, PLATFORM_MEMORY_NUM_BANKS)` with two platform banks |
| D-cache policy at 16 cores | write-through | `VX_CFG_DCACHE_WRITEBACK = int(dcache_is_llc and single_core)` |

## How, and on what

| Item | Value |
|---|---|
| Host | `ubuntu-32gb-fsn1-1`, 16 vCPU, 30 GiB, Ubuntu 26.04 |
| Toolchain | Verilator 5.054 (2026-11-01), tools tree `/home/ubuntu/vx/tools` |
| Source tree | clean export `~/vx/head-t0` of `416a361ef8db94a0de83eb3f2db782e3eaab4a65`; current HEAD `ddb9a7211` differs only under `docs/`, and `git status --short` shows `hw/` clean, so the elaborated RTL is the current RTL |
| Shape | `CONFIGS` of the frozen T0 configuration: 1 cluster, 16 cores, 4 warps × 4 threads, issue width 4, 2 DXA cores, TCU and DXA on, `WGMMA_NRC=16`, socket size 1, XLEN 32 |
| Platform | Linux x86-64 |

Two elaborations, because the numbers and the hierarchy come from different
stages of the tool.

**Values.** [`probe.sv`](probe.sv) imports `VX_gpu_pkg` and reports the
package's elaborated constants from a generate-time `$fatal`, so the message
is produced by Verilator while elaborating, not by a simulation. Run with
[`probe.sh`](probe.sh); output in [`probe.log`](probe.log):

```
SHAPE NUM_SOCKETS=16 L2_MEM_PORTS=2 L2_NUM_REQS=32 L1_MEM_PORTS=2 L2_SECTOR_SIZE=64 DCACHE_WRITEBACK=0
```

Those values are the ones `VX_socket` binds its cache to: the dcache instance
in `hw/rtl/VX_socket.sv` takes `.WRITEBACK (`VX_CFG_DCACHE_WRITEBACK)`, and
the cluster declares `mem_bus_if [L2_MEM_PORTS]`. So at this shape the dcache
is write-through, and the cluster presents two memory ports, each 64 B wide
(`L2_SECTOR_SIZE = 64`).

**Hierarchy.** Verilator 5.054 has no XML netlist, and its AST dump exists
only in debug builds, which write one file per compilation stage — far more
than the disk holds at sixteen sockets. [`tree.py`](tree.py) derives the
driver's own `verilator` argument vector from `make -n verilate` in the
rtlsim directory, runs it with `--lint-only --debug --dump-tree`, and keeps
only the parameter stage while deleting the others as they appear. That stage
is where parameter-dependent generate loops are expanded, so it is the first
one whose cells are the real instances. Parameterised instances are copied per
distinct parameter set and named `VX_*__pi<hex>`, which is what
[`count-shape.sh`](count-shape.sh) counts; output in
[`counts.txt`](counts.txt):

```
VX_cluster               1
VX_socket__pi            16
VX_core__pi              16
VX_cache_cluster__pi     32
VX_cache_wrap__pi        34
--- cluster body (lines 11655..15145) ---
sockets_in_cluster_body: 16
--- memory port arrays ---
l2_mem_bus_if_in_cluster_body: l2_mem_bus_if__BRA__0__KET__ l2_mem_bus_if__BRA__1__KET__
per_cluster_mem_bus_if: 2
per_socket_mem_bus_if:  32
```

Read together with the values: one cluster holding sixteen `VX_socket`
instances, each of which holds one `VX_core` (`SOCKET_SIZE = 1`) and one
icache and one dcache (`VX_cache_cluster__pi` = 32 = 16 + 16, each with one
`VX_cache_wrap` unit, plus the cluster's L2 wrapper and the device L3 wrapper
= 34 wraps). The cluster's L2-side interface array has exactly two elements,
and the device-level `per_cluster_mem_bus_if` also has two, which is the same
two ports seen from the other side; `per_socket_mem_bus_if` has 32 = 16
sockets × `L1_MEM_PORTS` 2.

## Limitations, stated

- **The tree run was stopped after the parameter stage.** The stage file was
  complete and stable (227,246,991 B) and is what the counts come from; the
  elaboration's later stages were interrupted because each of them re-dumps the
  same tree. A completed elaboration of this same shape is already filed:
  [T-G-5a](../T-G-5a/record.md) linted it with 0 `%Error`, so "the shape
  elaborates" is not at issue here — only "what the elaborated instances are".
- **The values are package-level constants, not a waveform.** `DCACHE_WRITEBACK
  = 0` is the value the socket's dcache instance is parameterised with; no
  traffic was run, so write-through behavior is not demonstrated, only its
  configuration.
- **Nothing here is a G3 result.** T-G-5b remains BLOCKED (no harness); this
  record only replaces the note's arithmetic with a measurement.

## Reproduction

```bash
# values, seconds
WORK=/home/ubuntu/vx/head-t0 ./probe.sh

# hierarchy, tens of minutes, keeps one 227 MB stage file
CONFIGS='-DVX_CFG_NUM_CLUSTERS=1 -DVX_CFG_NUM_CORES=16 -DVX_CFG_NUM_WARPS=4 \
  -DVX_CFG_NUM_THREADS=4 -DVX_CFG_ISSUE_WIDTH=4 -DVX_CFG_NUM_DXA_CORES=2 \
  -DVX_CFG_EXT_TCU_ENABLE -DVX_CFG_EXT_DXA_ENABLE -DVX_CFG_TCU_WGMMA_ENABLE \
  -DWGMMA_NRC=16 -DVX_CFG_SOCKET_SIZE=1' \
  OUT_DIR=/tmp/shape16 KEEP_PATH=/tmp/shape16-param.tree python3 tree.py

./count-shape.sh /tmp/shape16-param.tree
```
