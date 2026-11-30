#!/usr/bin/env bash
# Read the instance counts out of the parameter-stage tree dump of the frozen
# 1-cluster x 16-core elaboration.
#
# Verilator expands parameter-dependent generate loops at V3Param, and copies
# each instance whose parameters differ into its own module body with a
# __pi<hex> suffix. So the names counted here are the copied bodies, and a
# count of the source names would report one.
set -euo pipefail

f=${1:-/tmp/shape16-param.tree}

echo "tree: $f ($(stat -c %s "$f") bytes)"
echo "stage: $(head -1 "$f")"

for m in VX_cluster VX_socket__pi VX_core__pi VX_cache_cluster__pi VX_cache_wrap__pi; do
    printf "%-24s %s\n" "$m" "$(grep -c -- "-> MODULE .*  $m" "$f")"
done

# Module definitions start at column 5 with "1: MODULE"; instance lines are
# deeper in the path column, so anchoring keeps the cluster's own body.
start=$(grep -n "^    1: MODULE 0x.*  VX_cluster__pi" "$f" | head -1 | cut -d: -f1)
end=$(awk -v s="$start" 'NR>s && /^    1: MODULE 0x/ {print NR; exit}' "$f")
sed -n "${start},${end}p" "$f" > /tmp/cluster-body.txt

echo "--- cluster body (lines ${start}..${end}) ---"
echo "sockets_in_cluster_body: $(grep -c -- '-> MODULE .*  VX_socket__pi' /tmp/cluster-body.txt)"

echo "--- memory port arrays ---"
echo "l2_mem_bus_if_in_cluster_body: $(grep -o 'l2_mem_bus_if__BRA__[0-9]*__KET__' /tmp/cluster-body.txt | sort -u | tr '\n' ' ')"
echo "per_cluster_mem_bus_if: $(grep -o 'per_cluster_mem_bus_if__BRA__[0-9]*__KET__' "$f" | sort -u | wc -l)"
echo "per_socket_mem_bus_if:  $(grep -o 'per_socket_mem_bus_if__BRA__[0-9]*__KET__' "$f" | sort -u | wc -l)"
