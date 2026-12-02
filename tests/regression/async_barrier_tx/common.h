#ifndef _ASYNC_BARRIER_TX_COMMON_H_
#define _ASYNC_BARRIER_TX_COMMON_H_

#include <stdint.h>

// One DXA tile per block, consumed only after its last byte lands.
#define TX_TILE_ELEMS 16
#define TX_BLOCK_THREADS 4

typedef struct {
  uint32_t num_blocks;
  uint64_t src_addr;
  uint64_t dst_addr;
} kernel_arg_t;

#endif
