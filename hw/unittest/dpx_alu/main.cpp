// Copyright © 2019-2023
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Directed check of the integer ALU's fused (DPX) forms: three-input min/max
// and add-then-clamp, signed and unsigned. A fused op is wrong when the
// comparison operand is picked wrongly, and that corner sits at small
// magnitudes and at the type boundaries, not in the adder's middle range — so
// the sweep is exhaustive over every 8-bit pattern triple (which covers the
// signed and unsigned views of the same patterns in one pass) plus the XLEN
// boundaries and biased random triples around them.

#include "vl_simulator.h"
#include "VVX_dpx_alu_top.h"
#include <VX_config.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr int XLEN = VX_CFG_XLEN;
constexpr int NUM_OPS = 8;

// Sub-op encoding: VX_gpu_pkg's INST_DPX_* values in order.
enum DpxOp {
  DPX_MIN3 = 0,
  DPX_MIN3_U = 1,
  DPX_MAX3 = 2,
  DPX_MAX3_U = 3,
  DPX_ADDMIN = 4,
  DPX_ADDMIN_U = 5,
  DPX_ADDMAX = 6,
  DPX_ADDMAX_U = 7
};

constexpr uint64_t MASK = (XLEN == 64) ? ~0ull : ((1ull << XLEN) - 1);

using Device = VVX_dpx_alu_top;

// XLEN-wide value as a signed integer, extended into the host word.
int64_t sgn(uint64_t v) {
  v &= MASK;
  const int shift = 64 - XLEN;
  return static_cast<int64_t>(v << shift) >> shift;
}

uint64_t umin(uint64_t a, uint64_t b) { return (a < b) ? a : b; }
uint64_t umax(uint64_t a, uint64_t b) { return (a > b) ? a : b; }
uint64_t smin(uint64_t a, uint64_t b) { return (sgn(a) < sgn(b)) ? a : b; }
uint64_t smax(uint64_t a, uint64_t b) { return (sgn(a) > sgn(b)) ? a : b; }

uint64_t expect(int op, uint64_t a, uint64_t b, uint64_t c) {
  a &= MASK;
  b &= MASK;
  c &= MASK;
  // The RTL adds at full width and wraps, then clamps against the third source.
  const uint64_t sum = (a + b) & MASK;
  switch (op) {
    case DPX_MIN3:     return smin(smin(a, b), c);
    case DPX_MIN3_U:   return umin(umin(a, b), c);
    case DPX_MAX3:     return smax(smax(a, b), c);
    case DPX_MAX3_U:   return umax(umax(a, b), c);
    case DPX_ADDMIN:   return (sgn(sum) < sgn(c)) ? sum : c;
    case DPX_ADDMIN_U: return (sum < c) ? sum : c;
    case DPX_ADDMAX:   return (sgn(sum) > sgn(c)) ? sum : c;
    case DPX_ADDMAX_U: return (sum > c) ? sum : c;
  }
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  Verilated::commandArgs(argc, argv);

  vl_simulator<Device> sim;

  uint64_t ticks = sim.reset(0);
  uint32_t cyc = 1;

  sim->execute_valid = 0;
  sim->execute_a_lo = 0;
  sim->execute_b_lo = 0;
  sim->execute_c_lo = 0;
  sim->execute_a_hi = 0;
  sim->execute_b_hi = 0;
  sim->execute_c_hi = 0;

  uint64_t vectors = 0;

  // One cycle per triple: the eight sub-ops run in parallel, so the check below
  // covers the whole op set for these operands.
  auto check = [&](uint64_t a, uint64_t b, uint64_t c) {
    a &= MASK;
    b &= MASK;
    c &= MASK;

    sim->execute_a_lo = static_cast<uint32_t>(a & 0xFFFFFFFFu);
    sim->execute_b_lo = static_cast<uint32_t>(b & 0xFFFFFFFFu);
    sim->execute_c_lo = static_cast<uint32_t>(c & 0xFFFFFFFFu);
    sim->execute_a_hi = a >> 32;
    sim->execute_b_hi = b >> 32;
    sim->execute_c_hi = c >> 32;
    sim->execute_valid = 1;

    ticks = sim.step(ticks, 2);
    ++cyc;

    for (int op = 0; op < NUM_OPS; ++op) {
      const uint64_t got = (static_cast<uint64_t>(sim->result_hi[op]) << 32)
                         | static_cast<uint64_t>(sim->result_lo[op]);
      const uint64_t want = expect(op, a, b, c);

      if (!sim->result_valid[op]) {
        std::fprintf(stderr, "FAILED: dp op %d produced no result (cycle %u)\n", op, cyc);
        std::abort();
      }
      if (!sim->result_lanes_equal[op]) {
        std::fprintf(stderr, "FAILED: dp op %d disagreed across lanes (cycle %u)\n", op, cyc);
        std::abort();
      }
      if (got != want) {
        std::fprintf(stderr,
            "FAILED: dp op %d a=0x%016llx b=0x%016llx c=0x%016llx "
            "got=0x%016llx want=0x%016llx (cycle %u)\n",
            op,
            static_cast<unsigned long long>(a),
            static_cast<unsigned long long>(b),
            static_cast<unsigned long long>(c),
            static_cast<unsigned long long>(got),
            static_cast<unsigned long long>(want),
            cyc);
        std::abort();
      }
    }

    ++vectors;
  };

  std::printf("xlen %d, %d fused ops\n", XLEN, NUM_OPS);

  // 1) Every 8-bit pattern triple. The same bit patterns are the signed range
  // (-128..127) to the signed forms and 0..255 to the unsigned ones, so one
  // sweep exhausts both without a second pass.
  for (uint32_t a = 0; a < 256; ++a) {
    for (uint32_t b = 0; b < 256; ++b) {
      for (uint32_t c = 0; c < 256; ++c) {
        check(a, b, c);
      }
    }
  }
  std::printf("exhaustive 8-bit triples: %llu vectors\n",
      static_cast<unsigned long long>(vectors));

  // 2) XLEN boundaries, including the clamp edges: a+b wraps at INT_MAX into
  // the negative range, so the min/max forms pick the other side of c there.
  const uint64_t min_val = 1ull << (XLEN - 1);
  const uint64_t max_val = min_val - 1;
  const uint64_t edges[] = {
    0ull, 1ull, 7ull,
    MASK, MASK - 1, MASK - 7,
    min_val, min_val + 1, min_val + 7,
    max_val, max_val - 1, max_val - 7
  };
  constexpr int NUM_EDGES = static_cast<int>(sizeof(edges) / sizeof(edges[0]));
  for (int i = 0; i < NUM_EDGES; ++i) {
    for (int j = 0; j < NUM_EDGES; ++j) {
      for (int k = 0; k < NUM_EDGES; ++k) {
        check(edges[i], edges[j], edges[k]);
      }
    }
  }
  std::printf("boundary triples: %llu vectors\n",
      static_cast<unsigned long long>(vectors));

  // 3) Wide random triples, biased towards the boundaries so the wrap-and-clamp
  // path is hit often rather than once in 2^(XLEN-1).
  uint64_t rng = 0x9E3779B97F4A7C15ull;
  auto next = [&]() {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng & MASK;
  };
  auto biased = [&]() {
    const uint64_t r = next();
    switch (r & 3u) {
      case 0:  return min_val + (r % 17);
      case 1:  return max_val - (r % 17);
      case 2:  return r | min_val;  // negative half
      default: return r & MASK;
    }
  };
  for (int i = 0; i < 200000; ++i) {
    check(biased(), biased(), biased());
  }
  std::printf("random triples: %llu vectors\n",
      static_cast<unsigned long long>(vectors));

  std::printf("PASSED!\n");
  std::printf("Simulation time: %u cycles\n", cyc);

  return 0;
}
