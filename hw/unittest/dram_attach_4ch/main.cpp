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

// Focused four-channel decode and ECC isolation check for VX_dram_attach.
// Requests check channel-isolated block decode at both window edges, unchanged
// pass-through outside the window, and per-channel ECC state.

#include "vl_simulator.h"
#include "VVX_dram_attach_4ch_top.h"
#include "VX_config.h"
#include "VX_types.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <deque>
#include <unordered_map>
#include <vector>

namespace {

using Device = VVX_dram_attach_4ch_top;
using Block = std::array<uint8_t, 64>;

constexpr int BLOCK_BYTES = 64;
constexpr uint32_t DATA_COLS = 8;
constexpr int DATA_COL_BITS = 3;
constexpr int BANK_GROUPS = VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS;
constexpr int BANKS_PER_GROUP = VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP;
constexpr int ROW_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS;
constexpr int COL_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS;
constexpr uint32_t WINDOW_BASE = VX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR;
constexpr uint64_t ALL_BE = ~uint64_t(0);

constexpr int clog2(uint32_t value) {
  int bits = 0;
  while ((uint32_t(1) << bits) < value) {
    ++bits;
  }
  return bits;
}

constexpr int BANK_BITS = clog2(BANK_GROUPS * BANKS_PER_GROUP);
constexpr int NUM_BANKS = 1 << BANK_BITS;
constexpr int ADDR_WIDTH = DATA_COL_BITS + BANK_BITS + ROW_BITS;
constexpr uint32_t WINDOW_BLOCKS = uint32_t(1) << (ADDR_WIDTH + 2);
constexpr uint32_t WINDOW_BASE_BLK = WINDOW_BASE >> 6;

[[noreturn]] void fail(const char* what) {
  std::fprintf(stderr, "FAILED: %s\n", what);
  std::abort();
}

void check(bool cond, const char* what) {
  if (!cond) {
    fail(what);
  }
}

bool block_eq(const Block& a, const Block& b) { return a == b; }

Block pattern_block(uint8_t seed) {
  Block b{};
  for (int i = 0; i < BLOCK_BYTES; ++i) {
    b[i] = static_cast<uint8_t>((seed * 37 + i * 11 + 5) & 0xff);
  }
  return b;
}

template <typename Port>
Block port_to_block_at(const Port& port, int word_offset) {
  Block b{};
  if constexpr (std::is_integral_v<Port>) {
    const uint64_t v = static_cast<uint64_t>(port);
    for (int i = 0; i < 8; ++i) {
      b[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xffu);
    }
  } else {
    for (int i = 0; i < 16; ++i) {
      const uint32_t w = static_cast<uint32_t>(port[word_offset + i]);
      b[4 * i + 0] = static_cast<uint8_t>(w & 0xffu);
      b[4 * i + 1] = static_cast<uint8_t>((w >> 8) & 0xffu);
      b[4 * i + 2] = static_cast<uint8_t>((w >> 16) & 0xffu);
      b[4 * i + 3] = static_cast<uint8_t>((w >> 24) & 0xffu);
    }
  }
  return b;
}

template <typename Port>
void block_to_port_at(Port& port, int word_offset, const Block& b) {
  if constexpr (std::is_integral_v<Port>) {
    (void)word_offset;
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
      v |= static_cast<uint64_t>(b[i]) << (8 * i);
    }
    port = static_cast<Port>(v);
  } else {
    for (int i = 0; i < 16; ++i) {
      port[word_offset + i] = static_cast<uint32_t>(b[4 * i + 0])
                              | (static_cast<uint32_t>(b[4 * i + 1]) << 8)
                              | (static_cast<uint32_t>(b[4 * i + 2]) << 16)
                              | (static_cast<uint32_t>(b[4 * i + 3]) << 24);
    }
  }
}

template <typename Port>
uint64_t port_to_u64_at(const Port& port, int word_offset) {
  if constexpr (std::is_integral_v<Port>) {
    (void)word_offset;
    return static_cast<uint64_t>(port);
  } else {
    return static_cast<uint64_t>(static_cast<uint32_t>(port[word_offset]))
           | (static_cast<uint64_t>(static_cast<uint32_t>(port[word_offset + 1])) << 32);
  }
}

template <typename Port>
void u64_to_port_at(Port& port, int word_offset, uint64_t value) {
  if constexpr (std::is_integral_v<Port>) {
    (void)word_offset;
    port = static_cast<Port>(value);
  } else {
    port[word_offset] = static_cast<uint32_t>(value & 0xffffffffu);
    port[word_offset + 1] = static_cast<uint32_t>(value >> 32);
  }
}

template <typename Port>
uint32_t port_get_u32(const Port& port, int index) {
  if constexpr (std::is_integral_v<Port>) {
    return static_cast<uint32_t>(static_cast<uint64_t>(port) >> (32 * index));
  } else {
    return static_cast<uint32_t>(port[index]);
  }
}

template <typename Port>
void u32_to_port_at(Port& port, int word_offset, uint32_t value) {
  if constexpr (std::is_integral_v<Port>) {
    (void)word_offset;
    port = static_cast<Port>(value);
  } else {
    port[word_offset] = value;
    for (int i = word_offset + 1; i < word_offset + 4; ++i) {
      if (i < static_cast<int>(sizeof(Port) / sizeof(port[0]))) {
        port[i] = 0;
      }
    }
  }
}

enum CmdType : uint8_t {
  CMD_NOP = 0,
  CMD_ACT = 1,
  CMD_PRE = 2,
  CMD_RD = 3,
  CMD_WR = 4,
  CMD_REF = 5,
};

struct PhySample {
  bool train_req = false;
  bool cmd_valid = false;
  bool cmd_ready = false;
  uint8_t cmd_type = CMD_NOP;
  uint8_t cmd_bank = 0;
  uint16_t cmd_row = 0;
  uint8_t cmd_col = 0;
  bool wr_valid = false;
  bool wr_ready = false;
  Block wr_data = {};
  uint64_t wr_be = 0;
  bool rd_ready = false;
};

class AttachModel {
public:
  static constexpr int TRAIN_CYCLES = 4;
  static constexpr int READ_LATENCY = 3;

  bool cmd_ready() const { return true; }
  bool wr_ready() const { return true; }
  bool rd_valid() const { return rd_valid_; }
  const Block& rd_data() const { return rd_data_; }
  bool phy_train_done() const { return phy_train_done_; }

  void step(const PhySample& s) {
    if (s.train_req) {
      if (train_count_ < TRAIN_CYCLES) {
        ++train_count_;
      }
      phy_train_done_ = (train_count_ >= TRAIN_CYCLES);
    } else {
      train_count_ = 0;
      phy_train_done_ = false;
    }

    if (rd_valid_ && s.rd_ready) {
      rd_valid_ = false;
    }
    for (auto& pending : pending_reads_) {
      if (pending.delay > 0) {
        --pending.delay;
      }
    }
    if (!rd_valid_ && !pending_reads_.empty()
        && pending_reads_.front().delay == 0) {
      rd_valid_ = true;
      rd_data_ = pending_reads_.front().block;
      pending_reads_.pop_front();
    }

    if (!(s.cmd_valid && s.cmd_ready)) {
      return;
    }
    if (s.cmd_bank >= NUM_BANKS) {
      fail("controller issued a bank outside the part geometry");
    }

    switch (s.cmd_type) {
    case CMD_WR: {
      if (!(s.wr_valid && s.wr_ready)) {
        fail("write command without a write data handshake");
      }
      Block& block = block_at(s.cmd_bank, s.cmd_row, s.cmd_col);
      for (int i = 0; i < BLOCK_BYTES; ++i) {
        if ((s.wr_be >> i) & 1ULL) {
          block[i] = s.wr_data[i];
        }
      }
      break;
    }
    case CMD_RD:
      pending_reads_.push_back(PendingRead{
          block_at(s.cmd_bank, s.cmd_row, s.cmd_col), READ_LATENCY});
      break;
    case CMD_ACT:
    case CMD_PRE:
    case CMD_REF:
    case CMD_NOP:
      break;
    default:
      fail("illegal command type");
    }
  }

private:
  static uint32_t key_of(int bank, int row, int col) {
    return (static_cast<uint32_t>(bank) << (ROW_BITS + COL_BITS))
           | (static_cast<uint32_t>(row) << COL_BITS)
           | static_cast<uint32_t>(col);
  }

  Block& block_at(int bank, int row, int col) {
    const uint32_t key = key_of(bank, row, col);
    auto it = mem_.find(key);
    if (it == mem_.end()) {
      it = mem_.emplace(key, Block{}).first;
    }
    return it->second;
  }

  std::unordered_map<uint32_t, Block> mem_;
  int train_count_ = 0;
  bool phy_train_done_ = false;
  struct PendingRead {
    Block block = {};
    int delay = 0;
  };
  std::deque<PendingRead> pending_reads_;
  bool rd_valid_ = false;
  Block rd_data_ = {};
};

struct TickResult {
  bool req_ready[2] = {};
  bool rsp_valid[2] = {};
  uint32_t enabled = 0;
  bool dcr_rsp_valid = false;
  uint32_t dcr_rsp_data = 0;
};

struct ExtReq {
  int port = 0;
  bool rw = false;
  uint32_t addr = 0;
  uint8_t tag = 0;
  uint64_t cycle = 0;
};

struct MemRsp {
  int port = 0;
  Block data = {};
  uint8_t tag = 0;
  uint64_t cycle = 0;
};

class Harness {
public:
  Harness()
      : sim_()
      , ticks_(0)
      , cycle_(0)
      , models_() {
    drive_defaults();
    apply_model_inputs();
    ticks_ = sim_.reset(0);
    apply_model_inputs();
  }

  uint32_t enabled() { return static_cast<uint32_t>(sim_->dut_enabled); }
  uint32_t ecc_corrected_count(int ch) {
    return port_get_u32(sim_->ecc_corrected_count, ch);
  }
  uint32_t ecc_uncorrected_count(int ch) {
    return port_get_u32(sim_->ecc_uncorrected_count, ch);
  }
  bool ecc_fault_sticky(int ch) {
    return ((static_cast<uint32_t>(sim_->ecc_fault_sticky) >> ch) & 1u) != 0;
  }
  bool ecc_fault_uncorrected(int ch) {
    return ((static_cast<uint32_t>(sim_->ecc_fault_uncorrected) >> ch) & 1u) != 0;
  }
  uint8_t ecc_last_syndrome(int ch) {
    return static_cast<uint8_t>(
        (static_cast<uint32_t>(sim_->ecc_last_syndrome) >> (ch * 8)) & 0xffu);
  }

  const std::vector<MemRsp>& responses() const { return responses_; }
  const std::vector<ExtReq>& ext_reqs() const { return ext_reqs_; }
  uint32_t geom_window_base() { return sim_->geom_window_base; }
  uint32_t geom_window_size() { return sim_->geom_window_size; }
  void set_ext_req_ready(bool ready) { drive_ext_req_ready_ = ready; }
  void set_fault_channel_tag_mismatch(bool on) { drive_fault_channel_tag_ = on; }

  bool offer_request(int port, bool write, uint32_t addr, const Block& data,
                     uint64_t byteen, uint8_t tag) {
    drive_req_valid_[port] = true;
    drive_req_rw_[port] = write;
    drive_req_addr_[port] = addr;
    drive_req_data_[port] = data;
    drive_req_byteen_[port] = byteen;
    drive_req_tag_[port] = tag;
    TickResult r = tick();
    drive_req_valid_[port] = false;
    return r.req_ready[port];
  }

  TickResult tick() {
    apply_model_inputs();
    apply_drive();
    sim_->eval();

    if ((sim_->e0_req_valid != 0) && (sim_->e0_req_ready != 0)) {
      ext_reqs_.push_back(ExtReq{0, sim_->e0_req_rw != 0,
                                 static_cast<uint32_t>(sim_->e0_req_addr),
                                 static_cast<uint8_t>(sim_->e0_req_tag), cycle_});
    }

    TickResult r;
    r.req_ready[0] = (sim_->p0_req_ready != 0);
    r.req_ready[1] = (sim_->p1_req_ready != 0);
    r.rsp_valid[0] = (sim_->p0_rsp_valid != 0);
    r.rsp_valid[1] = (sim_->p1_rsp_valid != 0);
    r.enabled = enabled();

    for (int port = 0; port < 2; ++port) {
      if (r.rsp_valid[port] && drive_rsp_ready_[port]) {
        const Block data = (port == 0)
            ? port_to_block_at(sim_->p0_rsp_data, 0)
            : port_to_block_at(sim_->p1_rsp_data, 0);
        const uint8_t tag = (port == 0)
            ? static_cast<uint8_t>(sim_->p0_rsp_tag)
            : static_cast<uint8_t>(sim_->p1_rsp_tag);
        responses_.push_back(MemRsp{port, data, tag, cycle_});
      }
    }

    std::array<PhySample, 4> samples;
    for (int ch = 0; ch < 4; ++ch) {
      PhySample& sample = samples[ch];
      sample.train_req = ((static_cast<uint32_t>(sim_->phy_train_req) >> ch) & 1u) != 0;
      sample.cmd_valid = ((static_cast<uint32_t>(sim_->phy_cmd_valid) >> ch) & 1u) != 0;
      sample.cmd_ready = ((static_cast<uint32_t>(sim_->phy_cmd_ready) >> ch) & 1u) != 0;
      sample.cmd_type = static_cast<uint8_t>(
          (static_cast<uint32_t>(sim_->phy_cmd_type) >> (ch * 3)) & 0x7u);
      sample.cmd_bank = static_cast<uint8_t>(
          (static_cast<uint32_t>(sim_->phy_cmd_bank) >> (ch * BANK_BITS))
          & ((1u << BANK_BITS) - 1u));
      sample.cmd_row = static_cast<uint16_t>(
          (port_to_u64_at(sim_->phy_cmd_row, 0) >> (ch * ROW_BITS))
          & ((uint64_t(1) << ROW_BITS) - 1u));
      sample.cmd_col = static_cast<uint8_t>(
          (static_cast<uint32_t>(sim_->phy_cmd_col) >> (ch * COL_BITS))
          & ((1u << COL_BITS) - 1u));
      sample.wr_valid = ((static_cast<uint32_t>(sim_->phy_wr_valid) >> ch) & 1u) != 0;
      sample.wr_ready = ((static_cast<uint32_t>(sim_->phy_wr_ready) >> ch) & 1u) != 0;
      sample.wr_data = port_to_block_at(sim_->phy_wr_data, ch * 16);
      sample.wr_be = port_to_u64_at(sim_->phy_wr_be, ch * 2);
      sample.rd_ready = ((static_cast<uint32_t>(sim_->phy_rd_ready) >> ch) & 1u) != 0;
    }

    ticks_ = sim_.step(ticks_, 2);
    for (int ch = 0; ch < 4; ++ch) {
      models_[ch].step(samples[ch]);
    }
    r.dcr_rsp_valid = (sim_->dcr_rsp_valid != 0);
    r.dcr_rsp_data = static_cast<uint32_t>(sim_->dcr_rsp_data);
    ++cycle_;
    return r;
  }

  void startup() {
    for (int i = 0; i < 2000; ++i) {
      if (tick().enabled == 0xfu) {
        return;
      }
    }
    fail("four-channel controller did not become ready");
  }

  void submit(int port, bool write, uint32_t addr, const Block& data,
              uint64_t byteen, uint8_t tag) {
    drive_req_valid_[port] = true;
    drive_req_rw_[port] = write;
    drive_req_addr_[port] = addr;
    drive_req_data_[port] = data;
    drive_req_byteen_[port] = byteen;
    drive_req_tag_[port] = tag;
    bool accepted = false;
    for (int i = 0; i < 3000 && !accepted; ++i) {
      accepted = tick().req_ready[port];
    }
    drive_req_valid_[port] = false;
    if (!accepted) {
      fail("upstream request was not accepted");
    }
  }

  void submit_write(int port, uint32_t addr, const Block& data, uint8_t tag) {
    submit(port, true, addr, data, ALL_BE, tag);
  }

  void submit_read(int port, uint32_t addr, uint8_t tag) {
    Block zero{};
    submit(port, false, addr, zero, 0, tag);
  }

  MemRsp wait_response(int port, uint8_t tag, size_t from, const char* what) {
    for (int i = 0; i < 8000; ++i) {
      for (size_t j = from; j < responses_.size(); ++j) {
        if (responses_[j].port == port && responses_[j].tag == tag) {
          return responses_[j];
        }
      }
      tick();
    }
    fail(what);
  }

  MemRsp read_sync(int port, uint32_t addr, uint8_t tag, const char* what) {
    const size_t base = responses_.size();
    submit_read(port, addr, tag);
    return wait_response(port, tag, base, what);
  }

  void set_ecc_inject(int ch, bool valid, int word, int lane, bool is_double) {
    ecc_inject_valid_[ch] = valid;
    ecc_inject_word_[ch] = static_cast<uint8_t>(word & 7);
    ecc_inject_lane_[ch] = static_cast<uint8_t>(lane & 0x7f);
    ecc_inject_double_[ch] = is_double;
  }

  void dcr_write(uint32_t addr, uint32_t data) {
    drive_dcr_valid_ = true;
    drive_dcr_rw_ = true;
    drive_dcr_addr_ = addr;
    drive_dcr_data_ = data;
    tick();
    drive_dcr_valid_ = false;
    tick();
  }

  uint32_t dcr_read(uint32_t addr) {
    drive_dcr_valid_ = true;
    drive_dcr_rw_ = false;
    drive_dcr_addr_ = addr;
    drive_dcr_data_ = 0;
    TickResult r = tick();
    drive_dcr_valid_ = false;
    for (int i = 0; i < 16 && !r.dcr_rsp_valid; ++i) {
      r = tick();
    }
    check(r.dcr_rsp_valid, "DRAM status DCR read returned no response");
    tick();
    return r.dcr_rsp_data;
  }

  void pulse_ecc_clear(int ch) {
    dcr_write(VX_DCR_DRAM_STATE_BEGIN
                  + ch * VX_DCR_DRAM_CH_STRIDE
                  + VX_DCR_DRAM_CLEAR_OFF,
              1);
  }

private:
  void drive_defaults() {
    for (int p = 0; p < 2; ++p) {
      drive_req_valid_[p] = false;
      drive_req_rw_[p] = false;
      drive_req_addr_[p] = 0;
      drive_req_data_[p] = {};
      drive_req_byteen_[p] = 0;
      drive_req_tag_[p] = 0;
      drive_rsp_ready_[p] = true;
    }
    for (int ch = 0; ch < 4; ++ch) {
      ecc_inject_valid_[ch] = false;
      ecc_inject_word_[ch] = 0;
      ecc_inject_lane_[ch] = 0;
      ecc_inject_double_[ch] = false;
    }
    drive_dcr_valid_ = false;
    drive_dcr_rw_ = false;
    drive_dcr_addr_ = 0;
    drive_dcr_data_ = 0;
  }

  void apply_model_inputs() {
    uint32_t train_done_bits = 0;
    uint32_t cmd_ready_bits = 0;
    uint32_t wr_ready_bits = 0;
    uint32_t rd_valid_bits = 0;
    for (int ch = 0; ch < 4; ++ch) {
      if (models_[ch].phy_train_done()) {
        train_done_bits |= (1u << ch);
      }
      if (models_[ch].cmd_ready()) {
        cmd_ready_bits |= (1u << ch);
      }
      if (models_[ch].wr_ready()) {
        wr_ready_bits |= (1u << ch);
      }
      if (models_[ch].rd_valid()) {
        rd_valid_bits |= (1u << ch);
      }
      block_to_port_at(sim_->phy_rd_data, ch * 16, models_[ch].rd_data());
    }
    sim_->phy_train_done = train_done_bits;
    sim_->phy_cmd_ready = cmd_ready_bits;
    sim_->phy_wr_ready = wr_ready_bits;
    sim_->phy_rd_valid = rd_valid_bits;
  }

  void apply_drive() {
    sim_->fault_channel_tag_mismatch = drive_fault_channel_tag_ ? 1 : 0;
    sim_->e0_req_ready = drive_ext_req_ready_ ? 1 : 0;
    sim_->e0_rsp_valid = 0;
    block_to_port_at(sim_->e0_rsp_data, 0, Block{});
    u32_to_port_at(sim_->e0_rsp_tag, 0, 0);

    sim_->p0_req_valid = drive_req_valid_[0] ? 1 : 0;
    sim_->p0_req_rw = drive_req_rw_[0] ? 1 : 0;
    u32_to_port_at(sim_->p0_req_addr, 0, drive_req_addr_[0]);
    block_to_port_at(sim_->p0_req_data, 0, drive_req_data_[0]);
    u64_to_port_at(sim_->p0_req_byteen, 0, drive_req_byteen_[0]);
    u32_to_port_at(sim_->p0_req_tag, 0, drive_req_tag_[0]);
    sim_->p0_req_attr = 0;
    sim_->p0_rsp_ready = drive_rsp_ready_[0] ? 1 : 0;

    sim_->p1_req_valid = drive_req_valid_[1] ? 1 : 0;
    sim_->p1_req_rw = drive_req_rw_[1] ? 1 : 0;
    u32_to_port_at(sim_->p1_req_addr, 0, drive_req_addr_[1]);
    block_to_port_at(sim_->p1_req_data, 0, drive_req_data_[1]);
    u64_to_port_at(sim_->p1_req_byteen, 0, drive_req_byteen_[1]);
    u32_to_port_at(sim_->p1_req_tag, 0, drive_req_tag_[1]);
    sim_->p1_req_attr = 0;
    sim_->p1_rsp_ready = drive_rsp_ready_[1] ? 1 : 0;

    uint32_t inject_valid = 0;
    uint32_t inject_word = 0;
    uint32_t inject_lane = 0;
    uint32_t inject_double = 0;
    for (int ch = 0; ch < 4; ++ch) {
      if (ecc_inject_valid_[ch]) {
        inject_valid |= (1u << ch);
      }
      inject_word |= static_cast<uint32_t>(ecc_inject_word_[ch]) << (ch * 3);
      inject_lane |= static_cast<uint32_t>(ecc_inject_lane_[ch]) << (ch * 7);
      if (ecc_inject_double_[ch]) {
        inject_double |= (1u << ch);
      }
    }
    sim_->ecc_inject_valid = inject_valid;
    sim_->ecc_inject_word = inject_word;
    sim_->ecc_inject_lane = inject_lane;
    sim_->ecc_inject_double = inject_double;

    sim_->dcr_req_valid = drive_dcr_valid_ ? 1 : 0;
    sim_->dcr_req_rw = drive_dcr_rw_ ? 1 : 0;
    sim_->dcr_req_addr = drive_dcr_addr_;
    sim_->dcr_req_data = drive_dcr_data_;
  }

  vl_simulator<Device> sim_;
  uint64_t ticks_;
  uint64_t cycle_;
  std::array<AttachModel, 4> models_;
  std::vector<MemRsp> responses_;
  std::vector<ExtReq> ext_reqs_;
  bool drive_ext_req_ready_ = true;
  bool drive_fault_channel_tag_ = false;

  bool drive_req_valid_[2] = {};
  bool drive_req_rw_[2] = {};
  uint32_t drive_req_addr_[2] = {};
  Block drive_req_data_[2] = {};
  uint64_t drive_req_byteen_[2] = {};
  uint8_t drive_req_tag_[2] = {};
  bool drive_rsp_ready_[2] = {};

  bool ecc_inject_valid_[4] = {};
  uint8_t ecc_inject_word_[4] = {};
  uint8_t ecc_inject_lane_[4] = {};
  bool ecc_inject_double_[4] = {};
  bool drive_dcr_valid_ = false;
  bool drive_dcr_rw_ = false;
  uint32_t drive_dcr_addr_ = 0;
  uint32_t drive_dcr_data_ = 0;
};

uint32_t channel_addr(int channel, uint32_t bank, uint32_t row, uint32_t col) {
  check(col < DATA_COLS, "channel address column is outside the data columns");
  const uint32_t local_block =
      (row << (DATA_COL_BITS + BANK_BITS))
      | (bank << DATA_COL_BITS)
      | col;
  check(channel < 4, "channel address selects an invalid channel");
  const uint32_t block_index = (local_block << 2) | static_cast<uint32_t>(channel);
  return WINDOW_BASE_BLK + block_index;
}

void case_four_channel_decode() {
  Harness h;
  h.startup();
  check(h.geom_window_base() == WINDOW_BASE
        && h.geom_window_size() == WINDOW_BLOCKS * BLOCK_BYTES,
        "four-channel DRAM window does not match the configured base and channel count");

  const uint32_t first_base = WINDOW_BASE_BLK;
  const uint32_t last_base = WINDOW_BASE_BLK + WINDOW_BLOCKS - 4;
  check(last_base + 3 == WINDOW_BASE_BLK + WINDOW_BLOCKS - 1,
        "four-channel boundary block indices are wrong");
  std::array<Block, 4> first_data;
  std::array<Block, 4> last_data;
  for (int ch = 0; ch < 4; ++ch) {
    first_data[ch] = pattern_block(static_cast<uint8_t>(0x31 + ch * 0x11));
    last_data[ch] = pattern_block(static_cast<uint8_t>(0x61 + ch * 0x11));
    const int port = ch & 1;
    h.submit_write(port, first_base + ch, first_data[ch],
                   static_cast<uint8_t>(0x10 + ch));
    h.submit_write(port, last_base + ch, last_data[ch],
                   static_cast<uint8_t>(0x20 + ch));
  }
  for (int ch = 0; ch < 4; ++ch) {
    const int port = (ch & 1) ^ 1;
    const MemRsp first = h.read_sync(
        port, first_base + ch, static_cast<uint8_t>(0x40 + ch),
        "first four-channel block read timeout");
    const MemRsp last = h.read_sync(
        port, last_base + ch, static_cast<uint8_t>(0x50 + ch),
        "last four-channel block read timeout");
    check(block_eq(first.data, first_data[ch])
          && block_eq(last.data, last_data[ch]),
          "four-channel block decode aliased or used the wrong channel");
  }

  h.set_ext_req_ready(true);
  const size_t ext_before = h.ext_reqs().size();
  const Block ext_data = pattern_block(0x75);
  check(h.offer_request(0, true, WINDOW_BASE_BLK - 1, ext_data, ALL_BE, 0x71),
        "request below the four-channel window was not forwarded to ext_if");
  check(h.offer_request(0, false, WINDOW_BASE_BLK + WINDOW_BLOCKS, ext_data, 0, 0x72),
        "request above the four-channel window was not forwarded to ext_if");
  check(h.ext_reqs().size() == ext_before + 2,
        "outside-window requests did not reach ext_if unchanged");
  check(h.ext_reqs()[ext_before].port == 0
        && h.ext_reqs()[ext_before].rw
        && h.ext_reqs()[ext_before].addr == WINDOW_BASE_BLK - 1
        && h.ext_reqs()[ext_before].tag == 0x71,
        "below-window external request fields changed");
  check(h.ext_reqs()[ext_before + 1].port == 0
        && !h.ext_reqs()[ext_before + 1].rw
        && h.ext_reqs()[ext_before + 1].addr == WINDOW_BASE_BLK + WINDOW_BLOCKS
        && h.ext_reqs()[ext_before + 1].tag == 0x72,
        "above-window external request fields changed");

  std::printf("four-channel decode boundaries: ok (window=%u bytes, first and last block of each channel)\n",
              h.geom_window_size());
}

void check_clean_channel(Harness& h, int ch, const char* what) {
  check(h.ecc_corrected_count(ch) == 0
        && h.ecc_uncorrected_count(ch) == 0
        && !h.ecc_fault_sticky(ch)
        && !h.ecc_fault_uncorrected(ch)
        && h.ecc_last_syndrome(ch) == 0,
        what);
}

void case_per_channel_ecc_isolation() {
  Harness h;
  h.startup();
  check(h.enabled() == 0xfu, "all four DRAM channels were not enabled");
  for (int ch = 0; ch < 4; ++ch) {
    check_clean_channel(h, ch, "channel ECC status was not clean after reset");
  }

  std::array<uint32_t, 4> addr;
  std::array<Block, 4> data;
  for (int ch = 0; ch < 4; ++ch) {
    addr[ch] = channel_addr(ch, ch, 0, ch);
    data[ch] = pattern_block(static_cast<uint8_t>(0x11 + ch * 0x10));
    h.submit_write(ch & 1, addr[ch], data[ch],
                   static_cast<uint8_t>(0x10 + ch));
  }
  for (int ch = 0; ch < 4; ++ch) {
    const MemRsp r = h.read_sync(
        (ch & 1) ^ 1, addr[ch], static_cast<uint8_t>(0x20 + ch),
        "channel clean read timeout");
    check(block_eq(r.data, data[ch]), "channel clean data mismatch");
    check_clean_channel(h, ch, "channel clean read reported ECC fault");
  }

  // Inject a single-bit error only on channel 0.
  h.set_ecc_inject(0, true, 3, 17, false);
  MemRsp r = h.read_sync(0, addr[0], 0x30, "channel 0 single-bit read timeout");
  h.set_ecc_inject(0, false, 0, 0, false);
  check(block_eq(r.data, data[0]), "channel 0 single-bit error was not corrected");
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0,
        "channel 0 single-bit counter wrong");
  check(h.ecc_fault_sticky(0) && !h.ecc_fault_uncorrected(0)
        && h.ecc_last_syndrome(0) != 0,
        "channel 0 single-bit fault status wrong");
  const uint8_t syndrome_ch0 = h.ecc_last_syndrome(0);
  for (int ch = 1; ch < 4; ++ch) {
    check_clean_channel(h, ch, "another channel changed after channel 0 error");
  }

  // Inject a double-bit error only on channel 1.
  h.set_ecc_inject(1, true, 5, 10, true);
  h.read_sync(1, addr[1], 0x31, "channel 1 double-bit read timeout");
  h.set_ecc_inject(1, false, 0, 0, false);
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0
        && h.ecc_fault_sticky(0) && !h.ecc_fault_uncorrected(0)
        && h.ecc_last_syndrome(0) == syndrome_ch0,
        "channel 0 ECC status changed after channel 1 error");
  check(h.ecc_corrected_count(1) == 0 && h.ecc_uncorrected_count(1) == 1,
        "channel 1 double-bit counter wrong");
  check(h.ecc_fault_sticky(1) && h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) != 0,
        "channel 1 double-bit fault status wrong");
  const uint8_t syndrome_ch1 = h.ecc_last_syndrome(1);
  for (int ch = 2; ch < 4; ++ch) {
    check_clean_channel(h, ch, "another channel changed after channel 1 error");
  }

  // Inject a single-bit error only on channel 2.
  h.set_ecc_inject(2, true, 1, 10, false);
  r = h.read_sync(0, addr[2], 0x32, "channel 2 single-bit read timeout");
  h.set_ecc_inject(2, false, 0, 0, false);
  check(block_eq(r.data, data[2]), "channel 2 single-bit error was not corrected");
  check(h.ecc_corrected_count(2) == 1 && h.ecc_uncorrected_count(2) == 0,
        "channel 2 single-bit counter wrong");
  check(h.ecc_fault_sticky(2) && !h.ecc_fault_uncorrected(2)
        && h.ecc_last_syndrome(2) != 0,
        "channel 2 single-bit fault status wrong");
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0
        && h.ecc_last_syndrome(0) == syndrome_ch0,
        "channel 0 ECC status changed after channel 2 error");
  check(h.ecc_corrected_count(1) == 0 && h.ecc_uncorrected_count(1) == 1
        && h.ecc_fault_sticky(1) && h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) == syndrome_ch1,
        "channel 1 ECC status changed after channel 2 error");
  check_clean_channel(h, 3, "channel 3 ECC status changed after channel 2 error");
  const uint8_t syndrome_ch2 = h.ecc_last_syndrome(2);

  // Inject a double-bit error only on channel 3.
  h.set_ecc_inject(3, true, 6, 20, true);
  h.read_sync(1, addr[3], 0x33, "channel 3 double-bit read timeout");
  h.set_ecc_inject(3, false, 0, 0, false);
  check(h.ecc_corrected_count(3) == 0 && h.ecc_uncorrected_count(3) == 1,
        "channel 3 double-bit counter wrong");
  check(h.ecc_fault_sticky(3) && h.ecc_fault_uncorrected(3)
        && h.ecc_last_syndrome(3) != 0,
        "channel 3 double-bit fault status wrong");
  check(h.ecc_corrected_count(2) == 1 && h.ecc_uncorrected_count(2) == 0
        && h.ecc_fault_sticky(2) && !h.ecc_fault_uncorrected(2)
        && h.ecc_last_syndrome(2) == syndrome_ch2,
        "channel 2 ECC status changed after channel 3 error");
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0,
        "channel 0 ECC status changed after channel 3 error");
  check(h.ecc_corrected_count(1) == 0 && h.ecc_uncorrected_count(1) == 1,
        "channel 1 ECC status changed after channel 3 error");
  const uint8_t syndrome_ch3 = h.ecc_last_syndrome(3);

  // Clear each channel in turn; only that channel's fault state clears.
  h.pulse_ecc_clear(0);
  check(!h.ecc_fault_sticky(0) && !h.ecc_fault_uncorrected(0)
        && h.ecc_last_syndrome(0) == 0,
        "channel 0 fault clear failed");
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0,
        "channel 0 counters changed on fault clear");
  check(h.ecc_fault_sticky(1) && h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) == syndrome_ch1,
        "channel 1 fault state changed on channel 0 clear");
  h.pulse_ecc_clear(1);
  check(!h.ecc_fault_sticky(1) && !h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) == 0,
        "channel 1 fault clear failed");
  check(h.ecc_corrected_count(1) == 0 && h.ecc_uncorrected_count(1) == 1,
        "channel 1 counters changed on fault clear");
  check(h.ecc_fault_sticky(2) && !h.ecc_fault_uncorrected(2)
        && h.ecc_last_syndrome(2) == syndrome_ch2,
        "channel 2 fault state changed on channel 1 clear");
  h.pulse_ecc_clear(2);
  check(!h.ecc_fault_sticky(2) && !h.ecc_fault_uncorrected(2)
        && h.ecc_last_syndrome(2) == 0,
        "channel 2 fault clear failed");
  check(h.ecc_corrected_count(2) == 1 && h.ecc_uncorrected_count(2) == 0,
        "channel 2 counters changed on fault clear");
  check(h.ecc_fault_sticky(3) && h.ecc_fault_uncorrected(3)
        && h.ecc_last_syndrome(3) == syndrome_ch3,
        "channel 3 fault state changed on channel 2 clear");
  h.pulse_ecc_clear(3);
  check(!h.ecc_fault_sticky(3) && !h.ecc_fault_uncorrected(3)
        && h.ecc_last_syndrome(3) == 0,
        "channel 3 fault clear failed");
  check(h.ecc_corrected_count(3) == 0 && h.ecc_uncorrected_count(3) == 1,
        "channel 3 counters changed on fault clear");

  // Mixed case: single-bit errors on all four channels at different words/lanes.
  for (int ch = 0; ch < 4; ++ch) {
    h.set_ecc_inject(ch, true, ch + 2, 10 + ch * 7, false);
  }
  for (int ch = 0; ch < 4; ++ch) {
    r = h.read_sync(ch & 1, addr[ch], static_cast<uint8_t>(0x40 + ch),
                    "mixed channel read timeout");
    check(block_eq(r.data, data[ch]), "mixed channel correction failed");
  }
  for (int ch = 0; ch < 4; ++ch) {
    h.set_ecc_inject(ch, false, 0, 0, false);
  }
  check(h.ecc_corrected_count(0) == 2 && h.ecc_uncorrected_count(0) == 0,
        "mixed channel 0 counter wrong");
  check(h.ecc_corrected_count(1) == 1 && h.ecc_uncorrected_count(1) == 1,
        "mixed channel 1 counter wrong");
  check(h.ecc_corrected_count(2) == 2 && h.ecc_uncorrected_count(2) == 0,
        "mixed channel 2 counter wrong");
  check(h.ecc_corrected_count(3) == 1 && h.ecc_uncorrected_count(3) == 1,
        "mixed channel 3 counter wrong");
  for (int ch = 0; ch < 4; ++ch) {
    check(h.ecc_fault_sticky(ch) && !h.ecc_fault_uncorrected(ch)
          && h.ecc_last_syndrome(ch) != 0,
          "mixed channel fault status wrong");
  }
  for (int a = 0; a < 4; ++a) {
    for (int b = a + 1; b < 4; ++b) {
      check(h.ecc_last_syndrome(a) != h.ecc_last_syndrome(b),
            "mixed channel syndrome was not independent");
    }
  }

  std::printf("four-channel ECC isolation: ok (corr=%u/%u/%u/%u, syndromes=0x%02x/0x%02x/0x%02x/0x%02x)\n",
              h.ecc_corrected_count(0), h.ecc_corrected_count(1),
              h.ecc_corrected_count(2), h.ecc_corrected_count(3),
              h.ecc_last_syndrome(0), h.ecc_last_syndrome(1),
              h.ecc_last_syndrome(2), h.ecc_last_syndrome(3));
}

uint32_t dcr_dram_reg(int ch, uint32_t off) {
  return VX_DCR_DRAM_STATE_BEGIN
         + static_cast<uint32_t>(ch) * VX_DCR_DRAM_CH_STRIDE
         + off;
}

void case_dcr_ecc_status() {
  Harness h;
  h.startup();

  const uint32_t addr0 = channel_addr(0, 0, 0, 0);
  const uint32_t addr2 = channel_addr(2, 0, 0, 2);
  const Block data0 = pattern_block(0x91);
  const Block data2 = pattern_block(0xa3);
  h.submit_write(0, addr0, data0, 0x11);
  h.submit_write(0, addr2, data2, 0x12);

  h.set_ecc_inject(0, true, 2, 13, false);
  MemRsp r = h.read_sync(0, addr0, 0x21, "DCR status channel 0 read timeout");
  h.set_ecc_inject(0, false, 0, 0, false);
  check(block_eq(r.data, data0), "DCR status channel 0 correction failed");

  h.set_ecc_inject(2, true, 4, 19, true);
  h.read_sync(0, addr2, 0x22, "DCR status channel 2 read timeout");
  h.set_ecc_inject(2, false, 0, 0, false);

  for (int ch = 0; ch < 4; ++ch) {
    const uint32_t corr = h.dcr_read(
        dcr_dram_reg(ch, VX_DCR_DRAM_CORRECTED_OFF));
    const uint32_t uncorr = h.dcr_read(
        dcr_dram_reg(ch, VX_DCR_DRAM_UNCORRECTED_OFF));
    if (ch == 0) {
      check(corr == 1 && uncorr == 0, "DCR channel 0 counters wrong");
    } else if (ch == 2) {
      check(corr == 0 && uncorr == 1, "DCR channel 2 counters wrong");
    } else {
      check(corr == 0 && uncorr == 0, "DCR clean channel counters wrong");
    }
  }

  const uint32_t fault0 = h.dcr_read(
      dcr_dram_reg(0, VX_DCR_DRAM_FAULT_OFF));
  check((fault0 & 1u) != 0 && (fault0 & 2u) == 0,
        "DCR channel 0 single-bit fault flags wrong");
  check(((fault0 >> 8) & 0xffu) == h.ecc_last_syndrome(0),
        "DCR channel 0 syndrome mismatch");
  const uint32_t fault2 = h.dcr_read(
      dcr_dram_reg(2, VX_DCR_DRAM_FAULT_OFF));
  check((fault2 & 3u) == 3u, "DCR channel 2 double-bit fault flags wrong");
  check(((fault2 >> 8) & 0xffu) == h.ecc_last_syndrome(2),
        "DCR channel 2 syndrome mismatch");
  check(h.dcr_read(dcr_dram_reg(1, VX_DCR_DRAM_FAULT_OFF)) == 0
        && h.dcr_read(dcr_dram_reg(3, VX_DCR_DRAM_FAULT_OFF)) == 0,
        "DCR clean channel fault flags wrong");
  check(h.dcr_read(dcr_dram_reg(0, VX_DCR_DRAM_CLEAR_OFF)) == 0,
        "DCR clear register read was not zero");

  h.dcr_write(dcr_dram_reg(0, VX_DCR_DRAM_CLEAR_OFF), 0);
  check(h.dcr_read(dcr_dram_reg(0, VX_DCR_DRAM_FAULT_OFF)) == fault0,
        "DCR clear write of zero changed channel 0 fault state");

  h.dcr_write(dcr_dram_reg(0, VX_DCR_DRAM_CLEAR_OFF), 1);
  check(h.dcr_read(dcr_dram_reg(0, VX_DCR_DRAM_FAULT_OFF)) == 0,
        "DCR channel 0 clear did not clear fault state");
  check(h.dcr_read(dcr_dram_reg(0, VX_DCR_DRAM_CORRECTED_OFF)) == 1
        && h.dcr_read(dcr_dram_reg(0, VX_DCR_DRAM_UNCORRECTED_OFF)) == 0,
        "DCR channel 0 clear changed counters");
  check(h.dcr_read(dcr_dram_reg(2, VX_DCR_DRAM_FAULT_OFF)) == fault2,
        "DCR channel 0 clear changed channel 2 fault state");

  h.dcr_write(dcr_dram_reg(2, VX_DCR_DRAM_CLEAR_OFF), 1);
  check(h.dcr_read(dcr_dram_reg(2, VX_DCR_DRAM_FAULT_OFF)) == 0,
        "DCR channel 2 clear did not clear fault state");
  check(h.dcr_read(dcr_dram_reg(2, VX_DCR_DRAM_UNCORRECTED_OFF)) == 1,
        "DCR channel 2 clear changed counters");

  std::printf("four-channel DCR ECC status: ok (ch0=1/0 ch2=0/1, per-channel clear)\n");
}

void case_channel_tag_mismatch_fails() {
  std::array<bool, 4> raised{};
  Verilated::threadContextp()->fatalOnError(false);
  for (int ch = 0; ch < 4; ++ch) {
    Verilated::threadContextp()->gotError(false);
    Verilated::threadContextp()->gotFinish(false);
    Harness h;
    h.startup();
    h.set_fault_channel_tag_mismatch(true);
    h.submit_read(ch & 1, channel_addr(ch, 0, 0, ch),
                  static_cast<uint8_t>(0x70 + ch));
    for (int i = 0; i < 3000 && !raised[ch]; ++i) {
      h.tick();
      raised[ch] = Verilated::threadContextp()->gotError();
    }
    h.set_fault_channel_tag_mismatch(false);
    Verilated::threadContextp()->gotError(false);
    Verilated::threadContextp()->gotFinish(false);
  }
  Verilated::threadContextp()->fatalOnError(true);
  for (int ch = 0; ch < 4; ++ch) {
    check(raised[ch], "channel-tag mismatch did not raise a simulation error");
  }
  std::printf("four-channel channel-tag mismatch fails simulation: ok (channels=0,1,2,3)\n");
}

}  // namespace

int main() {
  case_four_channel_decode();
  case_per_channel_ecc_isolation();
  case_dcr_ecc_status();
  case_channel_tag_mismatch_fails();
  std::printf("PASSED!\n");
  return 0;
}
