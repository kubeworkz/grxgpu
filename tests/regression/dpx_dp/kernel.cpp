#include <vx_spawn2.h>
#include <vx_intrinsics.h>
#include "common.h"

// Two dynamic-programming inner loops, each written twice over the same
// operands: once with the fused DPX forms (vx_vmax3 / vx_vaddmin) and once with
// the scalar compare/select chain those forms replace. Both results leave the
// kernel, so the two ALU paths are compared on the values the same thread
// produced -- there is no second source of truth and no host-side DP.
//
// Smith-Waterman reduces the max of three predecessors before the score is
// added and clamps at zero; Floyd-Warshall takes the min of a sum against the
// distance already stored. The row/distance state of the two paths is kept in
// separate arrays so neither can steer the other through an intermediate.

static inline uint32_t xorshift(uint32_t s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

static inline int scalar_max3(int a, int b, int c) {
  int m = a > b ? a : b;
  return m > c ? m : c;
}

__kernel void kernel_main(kernel_arg_t* __UNIFORM__ arg) {
  uint32_t tid = blockIdx.x * blockDim.x + threadIdx.x;
  if (tid >= arg->num_jobs) {
    return;
  }

  uint32_t* out = reinterpret_cast<uint32_t*>(arg->dst_addr);

  // ---- Smith-Waterman: max-of-three plus score, clamped at zero ----
  int seq_a[SW_LEN];
  int seq_b[SW_LEN];

  uint32_t rng = xorshift(tid * 2654435761u + 1u);
  for (uint32_t i = 0; i < SW_LEN; ++i) {
    rng = xorshift(rng);
    seq_a[i] = static_cast<int>(rng & 3u);
  }
  for (uint32_t i = 0; i < SW_LEN; ++i) {
    rng = xorshift(rng);
    seq_b[i] = static_cast<int>(rng & 3u);
  }

  int prev_dpx[SW_LEN + 1], cur_dpx[SW_LEN + 1];
  int prev_ref[SW_LEN + 1], cur_ref[SW_LEN + 1];
  for (uint32_t j = 0; j <= SW_LEN; ++j) {
    prev_dpx[j] = 0;
    prev_ref[j] = 0;
  }

  int best_dpx = 0;
  int best_ref = 0;
  for (uint32_t i = 1; i <= SW_LEN; ++i) {
    cur_dpx[0] = 0;
    cur_ref[0] = 0;
    for (uint32_t j = 1; j <= SW_LEN; ++j) {
      int score = (seq_a[i - 1] == seq_b[j - 1]) ? SW_MATCH : SW_MISMATCH;

      // min(a+b,c) is the clamp: max(addmax(best, 0, 0), ...) is max(best, 0).
      int dpx_h = static_cast<int>(vx_vaddmax(
          vx_vmax3(static_cast<size_t>(prev_dpx[j - 1] + score),
                   static_cast<size_t>(prev_dpx[j] - SW_GAP),
                   static_cast<size_t>(cur_dpx[j - 1] - SW_GAP)),
          0, 0));

      int ref_m = scalar_max3(prev_ref[j - 1] + score,
                              prev_ref[j] - SW_GAP,
                              cur_ref[j - 1] - SW_GAP);
      int ref_h = ref_m > 0 ? ref_m : 0;

      cur_dpx[j] = dpx_h;
      cur_ref[j] = ref_h;
      best_dpx = dpx_h > best_dpx ? dpx_h : best_dpx;
      best_ref = ref_h > best_ref ? ref_h : best_ref;
    }

    for (uint32_t j = 0; j <= SW_LEN; ++j) {
      prev_dpx[j] = cur_dpx[j];
      prev_ref[j] = cur_ref[j];
    }
  }

  // ---- Floyd-Warshall: min(d[i][j], d[i][k] + d[k][j]) ----
  int dist_dpx[FW_N * FW_N];
  int dist_ref[FW_N * FW_N];

  rng = xorshift(tid * 2246822519u + 7u);
  for (uint32_t i = 0; i < FW_N; ++i) {
    for (uint32_t j = 0; j < FW_N; ++j) {
      int v = 0;
      if (i != j) {
        rng = xorshift(rng);
        v = 1 + static_cast<int>(rng % 97u);
      }
      dist_dpx[i * FW_N + j] = v;
      dist_ref[i * FW_N + j] = v;
    }
  }

  for (uint32_t k = 0; k < FW_N; ++k) {
    for (uint32_t i = 0; i < FW_N; ++i) {
      int dpx_ik = dist_dpx[i * FW_N + k];
      int ref_ik = dist_ref[i * FW_N + k];
      for (uint32_t j = 0; j < FW_N; ++j) {
        int dpx_kj = dist_dpx[k * FW_N + j];
        dist_dpx[i * FW_N + j] = static_cast<int>(vx_vaddmin(
            static_cast<size_t>(dpx_ik),
            static_cast<size_t>(dpx_kj),
            static_cast<size_t>(dist_dpx[i * FW_N + j])));

        int sum = ref_ik + dist_ref[k * FW_N + j];
        int ref_cur = dist_ref[i * FW_N + j];
        dist_ref[i * FW_N + j] = sum < ref_cur ? sum : ref_cur;
      }
    }
  }

  // ---- results ----
  uint32_t* slot = out + tid * DPX_WORDS_PER_THREAD;
  slot[0] = static_cast<uint32_t>(best_dpx);
  slot[1] = static_cast<uint32_t>(best_ref);

  // The best score alone would let a difference below the maximum hide; the
  // final row is written per cell so the tail of the table is compared exactly.
  int* sw_dpx = reinterpret_cast<int*>(slot + 2);
  int* sw_ref = sw_dpx + (SW_LEN + 1);
  for (uint32_t j = 0; j <= SW_LEN; ++j) {
    sw_dpx[j] = prev_dpx[j];
    sw_ref[j] = prev_ref[j];
  }

  int* fw_dpx = sw_ref + (SW_LEN + 1);
  int* fw_ref = fw_dpx + FW_N * FW_N;
  for (uint32_t i = 0; i < FW_N * FW_N; ++i) {
    fw_dpx[i] = dist_dpx[i];
    fw_ref[i] = dist_ref[i];
  }
}
