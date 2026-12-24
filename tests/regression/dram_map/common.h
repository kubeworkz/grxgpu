#ifndef _COMMON_H_
#define _COMMON_H_

#include <stdint.h>

// Blocks chosen across the dense 23-bit LPDDR5 address map. Each block is
// 64 B; the map bits are column[2:0], bank[3:0], row[15:0].
#define DRAM_MAP_MAX_BLOCKS 16

typedef struct {
  uint32_t num_blocks;
  uint64_t src_addrs[DRAM_MAP_MAX_BLOCKS];
  uint64_t dst_addrs[DRAM_MAP_MAX_BLOCKS];
} kernel_arg_t;

#endif
