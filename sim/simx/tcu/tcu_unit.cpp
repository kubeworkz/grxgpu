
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

#include <VX_types.h>
#include "tcu_unit.h"
#include "tensor_cfg.h"
#include <rvfloats.h>
#include "core.h"
#include "../dxa/dxa_unit.h"
#include "../sfu_unit.h"
#include "scheduler.h"
#include "local_mem.h"
#include "processor_impl.h"
#include "mem/memory.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <type_traits>

using namespace vortex;

namespace vt = vortex::tensor;
using cfg    = vt::wmma_config_t<VX_CFG_NUM_THREADS>;
using wg_cfg = vt::wgmma_config_t<VX_CFG_NUM_THREADS, vt::fp32, vt::fp32>;
static constexpr uint32_t kFedpWords = wg_cfg::fedpK;
#ifdef VX_CFG_TCU_FEDP2K
static constexpr bool kFedp2K = true;
#else
static constexpr bool kFedp2K = false;
#endif

// Dot-product pipeline depth of the configured tensor-PE type
// (multiply / align / accumulate-reduce / round stage sum).
#if defined(VX_CFG_TCU_TYPE_DSP)
static constexpr uint32_t kFedpLatency = 1 + 8 + log2ceil(2 * cfg::tcK + 1) * 11;
#elif defined(VX_CFG_TCU_TYPE_BHF)
static constexpr uint32_t kFedpLatency = (2 + 1) + 1 + log2ceil(2 * cfg::tcK + 1) * (2 + 1);
#elif defined(VX_CFG_TCU_TYPE_FPNEW)
static constexpr uint32_t kFedpLatency = 6 + 1 + log2ceil(2 * cfg::tcK) * 7 + 7;
#elif defined(VX_CFG_TCU_TYPE_DPI)
static constexpr uint32_t kFedpLatency = 2 + 2;
#else // TFR
static constexpr uint32_t kFedpLatency = 1 + 1 + 1 + 1;
#endif
// End-to-end MMA uop cost: dispatch plus the dot-product pipeline.
static constexpr uint32_t kMmaLatency = 1 + kFedpLatency;

inline uint64_t nan_box(uint32_t value) {
  return value | 0xffffffff00000000;
}

static inline uint8_t unpack_u8(uint32_t word, uint32_t idx) {
  return (word >> (idx * 8)) & 0xffu;
}

// FMA<It, Ot>: fused multiply-add returning an Ot-typed accumulator (bit-packed in uint32).
// Widens narrow inputs/accumulator to fp32, performs mul+add, rounds once to Ot.
template <typename It, typename Ot>
struct FMA {
  using itype = typename It::dtype;
  using otype = typename Ot::dtype;
  static uint32_t eval(itype a, itype b, uint32_t c) {
    otype fa = static_cast<otype>(a);
    otype fb = static_cast<otype>(b);
    otype fc = bit_cast<otype>(c);
    return bit_cast<uint32_t>(fa * fb + fc);
  }
};

// -- fp16 inputs --
template <> struct FMA<vt::fp16, vt::fp32> {
  static uint32_t eval(uint16_t a, uint16_t b, uint32_t c) {
    auto fa = rv_htof_s(a, 0, nullptr);
    auto fb = rv_htof_s(b, 0, nullptr);
    return rv_fadd_s(rv_fmul_s(fa, fb, 0, nullptr), c, 0, nullptr);
  }
};
template <> struct FMA<vt::fp16, vt::fp16> {
  static uint32_t eval(uint16_t a, uint16_t b, uint32_t c) {
    auto fa = rv_htof_s(a, 0, nullptr);
    auto fb = rv_htof_s(b, 0, nullptr);
    auto fc = rv_htof_s(uint16_t(c), 0, nullptr);
    return rv_ftoh_s(rv_fmadd_s(fa, fb, fc, 0, nullptr), 0, nullptr);
  }
};

// -- bf16 inputs --
template <> struct FMA<vt::bf16, vt::fp32> {
  static uint32_t eval(uint16_t a, uint16_t b, uint32_t c) {
    auto fa = rv_btof_s(a, 0, nullptr);
    auto fb = rv_btof_s(b, 0, nullptr);
    return rv_fadd_s(rv_fmul_s(fa, fb, 0, nullptr), c, 0, nullptr);
  }
};
template <> struct FMA<vt::bf16, vt::bf16> {
  static uint32_t eval(uint16_t a, uint16_t b, uint32_t c) {
    auto fa = rv_btof_s(a, 0, nullptr);
    auto fb = rv_btof_s(b, 0, nullptr);
    auto fc = rv_btof_s(uint16_t(c), 0, nullptr);
    return rv_ftob_s(rv_fmadd_s(fa, fb, fc, 0, nullptr), 0, nullptr);
  }
};

// -- fp8 inputs --
template <> struct FMA<vt::fp8, vt::fp32> {
  static uint32_t eval(uint8_t a, uint8_t b, uint32_t c) {
    auto fa = rv_e4m3tof_s(a, 0, nullptr);
    auto fb = rv_e4m3tof_s(b, 0, nullptr);
    return rv_fadd_s(rv_fmul_s(fa, fb, 0, nullptr), c, 0, nullptr);
  }
};
template <> struct FMA<vt::fp8, vt::fp8> {
  static uint32_t eval(uint8_t a, uint8_t b, uint32_t c) {
    auto fa = rv_e4m3tof_s(a, 0, nullptr);
    auto fb = rv_e4m3tof_s(b, 0, nullptr);
    auto fc = rv_e4m3tof_s(uint8_t(c), 0, nullptr);
    return rv_ftoe4m3_s(rv_fmadd_s(fa, fb, fc, 0, nullptr), 0, nullptr);
  }
};

// -- bf8 inputs --
template <> struct FMA<vt::bf8, vt::fp32> {
  static uint32_t eval(uint8_t a, uint8_t b, uint32_t c) {
    auto fa = rv_e5m2tof_s(a, 0, nullptr);
    auto fb = rv_e5m2tof_s(b, 0, nullptr);
    return rv_fadd_s(rv_fmul_s(fa, fb, 0, nullptr), c, 0, nullptr);
  }
};
template <> struct FMA<vt::bf8, vt::bf8> {
  static uint32_t eval(uint8_t a, uint8_t b, uint32_t c) {
    auto fa = rv_e5m2tof_s(a, 0, nullptr);
    auto fb = rv_e5m2tof_s(b, 0, nullptr);
    auto fc = rv_e5m2tof_s(uint8_t(c), 0, nullptr);
    return rv_ftoe5m2_s(rv_fmadd_s(fa, fb, fc, 0, nullptr), 0, nullptr);
  }
};

// -- tf32 inputs --
template <> struct FMA<vt::tf32, vt::fp32> {
  static uint32_t eval(uint32_t a, uint32_t b, uint32_t c) {
    auto fa = rv_tf32tof_s(a, 0, nullptr);
    auto fb = rv_tf32tof_s(b, 0, nullptr);
    return rv_fadd_s(rv_fmul_s(fa, fb, 0, nullptr), c, 0, nullptr);
  }
};
template <> struct FMA<vt::tf32, vt::tf32> {
  static uint32_t eval(uint32_t a, uint32_t b, uint32_t c) {
    auto fa = rv_tf32tof_s(a, 0, nullptr);
    auto fb = rv_tf32tof_s(b, 0, nullptr);
    auto fc = rv_tf32tof_s(c, 0, nullptr);
    return rv_ftotf32_s(rv_fmadd_s(fa, fb, fc, 0, nullptr), 0, nullptr);
  }
};

// Generic FEDP: universal rule keyed on output width.
//   * Wide Ot (fp32): accumulate Σ(a_k*b_k) in fp32, add c_val last.
//   * Narrow Ot (fp16/bf16/fp8/bf8/…): chain FMA<It,Ot> so the accumulator is
//     rounded to Ot each step.
template <typename It, typename Ot>
struct FEDP {
  using itype = typename It::dtype;
  static uint32_t eval(const reg_data_t *a_row, const reg_data_t *b_col, uint32_t c_val) {
    return eval_n(a_row, b_col, c_val, cfg::tcK);
  }

  static uint32_t eval_n(const reg_data_t *a_row, const reg_data_t *b_col, uint32_t c_val, uint32_t k_words) {
    constexpr uint32_t i_ratio = sizeof(uint32_t) / sizeof(itype);
    static_assert(i_ratio * sizeof(itype) == sizeof(uint32_t), "FEDP: tcK * i_ratio must be <= 32");
    if constexpr (std::is_same_v<Ot, vt::fp32>) {
      uint32_t acc = 0;
      for (uint32_t z = 0; z < k_words; ++z) {
        auto a = reinterpret_cast<const itype *>(&a_row[z].u32);
        auto b = reinterpret_cast<const itype *>(&b_col[z].u32);
        uint32_t prod = 0;
        for (uint32_t i = 0; i < i_ratio; ++i) {
          prod = FMA<It, vt::fp32>::eval(a[i], b[i], prod);
        }
        acc = rv_fadd_s(prod, acc, 0, nullptr);
      }
      return rv_fadd_s(c_val, acc, 0, nullptr);
    } else {
      uint32_t acc = c_val;
      for (uint32_t z = 0; z < k_words; ++z) {
        auto a = reinterpret_cast<const itype *>(&a_row[z].u32);
        auto b = reinterpret_cast<const itype *>(&b_col[z].u32);
        for (uint32_t i = 0; i < i_ratio; ++i) {
          acc = FMA<It, Ot>::eval(a[i], b[i], acc);
        }
      }
      return acc;
    }
  }
};

template <>
struct FEDP<vt::int4, vt::int32>{
  static uint32_t eval(const reg_data_t *a_row, const reg_data_t *b_col, uint32_t c_val) {
    return eval_n(a_row, b_col, c_val, cfg::tcK);
  }

  static uint32_t eval_n(const reg_data_t *a_row, const reg_data_t *b_col, uint32_t c_val, uint32_t k_words) {
    auto acc = bit_cast<int32_t>(c_val);
    for (uint32_t z = 0; z < k_words; ++z) {
      auto a = a_row[z].u32;
      auto b = b_col[z].u32;
      for (uint32_t i = 0; i < 8; ++i) { // 8 * 4 bits = 32 bits
        int32_t a_val = (a >> (i * 4)) & 0xF;
        int32_t b_val = (b >> (i * 4)) & 0xF;
        if (a_val & 0x8) {
          a_val |= 0xFFFFFFF0;
        }
        if (b_val & 0x8) {
          b_val |= 0xFFFFFFF0;
        }
        acc += a_val * b_val;
      }
    }
    return bit_cast<uint32_t>(acc);
  }
};

template <>
struct FEDP<vt::uint4, vt::int32>{
  static uint32_t eval(const reg_data_t *a_row, const reg_data_t *b_col, uint32_t c_val) {
    return eval_n(a_row, b_col, c_val, cfg::tcK);
  }

  static uint32_t eval_n(const reg_data_t *a_row, const reg_data_t *b_col, uint32_t c_val, uint32_t k_words) {
    auto acc = bit_cast<int32_t>(c_val);
    for (uint32_t z = 0; z < k_words; ++z) {
      auto a = a_row[z].u32;
      auto b = b_col[z].u32;
      for (uint32_t i = 0; i < 8; ++i) { // 8 * 4 bits = 32 bits
        int32_t a_val = (a >> (i * 4)) & 0xF;
        int32_t b_val = (b >> (i * 4)) & 0xF;
        acc += a_val * b_val;
      }
    }
    return bit_cast<uint32_t>(acc);
  }
};

using PFN_FEDP_N = uint32_t (*)(const reg_data_t*, const reg_data_t*, uint32_t, uint32_t);

static PFN_FEDP_N select_FEDP_N(uint32_t IT, uint32_t OT) {
  switch (OT) {
  case vt::fp32::id:
    switch (IT) {
    case vt::fp16::id:
      return FEDP<vt::fp16, vt::fp32>::eval_n;
    case vt::bf16::id:
      return FEDP<vt::bf16, vt::fp32>::eval_n;
    case vt::fp8::id:
      return FEDP<vt::fp8, vt::fp32>::eval_n;
    case vt::bf8::id:
      return FEDP<vt::bf8, vt::fp32>::eval_n;
    case vt::tf32::id:
      return FEDP<vt::tf32, vt::fp32>::eval_n;
    default:
      break;
    }
    break;
  case vt::fp16::id:
    if (IT == vt::fp16::id)
      return FEDP<vt::fp16, vt::fp16>::eval_n;
    break;
  case vt::bf16::id:
    if (IT == vt::bf16::id)
      return FEDP<vt::bf16, vt::bf16>::eval_n;
    break;
  case vt::fp8::id:
    if (IT == vt::fp8::id)
      return FEDP<vt::fp8, vt::fp8>::eval_n;
    break;
  case vt::bf8::id:
    if (IT == vt::bf8::id)
      return FEDP<vt::bf8, vt::bf8>::eval_n;
    break;
  case vt::tf32::id:
    if (IT == vt::tf32::id)
      return FEDP<vt::tf32, vt::tf32>::eval_n;
    break;
  case vt::int32::id:
    switch (IT) {
    case vt::int8::id:
      return FEDP<vt::int8, vt::int32>::eval_n;
    case vt::uint8::id:
      return FEDP<vt::uint8, vt::int32>::eval_n;
    case vt::int4::id:
      return FEDP<vt::int4, vt::int32>::eval_n;
    case vt::uint4::id:
      return FEDP<vt::uint4, vt::int32>::eval_n;
    default:
      break;
    }
    break;
  default:
    break;
  }
  std::cout << "Error: unsupported mma format: " << IT << " -> " << OT << "!" << std::endl;
  std::abort();
}

// Format-agnostic sparse gather: for each bword, iterate over its elem_count packed
// elements, collect those flagged by lo_mask/hi_mask respectively.
static inline uint32_t gather_sparse(uint32_t bword0, uint32_t bword1,
                                     uint32_t lo_mask, uint32_t hi_mask,
                                     uint32_t elem_bits) {
  uint32_t elem_count = 32 / elem_bits;
  uint32_t elem_mask  = (elem_bits < 32) ? ((1u << elem_bits) - 1u) : ~0u;
  assert((uint32_t)(__builtin_popcount(lo_mask) + __builtin_popcount(hi_mask)) == elem_count &&
         "gather_sparse: total selected elements must equal elem_count");
  uint32_t out = 0, k = 0;
  for (uint32_t i = 0; i < elem_count; ++i) {
    if (lo_mask & (1u << i))
      out |= ((bword0 >> (i * elem_bits)) & elem_mask) << (k++ * elem_bits);
  }
  for (uint32_t i = 0; i < elem_count; ++i) {
    if (hi_mask & (1u << i))
      out |= ((bword1 >> (i * elem_bits)) & elem_mask) << (k++ * elem_bits);
  }
  return out;
}

static inline uint32_t meta_num_cols(uint32_t fmt_s) {
  return vt::sparse_meta_num_cols(fmt_s, VX_CFG_NUM_THREADS);
}

static inline uint32_t meta_row_width(uint32_t elem_bits) {
  // Each K-step uses (32/elem_bits) meta bits per half (lo and hi), 2 halves per row.
  return cfg::tcK * 2 * (32 / elem_bits);
}

class TcuUnit::Impl {
public:

  struct lmem_desc_t {
    uint64_t base = 0;
    uint32_t ldm = 0;
    bool col_major = false;
  };

  Impl(TcuUnit* simobject, Core* core)
    : simobject_(simobject)
    , core_(core)
    , sparse_meta_(VX_CFG_NUM_WARPS, std::vector<uint32_t>(kMetaBanks * kMaxMetaCols, 0))
  #ifdef VX_CFG_TCU_MX_ENABLE
    , mx_meta_a_(VX_CFG_NUM_WARPS, std::vector<uint32_t>(VX_CFG_NUM_THREADS, 0))
    , mx_meta_b_(VX_CFG_NUM_WARPS, std::vector<uint32_t>(VX_CFG_NUM_THREADS, 0))
  #endif
    , perf_stats_()
  {
    exec_done_.fill(false);
    wgmma_planned_warps_.fill(0);
    in_wgmma_.fill(false);
    wgmma_desc_.fill({0, 0});
  }

  ~Impl() {}

  void reset() {
    perf_stats_ = PerfStats();
    for (auto& sparse_meta : sparse_meta_) {
      std::fill(sparse_meta.begin(), sparse_meta.end(), 0);
    }
  #ifdef VX_CFG_TCU_MX_ENABLE
    for (auto& mx_meta : mx_meta_a_) {
      std::fill(mx_meta.begin(), mx_meta.end(), 0);
    }
    for (auto& mx_meta : mx_meta_b_) {
      std::fill(mx_meta.begin(), mx_meta.end(), 0);
    }
  #endif
    exec_done_.fill(false);
    wgmma_planned_warps_.fill(0);
    in_wgmma_.fill(false);
    lmem_desc_.clear();
    wgmma_desc_.fill({0, 0});
    cta_owner_a_.fill(-1);
    cta_owner_b_ = -1;
    wgmma_cta_owner_ = -1;
    wgmma_admitted_warps_ = 0;
    cur_block_ = 0;
    tgm_fsm_ = TgmFsmState{};
  #ifdef TCU_META_ENABLE
    agu_.fill(agu_state_t{});
    agu_issue_rr_ = 0;
  #endif
  }

#ifdef TCU_META_ENABLE
  // Each TCU block tracks one metadata transaction. Requests share the LSU
  // client port, while tags allow their memory latency to overlap.
  static constexpr uint32_t kAguBeats =
      (VX_CFG_NUM_THREADS + VX_CFG_NUM_LSU_LANES - 1) / VX_CFG_NUM_LSU_LANES;

  struct agu_state_t {
    bool busy = false;
    bool complete = false;
    instr_trace_t* trace = nullptr;
    uint32_t wid = 0;
    uint32_t selector = 0;
    uint32_t next_beat = 0;
    uint32_t rsp_count = 0;
    std::array<uint64_t, VX_CFG_NUM_THREADS> addrs{};
    std::array<uint32_t, VX_CFG_NUM_THREADS> words{};
  };
  std::array<agu_state_t, VX_CFG_NUM_TCU_BLOCKS> agu_;
  uint32_t agu_issue_rr_ = 0;

  void agu_start(uint32_t block, uint32_t wid, uint32_t selector,
                 uint64_t base_addr, instr_trace_t* trace) {
    assert((base_addr & 3) == 0 && "metadata base must be word-aligned");
    auto& agu = agu_.at(block);
    agu = agu_state_t{};
    agu.busy     = true;
    agu.trace    = trace;
    agu.wid      = wid;
    agu.selector = selector;
    for (uint32_t t = 0; t < VX_CFG_NUM_THREADS; ++t) {
      agu.addrs.at(t) = base_addr + uint64_t(t) * 4;
    }
  }

  void agu_step() {
    if (!simobject_->agu_req_out.full()) {
      for (uint32_t offset = 0; offset < VX_CFG_NUM_TCU_BLOCKS; ++offset) {
        uint32_t block = (agu_issue_rr_ + offset) % VX_CFG_NUM_TCU_BLOCKS;
        auto& agu = agu_.at(block);
        if (!agu.busy || agu.next_beat >= kAguBeats) {
          continue;
        }
        LsuReq req(VX_CFG_NUM_LSU_LANES);
        req.op   = MemOp::LD;
        req.tag  = block * kAguBeats + agu.next_beat;
        req.wid  = agu.wid;
        req.cid  = agu.trace->cid;
        req.uuid = agu.trace->uuid;
        for (uint32_t i = 0; i < VX_CFG_NUM_LSU_LANES; ++i) {
          uint32_t idx = agu.next_beat * VX_CFG_NUM_LSU_LANES + i;
          if (idx >= VX_CFG_NUM_THREADS) {
            break;
          }
          req.mask.set(i);
          req.addrs.at(i) = agu.addrs.at(idx);
          req.tids.at(i)  = idx % VX_CFG_NUM_THREADS;
        }
        simobject_->agu_req_out.send(req);
        ++agu.next_beat;
        agu_issue_rr_ = (block + 1) % VX_CFG_NUM_TCU_BLOCKS;
        break;
      }
    }

    if (!simobject_->agu_rsp_in.empty()) {
      auto& rsp = simobject_->agu_rsp_in.peek();
      uint32_t block = (uint32_t)rsp.tag / kAguBeats;
      uint32_t beat = (uint32_t)rsp.tag % kAguBeats;
      auto& agu = agu_.at(block);
      for (uint32_t lane = 0; lane < rsp.mask.size(); ++lane) {
        if (!rsp.mask.test(lane)) {
          continue;
        }
        uint32_t idx = beat * VX_CFG_NUM_LSU_LANES + lane;
        assert(idx < VX_CFG_NUM_THREADS && rsp.data.at(lane));
        uint32_t off = agu.addrs.at(idx) & (VX_CFG_MEM_BLOCK_SIZE - 1);
        uint32_t word = 0;
        std::memcpy(&word, rsp.data.at(lane)->data() + off, 4);
        agu.words.at(idx) = word;
        ++agu.rsp_count;
      }
      simobject_->agu_rsp_in.pop();
      if (agu.busy && !agu.complete && agu.rsp_count == VX_CFG_NUM_THREADS) {
        this->agu_deposit(agu);
        agu.complete = true;
      }
    }
  }

  // Deposit the fetched words into the selected metadata SRAM.
  void agu_deposit(const agu_state_t& agu) {
    uint32_t wid = agu.wid;
  #ifdef VX_CFG_TCU_MX_ENABLE
    if (agu.selector & 0x10) {
      auto& dst = (agu.selector & 1) ? mx_meta_b_.at(wid) : mx_meta_a_.at(wid);
      for (uint32_t lane = 0; lane < VX_CFG_NUM_THREADS; ++lane) {
        dst.at(lane) = agu.words.at(lane);
      }
      return;
    }
  #endif
  #ifdef VX_CFG_TCU_SPARSE_ENABLE
    uint32_t slot_idx = agu.selector & 0xf;
    // Map lane T to its (bank, col) metadata cell using the host pack layout:
    //   flat_store = slot*cols_per_load + T/BPS
    //   col  = flat_store / stores_per_col
    //   bank = (flat_store % stores_per_col)*BPS + T%BPS
    // Covers NT < kMetaBanks (stores_per_col > 1) as well as NT >= kMetaBanks.
    constexpr uint32_t PWD = kMetaBanks;
    constexpr uint32_t BPS = cfg::banks_per_store;
    constexpr uint32_t SPC = cfg::stores_per_col;
    constexpr uint32_t CPL = cfg::meta_cols_per_load;
    for (uint32_t T = 0; T < VX_CFG_NUM_THREADS; ++T) {
      uint32_t store_in_load   = T / BPS;
      uint32_t thread_in_store = T % BPS;
      uint32_t flat_store      = slot_idx * CPL + store_in_load;
      uint32_t col             = flat_store / SPC;
      uint32_t store_in_col    = flat_store % SPC;
      uint32_t bank            = store_in_col * BPS + thread_in_store;
      if (bank >= PWD || col >= kMaxMetaCols) {
        continue;
      }
      uint32_t word = agu.words.at(T);
      sparse_meta_.at(wid).at(bank * kMaxMetaCols + col) = word;
      // Trace: META_SRAM write (CSV: wid,bank,col,addr,value).
      if (const char* p = std::getenv("VORTEX_TCU_TRACE")) {
        if (p[0] == '1') {
          fprintf(stderr, "META_TRC,%u,%u,%u,0x%lx,0x%08x\n",
                  wid, bank, col, (unsigned long)agu.addrs.at(T), word);
        }
      }
    }
  #endif
  }
#endif // TCU_META_ENABLE

  void tgm_fsm_tick() {
    auto& fsm = tgm_fsm_;
    // IDLE: look for a new TGM trace
    if (fsm.phase == TgmFsmState::IDLE) {
      for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
        auto& input = simobject_->Inputs.at(b);
        if (input.empty()) continue;
        auto trace = input.peek();
        if (std::get<TcuType>(trace->op_type) != TcuType::TGM) continue;
        auto& instr = *trace->instr_ptr;
        auto tpuArgs = std::get<IntrTcuArgs>(instr.get_args());
        fsm.wid = trace->wid;
        fsm.cta_id = core_->scheduler().warp(trace->wid).cta_csrs.cta_id;
        fsm.a_desc = trace->src_data.at(0).at(0).u32;
        fsm.b_desc = trace->src_data.at(1).at(0).u32;
        fsm.fmt_s   = tpuArgs.fmt_s;
        fsm.k_current = 0;
        fsm.k_end = tpuArgs.step_k;
        // K_END passed via register a2 (x12) when present (TGM encoding).
        if (trace->src_data.size() > 2 && !trace->src_data.at(2).empty()) {
          uint32_t k_end = trace->src_data.at(2).at(0).u32;
          if (k_end != 0) fsm.k_end = k_end;
        }
        if (fsm.k_end == 0) fsm.k_end = 1;  // minimum 1 K-tile
        // Double-buffer stage stride — must match main.cpp's wgmma_dbuf_stride_elems.
        // Use cfg (WMMA config) to match main.cpp, NOT wg_cfg (WGMMA config).
        {
          uint32_t elem_bytes = elem_bits(fsm.fmt_s) / 8;
          uint32_t cta_M = VX_CFG_NUM_WARPS * cfg::xtileM;
          uint32_t stage_elems = cta_M * cfg::tileK + cfg::tileK * cfg::xtileN;
          uint32_t stage_bytes = stage_elems * elem_bytes;
          const uint32_t sweep = VX_CFG_LMEM_NUM_BANKS * (VX_CFG_XLEN / 8);
          uint32_t shift = ((sweep / 2) % VX_CFG_MEM_BLOCK_SIZE == 0) ? sweep / 2 : 0;
          fsm.stage_stride_bytes = ((stage_bytes + sweep - 1) / sweep) * sweep + shift;
        }
        fsm.stage = 0;
        fsm.compute_step = 0;
        uint32_t nrc = (tpuArgs.cd_nregs == 0) ? 8 : (tpuArgs.cd_nregs == 1) ? 16 : 32;
        // compute_total = 1 setup uop + k_steps * (m_steps*n_steps) MMA uops.
        // nrc == m_steps * n_steps for this context, so total = k_steps*nrc + 1.
        // Use wg_cfg (WGMMA geometry: m_steps=2) to match TcuUopGen, NOT cfg
        // (WMMA geometry: m_steps=4), or the fragment-register mapping differs.
        fsm.compute_total = wg_cfg::k_steps * nrc + 1;
        // Tile offsets come from registers a3 (tile_row) and a4 (tile_col).
        // Tile offsets derive from the CTA's block index (CSRs), exactly as
        // the kernel computes them: tile_row = blockIdx.y * cta_M,
        // tile_col = blockIdx.x * xtileN.
        {
          auto& csrs = core_->scheduler().warp(trace->wid).cta_csrs;
          fsm.tile_row = csrs.block_idx[1] * (VX_CFG_NUM_WARPS * wg_cfg::xtileM);
          fsm.tile_col = csrs.block_idx[0] * wg_cfg::xtileN;
        }
        uint32_t nrc_acc = (tpuArgs.cd_nregs == 0) ? 8 : (tpuArgs.cd_nregs == 1) ? 16 : 32;
        fsm.fragC.assign(nrc_acc, std::vector<reg_data_t>(VX_CFG_NUM_THREADS));
        wgmma_desc_[fsm.wid][0] = fsm.a_desc;
        wgmma_desc_[fsm.wid][1] = fsm.b_desc;
        fsm.has_prefetch = false;
        fsm.phase = TgmFsmState::FETCH;
        // Pre-register barrier events for DXA pair (A+B tiles)
        break;
      }
      if (fsm.phase == TgmFsmState::IDLE) return;
    }
    // FETCH: issue DXA pair for current stage
    if (fsm.phase == TgmFsmState::FETCH) {
      // (quiet) TGM_PHASE: FETCH
#ifdef VX_CFG_EXT_DXA_ENABLE
      // Encode the barrier id the kernel way: raw = (bar_no << 8) | cta_id,
      // then decode to the flat per-CTA barrier index. DXA decodes the raw
      // id at release time (bar_decode_id), so both sides must agree.
      uint32_t bar_no   = 2 + (fsm.wid % VX_CFG_NUM_WARPS);
      uint32_t raw_bar  = (bar_no << 8) | (fsm.cta_id & 0xff);
      uint32_t tgm_bar  = bar_decode_id(raw_bar, VX_CFG_NUM_BARRIERS);
      // DXA must place the FULL CTA A tile (cta_M rows) at the tile base so
      // every warp's COMPUTE pass reads its slice from the shared smem tile.
      // The warp's desc points at its own slice: subtract the slice byte
      // offset to recover the tile base.
      uint32_t e_bits    = elem_bits(fsm.fmt_s);
      uint32_t ldm_elems = (fsm.a_desc >> 16) * 8 / e_bits;
      uint32_t warp_rank = fsm.wid % VX_CFG_NUM_WARPS;
      uint32_t slice_bytes = warp_rank * wg_cfg::xtileM * ldm_elems * (e_bits / 8);
      // K offset in source elements = k-tile index * tileK_elems where
      // tileK_elems = k_steps * fedpK * i_ratio (i_ratio = 32/e_bits).
      uint32_t tile_k_elems = wg_cfg::k_steps * wg_cfg::fedpK * (32 / e_bits);
      DxaReq req{};
      req.core      = core_;
      req.uuid      = 0;
      req.wid       = fsm.wid;
      req.desc_slot = 0;
      req.bar_id    = raw_bar;
      req.cta_mask  = 0;
      req.smem_addr = uint64_t(VX_MEM_LMEM_BASE_ADDR) + fsm.stage * fsm.stage_stride_bytes + (fsm.a_desc & 0xFFFF) - slice_bytes;
      req.coords[0] = fsm.k_current * tile_k_elems;
      req.coords[1] = fsm.tile_row;
      req.pair        = true;
      req.desc_slot_b = 1;
      req.smem_addr_b = uint64_t(VX_MEM_LMEM_BASE_ADDR) + fsm.stage * fsm.stage_stride_bytes + (fsm.b_desc & 0xFFFF);
      req.coords_b[0] = fsm.tile_col;
      req.coords_b[1] = fsm.k_current * tile_k_elems;
      auto sfu = core_->sfu_unit();
      if (sfu && !sfu->dxa_req_out.full()) {
        // Arm the completion event BEFORE sending; DXA fires event_release on
        // the last smem write, which advances the barrier phase.
        core_->scheduler().barrier_unit().event_attach(tgm_bar, 2); // fused pair: A and B halves each release
        fsm.bar_wait_phase = core_->scheduler().barrier_unit().get_phase(tgm_bar);
        sfu->dxa_req_out.send(req);
        fsm.phase = TgmFsmState::WAIT_DXA;
      }
      // If channel is full, stay in FETCH and retry next tick
#else
      fsm.phase = TgmFsmState::COMPUTE;
      fsm.compute_step = 0;
#endif
    }
    // WAIT_DXA: wait for DXA pipeline latency
    if (fsm.phase == TgmFsmState::WAIT_DXA) {
      // Check DXA completion. If prefetch was issued in ADVANCE, use
      // the prefetch barrier phase. Otherwise use the FETCH barrier phase.
      uint32_t bar_no   = 2 + (fsm.wid % VX_CFG_NUM_WARPS);
      uint32_t raw_bar  = (bar_no << 8) | (fsm.cta_id & 0xff);
      uint32_t tgm_bar  = bar_decode_id(raw_bar, VX_CFG_NUM_BARRIERS);
      uint32_t expected_phase = fsm.has_prefetch ? fsm.prefetch_bar_wait_phase
                                                  : fsm.bar_wait_phase;
      if (core_->scheduler().barrier_unit().get_phase(tgm_bar) != expected_phase) {
        wgmma_desc_[fsm.wid][0] = fsm.a_desc;
        wgmma_desc_[fsm.wid][1] = fsm.b_desc;
        fsm.phase = TgmFsmState::COMPUTE;
        fsm.compute_step = 0;
      }
    }
    // COMPUTE: execute WGMMA uops (direct LMEM reads, bypass tbuf)
    if (fsm.phase == TgmFsmState::COMPUTE) {
      tgm_direct_read_ = true;
      // (quiet) TGM_PHASE: COMPUTE step=...
      if (fsm.compute_step < fsm.compute_total) {
        uint32_t m_steps = wg_cfg::m_steps;
        // nrc == m_steps * n_steps for this ctx; total includes the setup uop.
        uint32_t mn = (fsm.compute_total - 1) / wg_cfg::k_steps;  // m_steps * n_steps
        // Find TGM trace
        for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
          auto& input = simobject_->Inputs.at(b);
          if (input.empty()) continue;
          auto trace = input.peek();
          if (std::get<TcuType>(trace->op_type) != TcuType::TGM) continue;
          if (trace->wid != fsm.wid) continue;
          auto& tpuArgs = std::get<IntrTcuArgs>(trace->instr_ptr->get_args());
          auto& rd_data = trace->dst_data;
          if (rd_data.empty()) rd_data.assign(VX_CFG_NUM_THREADS, reg_data_t{});
          if (fsm.compute_step == 0) {
            // Setup uop: populate lmem_desc_/wgmma_desc_ from the descriptors
            // (the SS real path does this via plan_wgmma_lines which TGM skips).
            {
              uint32_t so = fsm.stage * fsm.stage_stride_bytes;
              uint32_t sa = (fsm.a_desc & 0xFFFF0000) | ((fsm.a_desc & 0xFFFF) + so);
              uint32_t sb = (fsm.b_desc & 0xFFFF0000) | ((fsm.b_desc & 0xFFFF) + so);
              this->wgmma(fsm.wid, tpuArgs.fmt_s, tpuArgs.fmt_d, 0, 0, 0,
                          sa, sb, rd_data, rd_data, rd_data,
                          rd_data, false, tpuArgs.cd_nregs, tpuArgs.is_a_smem, 1);
            }
          } else {
            uint32_t mma_idx = fsm.compute_step - 1;
            uint32_t k_step  = mma_idx / mn;
            uint32_t rem     = mma_idx % mn;
            uint32_t n       = rem / m_steps;
            uint32_t m       = rem % m_steps;
            uint32_t r       = n * m_steps + m;   // fragment register index
            auto& acc = fsm.fragC.at(r);          // [NT] lanes, persistent accumulator
            this->wgmma(fsm.wid, tpuArgs.fmt_s, tpuArgs.fmt_d, m, n, k_step,
                        fsm.a_desc, fsm.b_desc, acc, acc, acc, rd_data,
                        false, tpuArgs.cd_nregs, tpuArgs.is_a_smem, 0);
            // Fold the FEDP result back into the persistent accumulator.
            for (uint32_t t = 0; t < VX_CFG_NUM_THREADS; ++t)
              acc.at(t) = rd_data.at(t);
          }
          break;
        }
        ++fsm.compute_step;
      } else {
        fsm.phase = TgmFsmState::ADVANCE;
      }
    }
      tgm_direct_read_ = false;
    if (fsm.phase == TgmFsmState::ADVANCE) {
      // (quiet) TGM_PHASE: ADVANCE k=...
      fsm.stage ^= 1u;
      ++fsm.k_current;
      fsm.has_prefetch = false;
      if (fsm.k_current < fsm.k_end) {
#ifdef VX_CFG_EXT_DXA_ENABLE
        // Double-buffer: issue DXA prefetch for next K-tile NOW,
        // so it completes during the next COMPUTE phase.
        {
          uint32_t bar_no   = 2 + (fsm.wid % VX_CFG_NUM_WARPS);
          uint32_t raw_bar  = (bar_no << 8) | (fsm.cta_id & 0xff);
          uint32_t tgm_bar  = bar_decode_id(raw_bar, VX_CFG_NUM_BARRIERS);
          uint32_t e_bits    = elem_bits(fsm.fmt_s);
          uint32_t ldm_elems = (fsm.a_desc >> 16) * 8 / e_bits;
          uint32_t warp_rank = fsm.wid % VX_CFG_NUM_WARPS;
          uint32_t slice_bytes = warp_rank * wg_cfg::xtileM * ldm_elems * (e_bits / 8);
          uint32_t tile_k_elems = wg_cfg::k_steps * wg_cfg::fedpK * (32 / e_bits);
          DxaReq req{};
          req.core      = core_;
          req.uuid      = 0;
          req.wid       = fsm.wid;
          req.desc_slot = 0;
          req.bar_id    = raw_bar;
          req.cta_mask  = 0;
          req.smem_addr = uint64_t(VX_MEM_LMEM_BASE_ADDR) + fsm.stage * fsm.stage_stride_bytes + (fsm.a_desc & 0xFFFF) - slice_bytes;
          req.coords[0] = fsm.k_current * tile_k_elems;
          req.coords[1] = fsm.tile_row;
          req.pair        = true;
          req.desc_slot_b = 1;
          req.smem_addr_b = uint64_t(VX_MEM_LMEM_BASE_ADDR) + fsm.stage * fsm.stage_stride_bytes + (fsm.b_desc & 0xFFFF);
          req.coords_b[0] = fsm.tile_col;
          req.coords_b[1] = fsm.k_current * tile_k_elems;
          auto sfu = core_->sfu_unit();
          if (sfu && !sfu->dxa_req_out.full()) {
            core_->scheduler().barrier_unit().event_attach(tgm_bar, 2); // fused pair: A and B halves each release
            fsm.prefetch_bar_wait_phase = core_->scheduler().barrier_unit().get_phase(tgm_bar);
            sfu->dxa_req_out.send(req);
            fsm.has_prefetch = true;
          }
        }
#endif
        fsm.phase = TgmFsmState::WAIT_DXA;
      } else {
        fsm.phase = TgmFsmState::DONE;
      }
    }  // end ADVANCE
    // DONE: write fragC[0..NRC-1] to float registers f0..f[NRC-1], pop trace, reset FSM
    if (fsm.phase == TgmFsmState::DONE) {
      // Write the full NRC fragment per-lane into the TGM warp's fregs.
      uint32_t nrc = fsm.fragC.size();
      for (uint32_t i = 0; i < nrc; ++i) {
        for (uint32_t t = 0; t < VX_CFG_NUM_THREADS; ++t) {
          core_->dtm_set_freg_lane(fsm.wid, i, t, fsm.fragC.at(i).at(t).u64);
        }
      }
      // Pop the TGM trace belonging to THIS warp and send it to commit.
      for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
        auto& input = simobject_->Inputs.at(b);
        if (input.empty()) continue;
        auto trace = input.peek();
        if (std::get<TcuType>(trace->op_type) != TcuType::TGM) continue;
        if (trace->wid != fsm.wid) continue;
        // Commit path writes freg[rd=0] per-lane from dst_data; mirror the
        // first fragment register so the register file stays consistent.
        trace->dst_data.assign(VX_CFG_NUM_THREADS, reg_data_t{});
        for (uint32_t t = 0; t < VX_CFG_NUM_THREADS; ++t) {
          trace->dst_data[t].u64 = fsm.fragC.at(0).at(t).u64;
        }
        if (simobject_->Outputs.at(b).try_send(trace, kMmaLatency)) {
          input.pop();
          fsm.has_prefetch = false;
          fsm.phase = TgmFsmState::IDLE;
          // A TGM never reaches the per-block retire path, so its lockstep
          // admission slot is released here, when the trace leaves the FSM.
          this->release_cta_slot();
        }
        // else: commit path not ready — stay in DONE and retry next tick.
        // Never reset to IDLE while the trace is still in the input queue,
        // or the FSM re-grabs the same trace and re-runs the whole sequence.
        break;
      }
    }
  }

  void tick() {
  #ifdef TCU_META_ENABLE
    this->agu_step();
  #endif
  #ifdef VX_CFG_TCU_WGMMA_ENABLE
    this->tgm_fsm_tick();
    // (quiet) TCU_INPUT debug removed.
    // Q-warp lock-step probe.
    // Pass 1 — identify active WGMMA blocks and prime each one's plan() on
    // first uop. WMMA and TCU_LD blocks are unaffected (no Q-coupling).
    uint32_t wgmma_active = 0;
    for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
      auto& input = simobject_->Inputs.at(b);
      if (input.empty()) continue;
      auto trace = input.peek();
      { auto _tt = std::get<TcuType>(trace->op_type); if (!tcu_is_wgmma(_tt)) { if (_tt == TcuType::TGM) continue; continue; } }

      uint32_t wid = trace->wid;
      uint64_t wid_bit = (uint64_t(1) << wid);
      int32_t new_cta = (int32_t)core_->scheduler().warp(wid).cta_csrs.cta_id;
      auto& instr = *trace->instr_ptr;
      auto tpuArgs = std::get<IntrTcuArgs>(instr.get_args());

      if (tpuArgs.is_setup_uop)
        continue;

      wgmma_active |= (1u << b);

      // CTA-overlap fence — defer this block's WGMMA if any other block is
      // mid-flight with a different CTA. The shared B buffer assumes
      // single-CTA occupancy across all blocks. Issue-time admission control
      // (Core::issue) normally guarantees only one CTA is ever in flight, so
      // this fence is a safety net.
      bool block_other_cta_inflight = false;
      for (uint32_t k = 0; k < VX_CFG_NUM_TCU_BLOCKS; ++k) {
        if (k == b) continue;
        if (in_wgmma_.at(k) && cta_owner_a_.at(k) != new_cta) {
          block_other_cta_inflight = true;
          break;
        }
      }
      if (block_other_cta_inflight) {
        wgmma_active &= ~(1u << b);
        continue;
      }

      if (wgmma_planned_warps_.at(b) & wid_bit) continue;
      if (!(tpuArgs.step_m == 0 && tpuArgs.step_n == 0 && tpuArgs.step_k == 0)) {
        // Non-first uop arrived without a prior plan: first uop already drained.
        // Mark planned and continue (descriptors persist in lmem_desc_[wid]).
        wgmma_planned_warps_.at(b) |= wid_bit;
        continue;
      }
      uint32_t a_desc = wgmma_desc_[wid][0];
      uint32_t b_desc = wgmma_desc_[wid][1];
      bool needs_setup = kFedp2K && !tpuArgs.is_a_smem
                      && (std::get<TcuType>(trace->op_type) != TcuType::WGMMA_SP);
      if (tpuArgs.is_first_uop && !needs_setup) {
        if (tpuArgs.is_a_smem)
          a_desc = trace->src_data.at(0).at(0).u32;
        b_desc = trace->src_data.at(1).at(0).u32;
        wgmma_desc_[wid][0] = a_desc;
        wgmma_desc_[wid][1] = b_desc;
      }

      // Drop the shared B buffer only when no other block is mid-WGMMA —
      // otherwise we'd evict their resident bytes mid-flight.
      bool any_in_wgmma = false;
      for (auto v : in_wgmma_) any_in_wgmma = any_in_wgmma || v;
      auto& tbuf = simobject_->tbuf();
      if (!any_in_wgmma) {
        tbuf->invalidate_b();
        cta_owner_b_ = -1;
      }
      // Only drop the per-block A buffer when no warp is currently in flight.
      if (!in_wgmma_.at(b)) {
        tbuf->invalidate_a(b);
      }
      this->plan_wgmma_lines(b, wid, a_desc, b_desc, tpuArgs,
                             std::get<TcuType>(trace->op_type) == TcuType::WGMMA_SP);
      if (tbuf->ready_a(b) && tbuf->ready_b()) {
        ++perf_stats_.tbuf_cache_hits;
      }
      in_wgmma_.at(b) = true;
      wgmma_planned_warps_.at(b) |= wid_bit;
      cta_owner_a_.at(b) = new_cta;
      if (cta_owner_b_ == -1) cta_owner_b_ = new_cta;
    }

    // Pass 2 — all active WGMMA blocks must have A/B operands resident
    // before any of them advances.
    if (wgmma_active != 0) {
      uint32_t ready_mask = 0;
      auto& tbuf = simobject_->tbuf();
      bool any_a_pending = false, any_b_pending = false;
      for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
        if (!((wgmma_active >> b) & 1u)) continue;
        auto trace = simobject_->Inputs.at(b).peek();
        auto tpuArgs = std::get<IntrTcuArgs>(trace->instr_ptr->get_args());
        bool a_ok = !tpuArgs.is_a_smem || tbuf->ready_a(b);
        bool b_ok = tbuf->ready_b();
        if (!a_ok) any_a_pending = true;
        if (!b_ok) any_b_pending = true;
        if (a_ok && b_ok) ready_mask |= (1u << b);
      }
      if (ready_mask != wgmma_active) {
        ++perf_stats_.tbuf_stalls;
        // --- K512 livelock probe: dump state on long gates ---
        static uint64_t s_gate_ticks = 0;
        static bool s_gate_dumped = false;
        ++s_gate_ticks;
        if (s_gate_ticks > 2000000 && !s_gate_dumped) {
          s_gate_dumped = true;
          fprintf(stderr, "TCU-LIVELOCK: gate held %llu ticks\n",
                  (unsigned long long)s_gate_ticks);
          for (uint32_t b2 = 0; b2 < VX_CFG_NUM_TCU_BLOCKS; ++b2) {
            if (!((wgmma_active >> b2) & 1u)) continue;
            fprintf(stderr, "  blk%u: pendA=%llu pendB=%llu inWgmma=%u\n",
                    b2,
                    (unsigned long long)tbuf->pending_a(b2),
                    (unsigned long long)tbuf->pending_b(),
                    in_wgmma_.at(b2) ? 1u : 0u);
          }
          fprintf(stderr, "  tbuf lost_rsps=%llu\n",
                  (unsigned long long)tbuf->lost_rsps());
        }
        if (ready_mask == 0) s_gate_ticks = 0;
        // Classify which operand(s) hold the gate, and sample the outstanding
        // line counts on the single shared LMEM port.
        if (any_a_pending && any_b_pending) ++perf_stats_.tbuf_stall_ab;
        else if (any_a_pending)             ++perf_stats_.tbuf_stall_a_only;
        else                                ++perf_stats_.tbuf_stall_b_only;
        for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
          if (!((wgmma_active >> b) & 1u)) continue;
          perf_stats_.tbuf_pend_a_sum += tbuf->pending_a(b);
        }
        perf_stats_.tbuf_pend_b_sum += tbuf->pending_b();
        ++perf_stats_.tbuf_stall_samples;
        return; // hold all blocks; per-block dispatch deferred to next tick
      }
    }
  #endif

    for (uint32_t b = 0; b < VX_CFG_NUM_TCU_BLOCKS; ++b) {
      auto& input = simobject_->Inputs.at(b);
      if (input.empty())
        continue;
      auto trace = input.peek();
      auto tcu_type = std::get<TcuType>(trace->op_type);
      auto tpuArgs = std::get<IntrTcuArgs>(trace->instr_ptr->get_args());
// TGM traces are owned by the FSM - skip them here.
      if (tcu_type == TcuType::TGM) continue;

      #ifdef VX_CFG_TCU_WGMMA_ENABLE
      // CTA-overlap fence deferred this block — skip until pass 1 plans it.
      if (tcu_is_wgmma(tcu_type) && !tpuArgs.is_setup_uop &&
          !(wgmma_planned_warps_.at(b) & (uint64_t(1) << trace->wid)))
        continue;
      if (tcu_is_wgmma(tcu_type) && !tpuArgs.is_setup_uop) {
        int32_t this_cta = (int32_t)core_->scheduler().warp(trace->wid).cta_csrs.cta_id;
        bool block_other_cta_inflight = false;
        for (uint32_t k = 0; k < VX_CFG_NUM_TCU_BLOCKS; ++k) {
          if (k == b) continue;
          if (in_wgmma_.at(k) && cta_owner_a_.at(k) != this_cta) {
            block_other_cta_inflight = true;
            break;
          }
        }
        if (block_other_cta_inflight)
          continue;
      }
    #endif

      // Execute once per trace; results persist across backpressure retries
      // via exec_done_[b].
      if (!exec_done_.at(b)) {
        uint32_t wid = trace->wid;
        uint32_t num_threads = VX_CFG_NUM_THREADS;
        auto& rs1_data = trace->src_data[0];
        auto& rs2_data = trace->src_data[1];
        auto& rs3_data = trace->src_data[2];
        trace->dst_data.assign(num_threads, reg_data_t{});
        auto& rd_data = trace->dst_data;

        switch (tcu_type) {
        case TcuType::WMMA:
        case TcuType::WMMA_SP:
          this->wmma(wid, tpuArgs.fmt_s, tpuArgs.fmt_d,
                     tpuArgs.step_m, tpuArgs.step_n, tpuArgs.step_k,
                     rs1_data, rs2_data, rs3_data, rd_data,
                     tcu_is_sparse(tcu_type));
          break;
      #ifdef VX_CFG_TCU_WGMMA_ENABLE
        case TcuType::WGMMA:
        case TcuType::WGMMA_SP: {
          uint32_t a_desc = rs1_data.empty() ? 0 : rs1_data.at(0).u32;
          uint32_t b_desc = rs2_data.empty() ? 0 : rs2_data.at(0).u32;
          cur_block_ = b;
          // CTA lockstep invariant: no block may execute a WGMMA uop for a
          // different cta_id while another block is mid-WGMMA.
          if (!tpuArgs.is_setup_uop) {
            int32_t this_cta = (int32_t)core_->scheduler().warp(wid).cta_csrs.cta_id;
            for (uint32_t k = 0; k < VX_CFG_NUM_TCU_BLOCKS; ++k) {
              if (k == b) continue;
              if (in_wgmma_.at(k) && cta_owner_a_.at(k) != this_cta) {
                std::cerr << "*** TCU CTA lockstep violation: block " << b
                          << " executing WGMMA cta_id=" << this_cta
                          << " while block " << k << " holds cta_id="
                          << cta_owner_a_.at(k) << std::endl;
                std::abort();
              }
            }
          }
          this->wgmma(wid, tpuArgs.fmt_s, tpuArgs.fmt_d,
                      tpuArgs.step_m, tpuArgs.step_n, tpuArgs.step_k,
                      a_desc, b_desc, rs1_data, rs2_data, rs3_data, rd_data,
                      tcu_is_sparse(tcu_type),
                      tpuArgs.cd_nregs, tpuArgs.is_a_smem, tpuArgs.is_setup_uop);
        } break;
      #endif
      #ifdef TCU_META_ENABLE
        case TcuType::TCU_LD: {
          if (agu_.at(b).busy) {
            continue;
          }
          // rs1 is a full-width address (.u64); use u64 to avoid truncation on XLEN=64.
          uint64_t base_addr = rs1_data.empty() ? 0 : rs1_data.at(0).u64;
          this->agu_start(b, wid, tpuArgs.fmt_d, base_addr, trace);
        } break;
      #ifdef VX_CFG_TCU_WGMMA_ENABLE
        case TcuType::TGM: {
        } break;
      #endif
      #endif
        default:
          std::abort();
        }
        exec_done_.at(b) = true;
      }

      uint32_t delay = 0;
      switch (tcu_type) {
      case TcuType::WMMA:
      case TcuType::WMMA_SP:
      case TcuType::WGMMA:
      case TcuType::WGMMA_SP:
        delay = kMmaLatency;
        break;
      #ifdef VX_CFG_TCU_WGMMA_ENABLE
      case TcuType::TGM:
        delay = kMmaLatency;
        break;
      #endif
    #ifdef TCU_META_ENABLE
      case TcuType::TCU_LD:
        // The AGU round-trip models the memory latency; the remaining
        // cycles cover the metadata deposit and retire.
        delay = 3;
        break;
    #endif
      default:
        std::abort();
      }
    #ifdef TCU_META_ENABLE
      // TCU_LD retires only after its words are deposited into the
      // metadata SRAM.
      if (tcu_type == TcuType::TCU_LD) {
        auto& agu = agu_.at(b);
        assert(agu.busy && agu.trace == trace);
        if (!agu.complete) {
          continue; // metadata still in flight — hold the block
        }
      }
    #endif
      if (simobject_->Outputs.at(b).try_send(trace, delay)) {
        exec_done_.at(b) = false;
      #ifdef VX_CFG_TCU_WGMMA_ENABLE
        // Clear this warp's plan bit on its last uop so the next WGMMA
        // re-decodes descriptors. Block stays in_wgmma_ until all warps drain.
        if (tcu_is_wgmma(tcu_type) && trace->instr_ptr->get_fu_unlock()) {
          uint64_t wid_bit = (uint64_t(1) << trace->wid);
          wgmma_planned_warps_.at(b) &= ~wid_bit;
          if (wgmma_planned_warps_.at(b) == 0) {
            in_wgmma_.at(b) = false;
            cta_owner_a_.at(b) = -1;
          }
          // Release the WGMMA admission slot once every admitted warp has
          // retired its final uop.
          this->release_cta_slot();
        }
      #endif
      #ifdef TCU_META_ENABLE
        // TCU_LD retired: free the AGU for the next metadata load.
        if (tcu_type == TcuType::TCU_LD) {
          agu_.at(b) = agu_state_t{};
        }
      #endif
        DT(3, simobject_->name() << " execute: op=" << tcu_type << ", " << *trace);
        input.pop();
      }
    }
  }

  // Plan all line addresses required for the current WGMMA's A, B and
  // sparse-metadata tiles into the per-role caches inside TcuTbuf.
  // Lines already resident or in-flight are skipped (additive plan).
  void plan_wgmma_lines(uint32_t b, uint32_t wid,
                        uint32_t a_desc, uint32_t b_desc,
                        const IntrTcuArgs& args, bool is_sparse) {
    uint32_t fmt_s = args.fmt_s;
    bool is_a_smem = args.is_a_smem;
    uint32_t e_bits = elem_bits(fmt_s);
    // NRC: cd_nregs 0/1/2 → 8/16/32; xtileN = NRC * NT / xtileM.
    uint32_t nrc      = (args.cd_nregs == 0) ? 8 : (args.cd_nregs == 1) ? 16 : 32;
    uint32_t xtile_n  = (nrc * VX_CFG_NUM_THREADS) / wg_cfg::xtileM;

    lmem_desc_t sd_a{}, sd_b{};
    if (is_a_smem) {
      sd_a = {uint64_t(VX_MEM_LMEM_BASE_ADDR) + (a_desc & 0xFFFF), (a_desc >> 16) * 8 / e_bits, false};
      lmem_desc_[wid][0] = sd_a;
    }
    sd_b = {uint64_t(VX_MEM_LMEM_BASE_ADDR) + (b_desc & 0xFFFF), (b_desc >> 16) * 8 / e_bits, false};
    lmem_desc_[wid][1] = sd_b;

    // tileK = xtileK × ratio (ratio = 32/e_bits); sparse compresses K on A only.
    uint32_t ratio  = 32 / e_bits;
    uint32_t tile_k = uint32_t(wg_cfg::xtileK) * ratio;
    uint32_t a_k    = is_sparse ? (tile_k / 2) : tile_k;

    // ldm==0 → block-major layout; ldm!=0 → row-major (stride in elements).
    uint32_t fedp_words  = kFedpWords;
    uint32_t b_k_blk_dim = fedp_words * ratio;
    uint32_t a_k_blk_dim = is_sparse ? (cfg::tcK * ratio) : b_k_blk_dim;
    uint32_t a_blk_elems = cfg::tcM * a_k_blk_dim;
    uint32_t b_blk_elems = b_k_blk_dim * cfg::tcN;
    uint32_t n_steps     = xtile_n / cfg::tcN;

    auto& tbuf = simobject_->tbuf();

    // Plan A lines (SS mode only): xtileM rows × a_k columns.
    if (is_a_smem) {
      bool a_block_major = (sd_a.ldm == 0);
      std::vector<uint64_t> a_lines;
      a_lines.reserve(uint32_t(wg_cfg::xtileM) * a_k);
      for (uint32_t r = 0; r < wg_cfg::xtileM; ++r) {
        for (uint32_t c = 0; c < a_k; ++c) {
          uint64_t elem_off;
          if (a_block_major) {
            uint32_t m_blk = r / cfg::tcM;
            uint32_t i_in  = r % cfg::tcM;
            uint32_t k_blk = c / a_k_blk_dim;
            uint32_t k_in  = c % a_k_blk_dim;
            elem_off = (k_blk * wg_cfg::m_steps + m_blk) * a_blk_elems
                     + i_in * a_k_blk_dim + k_in;
          } else {
            elem_off = uint64_t(r) * sd_a.ldm + c;
          }
          uint64_t addr = sd_a.base + elem_off * e_bits / 8;
          a_lines.push_back(addr & ~uint64_t(VX_CFG_MEM_BLOCK_SIZE - 1));
        }
      }
      tbuf->plan_a(b, a_lines);
      // Sparse metadata is preloaded into sparse_meta_ via TCU_LD;
      // no metadata lines are planned through tbuf here.
    }

    // Plan B lines: always dense in K, tileK rows × xtileN columns.
    //   ldm == 0 → block-major; ldm != 0 → K-major (smem[n*ldm + k]).
    bool b_block_major = (sd_b.ldm == 0);
    std::vector<uint64_t> b_lines;
    b_lines.reserve(tile_k * xtile_n);
    for (uint32_t r = 0; r < tile_k; ++r) {
      for (uint32_t c = 0; c < xtile_n; ++c) {
        uint64_t elem_off;
        if (b_block_major) {
          uint32_t k_blk = r / b_k_blk_dim;
          uint32_t r_in  = r % b_k_blk_dim;
          uint32_t n_blk = c / cfg::tcN;
          uint32_t n_in  = c % cfg::tcN;
          // Within-block layout: N outer, K inner.
          elem_off = (k_blk * n_steps + n_blk) * b_blk_elems
                   + n_in * b_k_blk_dim + r_in;
        } else {
          elem_off = uint64_t(c) * sd_b.ldm + r;
        }
        uint64_t addr = sd_b.base + elem_off * e_bits / 8;
        b_lines.push_back(addr & ~uint64_t(VX_CFG_MEM_BLOCK_SIZE - 1));
      }
    }
    tbuf->plan_b(b_lines);
  }


  void wmma(uint32_t wid,
            uint32_t fmt_s,
            uint32_t fmt_d,
            uint32_t step_m,
            uint32_t step_n,
            uint32_t step_k,
            const std::vector<reg_data_t>& rs1_data,
            const std::vector<reg_data_t>& rs2_data,
            const std::vector<reg_data_t>& rs3_data,
            std::vector<reg_data_t>& rd_data,
            bool is_sparse) {
    if (is_sparse) {
      if (!vt::sparse_format_supported(fmt_s)) {
        std::cout << "Error: WMMA_SP unsupported input format: "
                  << vt::fmt_string(fmt_s) << " (id=" << fmt_s
                  << ")." << std::endl;
        std::abort();
      }
      if ((VX_CFG_NUM_THREADS % cfg::b_block_size_sp) != 0) {
        std::cout << "Error: VX_CFG_NUM_THREADS must be divisible by sparse B block size" << std::endl;
        std::abort();
      }
    }

    uint32_t a_off = (step_m % cfg::a_sub_blocks) * cfg::a_block_size;
    uint32_t b_off = is_sparse
                   ? (step_n % cfg::b_sub_blocks_sp) * cfg::b_block_size_sp
                   : (step_n % cfg::b_sub_blocks)    * cfg::b_block_size;

    // WMMA occupies the low half of a widened FEDP and zeros the unused half.
    reg_data_t a_tile[cfg::tcM * kFedpWords] = {};
    for (uint32_t i = 0; i < cfg::tcM; ++i) {
      for (uint32_t z = 0; z < cfg::tcK; ++z) {
        a_tile[i * kFedpWords + z] = rs1_data.at(a_off + i * cfg::tcK + z);
      }
    }

    reg_data_t b_tile[cfg::tcM * cfg::tcN * kFedpWords] = {};
    if (is_sparse) {
      constexpr uint32_t kCompression = 2;
      uint32_t ebits = elem_bits(fmt_s);
      uint32_t meta_bits = 32 / ebits;
      uint32_t bank = step_m * (cfg::k_steps / 2) + step_k;
      auto meta_bit = [&](uint32_t bit_idx) {
        return (sparse_meta_.at(wid).at(bank * kMaxMetaCols + bit_idx / 32) >> (bit_idx % 32)) & 1u;
      };
      for (uint32_t i = 0; i < cfg::tcM; ++i) {
        uint32_t row_base = i * meta_row_width(ebits);
        for (uint32_t j = 0; j < cfg::tcN; ++j) {
          // Sym-sparse pairs columns (j with j+tcN/2); with tcN<2 there is
          // nothing to pair, so keep j untransformed. The tcN>=2 guard also
          // keeps the tcN/2 constexpr division well-defined for 1-thread
          // builds (NUM_THREADS=1 -> tcN=1) that never run TCU kernels.
          uint32_t j_sp = (cfg::sym_sparse && cfg::tcN >= 2) ? (j % (cfg::tcN / 2)) : j;
          for (uint32_t z = 0; z < cfg::tcK; ++z) {
            uint32_t b_idx = b_off + j_sp * cfg::tcK * kCompression + z * kCompression;
            uint32_t lo = 0, hi = 0;
            for (uint32_t b = 0; b < meta_bits; ++b) {
              lo |= meta_bit(row_base + meta_bits * z + b) << b;
              hi |= meta_bit(row_base + meta_bits * (cfg::tcK + z) + b) << b;
            }
            b_tile[(i * cfg::tcN + j) * kFedpWords + z].u32 =
                gather_sparse(rs2_data.at(b_idx).u32, rs2_data.at(b_idx + 1).u32, lo, hi, ebits);
          }
        }
      }
    } else {
      for (uint32_t i = 0; i < cfg::tcM; ++i) {
        for (uint32_t j = 0; j < cfg::tcN; ++j) {
          for (uint32_t z = 0; z < cfg::tcK; ++z) {
            b_tile[(i * cfg::tcN + j) * kFedpWords + z] = rs2_data.at(b_off + j * cfg::tcK + z);
          }
        }
      }
    }

    fedp_tile(wid, step_m, step_n, step_k, fmt_s, fmt_d,
              a_tile, b_tile, rs3_data, rd_data,
              is_sparse, kFedpWords, cfg::tcK,
              cfg::k_steps * cfg::tcK);
  }

  void wgmma(uint32_t wid,
             uint32_t fmt_s,
             uint32_t fmt_d,
             uint32_t step_m,
             uint32_t step_n,
             uint32_t step_k,
             uint32_t a_desc,
             uint32_t b_desc,
             const std::vector<reg_data_t>& rs1_data,
             const std::vector<reg_data_t>& rs2_data,
             const std::vector<reg_data_t>& rs3_data,
             std::vector<reg_data_t>& rd_data,
             bool is_sparse,
             uint32_t cd_nregs,
             uint32_t is_a_smem,
             uint32_t is_setup_uop) {
    if (is_sparse && !vt::sparse_format_supported(fmt_s)) {
      std::cout << "Error: WGMMA_SP unsupported input format: "
                << vt::fmt_string(fmt_s) << " (id=" << fmt_s << ")" << std::endl;
      std::abort();
    }

    uint32_t ratio   = elem_ratio(fmt_s);
    uint32_t k_words = is_sparse ? cfg::tcK : kFedpWords;
    uint32_t e_bits = elem_bits(fmt_s);

    // Decode smem descriptors (B always from smem, A optionally).
    if (is_setup_uop) {
      wgmma_desc_[wid][0] = a_desc;
      wgmma_desc_[wid][1] = b_desc;
      if (is_a_smem) {
        lmem_desc_[wid][0] = {uint64_t(VX_MEM_LMEM_BASE_ADDR) + (a_desc & 0xFFFF), (a_desc >> 16) * 8 / e_bits, false};
      }
      lmem_desc_[wid][1] = {uint64_t(VX_MEM_LMEM_BASE_ADDR) + (b_desc & 0xFFFF), (b_desc >> 16) * 8 / e_bits, false};
      uint32_t nrc = (cd_nregs == 0) ? 8 : (cd_nregs == 1) ? 16 : 32;
      cur_xtile_n_ = (nrc * VX_CFG_NUM_THREADS) / wg_cfg::xtileM;
      return;
    }

    lmem_desc_t sd_a = lmem_desc_[wid][0];
    lmem_desc_t sd_b = lmem_desc_[wid][1];
    // load_lmem_word distinguishes A from B by descriptor base.
    cur_a_desc_base_ = is_a_smem ? sd_a.base : ~uint64_t(0);
    cur_is_sparse_ = is_sparse;
    // NRC: cd_nregs 0/1/2 → 8/16/32; xtileN = NRC * NT / xtileM.
    {
      uint32_t nrc = (cd_nregs == 0) ? 8 : (cd_nregs == 1) ? 16 : 32;
      cur_xtile_n_ = (nrc * VX_CFG_NUM_THREADS) / wg_cfg::xtileM;
    }

    reg_data_t a_tile[cfg::tcM * kFedpWords] = {};
    for (uint32_t i = 0; i < cfg::tcM; ++i) {
      uint32_t a_row_idx = step_m * cfg::tcM + i;
      for (uint32_t z = 0; z < k_words; ++z) {
        if (is_a_smem) {
          uint32_t k_elem = (step_k * k_words + z) * ratio;
          a_tile[i * k_words + z].u32 =
              load_lmem_word(sd_a, a_row_idx, k_elem, fmt_s, false, false);
        } else {
          if (z < cfg::tcK) {
            a_tile[i * k_words + z] = rs1_data.at(i * cfg::tcK + z);
          } else {
            a_tile[i * k_words + z] = rs2_data.at(i * cfg::tcK + (z - cfg::tcK));
          }
        }
      }
    }

    reg_data_t b_tile[cfg::tcM * cfg::tcN * kFedpWords] = {};
    if (is_sparse) {
      uint32_t ebits       = elem_bits(fmt_s);
      uint32_t rtl_i_ratio = 32 / ebits;
      uint32_t meta_row_w  = k_words * 2 * rtl_i_ratio;
      // Bank encoding {step_m, step_k_half}: m=1 → bank (cfg::k_steps/2).
      uint32_t wg_bank = step_m * (cfg::k_steps / 2) + step_k;
      // Metadata is preloaded into sparse_meta_ via TCU_LD before dispatch.
      auto meta_bit_wg = [&](uint32_t bit_idx) -> uint32_t {
        uint32_t word_idx = wg_bank * kMaxMetaCols + bit_idx / 32;
        uint32_t word_val = sparse_meta_.at(wid).at(word_idx);
        // Trace: META_RD (CSV: wid,step_m,step_k,bank,value).
        if (const char* p = std::getenv("VORTEX_TCU_TRACE")) {
          if (p[0] == '1' && (bit_idx % 32) == 0) {
            fprintf(stderr, "META_RD,%u,%u,%u,%u,0x%08x\n",
                    wid, step_m, step_k, wg_bank, word_val);
          }
        }
        return (word_val >> (bit_idx % 32)) & 1u;
      };
      for (uint32_t i = 0; i < cfg::tcM; ++i) {
        uint32_t row_base = i * meta_row_w;
        for (uint32_t j = 0; j < cfg::tcN; ++j) {
          uint32_t b_col_idx = step_n * cfg::tcN + j;
          for (uint32_t z = 0; z < k_words; ++z) {
            uint32_t lo = 0, hi = 0;
            for (uint32_t b = 0; b < rtl_i_ratio; ++b) {
              lo |= meta_bit_wg(row_base + rtl_i_ratio * z              + b) << b;
              hi |= meta_bit_wg(row_base + rtl_i_ratio * (k_words + z) + b) << b;
            }
            constexpr uint32_t kCompression = 2;
            uint32_t k_elem_b0 = (step_k * k_words + z) * ratio * kCompression;
            uint32_t bword0 = load_lmem_word(sd_b, k_elem_b0,         b_col_idx, fmt_s, true, true);
            uint32_t bword1 = load_lmem_word(sd_b, k_elem_b0 + ratio, b_col_idx, fmt_s, true, true);
            uint32_t gathered = gather_sparse(bword0, bword1, lo, hi, ebits);
            b_tile[(i * cfg::tcN + j) * k_words + z].u32 = gathered;
            // Trace: B-gather (CSV: wid,step_m,step_n,i,lane,bword0,bword1,lo,hi,gathered).
            if (const char* p = std::getenv("VORTEX_TCU_TRACE")) {
              if (p[0] == '1') {
                fprintf(stderr, "GATHER,%u,%u,%u,%u,%u,0x%08x,0x%08x,%u,%u,0x%08x\n",
                        wid, step_m, step_n, i, j*k_words+z,
                        bword0, bword1, lo, hi, gathered);
              }
            }
          }
        }
      }
    } else {
      for (uint32_t i = 0; i < cfg::tcM; ++i) {
        for (uint32_t j = 0; j < cfg::tcN; ++j) {
          uint32_t b_col_idx = step_n * cfg::tcN + j;
          for (uint32_t z = 0; z < k_words; ++z) {
            uint32_t k_elem = (step_k * k_words + z) * ratio;
            b_tile[(i * cfg::tcN + j) * k_words + z].u32 =
                load_lmem_word(sd_b, k_elem, b_col_idx, fmt_s, true, false);
          }
        }
      }
    }

    fedp_tile(wid, step_m, step_n, step_k, fmt_s, fmt_d,
              a_tile, b_tile, rs3_data, rd_data,
              is_sparse, k_words, k_words,
              wg_cfg::k_steps * wg_cfg::fedpK);
    __unused(b_desc);
  }

  const PerfStats& perf_stats() const {
    // lmem_reads: total MemReq traffic from TcuTbuf (abuf + bbuf).
    perf_stats_.lmem_reads = simobject_->tbuf()->reads();
    return perf_stats_;
  }

  // ---- WGMMA CTA admission control (queried by Core::issue) ----

  bool wgmma_cta_blocked(uint32_t wid) const {
    int32_t cta = (int32_t)core_->scheduler().warp(wid).cta_csrs.cta_id;
    return (wgmma_cta_owner_ != -1 && wgmma_cta_owner_ != cta);
  }

  void wgmma_cta_admit(uint32_t wid) {
    int32_t cta = (int32_t)core_->scheduler().warp(wid).cta_csrs.cta_id;
    if (wgmma_cta_owner_ == -1) {
      wgmma_cta_owner_ = cta;
    }
    ++wgmma_admitted_warps_;
  }

private:
  void release_cta_slot() {
    if (wgmma_admitted_warps_ > 0) {
      --wgmma_admitted_warps_;
      if (wgmma_admitted_warps_ == 0) {
        wgmma_cta_owner_ = -1;
      }
    }
  }

  uint32_t elem_bits(uint32_t fmt_s) const {
    switch (fmt_s) {
    case vt::fp32::id:
    case vt::tf32::id:
    case vt::int32::id:
      return 32;
    case vt::fp16::id:
    case vt::bf16::id:
      return 16;
    case vt::fp8::id:
    case vt::bf8::id:
    case vt::int8::id:
    case vt::uint8::id:
    case vt::mxfp8::id:
    case vt::mxbf8::id:
    case vt::mxfp6::id:
    case vt::nvfp6::id:
      return 8;
    case vt::int4::id:
    case vt::uint4::id:
    case vt::mxfp4::id:
    case vt::nvfp4::id:
      return 4;
    default:
      std::abort();
    }
  }

  uint32_t elem_ratio(uint32_t fmt_s) const {
    return 32 / elem_bits(fmt_s);
  }

  uint32_t mx_tile_scale_blocks(uint32_t fmt_s, uint32_t tile_k_words) const {
    uint32_t logical_tile_k = tile_k_words * elem_ratio(fmt_s);
    uint32_t block_size = vt::mx_scale_block_size(fmt_s);
    return std::max(1u, (logical_tile_k + block_size - 1) / block_size);
  }

  static uint8_t meta_byte(const std::vector<uint32_t>& words, uint32_t index) {
    return (words.at(index / 4) >> (8 * (index & 0x3))) & 0xff;
  }

  uint32_t eval_mx_fedp(uint32_t wid, uint32_t fmt_s, uint32_t fmt_d,
                        uint32_t step_m, uint32_t step_n, uint32_t step_k,
                        uint32_t i, uint32_t j, const reg_data_t* a_row,
                        const reg_data_t* b_col, uint32_t c_val, bool is_sparse,
                        uint32_t fedp_words, uint32_t tile_k_words) const {
#ifndef VX_CFG_TCU_MX_ENABLE
    __unused(wid, fmt_s, fmt_d, step_m, step_n, step_k, i, j, a_row, b_col,
             is_sparse, fedp_words, tile_k_words);
    return c_val;
#else
    uint32_t ratio = elem_ratio(fmt_s);
    uint32_t scale_blocks_k = mx_tile_scale_blocks(fmt_s, tile_k_words);
    uint32_t block_size = vt::mx_scale_block_size(fmt_s);
    auto scale_a = [&](uint32_t elem_k) {
      uint32_t row = step_m * cfg::tcM + i;
      return meta_byte(mx_meta_a_.at(wid), row * scale_blocks_k + elem_k / block_size);
    };
    auto scale_b = [&](uint32_t elem_k) {
      uint32_t col = step_n * cfg::tcN + j;
      return meta_byte(mx_meta_b_.at(wid), col * scale_blocks_k + elem_k / block_size);
    };

    if (fmt_d == vt::fp32::id) {
      uint32_t acc = c_val;
      for (uint32_t z = 0; z < fedp_words; ++z) {
        for (uint32_t e = 0; e < ratio; ++e) {
          uint32_t sparse_ratio = is_sparse ? 2 : 1;
          uint32_t elem_k = ((step_k * fedp_words + z) * ratio + e) * sparse_ratio;
          uint32_t xa, xb;
          if (fmt_s == vt::mxfp8::id) {
            xa = rv_mxfp8tof_s((a_row[z].u32 >> (8 * e)) & 0xff, scale_a(elem_k), 0, nullptr);
            xb = rv_mxfp8tof_s((b_col[z].u32 >> (8 * e)) & 0xff, scale_b(elem_k), 0, nullptr);
          } else if (fmt_s == vt::mxbf8::id) {
            xa = rv_mxbf8tof_s((a_row[z].u32 >> (8 * e)) & 0xff, scale_a(elem_k), 0, nullptr);
            xb = rv_mxbf8tof_s((b_col[z].u32 >> (8 * e)) & 0xff, scale_b(elem_k), 0, nullptr);
          } else if (fmt_s == vt::mxfp4::id) {
            xa = rv_mxfp4tof_s((a_row[z].u32 >> (4 * e)) & 0xf, scale_a(elem_k), 0, nullptr);
            xb = rv_mxfp4tof_s((b_col[z].u32 >> (4 * e)) & 0xf, scale_b(elem_k), 0, nullptr);
          } else if (fmt_s == vt::nvfp4::id) {
            xa = rv_nvfp4tof_s((a_row[z].u32 >> (4 * e)) & 0xf, scale_a(elem_k), 0, nullptr);
            xb = rv_nvfp4tof_s((b_col[z].u32 >> (4 * e)) & 0xf, scale_b(elem_k), 0, nullptr);
          } else if (fmt_s == vt::mxfp6::id) {
            xa = rv_mxfp6tof_s((a_row[z].u32 >> (8 * e)) & 0xff, scale_a(elem_k), 0, nullptr);
            xb = rv_mxfp6tof_s((b_col[z].u32 >> (8 * e)) & 0xff, scale_b(elem_k), 0, nullptr);
          } else if (fmt_s == vt::nvfp6::id) {
            xa = rv_nvfp6tof_s((a_row[z].u32 >> (8 * e)) & 0xff, scale_a(elem_k), 0, nullptr);
            xb = rv_nvfp6tof_s((b_col[z].u32 >> (8 * e)) & 0xff, scale_b(elem_k), 0, nullptr);
          } else {
            std::abort();
          }
          acc = rv_fadd_s(rv_fmul_s(xa, xb, 0, nullptr), acc, 0, nullptr);
        }
      }
      return acc;
    }

    std::cout << "Error: unsupported MX mma format: " << fmt_s << " -> " << fmt_d << "!" << std::endl;
    std::abort();
#endif
  }

  // Gather one 32-bit operand word from a TCU line cache.
  // `read_line` is supplied by the caller and routes to the right per-role
  // buffer inside TcuTbuf (A → read_a, B → read_b). For sub-32-bit formats,
  // packs `ratio = 32 / e_bits` adjacent elements along the K direction
  // (col for A, row for B via pack_along_row).
  template <typename ReadLine>
  uint32_t gather_word(ReadLine read_line, const lmem_desc_t& desc,
                       uint32_t row, uint32_t col,
                       uint32_t fmt_s, bool pack_along_row, bool sparse_b,
                       bool sparse_a_layout) const {
    uint32_t e_bits  = elem_bits(fmt_s);
    uint32_t ratio   = (e_bits >= 32) ? 1 : (32 / e_bits);
    uint32_t result = 0;
    for (uint32_t r = 0; r < ratio; ++r) {
      uint32_t cur_row = pack_along_row ? (row + r) : row;
      uint32_t cur_col = pack_along_row ? col       : (col + r);
      uint64_t elem_off;
      if (desc.ldm == 0) {
        // Block-major SMEM. K dimension is along col for A (pack_along_row
        // false) and along row for B (pack_along_row true).
        uint32_t k_blk_dim = (sparse_a_layout && !pack_along_row)
                           ? (cfg::tcK * ratio)
                           : (kFedpWords * ratio);
        if (pack_along_row && sparse_b) {
          // Sparse B in flat (candidate-pair) layout: block-contiguous
          // K-word-major / N-inner order [kw_in*tcN + n_in] (mirrors
          // vx_tensor.h b_sp_flat_idx). The bbuf applies the candidate-pair
          // read-perm; here we just read logically.
          uint32_t b_tcK_words = cfg::tcK * 2;
          uint32_t k_word = cur_row / ratio;
          uint32_t elem   = cur_row % ratio;
          uint32_t k_blk  = k_word / b_tcK_words;
          uint32_t kw_in  = k_word % b_tcK_words;
          uint32_t n_blk  = cur_col / cfg::tcN;
          uint32_t n_in   = cur_col % cfg::tcN;
          uint32_t blk_words = cfg::tcN * b_tcK_words;
          uint32_t n_steps   = cur_xtile_n_ / cfg::tcN;
          uint64_t word_off  = (k_blk * n_steps + n_blk) * blk_words
                             + (kw_in * cfg::tcN + n_in);
          elem_off = word_off * ratio + elem;
        } else if (pack_along_row) {
          // Dense B (block-major): r is K coord, c is N coord; N outer, K inner.
          uint32_t k_blk = cur_row / k_blk_dim;
          uint32_t r_in  = cur_row % k_blk_dim;
          uint32_t n_blk = cur_col / cfg::tcN;
          uint32_t n_in  = cur_col % cfg::tcN;
          uint32_t b_blk_elems = k_blk_dim * cfg::tcN;
          uint32_t n_steps     = cur_xtile_n_ / cfg::tcN;
          elem_off = (k_blk * n_steps + n_blk) * b_blk_elems
                   + n_in * k_blk_dim + r_in;
        } else {
          // A: r is M coord, c is K coord.
          uint32_t m_blk = cur_row / cfg::tcM;
          uint32_t i_in  = cur_row % cfg::tcM;
          uint32_t k_blk = cur_col / k_blk_dim;
          uint32_t k_in  = cur_col % k_blk_dim;
          uint32_t a_blk_elems = cfg::tcM * k_blk_dim;
          elem_off = (k_blk * wg_cfg::m_steps + m_blk) * a_blk_elems
                   + i_in * k_blk_dim + k_in;
        }
      } else if (desc.col_major) {
        elem_off = uint64_t(cur_col) * desc.ldm + cur_row;
      } else if (pack_along_row) {
        // B: K-major (N-outer K-inner). cur_row=K, cur_col=N;
        // ldm = stride in elements between N rows.
        elem_off = uint64_t(cur_col) * desc.ldm + cur_row;
      } else {
        // A: row-major (M-outer K-inner). cur_row=M, cur_col=K.
        elem_off = uint64_t(cur_row) * desc.ldm + cur_col;
      }
      uint64_t byte_addr = desc.base + elem_off * e_bits / 8;
      auto line = read_line(byte_addr);
      if (!line) {
        std::cout << "Error: TCU buffer miss at 0x" << std::hex << byte_addr
                  << std::dec << std::endl;
        std::abort();
      }
      uint32_t off = byte_addr & (VX_CFG_MEM_BLOCK_SIZE - 1);
      if (e_bits == 32) {
        result = (uint32_t((*line)[off    ]))        |
                 (uint32_t((*line)[off + 1]) << 8)   |
                 (uint32_t((*line)[off + 2]) << 16)  |
                 (uint32_t((*line)[off + 3]) << 24);
        return result;
      } else if (e_bits == 16) {
        uint32_t val = uint32_t((*line)[off]) | (uint32_t((*line)[off + 1]) << 8);
        result |= (val & 0xFFFF) << (r * 16);
      } else if (e_bits == 8) {
        result |= uint32_t((*line)[off]) << (r * 8);
      } else if (e_bits == 4) {
        uint32_t val = (uint32_t((*line)[off]) >> (4 * (elem_off & 1))) & 0xf;
        result |= val << (r * 4);
      } else {
        std::abort();
      }
    }
    return result;
  }

  // Direct LMEM read for TGM: bypasses tbuf, reads straight from smem.
  // The smem layout is IDENTICAL to the tbuf path (DXA wrote it), so elem_off
  // must mirror gather_word: A row-major (ldm≠0) or block-major (ldm==0),
  // B block-major (ldm==0, N-outer K-inner within tcN blocks) or K-major.
  uint32_t load_lmem_word_direct(const lmem_desc_t& desc, uint32_t row, uint32_t col,
                                  uint32_t fmt_s, bool pack_along_row) const {
    uint32_t e_bits  = elem_bits(fmt_s);
    uint32_t ratio   = (e_bits >= 32) ? 1 : (32 / e_bits);
    uint32_t result  = 0;
    for (uint32_t r = 0; r < ratio; ++r) {
      uint32_t cur_row = pack_along_row ? (row + r) : row;
      uint32_t cur_col = pack_along_row ? col       : (col + r);
      uint64_t elem_off;
      if (desc.ldm == 0) {
        // Block-major SMEM (mirrors gather_word).
        uint32_t k_blk_dim = kFedpWords * ratio;
        if (pack_along_row) {
          // Dense B (block-major): r is K coord, c is N coord; N outer, K inner.
          uint32_t k_blk = cur_row / k_blk_dim;
          uint32_t r_in  = cur_row % k_blk_dim;
          uint32_t n_blk = cur_col / cfg::tcN;
          uint32_t n_in  = cur_col % cfg::tcN;
          uint32_t b_blk_elems = k_blk_dim * cfg::tcN;
          uint32_t n_steps     = cur_xtile_n_ / cfg::tcN;
          elem_off = (k_blk * n_steps + n_blk) * b_blk_elems
                   + n_in * k_blk_dim + r_in;
        } else {
          // A (block-major): r is M coord, c is K coord.
          uint32_t m_blk = cur_row / cfg::tcM;
          uint32_t i_in  = cur_row % cfg::tcM;
          uint32_t k_blk = cur_col / k_blk_dim;
          uint32_t k_in  = cur_col % k_blk_dim;
          uint32_t a_blk_elems = cfg::tcM * k_blk_dim;
          elem_off = (k_blk * wg_cfg::m_steps + m_blk) * a_blk_elems
                   + i_in * k_blk_dim + k_in;
        }
      } else if (pack_along_row) {
        // B: K-major (N-outer K-inner). cur_row=K, cur_col=N.
        elem_off = uint64_t(cur_col) * desc.ldm + cur_row;
      } else {
        // A: row-major (M-outer K-inner). cur_row=M, cur_col=K.
        elem_off = uint64_t(cur_row) * desc.ldm + cur_col;
      }
      uint64_t byte_addr = desc.base + elem_off * e_bits / 8;
      auto lmem = core_->local_mem();
      uint32_t val = lmem->read_word(byte_addr);
      if (e_bits == 32) {
        return val;
      } else if (e_bits == 16) {
        result |= (val & 0xFFFF) << (r * 16);
      } else if (e_bits == 8) {
        result |= (val & 0xFF) << (r * 8);
      } else {
        std::abort();
      }
    }
    return result;
  }

  // Routes A reads through the current block's A buffer; B through the shared B buffer.
  // sparse_b selects the flat candidate-pair B layout.
  uint32_t load_lmem_word(const lmem_desc_t& desc, uint32_t row, uint32_t col,
                          uint32_t fmt_s, bool pack_along_row, bool sparse_b) const {
    if (tgm_direct_read_) {
      return load_lmem_word_direct(desc, row, col, fmt_s, pack_along_row);
    }
    auto& tbuf = simobject_->tbuf();
    if (desc.base == cur_a_desc_base_) {
      uint32_t b = cur_block_;
      return gather_word([&](uint64_t addr) { return tbuf->read_a(b, addr); },
                         desc, row, col, fmt_s, pack_along_row, false, cur_is_sparse_);
    }
    return gather_word([&](uint64_t addr) { return tbuf->read_b(addr); },
                       desc, row, col, fmt_s, pack_along_row, sparse_b, false);
  }

  static constexpr uint32_t kSparseKSteps = cfg::k_steps / 2;
  static constexpr uint32_t kMetaBanks = cfg::m_steps * kSparseKSteps;
  static constexpr uint32_t kMaxMetaCols = VX_CFG_NUM_THREADS / 2;

  // FEDP tile computation for both WMMA and WGMMA.
  // a_tile: [tcM][k_words] flat array of pre-loaded A operand words.
  // b_tile: [tcM][tcN][k_words] flat array of pre-loaded B operand words
  //         (for dense, each i-slice is identical; for sparse, already gathered).
  void fedp_tile(uint32_t wid,
                 uint32_t step_m, uint32_t step_n, uint32_t step_k,
                 uint32_t fmt_s, uint32_t fmt_d,
                 const reg_data_t* a_tile,
                 const reg_data_t* b_tile,
                 const std::vector<reg_data_t>& rs3_data,
                 std::vector<reg_data_t>& rd_data,
                 bool is_sparse,
                 uint32_t k_words = cfg::tcK,
                 uint32_t fedp_words = cfg::tcK,
                 uint32_t tile_k_words = cfg::k_steps * cfg::tcK) {
    PFN_FEDP_N fedp = vt::mx_scale_format(fmt_s) ? nullptr : select_FEDP_N(fmt_s, fmt_d);

    for (uint32_t i = 0; i < cfg::tcM; ++i) {
      for (uint32_t j = 0; j < cfg::tcN; ++j) {
        auto t = i * cfg::tcN + j;
        auto c_val = rs3_data.at(t).u32;
        auto a_row = &a_tile[i * k_words];
        auto b_col = &b_tile[(i * cfg::tcN + j) * k_words];

        uint32_t d_val = vt::mx_scale_format(fmt_s)
                       ? eval_mx_fedp(wid, fmt_s, fmt_d, step_m, step_n, step_k,
                                      i, j, a_row, b_col, c_val, is_sparse,
                                      fedp_words, tile_k_words)
                       : fedp(a_row, b_col, c_val, k_words);

        rd_data.at(t).u64 = nan_box(d_val);
        DTH(3, simobject_->name() << " FEDP"
            << ": wid=" << wid << ", i=" << i << ", j=" << j
            << ", m=" << step_m << ", n=" << step_n
            << ", k=" << step_k << std::hex
            << ", a0=0x" << a_row[0].u32 << ", b0=0x" << b_col[0].u32
            << ", c=0x" << c_val << ", d=0x" << d_val << std::dec << std::endl);
      }
    }
  }

  TcuUnit*   simobject_;
  Core*         core_;
  std::vector<std::vector<uint32_t>> sparse_meta_;
#ifdef VX_CFG_TCU_MX_ENABLE
  std::vector<std::vector<uint32_t>> mx_meta_a_;
  std::vector<std::vector<uint32_t>> mx_meta_b_;
#endif
  std::unordered_map<uint32_t, lmem_desc_t[2]> lmem_desc_;
  std::array<std::array<uint32_t, 2>, VX_CFG_NUM_WARPS> wgmma_desc_;
  bool tgm_direct_read_ = false;  // TGM: bypass tbuf, read from LMEM directly
  mutable PerfStats perf_stats_;
  // Per-block guard: execute already happened for this trace; reset on pop().
  std::array<bool, VX_CFG_NUM_TCU_BLOCKS> exec_done_;
  // Per-block bitmask of warp IDs with planned WGMMA lines; cleared on fu_unlock.
  std::array<uint64_t, VX_CFG_NUM_TCU_BLOCKS> wgmma_planned_warps_;
  // True while a block is between its first and last WGMMA uop.
  std::array<bool, VX_CFG_NUM_TCU_BLOCKS> in_wgmma_;
  // Current block index, set before delegating to wgmma().
  uint32_t cur_block_ = 0;
  // A-descriptor base for the current wgmma(); distinguishes A from B in load_lmem_word.
  uint64_t cur_a_desc_base_ = ~uint64_t(0);
  bool cur_is_sparse_ = false;
  // xtileN for the active WGMMA (derived from NRC).
  uint32_t cur_xtile_n_ = 8;
  // CTA owner per block's A buffer and the shared B buffer (-1 = unowned).
  std::array<int32_t, VX_CFG_NUM_TCU_BLOCKS> cta_owner_a_{};
  int32_t cta_owner_b_ = -1;

  // Issue-time WGMMA CTA admission slot. `wgmma_cta_owner_` is the CTA whose
  // lockstep group currently owns the WGMMA path (-1 = vacant); a different
  // CTA's head uop is fenced out in Core::issue before it acquires the
  // per-lane FU lock. `wgmma_admitted_warps_` counts head uops issued but not
  // yet drained, so the slot is released only once every admitted warp has
  // retired its fu_unlock uop (the issue→TCU pipeline can otherwise make an
  // early "all blocks idle" check drop the slot too soon).
  int32_t wgmma_cta_owner_ = -1;
  uint32_t wgmma_admitted_warps_ = 0;

  TgmFsmState tgm_fsm_;
};

///////////////////////////////////////////////////////////////////////////////

op_string_t TcuUnit::op_string(TcuType tcu_type, IntrTcuArgs args) {
  bool is_sparse = tcu_is_sparse(tcu_type);
  switch (tcu_type) {
  case TcuType::WMMA:
  case TcuType::WMMA_SP:
    return {"WMMA." + std::string(is_sparse ? "SP." : "") + std::string(vt::fmt_string(args.fmt_s)) + "." + std::string(vt::fmt_string(args.fmt_d))
             + "." + std::to_string(args.step_m) + "." + std::to_string(args.step_n)
             + "." + std::to_string(args.step_k), ""};
  case TcuType::WGMMA:
  case TcuType::WGMMA_SP: {
    uint32_t nrc = (args.cd_nregs == 0) ? 8 : (args.cd_nregs == 1) ? 16 : 32;
    std::string src_mode = std::string(args.is_a_smem ? "S" : "R") + "S";
    return {"WGMMA." + std::string(is_sparse ? "SP." : "") + std::string(vt::fmt_string(args.fmt_s)) + "." + std::string(vt::fmt_string(args.fmt_d))
             + "." + std::to_string(nrc) + "." + src_mode
             + "." + std::to_string(args.step_m) + "." + std::to_string(args.step_n), ""};
  }
  case TcuType::TGM:
    return {"TGM." + std::string(vt::fmt_string(args.fmt_s)) + "." + std::string(vt::fmt_string(args.fmt_d))
             + "." + std::to_string((args.cd_nregs == 0) ? 8 : (args.cd_nregs == 1) ? 16 : 32), ""};
  case TcuType::TCU_LD:
    return {"TCU_LD." + std::string((args.fmt_d & 0x10) ? "MX." : "SP.")
             + std::string(vt::fmt_string(args.fmt_s)) + ".slot" + std::to_string(args.fmt_d & 0xf), ""};
  default:
    std::abort();
  }
}

///////////////////////////////////////////////////////////////////////////////

uint32_t TcuUopGen::uop_count(const Instr& instr) {
  if (instr.get_fu_type() != FUType::TCU)
    return 1;

  auto tcu_type = std::get<TcuType>(instr.get_op_type());
#ifdef VX_CFG_TCU_WGMMA_ENABLE
  auto args = std::get<IntrTcuArgs>(instr.get_args());
#endif

  if (tcu_is_wmma(tcu_type)) {
    using wmma = vt::wmma_config_t<VX_CFG_NUM_THREADS>;
    bool is_sparse = tcu_is_sparse(tcu_type);
    // Metadata SRAM is filled by a preceding TCU_LD instruction.
    uint32_t k_count = is_sparse ? (wmma::k_steps / 2) : wmma::k_steps;
    uint32_t mma_steps = (wmma::sym_sparse && is_sparse)
                       ? (wmma::m_steps * wmma::n_steps * wmma::k_steps)
                       : (wmma::m_steps * wmma::n_steps * k_count);
    return mma_steps;
  }

#ifdef VX_CFG_TCU_WGMMA_ENABLE
  if (tcu_is_wgmma(tcu_type)) {
    bool is_sparse = tcu_is_sparse(tcu_type);
    bool needs_setup = kFedp2K && !args.is_a_smem && !is_sparse;
    uint32_t nrc = (args.cd_nregs == 0) ? 8 : (args.cd_nregs == 1) ? 16 : 32;
    uint32_t k_count = is_sparse ? std::max(1u, wg_cfg::k_steps / 2) : wg_cfg::k_steps;
    uint32_t mma_uops = k_count * nrc;
    return mma_uops + needs_setup;
  }
  if (tcu_type == TcuType::TGM) {
    return 1;
  }
#endif

  return 1;
}

///////////////////////////////////////////////////////////////////////////////

Instr::Ptr TcuUopGen::get(const Instr& macro_instr, uint32_t uop_index) {
  auto tcu_type = std::get<TcuType>(macro_instr.get_op_type());
  auto args = std::get<IntrTcuArgs>(macro_instr.get_args());
  uint64_t parent_uuid = macro_instr.get_uuid();
  uint32_t total = uop_count(macro_instr);

  // Compute UUID for this micro-op
  uint32_t uuid_hi = (parent_uuid >> 32) & 0xffffffff;
  uint32_t uuid_lo = parent_uuid & 0xffffffff;
  uint32_t steps_shift = (total > 1) ? (32 - log2ceil(total)) : 0;
  uint64_t uop_uuid = (static_cast<uint64_t>(uuid_hi) << 32) | ((uop_index << steps_shift) | uuid_lo);

  auto uop_instr = std::allocate_shared<Instr>(pool_, uop_uuid, FUType::TCU);
  uop_instr->set_parent_uuid(parent_uuid);

  if (tcu_is_wmma(tcu_type)) {
    using wmma = vt::wmma_config_t<VX_CFG_NUM_THREADS>;
    constexpr uint32_t rc_base = 0, ra_base = 10;
    constexpr uint32_t rb_base = (wmma::NRB == 4) ? 28 : 24;
    bool is_sparse = tcu_is_sparse(tcu_type);
    uint32_t fmt_s = args.fmt_s;
    uint32_t fmt_d = args.fmt_d;

    {
      // MMA uops.
      uint32_t mma_idx = uop_index;
      uint32_t k_count = is_sparse ? (wmma::k_steps / 2) : wmma::k_steps;

      if (wmma::sym_sparse && is_sparse) {
        // Symmetric-sparse: flatten (m, n, k) into a single counter
        constexpr uint32_t lg_n = (wmma::n_steps > 1) ? log2ceil(wmma::n_steps) : 0;
        constexpr uint32_t lg_k = (wmma::k_steps > 1) ? log2ceil(wmma::k_steps) : 0;
        constexpr uint32_t step_bits = lg_n + lg_k;
        constexpr uint32_t step_mask = step_bits ? ((1u << step_bits) - 1) : 0;
        constexpr uint32_t sym_mask_lo = []() {
            uint32_t mask = 0;
            for (uint32_t lane = 0; lane < VX_CFG_NUM_THREADS; ++lane)
              // tcN>=2 guard: keeps the constexpr tcN/2 division well-defined
              // for 1-thread builds (the branch itself is unreachable there —
              // callers fall back to the standard k-major loop below).
              if ((lane % wmma::tcN) < (wmma::tcN >= 2 ? wmma::tcN / 2 : 0u)) mask |= (1u << lane);
            return mask;
          }();
        constexpr uint32_t all_lanes = (VX_CFG_NUM_THREADS == 32) ? 0xffffffffu : ((1u << VX_CFG_NUM_THREADS) - 1);

        uint32_t n_sp = step_bits ? (mma_idx & step_mask) : 0;
        uint32_t m_sp = mma_idx >> step_bits;
        // n_sp encodes both actual N step (high bits) and lo/hi half (low lg_k bits).
        // Extract just the N step for accum indexing; n_sp is still used for B register selection.
        uint32_t actual_n = lg_k ? (n_sp >> lg_k) : n_sp;
        uint32_t reg_rs3 = rc_base + (mma_idx >> 1);
        uop_instr->set_op_type(TcuType::WMMA_SP);
        uop_instr->set_args(IntrTcuArgs{0, 0, fmt_s, fmt_d, m_sp, actual_n, 0, 0, 0, 0});
        uop_instr->set_dest_reg(reg_rs3, RegType::Float);
        uop_instr->set_src_reg(0, ra_base + m_sp, RegType::Float);
        uop_instr->set_src_reg(1, rb_base + n_sp, RegType::Float);
        uop_instr->set_src_reg(2, reg_rs3, RegType::Float);
        // Symmetric sparse: no k-loop, always wb=1 and always reads C from RF
        uop_instr->set_tmask(ThreadMask(VX_CFG_NUM_THREADS, (mma_idx & 1) ? (all_lanes & ~sym_mask_lo) : sym_mask_lo));
      } else {
        // Standard k-major triple loop (dense or non-sym sparse)
        uint32_t b_sub = is_sparse ? wmma::b_sub_blocks_sp : wmma::b_sub_blocks;
        uint32_t mn = wmma::m_steps * wmma::n_steps;
        uint32_t k = mma_idx / mn;
        uint32_t rem = mma_idx % mn;
        uint32_t m = rem / wmma::n_steps;
        uint32_t n = rem % wmma::n_steps;
        // Bank-conflict-free register offset formulas (0 stalls).
        // Permutes A, B, C offsets so all three operands always land in
        // different GPR banks for every uop.
        uint32_t reg_rs1, reg_rs2, reg_rs3;
        if (is_sparse) {
          // Sparse non-sym: A=identity, B and C permuted for 0 stalls.
          // B={n[hi], ~(n[0]^k), ~k}, C={n[hi], m, ~(m^n[0])}
          uint32_t n_hi = n >> 1;
          uint32_t n_lo = n & 1;
          uint32_t a_off = (m / wmma::a_sub_blocks) * k_count + k;
          uint32_t b_off = (n_hi << 2) | ((1 - (n_lo ^ k)) << 1) | (1 - k);
          uint32_t c_off = (n_hi << 2) | (m << 1) | (1 - (m ^ n_lo));
          reg_rs1 = ra_base + a_off;
          reg_rs2 = rb_base + b_off;
          reg_rs3 = rc_base + c_off;
        } else if (b_sub == 1) {
          // Dense Pattern A (NT=4,16,64): m_steps=4, k_steps=2, n_steps=2
          // A={m[0], ~m[hi], k}, B={n^k, ~k}, C={m[0], ~m[hi], XNOR(m[hi],n)}
          uint32_t m_hi = m >> 1;
          uint32_t m_lo = m & 1;
          uint32_t a_off = (m_lo << 2) | ((1 - m_hi) << 1) | k;
          uint32_t b_off = ((n ^ k) << 1) | (1 - k);
          uint32_t c_off = (m_lo << 2) | ((1 - m_hi) << 1) | (1 - (m_hi ^ n));
          reg_rs1 = ra_base + a_off;
          reg_rs2 = rb_base + b_off;
          reg_rs3 = rc_base + c_off;
        } else {
          // Dense Pattern B (NT=8,32): m_steps=2, k_steps=4, n_steps=4, b_sub=2
          // A={k[0], ~m, m^k[hi]}, B={k[0], k[hi]^np, ~np}, C={n[0], ~m, n[hi]}
          uint32_t k_hi = k >> 1;
          uint32_t k_lo = k & 1;
          uint32_t n_pair = n >> 1;
          uint32_t n_lo = n & 1;
          uint32_t a_off = (k_lo << 2) | ((1 - m) << 1) | (m ^ k_hi);
          uint32_t b_off = (k_lo << 2) | ((k_hi ^ n_pair) << 1) | (1 - n_pair);
          uint32_t c_off = (n_lo << 2) | ((1 - m) << 1) | n_pair;
          reg_rs1 = ra_base + a_off;
          reg_rs2 = rb_base + b_off;
          reg_rs3 = rc_base + c_off;
        }
        uop_instr->set_op_type(is_sparse ? TcuType::WMMA_SP : TcuType::WMMA);
        uop_instr->set_args(IntrTcuArgs{0, 0, fmt_s, fmt_d, m, n, k, 0, 0, 0});
        uop_instr->set_dest_reg(reg_rs3, RegType::Float);
        uop_instr->set_src_reg(0, reg_rs1, RegType::Float);
        uop_instr->set_src_reg(1, reg_rs2, RegType::Float);
        uop_instr->set_src_reg(2, reg_rs3, RegType::Float);
      }
    }
  }
#ifdef VX_CFG_TCU_WGMMA_ENABLE
  else if (tcu_is_wgmma(tcu_type)) {
    constexpr uint32_t m_steps = wg_cfg::m_steps;
    constexpr uint32_t k_steps = wg_cfg::k_steps;
    constexpr uint32_t a_reg_k_steps = 2;
    uint32_t fmt_s = args.fmt_s;
    uint32_t fmt_d = args.fmt_d;
    bool is_sparse = tcu_is_sparse(tcu_type);
    bool is_a_smem = args.is_a_smem;
    bool needs_setup = kFedp2K && !is_a_smem && !is_sparse;
    uint32_t cd_nregs = args.cd_nregs;
    uint32_t k_count = is_sparse ? std::max(1u, k_steps / 2) : k_steps;
    constexpr uint32_t a0 = 10, a1 = 11;

    {
      uop_instr->set_op_type(is_sparse ? TcuType::WGMMA_SP : TcuType::WGMMA);

      if (needs_setup && uop_index == 0) {
        uop_instr->set_args(IntrTcuArgs{is_a_smem ? 1u : 0u, cd_nregs,
                                       fmt_s, fmt_d, 0, 0, 0, 1, 0, 1});
        uop_instr->set_src_reg(0, a0, RegType::Integer);
        uop_instr->set_src_reg(1, a1, RegType::Integer);
        uop_instr->set_fu_lock(true);
        uop_instr->set_fu_unlock(false);
        return uop_instr;
      }

      // MMA phase
      uint32_t mma_idx = uop_index - needs_setup;
      uint32_t ra_base = is_a_smem ? 10 : 24;

      // Loop order: m (inner) -> n (middle) -> k (outer). K-outer maximizes
      // per-block A-buffer reuse: each A_w[m,k] is consumed across the entire
      // (n,m) inner sweep, and each shared B[k,n] is consumed for m_steps
      // consecutive uops.
      uint32_t compute_total = total - needs_setup;
      uint32_t mn = compute_total / k_count;
      uint32_t k = mma_idx / mn;
      uint32_t rem = mma_idx % mn;
      uint32_t n = rem / m_steps;
      uint32_t m = rem % m_steps;
      uint32_t r = n * m_steps + m;

      bool first = (mma_idx == 0);
      bool last  = (uop_index == (total - 1));
      uop_instr->set_args(IntrTcuArgs{is_a_smem ? 1u : 0u, cd_nregs,
                                     fmt_s, fmt_d, m, n, k, first ? 1u : 0u, last ? 1u : 0u, 0});
      uop_instr->set_dest_reg(r, RegType::Float);
      if (!is_a_smem) {
        uint32_t rs1_off = is_sparse ? m : (m * a_reg_k_steps + k);
        uop_instr->set_src_reg(0, ra_base + rs1_off, RegType::Float);
        if (needs_setup)
          uop_instr->set_src_reg(1, ra_base + rs1_off + 1, RegType::Float);
      } else if (first) {
        uop_instr->set_src_reg(0, a0, RegType::Integer);
      }
      if (first && !needs_setup)
        uop_instr->set_src_reg(1, a1, RegType::Integer);
      uop_instr->set_src_reg(2, r, RegType::Float);
    }
    // fu_lock on first uop, fu_unlock on last uop
    uop_instr->set_fu_lock(uop_index == 0);
    uop_instr->set_fu_unlock(uop_index == (total - 1));
  }
#endif

  return uop_instr;
}

///////////////////////////////////////////////////////////////////////////////

TcuUnit::TcuUnit(const SimContext &ctx, const char* name, Core* core)
	: FuncUnit(ctx, name, core, 1u << log2ceil(kFedpLatency + 1)) // landing-queue depth bounds results awaiting the consumer
#ifdef TCU_META_ENABLE
	, agu_req_out(this)
	, agu_rsp_in(this)
#endif
	, impl_(new Impl(this, core))
{
  char sname[128];
  snprintf(sname, sizeof(sname), "%s-tbuf", name);
  tbuf_ = TcuTbuf::Create(sname);
}

TcuUnit::~TcuUnit() {
  delete impl_;
}

TcuTbuf::Ptr& TcuUnit::tbuf() {
  return tbuf_;
}

void TcuUnit::on_reset() {
  impl_->reset();
}

void TcuUnit::on_tick() {
  impl_->tick();
}

const TcuUnit::PerfStats &TcuUnit::perf_stats() const {
	return impl_->perf_stats();
}

bool TcuUnit::wgmma_cta_blocked(uint32_t wid) const {
	return impl_->wgmma_cta_blocked(wid);
}

void TcuUnit::wgmma_cta_admit(uint32_t wid) {
	impl_->wgmma_cta_admit(wid);
}

void TcuUnit::wmma(uint32_t wid,
                      uint32_t fmt_s,
                      uint32_t fmt_d,
                      uint32_t step_m,
                      uint32_t step_n,
                      uint32_t step_k,
                      const std::vector<reg_data_t>& rs1_data,
                      const std::vector<reg_data_t>& rs2_data,
                      const std::vector<reg_data_t>& rs3_data,
                      std::vector<reg_data_t>& rd_data,
                      bool is_sparse) {
  impl_->wmma(wid, fmt_s, fmt_d, step_m, step_n, step_k,
              rs1_data, rs2_data, rs3_data,
              rd_data,
              is_sparse);
}

void TcuUnit::wgmma(uint32_t wid,
                    uint32_t fmt_s,
                    uint32_t fmt_d,
                    uint32_t step_m,
                    uint32_t step_n,
                    uint32_t step_k,
                    uint32_t a_desc,
                    uint32_t b_desc,
                    const std::vector<reg_data_t>& rs1_data,
                    const std::vector<reg_data_t>& rs2_data,
                    const std::vector<reg_data_t>& rs3_data,
                    std::vector<reg_data_t>& rd_data,
                    bool is_sparse,
                    uint32_t cd_nregs,
                    uint32_t is_a_smem,
                    uint32_t is_setup_uop) {
  impl_->wgmma(wid, fmt_s, fmt_d, step_m, step_n, step_k, a_desc, b_desc,
               rs1_data, rs2_data, rs3_data, rd_data,
               is_sparse, cd_nregs, is_a_smem, is_setup_uop);
}
