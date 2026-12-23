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
// command-bus protocol checker.

#include "vl_simulator.h"
#include "VVX_dram_ctrl_top.h"
#include "dram_model.h"
#include "dram_types.h"
#include "protocol_checker.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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
};

struct BenchConfig {
  Fault fault = Fault::NONE;
  uint32_t weak_mask = 0;
};

BenchConfig g_cfg;

class Harness {
public:
  struct Rsp {
    uint64_t data = 0;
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
  uint32_t sim_ecc_corrected_count() { return sim_->ecc_corrected_count; }
  uint32_t sim_ecc_uncorrected_count() { return sim_->ecc_uncorrected_count; }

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
    s.wr_data = sim_->phy_wr_data;
    s.wr_ecc = sim_->phy_wr_ecc;

    s.rd_ready = (sim_->phy_rd_ready != 0);

    s.req_valid = (sim_->req_valid != 0);
    s.req_ready = (sim_->req_ready != 0);

    s.rsp_valid = (sim_->rsp_valid != 0);
    s.rsp_ready = (sim_->rsp_ready != 0);
    s.rsp_rdata = sim_->rsp_rdata;
    s.rsp_tag = sim_->rsp_tag;
    s.rsp_ecc_corrected = (sim_->rsp_ecc_corrected != 0);
    s.rsp_ecc_uncorrected = (sim_->rsp_ecc_uncorrected != 0);

    if (s.cmd_valid && s.cmd_ready) {
      if (fault_ == Fault::DROP_INIT_REF && s.cmd_type == CMD_REF) {
        s.cmd_valid = false;
      } else if (fault_ == Fault::HIDE_PRE && s.cmd_type == CMD_PRE) {
        s.cmd_valid = false;
      } else if (fault_ == Fault::WR_NO_VALID && s.cmd_type == CMD_WR) {
        s.wr_valid = false;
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
          s.cycle = fault_last_wr_cycle_ + (T_WTR - 1);
          fault_done_ = true;
        }
        break;
      case Fault::EARLY_WR_AFTER_RD:
        if (s.cmd_type == CMD_WR
            && fault_prev_valid_ && fault_prev_type_ == CMD_RD) {
          s.cycle = fault_last_rd_cycle_ + (T_RTW - 1);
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
      default:
        break;
      }
    }
    if (cmd_accepted) {
      fault_prev_type_ = s.cmd_type;
      fault_prev_valid_ = true;
      if (s.cmd_type == CMD_ACT) {
        fault_last_act_cycle_ = real_cycle;
        fault_act_seen_ = true;
      } else if (s.cmd_type == CMD_PRE) {
        fault_last_pre_cycle_ = real_cycle;
      } else if (s.cmd_type == CMD_REF) {
        fault_last_ref_cycle_ = real_cycle;
      } else if (s.cmd_type == CMD_WR) {
        fault_last_wr_cycle_ = real_cycle;
      } else if (s.cmd_type == CMD_RD) {
        fault_last_rd_cycle_ = real_cycle;
      }
    }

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

  void submit(bool write, uint32_t addr, uint64_t wdata, uint8_t tag) {
    sim_->req_valid = 1;
    sim_->req_write = write ? 1 : 0;
    sim_->req_addr = addr;
    sim_->req_wdata = wdata;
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

  void pulse_refresh() {
    sim_->refresh_req = 1;
    tick();
    sim_->refresh_req = 0;
  }

  size_t response_count() const { return responses_.size(); }

  Rsp read_sync(uint32_t addr, uint8_t tag) {
    const size_t base = responses_.size();
    submit(false, addr, 0, tag);
    for (int i = 0; i < 2000 && responses_.size() == base; ++i) {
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
    for (int i = 0; i < 4000 && responses_.size() < base + count; ++i) {
      tick();
    }
    check(responses_.size() >= base + count, "response timeout");
    return std::vector<Rsp>(responses_.begin() + base,
                            responses_.begin() + base + count);
  }

  void wait_for_wr_count(uint64_t target, const char* what) {
    for (int i = 0; i < 2000 && checker_.wr_count() < target; ++i) {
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
    sim_->req_wdata = 0;
    sim_->req_tag = 0;
    sim_->rsp_ready = 1;
    sim_->refresh_req = 0;
  }

  void apply_model_inputs() {
    sim_->phy_train_done = model_.phy_train_done() ? 1 : 0;
    sim_->phy_cmd_ready = model_.cmd_ready() ? 1 : 0;
    sim_->phy_wr_ready = model_.wr_ready() ? 1 : 0;
    sim_->phy_rd_valid = model_.rd_valid() ? 1 : 0;
    sim_->phy_rd_data = model_.rd_data();
    sim_->phy_rd_ecc = model_.rd_ecc();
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

void check_timing_rules(const Harness& h) {
  bool act_valid[NUM_BANKS] = {};
  uint64_t act_time[NUM_BANKS] = {};
  bool pre_valid[NUM_BANKS] = {};
  uint64_t pre_time[NUM_BANKS] = {};
  bool wr_valid[NUM_BANKS] = {};
  uint64_t wr_time[NUM_BANKS] = {};
  bool last_rd_valid = false;
  bool last_wr_valid = false;
  bool last_ref_valid = false;
  uint64_t last_rd_time = 0;
  uint64_t last_wr_time = 0;
  uint64_t last_ref_time = 0;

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
      act_valid[b] = true;
      act_time[b] = now;
      break;
    case CMD_PRE:
      if (!act_valid[b] || now - act_time[b] < T_RAS) {
        fail("tRAS timing violated");
      }
      if (wr_valid[b] && now - wr_time[b] < T_WR) {
        fail("tWR timing violated");
      }
      pre_valid[b] = true;
      pre_time[b] = now;
      break;
    case CMD_RD:
      if (!act_valid[b] || now - act_time[b] < T_RCD) {
        fail("tRCD timing violated");
      }
      if (last_wr_valid && now - last_wr_time < T_WTR) {
        fail("tWTR timing violated");
      }
      last_rd_valid = true;
      last_rd_time = now;
      break;
    case CMD_WR:
      if (!act_valid[b] || now - act_time[b] < T_RCD) {
        fail("tRCD timing violated");
      }
      if (last_rd_valid && now - last_rd_time < T_RTW) {
        fail("tRTW timing violated");
      }
      last_wr_valid = true;
      last_wr_time = now;
      wr_valid[b] = true;
      wr_time[b] = now;
      break;
    case CMD_REF:
      for (int i = 0; i < NUM_BANKS; ++i) {
        if (pre_valid[i] && now - pre_time[i] < T_RP) {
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

void case_timing_rules() {
  Harness h;
  h.startup();

  const uint32_t r0c0 = make_addr(0, 0, 0);
  const uint32_t r1c0 = make_addr(0, 1, 0);
  const uint64_t va = 0x3333444455556666ULL;
  const uint64_t vb = 0x777788889999aaaaULL;

  // Read a second row to cover ACT->RD, ACT->PRE and PRE->ACT.
  auto r = h.read_sync(r0c0, 1);
  check(r.data == 0, "timing read row 0 was not zero");
  r = h.read_sync(r1c0, 2);
  check(r.data == 0, "timing read row 1 was not zero");

  // A write after the row-1 read covers RD->WR.
  const uint64_t wr_base = h.checker().wr_count();
  h.submit(true, r1c0, va, 3);
  for (int i = 0; i < 200 && h.checker().wr_count() == wr_base; ++i) {
    h.tick();
  }
  check(h.checker().wr_count() == wr_base + 1, "timing write did not issue");

  // Switching rows after the write covers WR->PRE.
  r = h.read_sync(r0c0, 4);
  check(r.data == 0, "timing read back row 0 was not zero");

  // A write then a same-row read covers WR->RD.
  const uint64_t wr2_base = h.checker().wr_count();
  h.submit(true, r0c0, vb, 5);
  for (int i = 0; i < 200 && h.checker().wr_count() == wr2_base; ++i) {
    h.tick();
  }
  check(h.checker().wr_count() == wr2_base + 1,
        "timing second write did not issue");
  r = h.read_sync(make_addr(0, 0, 1), 6);
  check(r.data == 0, "timing row-hit read was not zero");

  // Refresh with an open bank covers PRE->REF and REF->ACT.
  const uint64_t ref_base = h.checker().ref_count();
  const uint64_t pre_base = h.checker().pre_count();
  h.pulse_refresh();
  for (int i = 0; i < 300 && h.checker().ref_count() == ref_base; ++i) {
    h.tick();
  }
  check(h.checker().ref_count() == ref_base + 1,
        "timing refresh did not issue REF");
  check(h.checker().pre_count() > pre_base,
        "timing refresh did not precharge the open bank");
  r = h.read_sync(r1c0, 7);
  check(r.data == va, "timing read after refresh returned wrong data");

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
  const uint64_t v = 0x123456789abcdef0ULL;
  h.submit(true, a, v, 1);
  const auto r = h.read_sync(a, 2);
  check(r.data == v && !r.corrected && !r.uncorrected, "post-init access failed");
  std::printf("init/training sequence: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_open_closed_row_transitions() {
  Harness h;
  h.startup();

  const uint32_t a10 = make_addr(0, 1, 0);
  const uint32_t a11 = make_addr(0, 1, 1);
  const uint32_t a20 = make_addr(0, 2, 0);
  const uint64_t va = 0x1111222233334444ULL;
  const uint64_t vb = 0x5555666677778888ULL;

  h.submit(true, a10, va, 1);
  auto r = h.read_sync(a10, 2);
  check(r.data == va, "row 1 write/read mismatch");
  check(h.checker().act_count() == 1 && h.checker().pre_count() == 0,
        "first access must activate one row without precharge");

  r = h.read_sync(a11, 3);
  check(r.data == 0, "unwritten row-hit column was not zero");
  check(h.checker().act_count() == 1 && h.checker().pre_count() == 0,
        "row hit caused an extra ACT or PRE");

  h.submit(true, a20, vb, 4);
  r = h.read_sync(a20, 5);
  check(r.data == vb, "row 2 write/read mismatch");
  check(h.checker().act_count() == 2 && h.checker().pre_count() == 1,
        "row change did not precharge then activate");

  r = h.read_sync(a10, 6);
  check(r.data == va, "row 1 data lost across precharge");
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
  const uint64_t va = 0xaaaa0000aaaa0001ULL;
  const uint64_t vb = 0xbbbb0000bbbb0002ULL;

  h.submit(true, a00, va, 1);
  auto r = h.read_sync(a00, 2);
  check(r.data == va, "bank conflict setup row 0 failed");
  h.submit(true, a10, vb, 3);
  r = h.read_sync(a10, 4);
  check(r.data == vb, "bank conflict setup row 1 failed");

  const uint64_t pre_before = h.checker().pre_count();
  const size_t base = h.response_count();
  h.submit(false, a00, 0, 5);
  h.submit(false, a10, 0, 6);
  const auto rsps = h.collect(base, 2);
  const auto* r5 = find_tag(rsps, 5);
  const auto* r6 = find_tag(rsps, 6);
  check(r5 != nullptr && r5->data == va, "bank conflict row 0 data mismatch");
  check(r6 != nullptr && r6->data == vb, "bank conflict row 1 data mismatch");
  check(h.checker().pre_count() >= pre_before + 1,
        "bank conflict to a different row did not precharge");
  std::printf("bank conflict: ok (cycle %llu)\n",
              static_cast<unsigned long long>(rsps.back().cycle));
}

void case_write_after_read_same_row() {
  Harness h;
  h.startup();

  const uint32_t a = make_addr(1, 3, 0);
  const uint64_t oldv = 0x0102030405060708ULL;
  const uint64_t newv = 0x1112131415161718ULL;

  h.submit(true, a, oldv, 1);
  auto r = h.read_sync(a, 2);
  check(r.data == oldv, "write-after-read setup failed");

  const uint64_t act_before = h.checker().act_count();
  const uint64_t pre_before = h.checker().pre_count();
  const size_t cmd_base = h.checker().commands().size();
  const size_t rsp_base = h.response_count();

  h.submit(false, a, 0, 3);
  h.submit(true, a, newv, 0);
  const auto rsps = h.collect(rsp_base, 1);
  check(rsps[0].tag == 3 && rsps[0].data == oldv,
        "write-after-read returned the new value");

  r = h.read_sync(a, 4);
  check(r.data == newv, "write-after-read write did not land");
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

void case_write_buffer_drain() {
  // Part A: writes below the drain threshold stay buffered while reads are
  // pending and drain only after the reads finish.
  {
    Harness h;
    h.startup();
    const uint32_t base_addr = make_addr(0, 0, 0);
    h.submit(true, base_addr, 0xfeedfacecafebeefULL, 1);
    auto r = h.read_sync(base_addr, 2);
    check(r.data == 0xfeedfacecafebeefULL, "write buffer setup failed");

    const uint64_t cmd_base = h.checker().commands().size();
    const uint64_t wr_base = h.checker().wr_count();
    const size_t rsp_base = h.response_count();

    for (int c = 0; c < 4; ++c) {
      h.submit(false, make_addr(0, 0, c), 0, static_cast<uint8_t>(c + 1));
    }
    for (int c = 4; c < 7; ++c) {
      h.submit(true, make_addr(0, 0, c), 0x1000ULL + c, 0);
    }
    h.submit(false, make_addr(0, 0, 7), 0, 9);

    h.collect(rsp_base, 5);
    h.wait_for_wr_count(wr_base + 3, "buffered writes did not drain");

    int64_t last_rd = -1;
    int64_t first_wr = -1;
    const auto& cmds = h.checker().commands();
    for (size_t i = cmd_base; i < cmds.size(); ++i) {
      if (cmds[i].type == CMD_RD) {
        last_rd = static_cast<int64_t>(cmds[i].cycle);
      }
      if (cmds[i].type == CMD_WR && first_wr < 0) {
        first_wr = static_cast<int64_t>(cmds[i].cycle);
      }
    }
    check(first_wr >= 0 && last_rd >= 0 && last_rd < first_wr,
          "below-threshold writes drained before pending reads");

    for (int c = 4; c < 7; ++c) {
      r = h.read_sync(make_addr(0, 0, c), static_cast<uint8_t>(10 + c));
      check(r.data == 0x1000ULL + c, "buffered write data mismatch");
    }
    check(h.model().wr_stall_cycles() > 0,
          "write buffer drain setup did not see write backpressure");
  }

  // Part B: reaching the threshold drains writes while reads are still queued.
  {
    Harness h;
    h.startup();
    const uint32_t base_addr = make_addr(0, 0, 0);
    h.submit(true, base_addr, 0x0a0b0c0d0e0f1011ULL, 1);
    auto r = h.read_sync(base_addr, 2);
    check(r.data == 0x0a0b0c0d0e0f1011ULL, "write buffer threshold setup failed");

    const uint64_t cmd_base = h.checker().commands().size();
    const uint64_t wr_base = h.checker().wr_count();
    const size_t rsp_base = h.response_count();

    for (int c = 0; c < 4; ++c) {
      h.submit(false, make_addr(0, 0, c), 0, static_cast<uint8_t>(c + 1));
    }
    for (int c = 4; c < 8; ++c) {
      h.submit(true, make_addr(0, 0, c), 0x2000ULL + c, 0);
    }

    h.collect(rsp_base, 4);
    h.wait_for_wr_count(wr_base + WRITE_DRAIN_THRESHOLD,
                        "threshold writes did not drain");

    int64_t first_wr = -1;
    int64_t last_rd = -1;
    const auto& cmds = h.checker().commands();
    for (size_t i = cmd_base; i < cmds.size(); ++i) {
      if (cmds[i].type == CMD_WR && first_wr < 0) {
        first_wr = static_cast<int64_t>(cmds[i].cycle);
      }
      if (cmds[i].type == CMD_RD) {
        last_rd = static_cast<int64_t>(cmds[i].cycle);
      }
    }
    check(first_wr >= 0 && last_rd >= 0 && first_wr < last_rd,
          "threshold writes did not drain while reads were pending");
    r = h.read_sync(make_addr(0, 0, 7), 9);
    check(r.data == 0x2007ULL, "threshold write data mismatch");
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
  const uint64_t va = 0xdeadbeef00000001ULL;
  const uint64_t vb = 0xdeadbeef00000002ULL;

  h.submit(true, a0, va, 1);
  auto r = h.read_sync(a0, 2);
  check(r.data == va, "refresh setup bank 0 failed");
  h.submit(true, a1, vb, 3);
  r = h.read_sync(a1, 4);
  check(r.data == vb, "refresh setup bank 1 failed");
  check(h.checker().act_count() == 2, "refresh setup did not open both banks");

  const uint64_t ref_base = h.checker().ref_count();
  const uint64_t pre_base = h.checker().pre_count();
  const uint64_t act_base = h.checker().act_count();
  const size_t rsp_base = h.response_count();

  h.submit(false, a0, 0, 5);
  h.pulse_refresh();
  h.submit(false, a1, 0, 6);
  const auto rsps = h.collect(rsp_base, 2);

  const auto* r5 = find_tag(rsps, 5);
  const auto* r6 = find_tag(rsps, 6);
  check(r5 != nullptr && r5->data == va, "refresh collision lost bank 0 data");
  check(r6 != nullptr && r6->data == vb, "refresh collision lost bank 1 data");
  check(h.checker().ref_count() == ref_base + 1,
        "refresh collision did not issue one REF");
  check(h.checker().pre_count() >= pre_base + 2,
        "refresh did not precharge both open banks");
  check(h.checker().act_count() >= act_base + 1,
        "pending access did not reopen its bank after refresh");

  h.submit(true, a0, va + 1, 7);
  r = h.read_sync(a0, 8);
  check(r.data == va + 1, "access after refresh failed");
  check(h.model().wr_stall_cycles() > 0,
        "refresh collision did not see write backpressure");
  std::printf("refresh collision: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_write_backpressure() {
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const uint64_t v0 = 0x5a5a0123456789abULL;
  const uint64_t wr_before = h.model().wr_accept_count();
  const uint64_t chk_wr_before = h.checker().wr_count();

  h.model().set_wr_backpressure(true);
  h.submit(true, a0, v0, 1);

  for (int i = 0; i < 200 && h.model().wr_stall_cycles() == 0; ++i) {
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
  for (int i = 0; i < 200 && h.model().wr_accept_count() == wr_before; ++i) {
    h.tick();
  }
  check(h.model().wr_accept_count() == wr_before + 1,
        "stalled write did not complete after wr_ready");
  check(h.checker().wr_count() == chk_wr_before + 1,
        "stalled write was accepted more than once");

  auto r = h.read_sync(a0, 2);
  check(r.data == v0 && !r.corrected && !r.uncorrected,
        "write under backpressure lost data");
  std::printf("write backpressure: ok (stalled %llu cycles, cycle %llu)\n",
              static_cast<unsigned long long>(h.model().wr_stall_cycles()),
              static_cast<unsigned long long>(r.cycle));
}

void case_ecc_single_bit_correct() {
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const uint64_t v0 = 0x0123456789abcdefULL;
  h.submit(true, a0, v0, 1);
  auto r = h.read_sync(a0, 2);
  check(r.data == v0 && !r.corrected && !r.uncorrected, "clean read failed");

  h.model().corrupt(0, 0, 0, 7);
  r = h.read_sync(a0, 3);
  check(r.data == v0, "single-bit data error was not corrected");
  check(r.corrected && !r.uncorrected, "single-bit data error flag wrong");

  const uint32_t a1 = make_addr(0, 0, 1);
  const uint64_t v1 = 0xfedcba9876543210ULL;
  h.submit(true, a1, v1, 4);
  r = h.read_sync(a1, 5);
  check(r.data == v1, "second clean write/read failed");

  h.model().corrupt(0, 0, 1, DATA_WIDTH + 3);
  r = h.read_sync(a1, 6);
  check(r.data == v1, "single-bit check error changed the data");
  check(r.corrected && !r.uncorrected, "single-bit check error flag wrong");

  check(h.sim_ecc_corrected_count() == 2 && h.sim_ecc_uncorrected_count() == 0,
        "single-bit error counters wrong");
  check(h.model().wr_stall_cycles() > 0,
        "ECC single-bit case did not see write backpressure");
  std::printf("ECC single-bit correct: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_ecc_double_bit_detect() {
  Harness h;
  h.startup();

  const uint32_t a0 = make_addr(0, 0, 0);
  const uint64_t v0 = 0x1122334455667788ULL;
  h.submit(true, a0, v0, 1);
  auto r = h.read_sync(a0, 2);
  check(r.data == v0 && !r.corrected && !r.uncorrected, "clean read failed");

  h.model().corrupt(0, 0, 0, 1);
  h.model().corrupt(0, 0, 0, 9);
  const uint64_t raw = h.model().stored(0, 0, 0).data;
  check(raw != v0, "corruption did not change stored data");

  r = h.read_sync(a0, 3);
  check(!r.corrected && r.uncorrected, "double-bit error was not detected");
  check(r.data == raw, "double-bit error was silently corrected");

  check(h.sim_ecc_corrected_count() == 0 && h.sim_ecc_uncorrected_count() == 1,
        "double-bit error counters wrong");
  check(h.model().wr_stall_cycles() > 0,
        "ECC double-bit case did not see write backpressure");
  std::printf("ECC double-bit detect: ok (cycle %llu)\n",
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
    {"write_buffer_drain", case_write_buffer_drain},
    {"write_backpressure", case_write_backpressure},
    {"refresh_collision", case_refresh_collision},
    {"ecc_single_bit_correct", case_ecc_single_bit_correct},
    {"ecc_double_bit_detect", case_ecc_double_bit_detect},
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
  const std::vector<Mutation> mutations = {
      {"drop-init-ref", "drop_init_ref", "init_ref",
       {"init_training"}},
      {"hide-pre", "hide_pre", "row_state,ref_closed",
       {"open_closed_row_transitions", "bank_conflict", "refresh_collision"}},
      {"wr-without-valid", "wr_no_valid", "wr_data",
       {"init_training", "open_closed_row_transitions", "bank_conflict",
        "write_after_read_same_row", "write_buffer_drain",
        "write_backpressure", "refresh_collision",
        "ecc_single_bit_correct", "ecc_double_bit_detect"}},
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
  };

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

  std::printf("dram_ctrl bench: banks=%d rows=%d cols=%d\n",
              NUM_BANKS, NUM_ROWS, NUM_COLS);
  case_init_training();
  case_open_closed_row_transitions();
  case_bank_conflict();
  case_write_after_read_same_row();
  case_timing_rules();
  case_write_buffer_drain();
  case_write_backpressure();
  case_refresh_collision();
  case_ecc_single_bit_correct();
  case_ecc_double_bit_detect();

  std::printf("PASSED!\n");
  return 0;
}
