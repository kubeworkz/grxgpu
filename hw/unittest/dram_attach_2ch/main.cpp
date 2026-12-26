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

// Focused two-channel ECC isolation check for VX_dram_attach. Errors are
// injected on one channel and on both channels at different words; each
// channel must keep independent counters, sticky flags, uncorrected status,
// last syndrome and clear control.

#include "vl_simulator.h"
#include "VVX_dram_attach_2ch_top.h"
#include "VX_config.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <deque>
#include <unordered_map>
#include <vector>

namespace {

using Device = VVX_dram_attach_2ch_top;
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
constexpr uint32_t WINDOW_BLOCKS = uint32_t(1) << (ADDR_WIDTH + 1);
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

    std::array<PhySample, 2> samples;
    for (int ch = 0; ch < 2; ++ch) {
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
          (static_cast<uint32_t>(sim_->phy_cmd_row) >> (ch * ROW_BITS))
          & ((1u << ROW_BITS) - 1u));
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
    for (int ch = 0; ch < 2; ++ch) {
      models_[ch].step(samples[ch]);
    }
    ++cycle_;
    return r;
  }

  void startup() {
    for (int i = 0; i < 2000; ++i) {
      if (tick().enabled == 0x3u) {
        return;
      }
    }
    fail("two-channel controller did not become ready");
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

  void pulse_ecc_clear(int ch) {
    ecc_clear_[ch] = true;
    tick();
    ecc_clear_[ch] = false;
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
    for (int ch = 0; ch < 2; ++ch) {
      ecc_inject_valid_[ch] = false;
      ecc_inject_word_[ch] = 0;
      ecc_inject_lane_[ch] = 0;
      ecc_inject_double_[ch] = false;
      ecc_clear_[ch] = false;
    }
  }

  void apply_model_inputs() {
    uint32_t train_done_bits = 0;
    uint32_t cmd_ready_bits = 0;
    uint32_t wr_ready_bits = 0;
    uint32_t rd_valid_bits = 0;
    for (int ch = 0; ch < 2; ++ch) {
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
    uint32_t clear_bits = 0;
    for (int ch = 0; ch < 2; ++ch) {
      if (ecc_inject_valid_[ch]) {
        inject_valid |= (1u << ch);
      }
      inject_word |= static_cast<uint32_t>(ecc_inject_word_[ch]) << (ch * 3);
      inject_lane |= static_cast<uint32_t>(ecc_inject_lane_[ch]) << (ch * 7);
      if (ecc_inject_double_[ch]) {
        inject_double |= (1u << ch);
      }
      if (ecc_clear_[ch]) {
        clear_bits |= (1u << ch);
      }
    }
    sim_->ecc_inject_valid = inject_valid;
    sim_->ecc_inject_word = inject_word;
    sim_->ecc_inject_lane = inject_lane;
    sim_->ecc_inject_double = inject_double;
    sim_->ecc_fault_clear = clear_bits;
  }

  vl_simulator<Device> sim_;
  uint64_t ticks_;
  uint64_t cycle_;
  std::array<AttachModel, 2> models_;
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

  bool ecc_inject_valid_[2] = {};
  uint8_t ecc_inject_word_[2] = {};
  uint8_t ecc_inject_lane_[2] = {};
  bool ecc_inject_double_[2] = {};
  bool ecc_clear_[2] = {};
};

uint32_t channel_addr(int channel, uint32_t bank, uint32_t row, uint32_t col) {
  check(col < DATA_COLS, "channel address column is outside the data columns");
  const uint32_t local_block =
      (row << (DATA_COL_BITS + BANK_BITS))
      | (bank << DATA_COL_BITS)
      | col;
  const uint32_t block_index = (local_block << 1) | static_cast<uint32_t>(channel);
  constexpr uint32_t WINDOW_BASE_BLK = WINDOW_BASE >> 6;
  return WINDOW_BASE_BLK + block_index;
}

void case_two_channel_decode() {
  Harness h;
  h.startup();
  check(h.geom_window_base() == WINDOW_BASE
        && h.geom_window_size() == WINDOW_BLOCKS * BLOCK_BYTES,
        "two-channel DRAM window does not match the configured base and channel count");

  const uint32_t first_ch0 = WINDOW_BASE_BLK;
  const uint32_t first_ch1 = WINDOW_BASE_BLK + 1;
  const uint32_t last_ch0 = WINDOW_BASE_BLK + WINDOW_BLOCKS - 2;
  const uint32_t last_ch1 = WINDOW_BASE_BLK + WINDOW_BLOCKS - 1;
  const Block d_first_ch0 = pattern_block(0x31);
  const Block d_first_ch1 = pattern_block(0x42);
  const Block d_last_ch0 = pattern_block(0x53);
  const Block d_last_ch1 = pattern_block(0x64);
  h.submit_write(0, first_ch0, d_first_ch0, 0x30);
  h.submit_write(1, first_ch1, d_first_ch1, 0x40);
  h.submit_write(0, last_ch0, d_last_ch0, 0x50);
  h.submit_write(1, last_ch1, d_last_ch1, 0x60);
  MemRsp r_first_ch0 = h.read_sync(1, first_ch0, 0x31, "first channel 0 block read timeout");
  MemRsp r_first_ch1 = h.read_sync(0, first_ch1, 0x41, "first channel 1 block read timeout");
  MemRsp r_last_ch0 = h.read_sync(1, last_ch0, 0x51, "last channel 0 block read timeout");
  MemRsp r_last_ch1 = h.read_sync(0, last_ch1, 0x61, "last channel 1 block read timeout");
  check(block_eq(r_first_ch0.data, d_first_ch0)
        && block_eq(r_first_ch1.data, d_first_ch1)
        && block_eq(r_last_ch0.data, d_last_ch0)
        && block_eq(r_last_ch1.data, d_last_ch1),
        "two-channel block decode aliased or used the wrong channel");

  h.set_ext_req_ready(true);
  const size_t ext_before = h.ext_reqs().size();
  const Block ext_data = pattern_block(0x75);
  check(h.offer_request(0, true, WINDOW_BASE_BLK - 1, ext_data, ALL_BE, 0x71),
        "request below the two-channel window was not forwarded to ext_if");
  check(h.offer_request(0, false, WINDOW_BASE_BLK + WINDOW_BLOCKS, ext_data, 0, 0x72),
        "request above the two-channel window was not forwarded to ext_if");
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

  std::printf("two-channel decode boundaries: ok (window=%u bytes, first ch0/ch1 and last ch0/ch1)\n",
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
  check(h.enabled() == 0x3u, "both DRAM channels were not enabled");
  check_clean_channel(h, 0, "channel 0 ECC status was not clean after reset");
  check_clean_channel(h, 1, "channel 1 ECC status was not clean after reset");

  const uint32_t addr0 = channel_addr(0, 0, 0, 0);
  const uint32_t addr1 = channel_addr(1, 1, 0, 3);
  const Block data0 = pattern_block(0x11);
  const Block data1 = pattern_block(0x22);
  h.submit_write(0, addr0, data0, 0x10);
  h.submit_write(1, addr1, data1, 0x20);
  MemRsp r0 = h.read_sync(0, addr0, 0x11, "channel 0 clean read timeout");
  MemRsp r1 = h.read_sync(1, addr1, 0x21, "channel 1 clean read timeout");
  check(block_eq(r0.data, data0), "channel 0 clean data mismatch");
  check(block_eq(r1.data, data1), "channel 1 clean data mismatch");
  check_clean_channel(h, 0, "channel 0 clean read reported ECC fault");
  check_clean_channel(h, 1, "channel 1 clean read reported ECC fault");

  // Inject a single-bit error only on channel 0. Channel 1 must stay clean.
  h.set_ecc_inject(0, true, 3, 17, false);
  r0 = h.read_sync(0, addr0, 0x12, "channel 0 single-bit read timeout");
  h.set_ecc_inject(0, false, 0, 0, false);
  check(block_eq(r0.data, data0), "channel 0 single-bit error was not corrected");
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0,
        "channel 0 single-bit counter wrong");
  check(h.ecc_fault_sticky(0) && !h.ecc_fault_uncorrected(0)
        && h.ecc_last_syndrome(0) != 0,
        "channel 0 single-bit fault status wrong");
  check_clean_channel(h, 1, "channel 1 ECC status changed after channel 0 error");
  const uint8_t syndrome_ch0 = h.ecc_last_syndrome(0);

  // Inject a double-bit error only on channel 1. Channel 0 must stay unchanged.
  h.set_ecc_inject(1, true, 5, 10, true);
  h.read_sync(1, addr1, 0x22, "channel 1 double-bit read timeout");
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

  // Clear faults on channel 0 only; counters keep their totals and channel 1
  // fault state is untouched.
  h.pulse_ecc_clear(0);
  check(h.ecc_corrected_count(0) == 1 && h.ecc_uncorrected_count(0) == 0,
        "channel 0 counters changed on fault clear");
  check(!h.ecc_fault_sticky(0) && !h.ecc_fault_uncorrected(0)
        && h.ecc_last_syndrome(0) == 0,
        "channel 0 fault clear failed");
  check(h.ecc_fault_sticky(1) && h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) == syndrome_ch1,
        "channel 1 fault state changed on channel 0 clear");
  h.pulse_ecc_clear(1);
  check(h.ecc_corrected_count(1) == 0 && h.ecc_uncorrected_count(1) == 1,
        "channel 1 counters changed on fault clear");
  check(!h.ecc_fault_sticky(1) && !h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) == 0,
        "channel 1 fault clear failed");

  // Mixed case: single-bit errors on both channels at different words/lanes.
  h.set_ecc_inject(0, true, 1, 10, false);
  h.set_ecc_inject(1, true, 6, 20, false);
  r0 = h.read_sync(0, addr0, 0x13, "mixed channel 0 read timeout");
  r1 = h.read_sync(1, addr1, 0x23, "mixed channel 1 read timeout");
  h.set_ecc_inject(0, false, 0, 0, false);
  h.set_ecc_inject(1, false, 0, 0, false);
  check(block_eq(r0.data, data0), "mixed channel 0 correction failed");
  check(block_eq(r1.data, data1), "mixed channel 1 correction failed");
  check(h.ecc_corrected_count(0) == 2 && h.ecc_uncorrected_count(0) == 0,
        "mixed channel 0 counter wrong");
  check(h.ecc_corrected_count(1) == 1 && h.ecc_uncorrected_count(1) == 1,
        "mixed channel 1 counter wrong");
  check(h.ecc_fault_sticky(0) && !h.ecc_fault_uncorrected(0)
        && h.ecc_last_syndrome(0) != 0,
        "mixed channel 0 fault status wrong");
  check(h.ecc_fault_sticky(1) && !h.ecc_fault_uncorrected(1)
        && h.ecc_last_syndrome(1) != 0,
        "mixed channel 1 fault status wrong");
  check(h.ecc_last_syndrome(0) != h.ecc_last_syndrome(1),
        "mixed channel syndrome was not independent");

  std::printf("two-channel ECC isolation: ok (channel 0 corr=%u syndrome=0x%02x, "
              "channel 1 corr=%u syndrome=0x%02x)\n",
              h.ecc_corrected_count(0), h.ecc_last_syndrome(0),
              h.ecc_corrected_count(1), h.ecc_last_syndrome(1));
}

void case_channel_tag_mismatch_fails() {
  Harness h;
  h.startup();
  Verilated::threadContextp()->fatalOnError(false);
  Verilated::threadContextp()->gotError(false);
  Verilated::threadContextp()->gotFinish(false);
  h.set_fault_channel_tag_mismatch(true);
  h.submit_read(0, WINDOW_BASE_BLK, 0x71);
  bool raised = false;
  for (int i = 0; i < 2000 && !raised; ++i) {
    h.tick();
    raised = Verilated::threadContextp()->gotError();
  }
  h.set_fault_channel_tag_mismatch(false);
  Verilated::threadContextp()->fatalOnError(true);
  check(raised, "channel-tag mismatch did not raise a simulation error");
  Verilated::threadContextp()->gotError(false);
  Verilated::threadContextp()->gotFinish(false);
  std::printf("channel-tag mismatch fails simulation: ok\n");
}

}  // namespace

int main() {
  case_two_channel_decode();
  case_per_channel_ecc_isolation();
  case_channel_tag_mismatch_fails();
  std::printf("PASSED!\n");
  return 0;
}
