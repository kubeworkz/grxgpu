#include "common.h"
#include <vx_spawn2.h>
#include <vx_tensor.h>
#include <vx_intrinsics.h>
#include <vx_dxa.h>
#include <vx_barrier.h>

namespace vt = vortex::tensor;
using ctx = vt::wgmma_context<VX_CFG_NUM_THREADS, vt::ITYPE, vt::OTYPE, false, WGMMA_NRC>;

// DXA descriptor slots (programmed by host in main.cpp).
[[maybe_unused]] constexpr uint32_t kDescA = 0;
[[maybe_unused]] constexpr uint32_t kDescB = 1;

// In the profiled double-buffer build, reload epilogue-only values after
// the main loop so they stay out of the loop's live register set.
// This avoids stack spills (the kernel stack is in global memory).
#if defined(WGMMA_DXA_DOUBLE_BUFFER) && defined(WGMMA_PROFILE_WAIT)
#define WGMMA_RELOAD_EPILOGUE
#endif

__kernel void kernel_main(kernel_arg_t* __UNIFORM__ arg) {
#ifndef WGMMA_RELOAD_EPILOGUE
  auto pC = reinterpret_cast<ctx::output_t *>(arg->C_addr);
#endif
#ifdef SW_LOAD_B
  auto pB = reinterpret_cast<const ctx::input_t *>(arg->B_addr);
#endif
#ifdef SW_LOAD_A
  auto pA = reinterpret_cast<const ctx::input_t *>(arg->A_addr);
#endif

#ifndef WGMMA_RELOAD_EPILOGUE
  uint32_t N = arg->N;
#endif
  uint32_t K = arg->K;

  uint32_t tid = threadIdx.x;
  uint32_t num_threads = blockDim.x;
  uint32_t warp_rank = tid / VX_CFG_NUM_THREADS;
  uint32_t num_warps = num_threads / VX_CFG_NUM_THREADS;

  // CTA tile dimensions
  uint32_t cta_M = num_warps * ctx::xtileM;
  uint32_t tile_row = blockIdx.y * cta_M;
  uint32_t tile_col = blockIdx.x * ctx::xtileN;

  // Initialize accumulator tile to zero.
  ctx::fragment_acc fragC;
  ctx::fill_fragment(fragC, 0);

  // Only the first warp in the CTA issues DXA commands.
  const bool is_dxa_warp = (get_sub_group_id() == 0);

#ifdef WGMMA_PROFILE_WAIT
  uint32_t profile_dxa_wait = 0;
  uint32_t profile_reuse_barrier = 0;
#endif

  // A is fetched row-major (ldm = tileK); B is fetched block-major (bbuf-native).

#ifdef WGMMA_DXA_DOUBLE_BUFFER
  // -----------------------------------------------------------------
  // Double-buffered: precompute BOTH stage base pointers outside the
  // loop, then just swap two pointers each iteration.  This eliminates:
  //   - the multiply (nxt * stage_stride) each iteration
  //   - the ternary (nxt == 0) ? bar0 : bar1 each iteration
  //   - the pointer arithmetic for smem + cur*stride + a_size
  // -----------------------------------------------------------------
  const uint32_t a_size      = cta_M * ctx::tileK;
  const uint32_t b_size      = ctx::tileK * ctx::xtileN;
  const uint32_t stage_stride = wgmma_dbuf_stride_elems(a_size + b_size, sizeof(ctx::input_t));

  auto smem = reinterpret_cast<ctx::input_t *>(__local_mem());
  const uint32_t a_warp_off = warp_rank * ctx::xtileM * ctx::tileK;

  // Precompute BOTH stage bases — A start and B start for each stage.
  auto stage_a0 = smem;                         // stage 0 A
  auto stage_a1 = smem + stage_stride;          // stage 1 A
  auto stage_b0 = smem + a_size;                // stage 0 B
  auto stage_b1 = smem + stage_stride + a_size; // stage 1 B

  // Two barriers, one per pipeline stage.
  vortex::barrier bar0(0);
  vortex::barrier bar1(1);

  // Prologue: issue the first K-tile into stage 0 (bar0) as one fused
  // A+B transfer — two sibling tile fetches (A and B), each releasing the
  // barrier once, so arm expect_tx(2). The barrier fires only after both
  // tiles are resident.
  if (is_dxa_warp) {
    bar0.expect_tx(2);
    vx_dxa_issue_2d_wg_pair(kDescA, kDescB, bar0.id(),
                            stage_a0, stage_b0, 0, tile_row, tile_col, 0);
  }

  // Running pointers — swapped each iteration, no multiply needed.
  auto cur_a = stage_a0;  auto nxt_a = stage_a1;
  auto cur_b = stage_b0;  auto nxt_b = stage_b1;

  uint32_t cur = 0;
  for (uint32_t k = 0; k < K; k += ctx::tileK) {
    uint32_t nxt = cur ^ 1u;

    // Prefetch the next K-tile into the other stage as one fused A+B
    // transfer while the WGMMA below consumes the current stage.
    if (k + ctx::tileK < K && is_dxa_warp) {
      vortex::barrier& bar_nxt = (nxt == 0) ? bar0 : bar1;
      bar_nxt.expect_tx(2);
      vx_dxa_issue_2d_wg_pair(kDescA, kDescB, bar_nxt.id(),
                              nxt_a, nxt_b, k + ctx::tileK, tile_row, tile_col, k + ctx::tileK);
    }

    // Wait for the current stage's DXA (all warps participate).
    vortex::barrier& bar_cur = (cur == 0) ? bar0 : bar1;
#ifdef WGMMA_PROFILE_WAIT
    uint32_t t1 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif
    bar_cur.arrive_and_wait();
#ifdef WGMMA_PROFILE_WAIT
    uint32_t t2 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif

    // Compute on the current stage — uses precomputed base pointers.
    auto A_warp = cur_a + a_warp_off;
    auto desc_b = vt::vx_make_smem_desc(cur_b, 0);

#if defined(WGMMA_RS) && (WGMMA_NRC <= 16)
    ctx::fragment_a fragA;
    ctx::load_matrix_sync(fragA, A_warp, ctx::tileK);
    ctx::wgmma_sync(fragC, fragA, desc_b, fragC);
#else
    auto desc_a = vt::vx_make_smem_desc(A_warp, ctx::tileK * sizeof(ctx::input_t));
    ctx::wgmma_sync(fragC, desc_a, desc_b, fragC);
#endif

    // Sync after WGMMA before this stage is reused by a later prefetch.
#ifdef WGMMA_PROFILE_WAIT
    uint32_t t3 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif
    bar_cur.arrive_and_wait();
#ifdef WGMMA_PROFILE_WAIT
    uint32_t t4 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
    profile_dxa_wait += t2 - t1;
    profile_reuse_barrier += t4 - t3;
#endif

    cur = nxt;
    // Swap stage pointers: the just-consumed stage becomes the next prefetch target.
    { auto tmp_a = cur_a; cur_a = nxt_a; nxt_a = tmp_a; }
    { auto tmp_b = cur_b; cur_b = nxt_b; nxt_b = tmp_b; }
  }
#else
  // -----------------------------------------------------------------
  // Single-buffered (default): DXA load, sync, compute, sync.
  // -----------------------------------------------------------------
  auto smem   = reinterpret_cast<ctx::input_t *>(__local_mem());
  auto A_smem = smem;
  auto B_smem = smem + cta_M * ctx::tileK;

  vortex::barrier bar(0);

  for (uint32_t k = 0; k < K; k += ctx::tileK) {
    {
    #if defined(SW_LOAD_A) && defined(SW_LOAD_B)
      // both via SW — no DXA needed
    #elif defined(SW_LOAD_A)
      if (is_dxa_warp) { bar.expect_tx(1); vx_dxa_issue_2d_wg(kDescB, bar.id(), B_smem, tile_col, k); }
    #elif defined(SW_LOAD_B)
      if (is_dxa_warp) { bar.expect_tx(1); vx_dxa_issue_2d_wg(kDescA, bar.id(), A_smem, k, tile_row); }
    #else
      if (is_dxa_warp) {
        bar.expect_tx(2);
        vx_dxa_issue_2d_wg(kDescA, bar.id(), A_smem, k, tile_row);
        vx_dxa_issue_2d_wg(kDescB, bar.id(), B_smem, tile_col, k);
      }
    #endif
    #ifdef SW_LOAD_A
      uint32_t a_size = cta_M * ctx::tileK;
      for (uint32_t i = 0; i < a_size; i += num_threads) {
        uint32_t idx = i + tid;
        uint32_t r = idx / ctx::tileK;
        uint32_t c = idx % ctx::tileK;
        A_smem[r * ctx::tileK + c] = pA[(tile_row + r) * K + (k + c)];
      }
    #endif
    #ifdef SW_LOAD_B
      uint32_t b_size = ctx::tileK * ctx::xtileN;
      for (uint32_t i = 0; i < b_size; i += num_threads) {
        uint32_t idx = i + tid;
        uint32_t r = idx / ctx::xtileN;
        uint32_t c = idx % ctx::xtileN;
        B_smem[ctx::b_blockmajor_idx(r, c)] = pB[(k + r) * N + (tile_col + c)];
      }
    #endif
    }

#ifdef WGMMA_PROFILE_WAIT
    uint32_t t1 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif
    bar.arrive_and_wait();
#ifdef WGMMA_PROFILE_WAIT
    uint32_t t2 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif

    auto A_warp = A_smem + warp_rank * ctx::xtileM * ctx::tileK;
    auto desc_b = vt::vx_make_smem_desc(B_smem, 0);

  #if defined(WGMMA_RS) && (WGMMA_NRC <= 16)
    ctx::fragment_a fragA;
    ctx::load_matrix_sync(fragA, A_warp, ctx::tileK);
    ctx::wgmma_sync(fragC, fragA, desc_b, fragC);
  #else
    auto desc_a = vt::vx_make_smem_desc(A_warp, ctx::tileK * sizeof(ctx::input_t));
    ctx::wgmma_sync(fragC, desc_a, desc_b, fragC);
  #endif

#ifdef WGMMA_PROFILE_WAIT
    uint32_t t3 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif
    bar.arrive_and_wait();
#ifdef WGMMA_PROFILE_WAIT
    uint32_t t4 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
    profile_dxa_wait += t2 - t1;
    profile_reuse_barrier += t4 - t3;
#endif
  }
#endif

  // Store the computed C tile to global memory.
#ifdef WGMMA_PROFILE_WAIT
  uint32_t profile_store_barrier = 0;
#endif
#ifdef WGMMA_RELOAD_EPILOGUE
  // Reload values after the loop (volatile reads cannot be hoisted).
  auto pC = reinterpret_cast<ctx::output_t *>(arg->C_addr);
  uint32_t store_tid = (uint32_t)csr_read(VX_CSR_CTA_THREAD_ID_X);
  uint32_t store_warp_rank = store_tid / VX_CFG_NUM_THREADS;
  uint32_t store_num_threads = (uint32_t)csr_read(VX_CSR_CTA_BLOCK_DIM_X);
  uint32_t store_N = arg->N;
#else
  uint32_t store_tid = tid;
  uint32_t store_warp_rank = warp_rank;
  uint32_t store_num_threads = num_threads;
  uint32_t store_N = N;
#endif
#ifdef WGMMA_COALESCE_C
  {
    auto smem_c = reinterpret_cast<ctx::output_t *>(__local_mem());
    auto warp_tile = smem_c + store_warp_rank * ctx::xtileM * ctx::xtileN;
    ctx::store_matrix_sync(warp_tile, fragC, ctx::xtileN);

    vortex::barrier bar_c(2);
#ifdef WGMMA_PROFILE_WAIT
    uint32_t tc0 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
#endif
    bar_c.arrive_and_wait();
#ifdef WGMMA_PROFILE_WAIT
    uint32_t tc1 = static_cast<uint32_t>(csr_read(VX_CSR_MCYCLE));
    profile_store_barrier = tc1 - tc0;
#endif

    const uint32_t tile_elems = cta_M * ctx::xtileN;
    for (uint32_t i = store_tid; i < tile_elems; i += store_num_threads) {
      uint32_t r = i / ctx::xtileN;
      uint32_t c = i % ctx::xtileN;
      pC[(tile_row + r) * store_N + tile_col + c] = smem_c[i];
    }
  }
#else
  auto pTileC = pC + (tile_row + store_warp_rank * ctx::xtileM) * store_N + tile_col;
  ctx::store_matrix_sync(pTileC, fragC, store_N);
#endif

#ifdef WGMMA_PROFILE_WAIT
  if (store_tid == 0) {
    uint32_t block_id = csr_read(VX_CSR_CTA_BLOCK_ID_Y) * csr_read(VX_CSR_CTA_GRID_DIM_X)
                      + csr_read(VX_CSR_CTA_BLOCK_ID_X);
    auto pStats = reinterpret_cast<phase_stats_t*>(arg->stats_addr);
    phase_stats_t s;
    s.dxa_wait_cycles = profile_dxa_wait;
    s.reuse_barrier_cycles = profile_reuse_barrier;
    s.store_barrier_cycles = profile_store_barrier;
    pStats[block_id] = s;
  }
#endif
}
