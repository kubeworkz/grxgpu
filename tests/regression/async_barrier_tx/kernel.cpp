#include <vx_spawn2.h>
#include <vx_intrinsics.h>

#include "common.h"

#ifdef VX_CFG_EXT_DXA_ENABLE
#include <vx_dxa.h>
#include <vx_barrier.h>

constexpr uint32_t kDescSrc = 0;
#endif

constexpr uint32_t kTileElems = TX_TILE_ELEMS;
constexpr uint32_t kTileBytes = kTileElems * sizeof(uint32_t);

__kernel void kernel_main(kernel_arg_t* arg) {
  auto shmem = reinterpret_cast<uint32_t*>(__local_mem());

#ifdef VX_CFG_EXT_DXA_ENABLE
  // The producer declares the tile in bytes, so the consumer unblocks on the
  // last byte of the tile rather than on a transfer count.
  vortex::barrier bar(0);
  if (get_sub_group_id() == 0) {
    bar.expect_tx_bytes(kTileBytes);
    vx_dxa_issue_1d_wg(kDescSrc, bar.id(), shmem, blockIdx.x * kTileElems);
  }
  bar.arrive_and_wait();
#else
  auto src = reinterpret_cast<const uint32_t*>(arg->src_addr);
  for (uint32_t i = threadIdx.x; i < kTileElems; i += blockDim.x) {
    shmem[i] = src[blockIdx.x * kTileElems + i];
  }
  __syncthreads();
#endif

  // Reading before the whole tile landed would publish a stale or missing word.
  auto dst = reinterpret_cast<uint32_t*>(arg->dst_addr);
  for (uint32_t i = threadIdx.x; i < kTileElems; i += blockDim.x) {
    dst[blockIdx.x * kTileElems + i] = shmem[i];
  }
}
