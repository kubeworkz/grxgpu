#include <vx_spawn2.h>
#include "common.h"

__kernel void kernel_main(kernel_arg_t* __UNIFORM__ arg) {
  uint32_t tid = blockIdx.x * blockDim.x + threadIdx.x;
  if (tid != 0) {
    return;
  }

  volatile uint32_t* addr0 = (volatile uint32_t*)0;
  volatile uint32_t* dst = (volatile uint32_t*)arg->dst_addr;
  uint32_t words = arg->num_words;

  // Put a nonzero value at address 0 before the fence.
  addr0[0] = 0x5a5a1234u;

  // Fill several cache lines with dirty data.
  for (uint32_t i = 0; i < words; ++i) {
    dst[i] = 0xa5000000u + i;
  }

  // This fence triggers the cache flush path.
  vx_fence();

  // If the flush installed a zero-filled line at address 0, this load
  // returns zero instead of the sentinel.
  uint32_t sentinel = addr0[0];
  dst[words] = (sentinel == 0x5a5a1234u) ? 1u : 0u;

  // After the flush drains all dirty writebacks, this load must see the
  // last value written before the fence.
  uint32_t last = dst[words - 1];
  dst[words + 1] = (last == (0xa5000000u + (words - 1))) ? 1u : 0u;
}
