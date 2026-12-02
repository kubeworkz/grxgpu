#ifndef _COMMON_H_
#define _COMMON_H_

// Smith-Waterman: the max-of-three fused form the DP disambiguation needs.
#define SW_LEN    48
#define SW_MATCH  3
#define SW_MISMATCH (-2)
#define SW_GAP    2

// Floyd-Warshall: the min-of-sum fused form.
#define FW_N      12

// Result words per thread:
//   [0]          best alignment score, DPX max-of-three path
//   [1]          best alignment score, scalar reference path
//   [2 ..]       FW_N*FW_N distance matrix, DPX min-of-sum path
//   [ .. +N*N)   FW_N*FW_N distance matrix, scalar reference path
#define DPX_WORDS_PER_THREAD (2 + 2 * FW_N * FW_N)

typedef struct {
  uint32_t num_jobs;  // total threads = grid_dim * block_dim
  uint64_t dst_addr;  // num_jobs * DPX_WORDS_PER_THREAD uint32_t results
} kernel_arg_t;

#endif
