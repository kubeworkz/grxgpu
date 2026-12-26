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

// Directed check of the DRAM controller against a behavioural DRAM model and a
// command-bus protocol checker. The data path is a 64 B block with inline
// check bytes in a reserved check column.

#include "vl_simulator.h"
#include "VVX_dram_ctrl_top.h"
#include "dram_model.h"
#include "dram_types.h"
#include "protocol_checker.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <vector>

namespace {

using Device = VVX_dram_ctrl_top;

[[noreturn]] void fail(const char* what) {
  std::fprintf(stderr, "FAILED: %s\n", what);
  std::abort();
}

void check(bool cond, const char* what) {
  if (!cond) {
    fail(what);
  }
}

bool block_eq(const Block& a, const Block& b) {
  return a == b;
}

Block pattern_block(uint8_t seed) {
  Block b{};
  for (int i = 0; i < BLOCK_BYTES; ++i) {
    b[i] = static_cast<uint8_t>((seed * 29 + i * 7 + 3) & 0xff);
  }
  return b;
}

template <typename Port>
Block port_to_block(const Port& port) {
  Block b{};
  for (int i = 0; i < 16; ++i) {
    const uint32_t w = static_cast<uint32_t>(port[i]);
    b[4 * i + 0] = static_cast<uint8_t>(w & 0xffu);
    b[4 * i + 1] = static_cast<uint8_t>((w >> 8) & 0xffu);
    b[4 * i + 2] = static_cast<uint8_t>((w >> 16) & 0xffu);
    b[4 * i + 3] = static_cast<uint8_t>((w >> 24) & 0xffu);
  }
  return b;
}

template <typename Port>
void block_to_port(Port& port, const Block& b) {
  for (int i = 0; i < 16; ++i) {
    port[i] = static_cast<uint32_t>(b[4 * i + 0])
              | (static_cast<uint32_t>(b[4 * i + 1]) << 8)
              | (static_cast<uint32_t>(b[4 * i + 2]) << 16)
              | (static_cast<uint32_t>(b[4 * i + 3]) << 24);
  }
}

template <typename Port>
uint64_t port_to_u64(const Port& port) {
  if constexpr (std::is_integral_v<Port>) {
    return static_cast<uint64_t>(port);
  } else {
    return static_cast<uint64_t>(static_cast<uint32_t>(port[0]))
           | (static_cast<uint64_t>(static_cast<uint32_t>(port[1])) << 32);
  }
}

template <typename Port>
void u64_to_port(Port& port, uint64_t value) {
  if constexpr (std::is_integral_v<Port>) {
    port = static_cast<Port>(value);
  } else {
    port[0] = static_cast<uint32_t>(value & 0xffffffffu);
    port[1] = static_cast<uint32_t>(value >> 32);
  }
}

inline bool fault_same_group(int a, int b) {
  return (a >> BANKS_PER_GROUP_BITS) == (b >> BANKS_PER_GROUP_BITS);
}

enum class Fault {
  NONE,
  DROP_INIT_REF,
  HIDE_PRE,
  WR_NO_VALID,
  IGNORE_WR_READY,
  HIDE_TRAINING_DONE,
  SHORT_TRCD,
  SHORT_TRAS,
  EARLY_ACT_AFTER_PRE,
  EARLY_CMD_AFTER_REF,
  EARLY_PRE_AFTER_WR,
  EARLY_RD_AFTER_WR,
  EARLY_WR_AFTER_RD,
  EARLY_REF_AFTER_PRE,
  BAD_PARTIAL_BE,
  BAD_CHECK_COL,
  BAD_CHECK_LANE,
  SHORT_TRC,
  SHORT_TFAW,
  SHORT_TCCD_S,
  SHORT_TCCD_L,
  SHORT_TRRD_S,
  SHORT_TRRD_L,
  SHORT_TRTP,
  SHORT_REFI,
  ECC_FLAG_MISSING,
  ECC_COUNTER_MISSING,
  RMW_ABORT_WRITE,
};

struct BenchConfig {
  Fault fault = Fault::NONE;
  uint32_t weak_mask = 0;
};

BenchConfig g_cfg;

class Harness {
public:
  struct Rsp {
    Block data = {};
    uint8_t tag = 0;
    bool corrected = false;
    bool uncorrected = false;
    uint64_t cycle = 0;
  };

  Harness()
      : sim_()
      , ticks_(0)
      , cycle_(0)
      , model_()
      , checker_(g_cfg.weak_mask)
      , fault_(g_cfg.fault) {
    drive_defaults();
    apply_model_inputs();
    ticks_ = sim_.reset(0);
    apply_model_inputs();
  }

  const ProtocolChecker& checker() const { return checker_; }
  DramModel& model() { return model_; }
  uint32_t sim_ecc_corrected_count() {
    return (fault_ == Fault::ECC_COUNTER_MISSING) ? 0 : sim_->ecc_corrected_count;
  }
  uint32_t sim_ecc_uncorrected_count() {
    return (fault_ == Fault::ECC_COUNTER_MISSING) ? 0 : sim_->ecc_uncorrected_count;
  }
  bool sim_ecc_fault_sticky() { return sim_->ecc_fault_sticky != 0; }
  bool sim_ecc_fault_uncorrected() { return sim_->ecc_fault_uncorrected != 0; }
  uint8_t sim_ecc_last_syndrome() { return sim_->ecc_last_syndrome; }
  bool sim_refresh_pending() { return sim_->refresh_pending != 0; }
  bool sim_refresh_active() { return sim_->refresh_active != 0; }
  bool saw_refresh_pending() const { return saw_refresh_pending_; }
  bool saw_refresh_active() const { return saw_refresh_active_; }

  Sample tick() {
    apply_model_inputs();
    sim_->eval();

    Sample s;
    s.cycle = cycle_;
    s.dut_ready = (sim_->dut_ready != 0);
    s.phy_train_req = (sim_->phy_train_req != 0);
    s.training_complete = model_.training_done();

    s.cmd_valid = (sim_->phy_cmd_valid != 0);
    s.cmd_ready = (sim_->phy_cmd_ready != 0);
    s.cmd_type = sim_->phy_cmd_type;
    s.cmd_bank = sim_->phy_cmd_bank;
    s.cmd_row = sim_->phy_cmd_row;
    s.cmd_col = sim_->phy_cmd_col;

    s.wr_valid = (sim_->phy_wr_valid != 0);
    s.wr_ready = (sim_->phy_wr_ready != 0);
    s.wr_data = port_to_block(sim_->phy_wr_data);
    s.wr_be = port_to_u64(sim_->phy_wr_be);

    s.rd_ready = (sim_->phy_rd_ready != 0);

    s.req_ready = (sim_->req_ready != 0);

    s.rsp_valid = (sim_->rsp_valid != 0);
    s.rsp_ready = (sim_->rsp_ready != 0);
    s.rsp_rdata = port_to_block(sim_->rsp_rdata);
    s.rsp_tag = sim_->rsp_tag;
    s.rsp_ecc_corrected = (sim_->rsp_ecc_corrected != 0);
    s.rsp_ecc_uncorrected = (sim_->rsp_ecc_uncorrected != 0);
    s.refresh_pending = (sim_->refresh_pending != 0);
    s.refresh_active = (sim_->refresh_active != 0);
    saw_refresh_pending_ |= s.refresh_pending;
    saw_refresh_active_ |= s.refresh_active;
    s.ecc_fault_sticky = (sim_->ecc_fault_sticky != 0);
    s.ecc_fault_uncorrected = (sim_->ecc_fault_uncorrected != 0);
    s.ecc_last_syndrome = sim_->ecc_last_syndrome;
    if (fault_ == Fault::ECC_FLAG_MISSING) {
      s.rsp_ecc_corrected = false;
      s.rsp_ecc_uncorrected = false;
    }

    if (s.cmd_valid && s.cmd_ready) {
      if (fault_ == Fault::DROP_INIT_REF && s.cmd_type == CMD_REF) {
        s.cmd_valid = false;
      } else if (fault_ == Fault::HIDE_PRE && s.cmd_type == CMD_PRE) {
        s.cmd_valid = false;
      } else if (fault_ == Fault::WR_NO_VALID && s.cmd_type == CMD_WR) {
        s.wr_valid = false;
      } else if (fault_ == Fault::BAD_PARTIAL_BE && !fault_done_
                 && s.cmd_type == CMD_WR && s.wr_valid && s.wr_ready
                 && s.cmd_col < DATA_COLS) {
        s.wr_be = 0x3ULL;
        fault_done_ = true;
      } else if (fault_ == Fault::BAD_CHECK_COL && !fault_done_
                 && s.cmd_type == CMD_WR && s.wr_valid && s.wr_ready
                 && s.cmd_col == CHECK_COL) {
        s.cmd_col = 0;
        fault_done_ = true;
      } else if (fault_ == Fault::BAD_CHECK_LANE && !fault_done_
                 && s.cmd_type == CMD_WR && s.wr_valid && s.wr_ready
                 && s.cmd_col == CHECK_COL) {
        s.wr_be = (s.wr_be << 8) | (s.wr_be >> 56);
        fault_done_ = true;
      }
    }

    if (fault_ == Fault::HIDE_TRAINING_DONE) {
      s.training_complete = false;
    }

    const uint64_t real_cycle = s.cycle;
    const bool cmd_accepted = s.cmd_valid && s.cmd_ready
        && (s.cmd_type != CMD_WR || (s.wr_valid && s.wr_ready));
    if (cmd_accepted && !fault_done_) {
      switch (fault_) {
      case Fault::SHORT_TRCD:
        if (s.cmd_type == CMD_RD || s.cmd_type == CMD_WR) {
          if (fault_prev_valid_ && fault_prev_type_ == CMD_ACT) {
            s.cycle = fault_last_act_cycle_ + (T_RCD - 1);
            fault_done_ = true;
          }
        }
        break;
      case Fault::SHORT_TRAS:
        if (s.cmd_type == CMD_PRE && fault_act_seen_) {
          s.cycle = fault_last_act_cycle_ + (T_RAS - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_ACT_AFTER_PRE:
        if (s.cmd_type == CMD_ACT
            && fault_prev_valid_ && fault_prev_type_ == CMD_PRE) {
          s.cycle = fault_last_pre_cycle_ + (T_RP - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_CMD_AFTER_REF:
        if (fault_prev_valid_ && fault_prev_type_ == CMD_REF) {
          s.cycle = fault_last_ref_cycle_ + (T_RFC - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_PRE_AFTER_WR:
        if (s.cmd_type == CMD_PRE
            && fault_prev_valid_ && fault_prev_type_ == CMD_WR) {
          s.cycle = fault_last_wr_cycle_ + (T_WR - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_RD_AFTER_WR:
        if (s.cmd_type == CMD_RD
            && fault_prev_valid_ && fault_prev_type_ == CMD_WR) {
          s.cycle = fault_last_wr_cycle_ + (T_WTR_S - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_WR_AFTER_RD:
        if (s.cmd_type == CMD_WR
            && fault_prev_valid_ && fault_prev_type_ == CMD_RD) {
          s.cycle = fault_last_rd_cycle_ + (T_RTW_S - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_REF_AFTER_PRE:
        if (s.cmd_type == CMD_REF
            && fault_prev_valid_ && fault_prev_type_ == CMD_PRE) {
          s.cycle = fault_last_pre_cycle_ + (T_RP - 1);
          fault_done_ = true;
        }
        break;
      case Fault::SHORT_TRC:
        if (s.cmd_type == CMD_ACT
            && fault_bank_act_valid_[s.cmd_bank]) {
          s.cycle = fault_bank_act_cycle_[s.cmd_bank] + (T_RC - 1);
          fault_done_ = true;
        }
        break;
      case Fault::SHORT_TFAW:
        if (s.cmd_type == CMD_ACT && fault_act_count_ >= 4) {
          s.cycle = fault_act_hist_[3] + (T_FAW - 1);
          fault_done_ = true;
        }
        break;
      case Fault::SHORT_TCCD_L:
      case Fault::SHORT_TCCD_S:
        if ((s.cmd_type == CMD_RD || s.cmd_type == CMD_WR)
            && !fault_done_) {
          const bool is_rd = (s.cmd_type == CMD_RD);
          const bool have_prev = is_rd ? fault_rd_seen_ : fault_wr_seen_;
          const int prev_bank = is_rd ? fault_last_rd_bank_ : fault_last_wr_bank_;
          const uint64_t prev_cycle = is_rd ? fault_last_rd_cycle_
                                            : fault_last_wr_cycle_;
          const bool same = fault_same_group(s.cmd_bank, prev_bank);
          const bool want_same = (fault_ == Fault::SHORT_TCCD_L);
          if (have_prev && same == want_same) {
            const int limit = want_same ? T_CCD_L : T_CCD_S;
            s.cycle = prev_cycle + (limit > 0 ? limit - 1 : 0);
            fault_done_ = true;
          }
        }
        break;
      case Fault::SHORT_TRRD_L:
      case Fault::SHORT_TRRD_S:
        if (s.cmd_type == CMD_ACT && fault_act_seen_ && !fault_done_) {
          const bool same = fault_same_group(s.cmd_bank, fault_last_act_bank_);
          const bool want_same = (fault_ == Fault::SHORT_TRRD_L);
          if (same == want_same) {
            const int limit = want_same ? T_RRD_L : T_RRD_S;
            s.cycle = fault_last_act_cycle_ + (limit > 0 ? limit - 1 : 0);
            fault_done_ = true;
          }
        }
        break;
      case Fault::SHORT_TRTP:
        if (s.cmd_type == CMD_PRE
            && fault_bank_rd_valid_[s.cmd_bank] && !fault_done_) {
          s.cycle = fault_bank_rd_cycle_[s.cmd_bank]
                    + (T_RTP > 0 ? T_RTP - 1 : 0);
          fault_done_ = true;
        }
        break;
      case Fault::SHORT_REFI:
        if (s.cmd_type == CMD_REF && fault_seen_ref_ && !fault_done_) {
          const uint64_t shorten = (T_REFI > 16) ? 8 : 1;
          s.cycle = fault_last_ref_cycle_
                    + (static_cast<uint64_t>(T_REFI) - shorten);
          fault_done_ = true;
        }
        break;
      default:
        break;
      }
    }
    if (cmd_accepted) {
      fault_prev_type_ = s.cmd_type;
      fault_prev_valid_ = true;
      if (s.cmd_type == CMD_ACT) {
        fault_last_act_cycle_ = real_cycle;
        fault_last_act_bank_ = s.cmd_bank;
        fault_act_seen_ = true;
        fault_bank_act_valid_[s.cmd_bank] = true;
        fault_bank_act_cycle_[s.cmd_bank] = real_cycle;
        fault_act_hist_[3] = fault_act_hist_[2];
        fault_act_hist_[2] = fault_act_hist_[1];
        fault_act_hist_[1] = fault_act_hist_[0];
        fault_act_hist_[0] = real_cycle;
        ++fault_act_count_;
      } else if (s.cmd_type == CMD_PRE) {
        fault_last_pre_cycle_ = real_cycle;
      } else if (s.cmd_type == CMD_REF) {
        fault_last_ref_cycle_ = real_cycle;
        fault_seen_ref_ = true;
      } else if (s.cmd_type == CMD_WR) {
        fault_last_wr_cycle_ = real_cycle;
        fault_last_wr_bank_ = s.cmd_bank;
        fault_wr_seen_ = true;
      } else if (s.cmd_type == CMD_RD) {
        fault_last_rd_cycle_ = real_cycle;
        fault_last_rd_bank_ = s.cmd_bank;
        fault_rd_seen_ = true;
        fault_bank_rd_valid_[s.cmd_bank] = true;
        fault_bank_rd_cycle_[s.cmd_bank] = real_cycle;
        last_rd_cmd_bank_ = s.cmd_bank;
        last_rd_cmd_row_ = s.cmd_row;
        last_rd_cmd_col_ = s.cmd_col;
      }
    }

    const uint32_t uncorr_now = sim_->ecc_uncorrected_count;
    if (fault_ == Fault::RMW_ABORT_WRITE && !fault_done_
        && uncorr_now != fault_last_uncorr_) {
      s.cmd_valid = true;
      s.cmd_ready = true;
      s.cmd_type = CMD_WR;
      s.cmd_bank = static_cast<uint8_t>(last_rd_cmd_bank_);
      s.cmd_row = static_cast<uint16_t>(last_rd_cmd_row_);
      s.cmd_col = static_cast<uint8_t>(last_rd_cmd_col_);
      s.wr_valid = true;
      s.wr_ready = true;
      s.wr_be = ~uint64_t(0);
      s.wr_data = s.rsp_rdata;
      fault_done_ = true;
    }
    fault_last_uncorr_ = uncorr_now;

    checker_.check_cycle(s);

    ticks_ = sim_.step(ticks_, 2);
    model_.step(s);

    if (s.rsp_valid && s.rsp_ready) {
      Rsp r;
      r.data = s.rsp_rdata;
      r.tag = s.rsp_tag;
      r.corrected = s.rsp_ecc_corrected;
      r.uncorrected = s.rsp_ecc_uncorrected;
      r.cycle = s.cycle;
      responses_.push_back(r);
    }

    ++cycle_;
    return s;
  }

  void startup() {
    for (int i = 0; i < 1000; ++i) {
      Sample s = tick();
      if (s.dut_ready) {
        return;
      }
    }
    fail("controller did not become ready after training and init");
  }

  void submit(bool write, uint32_t addr, const Block& wdata, uint64_t byteen,
              uint8_t tag) {
    sim_->req_valid = 1;
    sim_->req_write = write ? 1 : 0;
    sim_->req_addr = addr;
    block_to_port(sim_->req_wdata, wdata);
    u64_to_port(sim_->req_byteen, byteen);
    sim_->req_tag = tag;
    bool accepted = false;
    for (int i = 0; i < 2000 && !accepted; ++i) {
      Sample s = tick();
      accepted = s.req_ready;
    }
    if (!accepted) {
      fail("upstream request was not accepted");
    }
    sim_->req_valid = 0;
  }

  void submit_write(uint32_t addr, const Block& data, uint64_t byteen,
                    uint8_t tag) {
    submit(true, addr, data, byteen, tag);
  }

  void submit_read(uint32_t addr, uint8_t tag) {
    Block zero{};
    submit(false, addr, zero, 0, tag);
  }

  bool offer_request(bool write, uint32_t addr, const Block& wdata,
                     uint64_t byteen, uint8_t tag) {
    sim_->req_valid = 1;
    sim_->req_write = write ? 1 : 0;
    sim_->req_addr = addr;
    block_to_port(sim_->req_wdata, wdata);
    u64_to_port(sim_->req_byteen, byteen);
    sim_->req_tag = tag;
    const Sample s = tick();
    sim_->req_valid = 0;
    return s.req_ready;
  }

  void pulse_refresh() {
    sim_->refresh_req = 1;
    tick();
    sim_->refresh_req = 0;
  }

  void set_ecc_inject(bool valid, int word, int lane, bool is_double) {
    sim_->ecc_inject_valid = valid ? 1 : 0;
    sim_->ecc_inject_word = static_cast<uint8_t>(word & 7);
    sim_->ecc_inject_lane = static_cast<uint8_t>(lane & 0x7f);
    sim_->ecc_inject_double = is_double ? 1 : 0;
  }

  void pulse_ecc_clear() {
    sim_->ecc_fault_clear = 1;
    tick();
    sim_->ecc_fault_clear = 0;
  }

  size_t response_count() const { return responses_.size(); }

  Rsp read_sync(uint32_t addr, uint8_t tag) {
    const size_t base = responses_.size();
    submit_read(addr, tag);
    for (int i = 0; i < 3000 && responses_.size() == base; ++i) {
      tick();
    }
    check(responses_.size() > base, "read response timeout");
    for (size_t i = base; i < responses_.size(); ++i) {
      if (responses_[i].tag == tag) {
        return responses_[i];
      }
    }
    fail("read response with expected tag not found");
  }

  std::vector<Rsp> collect(size_t base, size_t count) {
    for (int i = 0; i < 5000 && responses_.size() < base + count; ++i) {
      tick();
    }
    check(responses_.size() >= base + count, "response timeout");
    return std::vector<Rsp>(responses_.begin() + base,
                            responses_.begin() + base + count);
  }

  void wait_for_wr_count(uint64_t target, const char* what) {
    for (int i = 0; i < 3000 && checker_.wr_count() < target; ++i) {
      tick();
    }
    check(checker_.wr_count() >= target, what);
  }

private:
  void drive_defaults() {
    sim_->fault_ignore_wr_ready = (fault_ == Fault::IGNORE_WR_READY) ? 1 : 0;
    sim_->req_valid = 0;
    sim_->req_write = 0;
    sim_->req_addr = 0;
    Block zero{};
    block_to_port(sim_->req_wdata, zero);
    u64_to_port(sim_->req_byteen, 0);
    sim_->req_tag = 0;
    sim_->rsp_ready = 1;
    sim_->refresh_req = 0;
    sim_->ecc_inject_valid = 0;
    sim_->ecc_inject_word = 0;
    sim_->ecc_inject_lane = 0;
    sim_->ecc_inject_double = 0;
    sim_->ecc_fault_clear = 0;
  }

  void apply_model_inputs() {
    sim_->phy_train_done = model_.phy_train_done() ? 1 : 0;
    sim_->phy_cmd_ready = model_.cmd_ready() ? 1 : 0;
    sim_->phy_wr_ready = model_.wr_ready() ? 1 : 0;
    sim_->phy_rd_valid = model_.rd_valid() ? 1 : 0;
    block_to_port(sim_->phy_rd_data, model_.rd_data());
  }

  vl_simulator<Device> sim_;
  uint64_t ticks_;
  uint64_t cycle_;
  DramModel model_;
  ProtocolChecker checker_;
  Fault fault_ = Fault::NONE;
  uint8_t fault_prev_type_ = CMD_NOP;
  bool fault_prev_valid_ = false;
  bool fault_done_ = false;
  bool fault_act_seen_ = false;
  uint64_t fault_last_act_cycle_ = 0;
  uint64_t fault_last_pre_cycle_ = 0;
  uint64_t fault_last_ref_cycle_ = 0;
  uint64_t fault_last_wr_cycle_ = 0;
  uint64_t fault_last_rd_cycle_ = 0;
  bool fault_rd_seen_ = false;
  bool fault_wr_seen_ = false;
  bool fault_seen_ref_ = false;
  int fault_last_rd_bank_ = 0;
  int fault_last_wr_bank_ = 0;
  int fault_last_act_bank_ = 0;
  bool fault_bank_act_valid_[NUM_BANKS] = {};
  uint64_t fault_bank_act_cycle_[NUM_BANKS] = {};
  bool fault_bank_rd_valid_[NUM_BANKS] = {};
  uint64_t fault_bank_rd_cycle_[NUM_BANKS] = {};
  uint64_t fault_act_hist_[4] = {};
  int fault_act_count_ = 0;
  int last_rd_cmd_bank_ = 0;
  int last_rd_cmd_row_ = 0;
  int last_rd_cmd_col_ = 0;
  uint32_t fault_last_uncorr_ = 0;
  bool saw_refresh_pending_ = false;
  bool saw_refresh_active_ = false;
  std::vector<Rsp> responses_;
};

const Harness::Rsp* find_tag(const std::vector<Harness::Rsp>& rsps, uint8_t tag) {
  for (const auto& r : rsps) {
    if (r.tag == tag) {
      return &r;
    }
  }
  return nullptr;
}

uint64_t last_ref_cycle(const Harness& h) {
  const auto& cmds = h.checker().commands();
  for (auto it = cmds.rbegin(); it != cmds.rend(); ++it) {
    if (it->type == CMD_REF) {
      return it->cycle;
    }
  }
  return 0;
}

struct CmdSpan {
  int64_t first_wr = -1;
  int64_t last_rd = -1;
};

CmdSpan scan_cmd_span(const Harness& h, size_t cmd_base) {
  CmdSpan span;
  const auto& cmds = h.checker().commands();
  for (size_t i = cmd_base; i < cmds.size(); ++i) {
    if (cmds[i].type == CMD_WR && span.first_wr < 0) {
      span.first_wr = static_cast<int64_t>(cmds[i].cycle);
    }
    if (cmds[i].type == CMD_RD) {
      span.last_rd = static_cast<int64_t>(cmds[i].cycle);
    }
  }
  return span;
}

void check_timing_rules(const Harness& h) {
  bool act_valid[NUM_BANKS] = {};
  uint64_t act_time[NUM_BANKS] = {};
  bool pre_valid[NUM_BANKS] = {};
  uint64_t pre_time[NUM_BANKS] = {};
  bool wr_valid[NUM_BANKS] = {};
  uint64_t wr_time[NUM_BANKS] = {};
  bool rd_valid[NUM_BANKS] = {};
  uint64_t rd_time[NUM_BANKS] = {};
  bool last_rd_valid = false;
  bool last_wr_valid = false;
  bool last_act_valid = false;
  bool last_ref_valid = false;
  int last_rd_bank = 0;
  int last_wr_bank = 0;
  int last_act_bank = 0;
  uint64_t last_rd_time = 0;
  uint64_t last_wr_time = 0;
  uint64_t last_act_time = 0;
  uint64_t last_ref_time = 0;
  bool hist_valid[4] = {};
  uint64_t hist_time[4] = {};

  auto same_group = [](int a, int b) {
    return (a >> BANKS_PER_GROUP_BITS) == (b >> BANKS_PER_GROUP_BITS);
  };

  for (const auto& c : h.checker().commands()) {
    const uint64_t now = c.cycle;
    const int b = c.bank;
    if (last_ref_valid && now - last_ref_time < T_RFC) {
      fail("tRFC timing violated");
    }
    switch (c.type) {
    case CMD_ACT:
      if (pre_valid[b] && now - pre_time[b] < T_RP) {
        fail("tRP timing violated");
      }
      if (act_valid[b] && now - act_time[b] < T_RC) {
        fail("tRC timing violated");
      }
      if (last_act_valid
          && now - last_act_time < (same_group(b, last_act_bank) ? T_RRD_L : T_RRD_S)) {
        fail("tRRD timing violated");
      }
      if (hist_valid[3] && now - hist_time[3] < T_FAW) {
        fail("tFAW timing violated");
      }
      act_valid[b] = true;
      act_time[b] = now;
      last_act_valid = true;
      last_act_time = now;
      last_act_bank = b;
      hist_time[3] = hist_time[2];
      hist_time[2] = hist_time[1];
      hist_time[1] = hist_time[0];
      hist_time[0] = now;
      hist_valid[3] = hist_valid[2];
      hist_valid[2] = hist_valid[1];
      hist_valid[1] = hist_valid[0];
      hist_valid[0] = true;
      break;
    case CMD_PRE:
      if (!act_valid[b] || now - act_time[b] < T_RAS) {
        fail("tRAS timing violated");
      }
      if (wr_valid[b] && now - wr_time[b] < T_WR) {
        fail("tWR timing violated");
      }
      if (rd_valid[b] && now - rd_time[b] < T_RTP) {
        fail("tRTP timing violated");
      }
      pre_valid[b] = true;
      pre_time[b] = now;
      break;
    case CMD_RD:
      if (!act_valid[b] || now - act_time[b] < T_RCD) {
        fail("tRCD timing violated");
      }
      if (last_wr_valid
          && now - last_wr_time < (same_group(b, last_wr_bank) ? T_WTR_L : T_WTR_S)) {
        fail("tWTR timing violated");
      }
      if (last_rd_valid
          && now - last_rd_time < (same_group(b, last_rd_bank) ? T_CCD_L : T_CCD_S)) {
        fail("tCCD timing violated");
      }
      last_rd_valid = true;
      last_rd_time = now;
      last_rd_bank = b;
      rd_valid[b] = true;
      rd_time[b] = now;
      break;
    case CMD_WR:
      if (!act_valid[b] || now - act_time[b] < T_RCD) {
        fail("tRCD timing violated");
      }
      if (last_rd_valid
          && now - last_rd_time < (same_group(b, last_rd_bank) ? T_RTW_L : T_RTW_S)) {
        fail("tRTW timing violated");
      }
      if (last_wr_valid
          && now - last_wr_time < (same_group(b, last_wr_bank) ? T_CCD_L : T_CCD_S)) {
        fail("tCCD timing violated");
      }
      last_wr_valid = true;
      last_wr_time = now;
      last_wr_bank = b;
      wr_valid[b] = true;
      wr_time[b] = now;
      break;
    case CMD_REF:
      for (int i = 0; i < NUM_BANKS; ++i) {
        if (pre_valid[i] && now - pre_time[i] < T_RPAB) {
          fail("precharge before REF timing violated");
        }
      }
      last_ref_valid = true;
      last_ref_time = now;
      break;
    default:
      break;
    }
  }
}

struct GroupTimingEvents {
  bool same_rd = false;
  bool diff_rd = false;
  bool same_wr = false;
  bool diff_wr = false;
  bool wtr_s = false;
  bool wtr_l = false;
  bool rtw_s = false;
  bool rtw_l = false;
  bool faw5 = false;
  bool rc_reopen = false;
  bool rpab_ref = false;
};

bool same_group_banks(int a, int b) {
  return (a >> BANKS_PER_GROUP_BITS) == (b >> BANKS_PER_GROUP_BITS);
}

void scan_group_timing_events(const Harness& h, GroupTimingEvents& ev) {
  bool act_valid[NUM_BANKS] = {};
  uint64_t act_time[NUM_BANKS] = {};
  bool pre_valid[NUM_BANKS] = {};
  uint64_t pre_time[NUM_BANKS] = {};
  bool wr_valid[NUM_BANKS] = {};
  uint64_t wr_time[NUM_BANKS] = {};
  bool rd_valid[NUM_BANKS] = {};
  uint64_t rd_time[NUM_BANKS] = {};
  bool hist_valid[4] = {};
  uint64_t hist_time[4] = {};
  bool last_rd_valid = false;
  bool last_wr_valid = false;
  bool last_act_valid = false;
  uint64_t last_rd_time = 0;
  uint64_t last_wr_time = 0;
  uint64_t last_act_time = 0;
  int last_rd_bank = 0;
  int last_wr_bank = 0;
  int last_act_bank = 0;

  for (const auto& c : h.checker().commands()) {
    const uint64_t now = c.cycle;
    const int b = c.bank;
    switch (c.type) {
    case CMD_ACT: {
      if (pre_valid[b]) {
        check(now - pre_time[b] >= static_cast<uint64_t>(T_RP), "tRP gap");
      }
      if (act_valid[b]) {
        check(now - act_time[b] >= static_cast<uint64_t>(T_RC), "tRC gap");
        if (last_act_valid && b == last_act_bank) {
          ev.rc_reopen = true;
        }
      }
      if (last_act_valid) {
        const uint64_t limit = static_cast<uint64_t>(
            same_group_banks(b, last_act_bank) ? T_RRD_L : T_RRD_S);
        check(now - last_act_time >= limit, "tRRD gap");
      }
      if (hist_valid[3]) {
        check(now - hist_time[3] >= static_cast<uint64_t>(T_FAW), "tFAW gap");
        ev.faw5 = true;
      }
      act_valid[b] = true;
      act_time[b] = now;
      last_act_valid = true;
      last_act_time = now;
      last_act_bank = b;
      hist_time[3] = hist_time[2];
      hist_time[2] = hist_time[1];
      hist_time[1] = hist_time[0];
      hist_time[0] = now;
      hist_valid[3] = hist_valid[2];
      hist_valid[2] = hist_valid[1];
      hist_valid[1] = hist_valid[0];
      hist_valid[0] = true;
      break;
    }
    case CMD_PRE: {
      check(act_valid[b] && now - act_time[b] >= static_cast<uint64_t>(T_RAS),
            "tRAS gap");
      if (wr_valid[b]) {
        check(now - wr_time[b] >= static_cast<uint64_t>(T_WR), "tWR gap");
      }
      if (rd_valid[b]) {
        check(now - rd_time[b] >= static_cast<uint64_t>(T_RTP), "tRTP gap");
      }
      pre_valid[b] = true;
      pre_time[b] = now;
      break;
    }
    case CMD_RD: {
      check(act_valid[b] && now - act_time[b] >= static_cast<uint64_t>(T_RCD),
            "tRCD gap");
      if (last_wr_valid) {
        const bool same = same_group_banks(b, last_wr_bank);
        const uint64_t limit = static_cast<uint64_t>(same ? T_WTR_L : T_WTR_S);
        check(now - last_wr_time >= limit, "tWTR gap");
        if (same) {
          ev.wtr_l = true;
        } else {
          ev.wtr_s = true;
        }
      }
      if (last_rd_valid) {
        const bool same = same_group_banks(b, last_rd_bank);
        const uint64_t limit = static_cast<uint64_t>(same ? T_CCD_L : T_CCD_S);
        check(now - last_rd_time >= limit, "tCCD RD gap");
        if (same) {
          ev.same_rd = true;
        } else {
          ev.diff_rd = true;
        }
      }
      last_rd_valid = true;
      last_rd_time = now;
      last_rd_bank = b;
      rd_valid[b] = true;
      rd_time[b] = now;
      break;
    }
    case CMD_WR: {
      check(act_valid[b] && now - act_time[b] >= static_cast<uint64_t>(T_RCD),
            "tRCD WR gap");
      if (last_rd_valid) {
        const bool same = same_group_banks(b, last_rd_bank);
        const uint64_t limit = static_cast<uint64_t>(same ? T_RTW_L : T_RTW_S);
        check(now - last_rd_time >= limit, "tRTW gap");
        if (same) {
          ev.rtw_l = true;
        } else {
          ev.rtw_s = true;
        }
      }
      if (last_wr_valid) {
        const bool same = same_group_banks(b, last_wr_bank);
        const uint64_t limit = static_cast<uint64_t>(same ? T_CCD_L : T_CCD_S);
        check(now - last_wr_time >= limit, "tCCD WR gap");
        if (same) {
          ev.same_wr = true;
        } else {
          ev.diff_wr = true;
        }
      }
      last_wr_valid = true;
      last_wr_time = now;
      last_wr_bank = b;
      wr_valid[b] = true;
      wr_time[b] = now;
      break;
    }
    case CMD_REF: {
      for (int i = 0; i < NUM_BANKS; ++i) {
        if (pre_valid[i]) {
          check(now - pre_time[i] >= static_cast<uint64_t>(T_RPAB),
                "tRPAB gap");
          ev.rpab_ref = true;
        }
      }
      break;
    }
    default:
      break;
    }
  }
}

void case_timing_rules() {
  Harness h;
  h.startup();

  const uint32_t r0c0 = make_addr(0, 0, 0);
  const uint32_t r1c0 = make_addr(0, 1, 0);
  const Block va = pattern_block(0x11);
  const Block vb = pattern_block(0x12);
  const Block zero{};

  // Read a second row to cover ACT->RD, ACT->PRE and PRE->ACT.
  auto r = h.read_sync(r0c0, 1);
  check(block_eq(r.data, zero), "timing read row 0 was not zero");
  r = h.read_sync(r1c0, 2);
  check(block_eq(r.data, zero), "timing read row 1 was not zero");

  // A write after the row-1 read covers RD->WR and data/check writes.
  uint64_t wr_base = h.checker().wr_count();
  h.submit_write(r1c0, va, all_bytes_mask(), 3);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "timing write did not issue data/check WR");

  // Switching rows after the write covers WR->PRE.
  r = h.read_sync(r0c0, 4);
  check(block_eq(r.data, zero), "timing read back row 0 was not zero");

  // A write then a same-row read covers WR->RD.
  wr_base = h.checker().wr_count();
  h.submit_write(r0c0, vb, all_bytes_mask(), 5);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "timing second write did not issue");
  r = h.read_sync(make_addr(0, 0, 1), 6);
  check(block_eq(r.data, zero), "timing row-hit read was not zero");

  // Refresh with an open bank covers PRE->REF and REF->ACT.
  const uint64_t ref_base = h.checker().ref_count();
  const uint64_t pre_base = h.checker().pre_count();
  h.pulse_refresh();
  for (int i = 0; i < 300 && h.checker().ref_count() == ref_base; ++i) {
    h.tick();
  }
  check(h.checker().ref_count() >= ref_base + 1,
        "timing refresh did not issue REF");
  check(h.checker().pre_count() > pre_base,
        "timing refresh did not precharge the open bank");
  r = h.read_sync(r1c0, 7);
  check(block_eq(r.data, va), "timing read after refresh returned wrong data");

  check_timing_rules(h);
  std::printf("timing rules: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_init_training() {
  Harness h;
  bool saw_train_req = false;
  bool saw_train_done = false;
  bool ready_seen = false;
  for (int i = 0; i < 200; ++i) {
    Sample s = h.tick();
    if (s.phy_train_req) {
      saw_train_req = true;
    }
    if (s.training_complete) {
      saw_train_done = true;
    }
    if (s.dut_ready) {
      ready_seen = true;
      break;
    }
  }
  check(saw_train_req, "training request was not asserted");
  check(saw_train_done, "training handshake did not complete");
  check(ready_seen, "controller did not become ready");
  check(h.checker().ref_count() == 1, "init must issue one REF command");
  check(h.checker().act_count() == 0 && h.checker().rd_count() == 0
        && h.checker().wr_count() == 0,
        "init must not issue access commands");

  const uint32_t a = make_addr(0, 0, 0);
  const Block v = pattern_block(0x21);
  h.submit_write(a, v, all_bytes_mask(), 1);
  const auto r = h.read_sync(a, 2);

  check(block_eq(r.data, v) && !r.corrected && !r.uncorrected,
        "post-init access failed");
  std::printf("init/training sequence: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_open_closed_row_transitions() {
  Harness h;
  h.startup();

  const uint32_t a10 = make_addr(0, 1, 0);
  const uint32_t a11 = make_addr(0, 1, 1);
  const uint32_t a20 = make_addr(0, 2, 0);
  const Block va = pattern_block(0x31);
  const Block vb = pattern_block(0x32);
  const Block zero{};

  h.submit_write(a10, va, all_bytes_mask(), 1);
  auto r = h.read_sync(a10, 2);
  check(block_eq(r.data, va), "row 1 write/read mismatch");
  check(h.checker().act_count() == 1 && h.checker().pre_count() == 0,
        "first access must activate one row without precharge");

  r = h.read_sync(a11, 3);
  check(block_eq(r.data, zero), "unwritten row-hit column was not zero");
  check(h.checker().act_count() == 1 && h.checker().pre_count() == 0,
        "row hit caused an extra ACT or PRE");

  h.submit_write(a20, vb, all_bytes_mask(), 4);
  r = h.read_sync(a20, 5);
  check(block_eq(r.data, vb), "row 2 write/read mismatch");
  check(h.checker().act_count() == 2 && h.checker().pre_count() == 1,
        "row change did not precharge then activate");

  r = h.read_sync(a10, 6);
  check(block_eq(r.data, va), "row 1 data lost across precharge");
  check(h.checker().act_count() == 3 && h.checker().pre_count() == 2,
        "return to row 1 did not reopen the row");
  std::printf("open and closed row transitions: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_bank_conflict() {
  Harness h;
  h.startup();

  const uint32_t a00 = make_addr(0, 0, 0);
  const uint32_t a10 = make_addr(0, 1, 0);
  const Block va = pattern_block(0x41);
  const Block vb = pattern_block(0x42);

  h.submit_write(a00, va, all_bytes_mask(), 1);
  auto r = h.read_sync(a00, 2);
  check(block_eq(r.data, va), "bank conflict setup row 0 failed");
  h.submit_write(a10, vb, all_bytes_mask(), 3);
  r = h.read_sync(a10, 4);
  check(block_eq(r.data, vb), "bank conflict setup row 1 failed");

  const uint64_t pre_before = h.checker().pre_count();
  const size_t base = h.response_count();
  h.submit_read(a00, 5);
  h.submit_read(a10, 6);
  const auto rsps = h.collect(base, 2);
  const auto* r5 = find_tag(rsps, 5);
  const auto* r6 = find_tag(rsps, 6);
  check(r5 != nullptr && block_eq(r5->data, va),
        "bank conflict row 0 data mismatch");
  check(r6 != nullptr && block_eq(r6->data, vb),
        "bank conflict row 1 data mismatch");
  check(h.checker().pre_count() >= pre_before + 1,
        "bank conflict to a different row did not precharge");
  std::printf("bank conflict: ok (cycle %llu)\n",
              static_cast<unsigned long long>(rsps.back().cycle));
}

void case_write_after_read_same_row() {
  Harness h;
  h.startup();

  const uint32_t a = make_addr(1, 3, 0);
  const Block oldv = pattern_block(0x51);
  const Block newv = pattern_block(0x52);

  h.submit_write(a, oldv, all_bytes_mask(), 1);
  auto r = h.read_sync(a, 2);
  check(block_eq(r.data, oldv), "write-after-read setup failed");

  const uint64_t act_before = h.checker().act_count();
  const uint64_t pre_before = h.checker().pre_count();
  const size_t cmd_base = h.checker().commands().size();
  const size_t rsp_base = h.response_count();

  h.submit_read(a, 3);
  h.submit_write(a, newv, all_bytes_mask(), 0);
  const auto rsps = h.collect(rsp_base, 1);
  check(rsps[0].tag == 3 && block_eq(rsps[0].data, oldv),
        "write-after-read returned the new value");

  r = h.read_sync(a, 4);
  check(block_eq(r.data, newv), "write-after-read write did not land");
  check(h.checker().act_count() == act_before,
        "write-after-read same row caused an extra ACT");
  check(h.checker().pre_count() == pre_before,
        "write-after-read same row caused an extra PRE");

  int64_t rd_cycle = -1;
  int64_t wr_cycle = -1;
  const auto& cmds = h.checker().commands();
  for (size_t i = cmd_base; i < cmds.size(); ++i) {
    const auto& c = cmds[i];
    if (c.bank == 1 && c.row == 3 && c.col == 0) {
      if (c.type == CMD_RD && rd_cycle < 0) {
        rd_cycle = static_cast<int64_t>(c.cycle);
      }
      if (c.type == CMD_WR && wr_cycle < 0) {
        wr_cycle = static_cast<int64_t>(c.cycle);
      }
    }
  }
  check(rd_cycle >= 0 && wr_cycle >= 0 && rd_cycle < wr_cycle,
        "read did not issue before the same-row write");
  std::printf("write-after-read same row: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void setup_write_buffer_case(Harness& h, uint8_t seed, const char* what) {
  h.startup();
  const uint32_t base_addr = make_addr(0, 0, 0);
  const Block vbase = pattern_block(seed);
  h.submit_write(base_addr, vbase, all_bytes_mask(), 1);
  const auto r = h.read_sync(base_addr, 2);
  check(block_eq(r.data, vbase), what);
}

void case_write_buffer_drain() {
  // Part A: writes below the drain threshold stay buffered while reads are
  // pending and drain only after the reads finish.
  {
    Harness h;
    setup_write_buffer_case(h, 0x61, "write buffer setup failed");
    auto r = Harness::Rsp{};

    const uint64_t cmd_base = h.checker().commands().size();
    const uint64_t wr_base = h.checker().wr_count();
    const size_t rsp_base = h.response_count();

    for (int c = 0; c < 4; ++c) {
      h.submit_read(make_addr(0, 0, c), static_cast<uint8_t>(c + 1));
    }
    for (int c = 4; c < 7; ++c) {
      h.submit_write(make_addr(0, 0, c), pattern_block(0x62 + c),
                     all_bytes_mask(), 0);
    }
    h.submit_read(make_addr(0, 0, 7), 9);

    h.collect(rsp_base, 5);
    h.wait_for_wr_count(wr_base + 3 * WRITES_PER_BLOCK,
                        "buffered writes did not drain");

    const CmdSpan span = scan_cmd_span(h, cmd_base);
    check(span.first_wr >= 0 && span.last_rd >= 0
          && span.last_rd < span.first_wr,
          "below-threshold writes drained before pending reads");

    for (int c = 4; c < 7; ++c) {
      r = h.read_sync(make_addr(0, 0, c), static_cast<uint8_t>(10 + c));
      check(block_eq(r.data, pattern_block(0x62 + c)),
            "buffered write data mismatch");
    }
    check(h.model().wr_stall_cycles() > 0,
          "write buffer drain setup did not see write backpressure");
  }

  // Part B: reaching the threshold drains writes while reads are still queued.
  {
    Harness h;
    setup_write_buffer_case(h, 0x71, "write buffer threshold setup failed");
    auto r = Harness::Rsp{};

    const uint64_t cmd_base = h.checker().commands().size();
    const uint64_t wr_base = h.checker().wr_count();
    const size_t rsp_base = h.response_count();

    for (int c = 0; c < 4; ++c) {
      h.submit_read(make_addr(0, 0, c), static_cast<uint8_t>(c + 1));
    }
    for (int c = 4; c < 8; ++c) {
      h.submit_write(make_addr(0, 0, c), pattern_block(0x72 + c),
                     all_bytes_mask(), 0);
    }

    h.collect(rsp_base, 4);
    h.wait_for_wr_count(wr_base + WRITE_DRAIN_THRESHOLD * WRITES_PER_BLOCK,
                        "threshold writes did not drain");

    const CmdSpan span = scan_cmd_span(h, cmd_base);
    check(span.first_wr >= 0 && span.last_rd >= 0
          && span.first_wr < span.last_rd,
          "threshold writes did not drain while reads were pending");
    r = h.read_sync(make_addr(0, 0, 7), 9);
    check(block_eq(r.data, pattern_block(0x72 + 7)),
          "threshold write data mismatch");
    check(h.model().wr_stall_cycles() > 0,
          "write buffer drain did not see write backpressure");
  }
  std::printf("write buffer drain: ok\n");
}

void case_refresh_collision() {
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const uint32_t a1 = make_addr(1, 0, 0);
  const Block va = pattern_block(0x81);
  const Block vb = pattern_block(0x82);

  h.submit_write(a0, va, all_bytes_mask(), 1);
  auto r = h.read_sync(a0, 2);
  check(block_eq(r.data, va), "refresh setup bank 0 failed");
  h.submit_write(a1, vb, all_bytes_mask(), 3);
  r = h.read_sync(a1, 4);
  check(block_eq(r.data, vb), "refresh setup bank 1 failed");
  check(h.checker().act_count() == 2, "refresh setup did not open both banks");

  const uint64_t ref_base = h.checker().ref_count();
  const uint64_t pre_base = h.checker().pre_count();
  const uint64_t act_base = h.checker().act_count();
  const size_t rsp_base = h.response_count();
  const Block va_mid = pattern_block(0x84);

  // Queue a read, a write to the same block, and a second read before the
  // refresh pulse. The pending write must survive the refresh and the later
  // read must observe it. A new request during refresh is backpressured by
  // req_ready until pending clears.
  h.submit_read(a0, 5);
  h.submit_write(a0, va_mid, all_bytes_mask(), 0);
  h.submit_read(a1, 6);
  h.pulse_refresh();
  const auto rsps = h.collect(rsp_base, 2);

  const auto* r5 = find_tag(rsps, 5);
  const auto* r6 = find_tag(rsps, 6);
  check(r5 != nullptr && block_eq(r5->data, va),
        "refresh collision lost bank 0 data");
  check(r6 != nullptr && block_eq(r6->data, vb),
        "refresh collision lost bank 1 data");
  check(h.checker().ref_count() >= ref_base + 1,
        "refresh collision did not issue one REF");
  check(h.checker().pre_count() >= pre_base + 2,
        "refresh did not precharge both open banks");
  check(h.checker().act_count() >= act_base + 1,
        "pending access did not reopen its bank after refresh");
  check(h.saw_refresh_pending() && h.saw_refresh_active(),
        "refresh status outputs did not report pending and active");

  r = h.read_sync(a0, 7);
  check(block_eq(r.data, va_mid),
        "queued write after refresh was lost or reordered");
  const Block va2 = pattern_block(0x83);
  h.submit_write(a0, va2, all_bytes_mask(), 8);
  r = h.read_sync(a0, 9);
  check(block_eq(r.data, va2), "access after refresh failed");
  check(h.model().wr_stall_cycles() > 0,
        "refresh collision did not see write backpressure");
  std::printf("refresh collision: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_refresh_timer() {
  if (!REFRESH_ENABLE) {
    std::printf("refresh timer: skipped (disabled)\n");
    return;
  }

  Harness h;
  h.startup();
  const uint64_t ref_base = h.checker().ref_count();
  const uint64_t init_ref = last_ref_cycle(h);
  check(init_ref > 0, "init refresh missing before timer test");

  const uint64_t first_limit = T_REFI + 2000;
  for (uint64_t i = 0; i < first_limit && h.checker().ref_count() == ref_base; ++i) {
    h.tick();
  }
  check(h.checker().ref_count() == ref_base + 1,
        "refresh timer did not issue the first timed REF");
  const uint64_t first_ref = last_ref_cycle(h);
  const uint64_t first_delta = first_ref - init_ref;
  check(first_delta + 4 >= static_cast<uint64_t>(T_REFI)
        && first_delta <= static_cast<uint64_t>(T_REFI) + 4,
        "refresh timer first interval is not T_REFI");

  for (uint64_t i = 0; i < first_limit && h.checker().ref_count() == ref_base + 1; ++i) {
    h.tick();
  }
  check(h.checker().ref_count() == ref_base + 2,
        "refresh timer did not issue the second timed REF");
  const uint64_t second_ref = last_ref_cycle(h);
  const uint64_t second_delta = second_ref - first_ref;
  check(second_delta + 4 >= static_cast<uint64_t>(T_REFI)
        && second_delta <= static_cast<uint64_t>(T_REFI) + 4,
        "refresh timer second interval is not T_REFI");

  const uint32_t a = make_addr(1, 2, 0);
  const Block v = pattern_block(0x8a);
  h.submit_write(a, v, all_bytes_mask(), 1);
  const auto r = h.read_sync(a, 2);
  check(block_eq(r.data, v), "access after timed refresh failed");
  std::printf("refresh timer: ok (interval %llu cycles, cycle %llu)\n",
              static_cast<unsigned long long>(second_delta),
              static_cast<unsigned long long>(r.cycle));
}

void case_write_backpressure() {
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const Block v0 = pattern_block(0x91);
  const uint64_t wr_before = h.model().wr_accept_count();
  const uint64_t chk_wr_before = h.checker().wr_count();

  h.model().set_wr_backpressure(true);
  h.submit_write(a0, v0, all_bytes_mask(), 1);

  for (int i = 0; i < 300 && h.model().wr_stall_cycles() == 0; ++i) {
    h.tick();
  }
  check(h.model().wr_stall_cycles() > 0, "write backpressure was not exercised");
  const uint64_t stalled_at = h.model().wr_stall_cycles();
  for (int i = 0; i < 3; ++i) {
    h.tick();
  }
  check(h.model().wr_stall_cycles() >= stalled_at + 3,
        "write did not stay stalled while wr_ready was low");
  check(h.model().wr_accept_count() == wr_before,
        "write advanced while wr_ready was low");
  check(h.checker().wr_count() == chk_wr_before,
        "checker saw a write while wr_ready was low");

  h.model().set_wr_backpressure(false);
  for (int i = 0; i < 400
                  && h.model().wr_accept_count() < wr_before + WRITES_PER_BLOCK;
       ++i) {
    h.tick();
  }
  check(h.model().wr_accept_count() == wr_before + WRITES_PER_BLOCK,
        "stalled write data/check commands did not complete after wr_ready");
  check(h.checker().wr_count() == chk_wr_before + WRITES_PER_BLOCK,
        "stalled write was accepted more than once");

  auto r = h.read_sync(a0, 2);
  check(block_eq(r.data, v0) && !r.corrected && !r.uncorrected,
        "write under backpressure lost data");
  std::printf("write backpressure: ok (stalled %llu cycles, cycle %llu)\n",
              static_cast<unsigned long long>(h.model().wr_stall_cycles()),
              static_cast<unsigned long long>(r.cycle));
}

void case_ecc_single_bit_correct() {
  if (!ECC_ENABLE) {
    std::printf("ECC single-bit correct: skipped (ECC off)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const Block v0 = pattern_block(0xa1);
  h.submit_write(a0, v0, all_bytes_mask(), 1);
  auto r = h.read_sync(a0, 2);
  check(block_eq(r.data, v0) && !r.corrected && !r.uncorrected,
        "clean read failed");

  const Block check_before = h.model().check_block(0, 0);
  check(!block_eq(check_before, Block{}),
        "check bytes were not stored in the inline check column");
  h.model().corrupt(0, 0, 0, 5, 13);
  r = h.read_sync(a0, 3);
  check(block_eq(r.data, v0), "single-bit data error was not corrected");
  check(r.corrected && !r.uncorrected, "single-bit data error flag wrong");

  const uint32_t a1 = make_addr(0, 0, 1);
  const Block v1 = pattern_block(0xa2);
  h.submit_write(a1, v1, all_bytes_mask(), 4);
  r = h.read_sync(a1, 5);
  check(block_eq(r.data, v1), "second clean write/read failed");

  h.model().corrupt(0, 0, 1, 2, WORD_WIDTH + 3);
  r = h.read_sync(a1, 6);
  check(block_eq(r.data, v1), "single-bit check error changed the data");
  check(r.corrected && !r.uncorrected, "single-bit check error flag wrong");

  check(h.sim_ecc_corrected_count() == 2 && h.sim_ecc_uncorrected_count() == 0,
        "single-bit error counters wrong");
  check(h.model().wr_stall_cycles() > 0,
        "ECC single-bit case did not see write backpressure");
  std::printf("ECC single-bit correct: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_ecc_double_bit_detect() {
  if (!ECC_ENABLE) {
    std::printf("ECC double-bit detect: skipped (ECC off)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const Block v0 = pattern_block(0xb1);
  h.submit_write(a0, v0, all_bytes_mask(), 1);
  auto r = h.read_sync(a0, 2);
  check(block_eq(r.data, v0) && !r.corrected && !r.uncorrected,
        "clean read failed");

  h.model().corrupt(0, 0, 0, 3, 6);
  h.model().corrupt(0, 0, 0, 3, 15);
  const Block raw = h.model().data_block(0, 0, 0);
  check(!block_eq(raw, v0), "corruption did not change stored data");

  r = h.read_sync(a0, 3);
  check(!r.corrected && r.uncorrected, "double-bit error was not detected");
  check(block_eq(r.data, raw), "double-bit error was silently corrected");

  check(h.sim_ecc_corrected_count() == 0 && h.sim_ecc_uncorrected_count() == 1,
        "double-bit error counters wrong");
  check(h.model().wr_stall_cycles() > 0,
        "ECC double-bit case did not see write backpressure");
  std::printf("ECC double-bit detect: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_partial_write_rmw() {
  Harness h;
  h.startup();

  const uint32_t a = make_addr(1, 4, 2);
  const Block v0 = pattern_block(0xc1);
  h.submit_write(a, v0, all_bytes_mask(), 1);
  auto r = h.read_sync(a, 2);
  check(block_eq(r.data, v0), "partial write setup failed");

  uint64_t be = 0;
  const int bytes[] = {0, 1, 7, 8, 15, 16, 31, 40, 55, 63};
  for (int i : bytes) {
    be |= uint64_t(1) << i;
  }
  const Block v1 = pattern_block(0xc2);
  Block expected = v0;
  for (int i = 0; i < BLOCK_BYTES; ++i) {
    if ((be >> i) & 1ULL) {
      expected[i] = v1[i];
    }
  }

  const uint64_t rd_before = h.checker().rd_count();
  const uint64_t wr_before = h.checker().wr_count();
  const uint64_t accept_before = h.model().wr_accept_count();
  const Block check_before = h.model().check_block(1, 4);

  h.submit_write(a, v1, be, 3);
  h.wait_for_wr_count(wr_before + WRITES_PER_BLOCK,
                      "partial write did not issue data/check WR");
  check(h.checker().rd_count() == rd_before + READS_PER_BLOCK,
        "partial write did not read data and check blocks");
  check(h.checker().wr_count() == wr_before + WRITES_PER_BLOCK,
        "partial write did not write data and check blocks");
  check(h.model().wr_accept_count() == accept_before + WRITES_PER_BLOCK,
        "partial write did not write both data and check blocks");

  const Block check_after = h.model().check_block(1, 4);
  if (ECC_ENABLE) {
    check(!block_eq(check_before, check_after),
          "partial write did not update the inline check bytes");
  } else {
    check(block_eq(check_before, check_after),
          "ECC off partial write changed check bytes");
  }
  r = h.read_sync(a, 4);
  check(block_eq(r.data, expected) && !r.corrected && !r.uncorrected,
        "partial write read-modify-write result mismatch");
  std::printf("partial write RMW: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_partial_write_rmw_ecc() {
  if (!ECC_ENABLE) {
    std::printf("partial write RMW with ECC correction: skipped (ECC off)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a = make_addr(1, 4, 2);
  const Block v0 = pattern_block(0xe1);
  h.submit_write(a, v0, all_bytes_mask(), 1);
  auto r = h.read_sync(a, 2);
  check(block_eq(r.data, v0) && !r.corrected && !r.uncorrected,
        "ECC partial write setup failed");

  // Flip a bit in byte 34 (word 4), which the partial write mask below does
  // not cover, so the write-back must carry the corrected old byte.
  h.model().corrupt(1, 4, 2, 4, 23);
  check(!block_eq(h.model().data_block(1, 4, 2), v0),
        "ECC partial write corruption did not change stored data");

  uint64_t be = 0;
  const int bytes[] = {0, 1, 7, 8, 15, 16, 31, 40, 55, 63};
  for (int i : bytes) {
    be |= uint64_t(1) << i;
  }
  const Block v1 = pattern_block(0xe2);
  Block expected = v0;
  for (int i = 0; i < BLOCK_BYTES; ++i) {
    if ((be >> i) & 1ULL) {
      expected[i] = v1[i];
    }
  }

  const uint64_t rd_before = h.checker().rd_count();
  const uint64_t wr_before = h.checker().wr_count();
  const Block check_before = h.model().check_block(1, 4);

  h.submit_write(a, v1, be, 3);
  h.wait_for_wr_count(wr_before + 2,
                      "ECC partial write did not issue data/check WR");
  check(h.checker().rd_count() == rd_before + 2,
        "ECC partial write did not read data and check blocks");
  check(block_eq(h.model().data_block(1, 4, 2), expected),
        "ECC partial write did not write back corrected data");
  check(!block_eq(h.model().check_block(1, 4), check_before),
        "ECC partial write did not update the inline check bytes");

  r = h.read_sync(a, 4);
  check(block_eq(r.data, expected) && !r.corrected && !r.uncorrected,
        "ECC partial write readback was not corrected and re-encoded");
  check(h.sim_ecc_corrected_count() == 1 && h.sim_ecc_uncorrected_count() == 0,
        "ECC partial write corrected error counter wrong");
  std::printf("partial write RMW with ECC correction: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

Block flip_block_bits(Block b, int word, int lane) {
  if (lane >= 0 && lane < 64) {
    const int bit = word * 64 + lane;
    b[bit / 8] ^= static_cast<uint8_t>(1u << (bit % 8));
  }
  return b;
}

void case_bank_group_timing() {
  Harness h;
  h.startup();

  const int diff_bank = (BANK_GROUPS > 1) ? (1 << BANKS_PER_GROUP_BITS) : 0;
  const int bank_list[5] = {0, 1, 2, 3, diff_bank};
  bool used[NUM_BANKS] = {};
  for (int i = 0; i < 5; ++i) {
    const int b = bank_list[i];
    if (b < 0 || b >= NUM_BANKS || used[b]) {
      continue;
    }
    used[b] = true;
    const uint32_t a = make_addr(b, 0, 0);
    const Block v = pattern_block(static_cast<uint8_t>(0x90 + b));
    h.submit_write(a, v, all_bytes_mask(), 1);
    const auto r = h.read_sync(a, 2);
    check(block_eq(r.data, v), "bank-group warm access failed");
  }

  // Reopen the same bank on a different row: ACT -> PRE -> ACT checks tRAS,
  // tRP, tRC and tWR/tRTP together.
  const uint32_t b0r1 = make_addr(0, 1, 0);
  const Block row1 = pattern_block(0x9a);
  h.submit_write(b0r1, row1, all_bytes_mask(), 3);
  auto r = h.read_sync(b0r1, 4);
  check(block_eq(r.data, row1), "bank-group row conflict write failed");
  r = h.read_sync(make_addr(0, 0, 0), 5);
  check(block_eq(r.data, pattern_block(0x90)),
        "bank-group reopen read failed");

  // Explicit WR -> RD turnaround to different and same bank groups.
  const int other = (diff_bank != 0) ? diff_bank : 1;
  uint64_t wr_base = h.checker().wr_count();
  h.submit_write(make_addr(0, 0, 2), pattern_block(0x9b),
                 all_bytes_mask(), 0);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "bank-group WTR diff write did not issue");
  r = h.read_sync(make_addr(other, 0, 0), 6);
  check(block_eq(r.data, pattern_block(static_cast<uint8_t>(0x90 + other))),
        "bank-group WTR diff read failed");

  wr_base = h.checker().wr_count();
  h.submit_write(make_addr(0, 0, 3), pattern_block(0x9c),
                 all_bytes_mask(), 0);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "bank-group WTR same write did not issue");
  r = h.read_sync(make_addr(1, 0, 0), 7);
  check(block_eq(r.data, pattern_block(0x91)),
        "bank-group WTR same read failed");

  // Explicit RD -> WR turnaround to different and same bank groups.
  r = h.read_sync(make_addr(0, 0, 0), 8);
  check(block_eq(r.data, pattern_block(0x90)), "bank-group RTW setup read failed");
  wr_base = h.checker().wr_count();
  h.submit_write(make_addr(other, 0, 2), pattern_block(0x9d),
                 all_bytes_mask(), 0);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "bank-group RTW diff write did not issue");

  r = h.read_sync(make_addr(0, 0, 0), 9);
  check(block_eq(r.data, pattern_block(0x90)), "bank-group RTW setup read 2 failed");
  wr_base = h.checker().wr_count();
  h.submit_write(make_addr(1, 0, 2), pattern_block(0x9e),
                 all_bytes_mask(), 0);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "bank-group RTW same write did not issue");

  // Refresh with open rows checks all-bank precharge T_RPAB before REF.
  const uint64_t ref_base = h.checker().ref_count();
  h.pulse_refresh();
  for (int i = 0; i < 1500 && h.checker().ref_count() == ref_base; ++i) {
    h.tick();
  }
  check(h.checker().ref_count() > ref_base,
        "bank-group refresh did not issue REF");

  GroupTimingEvents ev;
  scan_group_timing_events(h, ev);
  check(ev.same_rd && ev.same_wr,
        "bank-group timing did not exercise same-group column timing");
  if (BANK_GROUPS > 1) {
    check(ev.diff_rd && ev.diff_wr,
          "bank-group timing did not exercise different-group column timing");
    check(ev.wtr_s && ev.rtw_s,
          "bank-group timing did not exercise short turnaround");
  }
  check(ev.wtr_l && ev.rtw_l,
        "bank-group timing did not exercise long turnaround");
  check(ev.faw5, "bank-group timing did not exercise four-activation window");
  check(ev.rc_reopen, "bank-group timing did not exercise tRC reopen");
  check(ev.rpab_ref, "bank-group timing did not exercise T_RPAB refresh");
  check_timing_rules(h);
  std::printf("bank-group timing: ok (cycle %llu)\n",
              static_cast<unsigned long long>(h.checker().commands().back().cycle));
}

void case_ecc_injection_reporting() {
  if (!ECC_ENABLE) {
    std::printf("ECC injection/reporting: skipped (ECC off)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a = make_addr(0, 0, 0);
  const Block v = pattern_block(0xd1);
  h.submit_write(a, v, all_bytes_mask(), 1);
  auto r = h.read_sync(a, 2);
  check(block_eq(r.data, v) && !r.corrected && !r.uncorrected,
        "ECC injection clean read failed");
  check(h.sim_ecc_corrected_count() == 0
        && h.sim_ecc_uncorrected_count() == 0,
        "clean read incremented ECC counters");
  check(!h.sim_ecc_fault_sticky() && !h.sim_ecc_fault_uncorrected()
        && h.sim_ecc_last_syndrome() == 0,
        "clean read set ECC fault status");

  // Single-bit data injection on word 3, lane 17.
  h.set_ecc_inject(true, 3, 17, false);
  r = h.read_sync(a, 3);
  h.set_ecc_inject(false, 0, 0, false);
  check(block_eq(r.data, v) && r.corrected && !r.uncorrected,
        "injected single data error was not corrected");
  check(h.sim_ecc_corrected_count() == 1
        && h.sim_ecc_uncorrected_count() == 0,
        "single data error counter wrong");
  check(h.sim_ecc_fault_sticky() && !h.sim_ecc_fault_uncorrected()
        && h.sim_ecc_last_syndrome() != 0,
        "single data error sticky status wrong");

  // A clean response must not increment counters.
  r = h.read_sync(a, 4);
  check(block_eq(r.data, v) && !r.corrected && !r.uncorrected,
        "clean read after correction failed");
  check(h.sim_ecc_corrected_count() == 1
        && h.sim_ecc_uncorrected_count() == 0,
        "clean read incremented ECC counter");

  h.pulse_ecc_clear();
  check(!h.sim_ecc_fault_sticky() && !h.sim_ecc_fault_uncorrected()
        && h.sim_ecc_last_syndrome() == 0,
        "ECC fault clear did not clear sticky status");
  check(h.sim_ecc_corrected_count() == 1
        && h.sim_ecc_uncorrected_count() == 0,
        "ECC fault clear changed counters");

  // Single-bit check-bit injection on word 2, check lane 5 (lane 69).
  h.set_ecc_inject(true, 2, 64 + 5, false);
  r = h.read_sync(a, 5);
  h.set_ecc_inject(false, 0, 0, false);
  check(block_eq(r.data, v) && r.corrected && !r.uncorrected,
        "injected single check error was not corrected");
  check(h.sim_ecc_corrected_count() == 2
        && h.sim_ecc_uncorrected_count() == 0,
        "single check error counter wrong");

  // Double-bit data injection on word 5, lanes 10 and 11.
  h.pulse_ecc_clear();
  h.set_ecc_inject(true, 5, 10, true);
  r = h.read_sync(a, 6);
  h.set_ecc_inject(false, 0, 0, false);
  Block raw = flip_block_bits(v, 5, 10);
  raw = flip_block_bits(raw, 5, 11);
  check(!r.corrected && r.uncorrected,
        "injected double data error was not reported uncorrected");
  check(block_eq(r.data, raw),
        "injected double data error silently changed data");
  check(h.sim_ecc_corrected_count() == 2
        && h.sim_ecc_uncorrected_count() == 1,
        "double data error counter wrong");
  check(h.sim_ecc_fault_sticky() && h.sim_ecc_fault_uncorrected()
        && h.sim_ecc_last_syndrome() != 0,
        "double data error sticky status wrong");

  // Double-bit check injection on word 4, check lanes 6 and 7 (70 and 71).
  h.set_ecc_inject(true, 4, 64 + 6, true);
  r = h.read_sync(a, 7);
  h.set_ecc_inject(false, 0, 0, false);
  check(!r.corrected && r.uncorrected,
        "injected double check error was not reported uncorrected");
  check(h.sim_ecc_uncorrected_count() == 2,
        "double check error counter wrong");
  check(block_eq(r.data, v), "double check error corrupted returned data");
  h.pulse_ecc_clear();
  check(!h.sim_ecc_fault_sticky() && !h.sim_ecc_fault_uncorrected()
        && h.sim_ecc_last_syndrome() == 0,
        "second ECC fault clear failed");
  std::printf("ECC injection/reporting: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_rmw_abort_uncorrectable() {
  if (!ECC_ENABLE) {
    std::printf("RMW abort on uncorrectable: skipped (ECC off)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a = make_addr(1, 4, 2);
  const Block v0 = pattern_block(0xe1);
  h.submit_write(a, v0, all_bytes_mask(), 1);
  auto r = h.read_sync(a, 2);
  check(block_eq(r.data, v0), "RMW abort setup failed");

  h.model().corrupt(1, 4, 2, 3, 6);
  h.model().corrupt(1, 4, 2, 3, 15);
  const Block raw = h.model().data_block(1, 4, 2);
  check(!block_eq(raw, v0), "RMW abort corruption did not change data");

  const uint64_t rd_base = h.checker().rd_count();
  const uint64_t wr_base = h.checker().wr_count();
  const uint64_t uncorr_base = h.sim_ecc_uncorrected_count();
  const Block v1 = pattern_block(0xe2);
  h.submit_write(a, v1, uint64_t(1) << 10, 3);
  for (int i = 0; i < 2000 && h.checker().rd_count() < rd_base + 2; ++i) {
    h.tick();
  }
  for (int i = 0; i < 20; ++i) {
    h.tick();
  }
  check(h.checker().rd_count() == rd_base + 2,
        "uncorrectable RMW did not read data and check blocks");
  check(h.checker().wr_count() == wr_base,
        "uncorrectable RMW wrote data back");
  check(block_eq(h.model().data_block(1, 4, 2), raw),
        "uncorrectable RMW changed the stored block");
  check(h.sim_ecc_uncorrected_count() == uncorr_base + 1,
        "uncorrectable RMW counter wrong");
  check(h.sim_ecc_fault_sticky() && h.sim_ecc_fault_uncorrected()
        && h.sim_ecc_last_syndrome() != 0,
        "uncorrectable RMW sticky status wrong");

  h.pulse_ecc_clear();
  const uint64_t wr_fix = h.checker().wr_count();
  h.submit_write(a, v0, all_bytes_mask(), 4);
  h.wait_for_wr_count(wr_fix + WRITES_PER_BLOCK,
                      "RMW abort recovery full write failed");
  r = h.read_sync(a, 5);
  check(block_eq(r.data, v0) && !r.corrected && !r.uncorrected,
        "RMW abort recovery read failed");
  check(h.sim_ecc_uncorrected_count() == uncorr_base + 1,
        "RMW abort recovery changed the uncorrected counter");
  check(!h.sim_ecc_fault_sticky(),
        "RMW abort recovery clean read set sticky status");
  std::printf("RMW abort on uncorrectable: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_ecc_under_traffic() {
  if (!ECC_ENABLE) {
    std::printf("ECC under traffic: skipped (ECC off)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const uint32_t a1 = make_addr((BANK_GROUPS > 1) ? 4 : 1, 0, 0);
  const Block v0 = pattern_block(0xf1);
  const Block v1 = pattern_block(0xf2);
  h.submit_write(a0, v0, all_bytes_mask(), 1);
  h.submit_write(a1, v1, all_bytes_mask(), 2);
  auto r = h.read_sync(a0, 3);
  check(block_eq(r.data, v0), "ECC traffic setup read 0 failed");
  r = h.read_sync(a1, 4);
  check(block_eq(r.data, v1), "ECC traffic setup read 1 failed");

  const uint64_t corr_base = h.sim_ecc_corrected_count();
  const uint64_t uncorr_base = h.sim_ecc_uncorrected_count();
  const uint64_t ref_base = h.checker().ref_count();
  const size_t rsp_base = h.response_count();
  h.set_ecc_inject(true, 2, 9, false);
  h.submit_read(a0, 5);
  h.pulse_refresh();
  const auto rsps = h.collect(rsp_base, 1);
  h.set_ecc_inject(false, 0, 0, false);
  for (int i = 0; i < 1500 && h.checker().ref_count() == ref_base; ++i) {
    h.tick();
  }
  check(rsps[0].tag == 5 && block_eq(rsps[0].data, v0)
        && rsps[0].corrected && !rsps[0].uncorrected,
        "ECC read during refresh was not corrected");
  check(h.checker().ref_count() >= ref_base + 1,
        "ECC under traffic did not issue refresh");
  check(h.sim_ecc_corrected_count() == corr_base + 1
        && h.sim_ecc_uncorrected_count() == uncorr_base,
        "ECC under traffic counter wrong");
  check(h.sim_ecc_fault_sticky(), "ECC under traffic sticky status unset");

  const Block v1b = pattern_block(0xf3);
  const uint64_t wr_base = h.checker().wr_count();
  h.submit_write(a1, v1b, all_bytes_mask(), 6);
  h.wait_for_wr_count(wr_base + WRITES_PER_BLOCK,
                      "ECC traffic write did not issue");
  r = h.read_sync(a1, 7);
  check(block_eq(r.data, v1b) && !r.corrected && !r.uncorrected,
        "ECC traffic clean read after write failed");
  check(h.sim_ecc_corrected_count() == corr_base + 1
        && h.sim_ecc_uncorrected_count() == uncorr_base,
        "ECC traffic clean read incremented counter");
  std::printf("ECC under traffic: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_ecc_mode_off() {
  if (ECC_ENABLE) {
    std::printf("ECC mode off: skipped (ECC enabled)\n");
    return;
  }
  Harness h;
  h.startup();

  const uint32_t a = make_addr(0, 0, 0);
  const Block v0 = pattern_block(0xa1);
  uint64_t wr_base = h.checker().wr_count();
  uint64_t rd_base = h.checker().rd_count();
  h.submit_write(a, v0, all_bytes_mask(), 1);
  h.wait_for_wr_count(wr_base + 1, "ECC off write did not issue");
  check(h.checker().wr_count() == wr_base + 1,
        "ECC off wrote check bytes");
  check(block_eq(h.model().check_block(0, 0), Block{}),
        "ECC off generated check bytes");
  auto r = h.read_sync(a, 2);
  check(block_eq(r.data, v0) && !r.corrected && !r.uncorrected,
        "ECC off clean read failed");
  check(h.checker().rd_count() == rd_base + 1,
        "ECC off read issued a check-column read");
  check(h.sim_ecc_corrected_count() == 0
        && h.sim_ecc_uncorrected_count() == 0
        && !h.sim_ecc_fault_sticky(),
        "ECC off clean read reported ECC status");

  h.set_ecc_inject(true, 3, 17, false);
  r = h.read_sync(a, 3);
  h.set_ecc_inject(false, 0, 0, false);
  check(!r.corrected && !r.uncorrected,
        "ECC off reported a correction flag");
  check(block_eq(r.data, flip_block_bits(v0, 3, 17)),
        "ECC off did not return raw injected data");
  check(h.sim_ecc_corrected_count() == 0
        && h.sim_ecc_uncorrected_count() == 0
        && !h.sim_ecc_fault_sticky(),
        "ECC off reported ECC status for injected error");
  check(block_eq(h.model().check_block(0, 0), Block{}),
        "ECC off read changed check bytes");

  const Block v1 = pattern_block(0xa2);
  const uint64_t be = (uint64_t(1) << 0) | (uint64_t(1) << 10);
  Block expected = v0;
  for (int i = 0; i < BLOCK_BYTES; ++i) {
    if ((be >> i) & 1ULL) {
      expected[i] = v1[i];
    }
  }
  wr_base = h.checker().wr_count();
  rd_base = h.checker().rd_count();
  h.submit_write(a, v1, be, 4);
  h.wait_for_wr_count(wr_base + 1, "ECC off RMW write did not issue");
  check(h.checker().rd_count() == rd_base + 1,
        "ECC off RMW did not issue exactly one read");
  check(h.checker().wr_count() == wr_base + 1,
        "ECC off RMW did not issue exactly one write");
  check(block_eq(h.model().check_block(0, 0), Block{}),
        "ECC off RMW changed check bytes");
  r = h.read_sync(a, 5);
  check(block_eq(r.data, expected) && !r.corrected && !r.uncorrected,
        "ECC off partial write result mismatch");
  std::printf("ECC mode off: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_concurrency_write_merge() {
  Harness h;
  h.startup();

  const uint32_t row = 1;
  Block vals[4];
  for (int i = 0; i < 4; ++i) {
    vals[i] = pattern_block(static_cast<uint8_t>(0x20 + i));
    const uint32_t addr = make_addr(i % NUM_BANKS, row, 0);
    h.submit_write(addr, vals[i], all_bytes_mask(), static_cast<uint8_t>(i + 1));
    const auto r = h.read_sync(addr, static_cast<uint8_t>(i + 5));
    check(block_eq(r.data, vals[i]), "concurrency setup read failed");
  }

  const uint64_t cmd_base = h.checker().commands().size();
  const size_t rsp_base = h.response_count();
  for (int i = 0; i < 4; ++i) {
    h.submit_read(make_addr(i % NUM_BANKS, row, 0),
                  static_cast<uint8_t>(i + 1));
  }
  const auto rsps = h.collect(rsp_base, 4);
  for (int i = 0; i < 4; ++i) {
    const auto* r = find_tag(rsps, static_cast<uint8_t>(i + 1));
    check(r != nullptr && block_eq(r->data, vals[i]),
          "concurrent read data or tag mismatch");
  }
  const uint64_t first_rsp_cycle = rsps.front().cycle;
  int early_data_reads = 0;
  const auto& cmds = h.checker().commands();
  for (size_t i = cmd_base; i < cmds.size(); ++i) {
    if (cmds[i].type == CMD_RD && cmds[i].col < DATA_COLS
        && cmds[i].col < 8 && cmds[i].cycle < first_rsp_cycle) {
      ++early_data_reads;
    }
  }
  check(early_data_reads >= 2,
        "multiple reads were not in flight across banks");

  const uint32_t merge_addr = make_addr(1 % NUM_BANKS, 5, 2);
  const Block wa = pattern_block(0x31);
  const Block wb = pattern_block(0x32);
  const Block wc = pattern_block(0x33);
  const uint64_t be_a = (uint64_t(1) << 32) - 1;
  const uint64_t be_b = ((uint64_t(1) << 48) - 1) ^ ((uint64_t(1) << 16) - 1);
  const uint64_t be_c = ~((uint64_t(1) << 48) - 1);
  Block expected = wa;
  for (int i = 16; i < 48; ++i) {
    expected[i] = wb[i];
  }
  for (int i = 48; i < 64; ++i) {
    expected[i] = wc[i];
  }

  const uint64_t wr_base = h.checker().wr_count();
  h.submit_write(merge_addr, wa, be_a, 1);
  h.submit_write(merge_addr, wb, be_b, 2);
  h.submit_write(merge_addr, wc, be_c, 3);
  const size_t merge_rsp_base = h.response_count();
  h.submit_read(merge_addr, 9);
  const auto merge_rsps = h.collect(merge_rsp_base, 1);
  check(merge_rsps[0].tag == 9 && block_eq(merge_rsps[0].data, expected),
        "merged write data mismatch or read bypassed older write");
  check(h.checker().wr_count() == wr_base + WRITES_PER_BLOCK,
        "same-block writes were not merged into one block write");
  std::printf("concurrency/write merge: ok (early reads %d, cycle %llu)\n",
              early_data_reads,
              static_cast<unsigned long long>(merge_rsps[0].cycle));
}

void case_invalid_column_reject() {
  Harness h;
  h.startup();

  const uint64_t cmd_base = h.checker().commands().size();
  for (int col = CHECK_COL; col < NUM_COLS; ++col) {
    const uint32_t addr = make_addr(1, 2, col);
    for (int write = 0; write < 2; ++write) {
      const Block data = pattern_block(static_cast<uint8_t>(0xd0 + col));
      check(!h.offer_request(write != 0, addr, data, all_bytes_mask(), 1),
            "controller accepted request with reserved or out-of-range column");
      check(h.checker().commands().size() == cmd_base,
            "invalid column request issued a command");
      check(h.response_count() == 0,
            "invalid column request produced a response");
    }
  }

  const uint32_t valid_addr = make_addr(1, 2, 0);
  const Block v = pattern_block(0xd1);
  h.submit_write(valid_addr, v, all_bytes_mask(), 2);
  const auto r = h.read_sync(valid_addr, 3);
  check(block_eq(r.data, v), "valid request after invalid column attempts failed");
  std::printf("invalid column reject: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

using CaseFn = void (*)();

struct CaseEntry {
  const char* name;
  CaseFn fn;
};

const CaseEntry kCases[] = {
    {"init_training", case_init_training},
    {"open_closed_row_transitions", case_open_closed_row_transitions},
    {"bank_conflict", case_bank_conflict},
    {"write_after_read_same_row", case_write_after_read_same_row},
    {"timing_rules", case_timing_rules},
    {"bank_group_timing", case_bank_group_timing},
    {"write_buffer_drain", case_write_buffer_drain},
    {"write_backpressure", case_write_backpressure},
    {"refresh_collision", case_refresh_collision},
    {"refresh_timer", case_refresh_timer},
    {"ecc_single_bit_correct", case_ecc_single_bit_correct},
    {"ecc_double_bit_detect", case_ecc_double_bit_detect},
    {"ecc_injection_reporting", case_ecc_injection_reporting},
    {"rmw_abort_uncorrectable", case_rmw_abort_uncorrectable},
    {"ecc_under_traffic", case_ecc_under_traffic},
    {"ecc_mode_off", case_ecc_mode_off},
    {"partial_write_rmw", case_partial_write_rmw},
    {"partial_write_rmw_ecc", case_partial_write_rmw_ecc},
    {"concurrency_write_merge", case_concurrency_write_merge},
    {"invalid_column_reject", case_invalid_column_reject},
};

void run_case_by_name(const std::string& name) {
  for (const auto& c : kCases) {
    if (name == c.name) {
      c.fn();
      return;
    }
  }
  std::fprintf(stderr, "FAILED: unknown case '%s'\n", name.c_str());
  std::abort();
}

Fault parse_fault(const std::string& name) {
  if (name.empty() || name == "none") {
    return Fault::NONE;
  }
  if (name == "drop_init_ref") {
    return Fault::DROP_INIT_REF;
  }
  if (name == "hide_pre") {
    return Fault::HIDE_PRE;
  }
  if (name == "wr_no_valid") {
    return Fault::WR_NO_VALID;
  }
  if (name == "ignore_wr_ready") {
    return Fault::IGNORE_WR_READY;
  }
  if (name == "hide_training_done") {
    return Fault::HIDE_TRAINING_DONE;
  }
  if (name == "short_trcd") {
    return Fault::SHORT_TRCD;
  }
  if (name == "short_tras") {
    return Fault::SHORT_TRAS;
  }
  if (name == "early_act_after_pre") {
    return Fault::EARLY_ACT_AFTER_PRE;
  }
  if (name == "early_cmd_after_ref") {
    return Fault::EARLY_CMD_AFTER_REF;
  }
  if (name == "early_pre_after_wr") {
    return Fault::EARLY_PRE_AFTER_WR;
  }
  if (name == "early_rd_after_wr") {
    return Fault::EARLY_RD_AFTER_WR;
  }
  if (name == "early_wr_after_rd") {
    return Fault::EARLY_WR_AFTER_RD;
  }
  if (name == "early_ref_after_pre") {
    return Fault::EARLY_REF_AFTER_PRE;
  }
  if (name == "bad_partial_be") {
    return Fault::BAD_PARTIAL_BE;
  }
  if (name == "bad_check_col") {
    return Fault::BAD_CHECK_COL;
  }
  if (name == "bad_check_lane") {
    return Fault::BAD_CHECK_LANE;
  }
  if (name == "short_trc") {
    return Fault::SHORT_TRC;
  }
  if (name == "short_tfaw") {
    return Fault::SHORT_TFAW;
  }
  if (name == "short_tccd_s") {
    return Fault::SHORT_TCCD_S;
  }
  if (name == "short_tccd_l") {
    return Fault::SHORT_TCCD_L;
  }
  if (name == "short_trrd_s") {
    return Fault::SHORT_TRRD_S;
  }
  if (name == "short_trrd_l") {
    return Fault::SHORT_TRRD_L;
  }
  if (name == "short_trtp") {
    return Fault::SHORT_TRTP;
  }
  if (name == "short_refi") {
    return Fault::SHORT_REFI;
  }
  if (name == "ecc_flag_missing") {
    return Fault::ECC_FLAG_MISSING;
  }
  if (name == "ecc_counter_missing") {
    return Fault::ECC_COUNTER_MISSING;
  }
  if (name == "rmw_abort_write") {
    return Fault::RMW_ABORT_WRITE;
  }
  std::fprintf(stderr, "FAILED: unknown fault '%s'\n", name.c_str());
  std::abort();
}

void add_rule(uint32_t& mask, const std::string& name) {
  if (name == "all") {
    mask = 0xffffffffu;
  } else if (name == "training") {
    mask |= RULE_TRAINING;
  } else if (name == "init_ref") {
    mask |= RULE_INIT_REF;
  } else if (name == "trfc") {
    mask |= RULE_TRFC;
  } else if (name == "row_state") {
    mask |= RULE_ROW_STATE;
  } else if (name == "trp") {
    mask |= RULE_TRP;
  } else if (name == "tras") {
    mask |= RULE_TRAS;
  } else if (name == "trcd") {
    mask |= RULE_TRCD;
  } else if (name == "twr") {
    mask |= RULE_TWR;
  } else if (name == "twtr") {
    mask |= RULE_TWTR;
  } else if (name == "trtw") {
    mask |= RULE_TRTW;
  } else if (name == "wr_data") {
    mask |= RULE_WR_DATA;
  } else if (name == "ref_closed") {
    mask |= RULE_REF_CLOSED;
  } else if (name == "ref_trp") {
    mask |= RULE_REF_TRP;
  } else if (name == "wr_be") {
    mask |= RULE_WR_BE;
  } else if (name == "check_col") {
    mask |= RULE_CHECK_COL;
  } else if (name == "check_lane") {
    mask |= RULE_CHECK_LANE;
  } else if (name == "trc") {
    mask |= RULE_TRC;
  } else if (name == "tfaw") {
    mask |= RULE_FAW;
  } else if (name == "tccd") {
    mask |= RULE_TCCD;
  } else if (name == "trrd") {
    mask |= RULE_TRRD;
  } else if (name == "trtp") {
    mask |= RULE_TRTP;
  } else {
    std::fprintf(stderr, "FAILED: unknown checker rule '%s'\n", name.c_str());
    std::abort();
  }
}

uint32_t parse_weaken(const std::string& text) {
  uint32_t mask = 0;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t comma = text.find(',', pos);
    const std::string part = text.substr(
        pos, comma == std::string::npos ? std::string::npos : comma - pos);
    if (!part.empty()) {
      add_rule(mask, part);
    }
    if (comma == std::string::npos) {
      break;
    }
    pos = comma + 1;
  }
  return mask;
}

std::string shell_quote(const std::string& text) {
  std::string out = "'";
  for (char ch : text) {
    if (ch == '\'') {
      out += "'\\''";
    } else {
      out += ch;
    }
  }
  out += "'";
  return out;
}

bool run_child_case(const std::string& exe, const char* case_name,
                    const char* fault, const char* weaken) {
  std::string cmd = shell_quote(exe) + " --case=" + case_name;
  cmd += " --fault=";
  cmd += fault;
  if (weaken != nullptr && weaken[0] != '\0') {
    cmd += " --weaken=";
    cmd += weaken;
  }
  cmd += " >/dev/null 2>&1";

  return std::system(cmd.c_str()) == 0;
}

struct Mutation {
  const char* name;
  const char* fault;
  const char* weaken;
  std::vector<const char*> cases;
};

// Each fault is run with the strict checker. If a matching rule is named, the
// fault is run again with that rule weakened. The affected case must fail in
// every run.
void run_mutation_tests(const std::string& exe) {
  std::vector<Mutation> mutations = {
      {"drop-init-ref", "drop_init_ref", "init_ref",
       {"init_training"}},
      {"hide-pre", "hide_pre", "row_state,ref_closed",
       {"open_closed_row_transitions", "bank_conflict", "refresh_collision"}},
      {"wr-without-valid", "wr_no_valid", "wr_data",
       {"init_training", "open_closed_row_transitions", "bank_conflict",
        "write_after_read_same_row", "write_buffer_drain",
        "write_backpressure", "refresh_collision",
        "ecc_single_bit_correct", "ecc_double_bit_detect",
        "partial_write_rmw", "partial_write_rmw_ecc"}},
      {"ignore-wr-ready", "ignore_wr_ready", "",
       {"write_backpressure"}},
      {"hide-training-done", "hide_training_done", "training",
       {"init_training"}},
      {"short-trcd", "short_trcd", "trcd", {"timing_rules"}},
      {"short-tras", "short_tras", "tras", {"timing_rules"}},
      {"early-act-after-pre", "early_act_after_pre", "trp",
       {"timing_rules"}},
      {"early-cmd-after-ref", "early_cmd_after_ref", "trfc",
       {"timing_rules"}},
      {"early-pre-after-wr", "early_pre_after_wr", "twr",
       {"timing_rules"}},
      {"early-rd-after-wr", "early_rd_after_wr", "twtr",
       {"timing_rules"}},
      {"early-wr-after-rd", "early_wr_after_rd", "trtw",
       {"timing_rules"}},
      {"early-ref-after-pre", "early_ref_after_pre", "ref_trp",
       {"timing_rules"}},
      {"bad-partial-be", "bad_partial_be", "wr_be,check_col",
       {"partial_write_rmw"}},
      {"bad-check-col", "bad_check_col", "check_col",
       {"partial_write_rmw"}},
      {"bad-check-lane", "bad_check_lane", "check_lane",
       {"partial_write_rmw"}},
      {"short-trc", "short_trc", "trc",
       {"bank_group_timing"}},
      {"short-tfaw", "short_tfaw", "tfaw",
       {"bank_group_timing"}},
      {"short-tccd-l", "short_tccd_l", "tccd",
       {"bank_group_timing"}},
      {"short-trrd-l", "short_trrd_l", "trrd",
       {"bank_group_timing"}},
      {"short-trtp", "short_trtp", "trtp",
       {"bank_group_timing"}},
  };
  if (BANK_GROUPS > 1) {
    mutations.push_back({"short-tccd-s", "short_tccd_s", "tccd",
                         {"bank_group_timing"}});
    mutations.push_back({"short-trrd-s", "short_trrd_s", "trrd",
                         {"bank_group_timing"}});
  }
  if (REFRESH_ENABLE) {
    mutations.push_back({"short-refi", "short_refi", "",
                         {"refresh_timer"}});
  }
  if (ECC_ENABLE) {
    mutations.push_back({"ecc-flag-missing", "ecc_flag_missing", "",
                         {"ecc_injection_reporting", "ecc_under_traffic"}});
    mutations.push_back({"ecc-counter-missing", "ecc_counter_missing", "",
                         {"ecc_injection_reporting", "rmw_abort_uncorrectable",
                          "ecc_under_traffic"}});
    mutations.push_back({"rmw-abort-write", "rmw_abort_write", "",
                         {"rmw_abort_uncorrectable"}});
  }

  for (const auto& m : mutations) {
    for (const char* c : m.cases) {
      if (run_child_case(exe, c, m.fault, nullptr)) {
        std::fprintf(stderr,
                     "MUTATION FAILED: %s: case %s passed with the injected fault\n",
                     m.name, c);
        std::abort();
      }
      if (m.weaken != nullptr && m.weaken[0] != '\0') {
        if (run_child_case(exe, c, m.fault, m.weaken)) {
          std::fprintf(stderr,
                       "MUTATION FAILED: %s: case %s passed with weakened rules (%s)\n",
                       m.name, c, m.weaken);
          std::abort();
        }
      }
    }
    if (m.weaken != nullptr && m.weaken[0] != '\0') {
      std::printf("mutation %s: ok (weakened %s; %zu affected cases failed)\n",
                  m.name, m.weaken, m.cases.size());
    } else {
      std::printf("mutation %s: ok (no rule weakened; %zu affected cases failed)\n",
                  m.name, m.cases.size());
    }
  }
  std::printf("MUTATION TESTS PASSED!\n");
}

}  // namespace

int main(int argc, char** argv) {
  Verilated::commandArgs(argc, argv);

  std::string case_name;
  bool mutation_test = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--mutation-test") {
      mutation_test = true;
    } else if (arg.rfind("--case=", 0) == 0) {
      case_name = arg.substr(7);
    } else if (arg.rfind("--fault=", 0) == 0) {
      g_cfg.fault = parse_fault(arg.substr(8));
    } else if (arg.rfind("--weaken=", 0) == 0) {
      g_cfg.weak_mask = parse_weaken(arg.substr(9));
    } else {
      std::fprintf(stderr, "FAILED: unknown argument '%s'\n", arg.c_str());
      return 2;
    }
  }

  if (mutation_test) {
    run_mutation_tests(argv[0]);
    return 0;
  }

  if (!case_name.empty()) {
    run_case_by_name(case_name);
    return 0;
  }

  std::printf("dram_ctrl bench: banks=%d rows=%d cols=%d block=%dB\n",
              NUM_BANKS, NUM_ROWS, NUM_COLS, BLOCK_BYTES);
  for (const auto& c : kCases) {
    c.fn();
  }

  std::printf("PASSED!\n");
  return 0;
}
