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

// Focused check of the DRAM attach block: window decode, non-window pass-through,
// response/tag routing across two memory ports, and part-derived bank geometry.

#include "vl_simulator.h"
#include "VVX_dram_attach_top.h"
#include "VX_config.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace {

using Device = VVX_dram_attach_top;
using Block = std::array<uint8_t, 64>;

constexpr int BLOCK_BYTES = 64;
constexpr uint32_t DATA_COLS = 8;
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
constexpr int ADDR_WIDTH = COL_BITS + BANK_BITS + ROW_BITS;
constexpr uint32_t WINDOW_BLOCKS = uint32_t(1) << ADDR_WIDTH;
constexpr uint32_t WINDOW_SIZE = WINDOW_BLOCKS * BLOCK_BYTES;
constexpr uint32_t WINDOW_BASE_BLK = WINDOW_BASE >> 6;
constexpr uint32_t TEST_SRAM_BASE = 0x80000000u;
constexpr uint32_t TEST_SRAM_BLK = TEST_SRAM_BASE >> 6;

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
    b[i] = static_cast<uint8_t>((seed * 37 + i * 11 + 5) & 0xff);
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

template <typename Port>
uint32_t port_to_u32(const Port& port) {
  if constexpr (std::is_integral_v<Port>) {
    return static_cast<uint32_t>(port);
  } else {
    return static_cast<uint32_t>(port[0]);
  }
}

template <typename Port>
void u32_to_port(Port& port, uint32_t value) {
  if constexpr (std::is_integral_v<Port>) {
    port = static_cast<Port>(value);
  } else {
    port[0] = value;
    for (size_t i = 1; i < sizeof(Port) / sizeof(port[0]); ++i) {
      port[i] = 0;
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

struct CmdEntry {
  uint8_t type = 0;
  uint8_t bank = 0;
  uint16_t row = 0;
  uint8_t col = 0;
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
  const std::vector<CmdEntry>& commands() const { return commands_; }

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
    if (read_pending_) {
      if (read_delay_ > 0) {
        --read_delay_;
      }
      if (read_delay_ == 0) {
        rd_valid_ = true;
        rd_data_ = read_block_;
        read_pending_ = false;
      }
    }

    const bool cmd_hs = s.cmd_valid && s.cmd_ready;
    if (!cmd_hs) {
      return;
    }

    commands_.push_back(CmdEntry{s.cmd_type, s.cmd_bank, s.cmd_row, s.cmd_col});
    if (s.cmd_bank >= NUM_BANKS) {
      fail("controller issued a bank outside the part geometry");
    }

    switch (s.cmd_type) {
    case CMD_WR:
      if (!(s.wr_valid && s.wr_ready)) {
        fail("write command without a write data handshake");
      }
      {
        Block& block = block_at(s.cmd_bank, s.cmd_row, s.cmd_col);
        for (int i = 0; i < BLOCK_BYTES; ++i) {
          if ((s.wr_be >> i) & 1ULL) {
            block[i] = s.wr_data[i];
          }
        }
      }
      break;
    case CMD_RD:
      if (read_pending_ || rd_valid_) {
        fail("read accepted while a read response was pending");
      }
      read_block_ = block_at(s.cmd_bank, s.cmd_row, s.cmd_col);
      read_pending_ = true;
      read_delay_ = READ_LATENCY;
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
  std::vector<CmdEntry> commands_;

  int train_count_ = 0;
  bool phy_train_done_ = false;

  bool read_pending_ = false;
  int read_delay_ = 0;
  Block read_block_ = {};
  bool rd_valid_ = false;
  Block rd_data_ = {};
};

struct TickResult {
  bool enabled = false;
  bool req_ready[2] = {};
  bool rsp_valid[2] = {};
  bool refresh_pending = false;
  bool refresh_active = false;
  bool ecc_fault_sticky = false;
  bool ecc_fault_uncorrected = false;
  uint8_t ecc_last_syndrome = 0;
};

struct ExtReq {
  int port = 0;
  bool rw = false;
  uint32_t addr = 0;
  Block data = {};
  uint64_t byteen = 0;
  uint8_t tag = 0;
  uint32_t attr = 0;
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
      , model_() {
    drive_defaults();
    apply_model_inputs();
    ticks_ = sim_.reset(0);
    apply_model_inputs();
  }

  AttachModel& model() { return model_; }
  const std::vector<ExtReq>& ext_reqs() const { return ext_reqs_; }
  const std::vector<MemRsp>& responses() const { return responses_; }

  uint32_t geom_bank_groups() { return sim_->geom_bank_groups; }
  uint32_t geom_banks_per_group() { return sim_->geom_banks_per_group; }
  uint32_t geom_bank_bits() { return sim_->geom_bank_bits; }
  uint32_t geom_num_banks() { return sim_->geom_num_banks; }
  uint32_t geom_row_bits() { return sim_->geom_row_bits; }
  uint32_t geom_col_bits() { return sim_->geom_col_bits; }
  uint32_t geom_addr_width() { return sim_->geom_addr_width; }
  uint32_t geom_window_base() { return sim_->geom_window_base; }
  uint32_t geom_window_size() { return sim_->geom_window_size; }
  uint32_t ecc_corrected_count() { return sim_->ecc_corrected_count; }
  uint32_t ecc_uncorrected_count() { return sim_->ecc_uncorrected_count; }
  bool ecc_fault_sticky() { return sim_->ecc_fault_sticky != 0; }
  bool ecc_fault_uncorrected() { return sim_->ecc_fault_uncorrected != 0; }
  uint8_t ecc_last_syndrome() { return sim_->ecc_last_syndrome; }
  bool saw_refresh_pending() const { return saw_refresh_pending_; }
  bool saw_refresh_active() const { return saw_refresh_active_; }
  bool sim_refresh_pending() { return sim_->refresh_pending != 0; }

  TickResult tick() {
    apply_model_inputs();
    apply_drive();
    sim_->eval();

    TickResult r;
    r.enabled = (sim_->dut_enabled != 0);
    r.req_ready[0] = (sim_->p0_req_ready != 0);
    r.req_ready[1] = (sim_->p1_req_ready != 0);
    r.rsp_valid[0] = (sim_->p0_rsp_valid != 0);
    r.rsp_valid[1] = (sim_->p1_rsp_valid != 0);
    r.refresh_pending = (sim_->refresh_pending != 0);
    r.refresh_active = (sim_->refresh_active != 0);
    r.ecc_fault_sticky = (sim_->ecc_fault_sticky != 0);
    r.ecc_fault_uncorrected = (sim_->ecc_fault_uncorrected != 0);
    r.ecc_last_syndrome = sim_->ecc_last_syndrome;
    saw_refresh_pending_ |= r.refresh_pending;
    saw_refresh_active_ |= r.refresh_active;

    PhySample phy;
    phy.train_req = (sim_->phy_train_req != 0);
    phy.cmd_valid = (sim_->phy_cmd_valid != 0);
    phy.cmd_ready = (sim_->phy_cmd_ready != 0);
    phy.cmd_type = sim_->phy_cmd_type;
    phy.cmd_bank = sim_->phy_cmd_bank;
    phy.cmd_row = sim_->phy_cmd_row;
    phy.cmd_col = sim_->phy_cmd_col;
    phy.wr_valid = (sim_->phy_wr_valid != 0);
    phy.wr_ready = (sim_->phy_wr_ready != 0);
    phy.wr_data = port_to_block(sim_->phy_wr_data);
    phy.wr_be = port_to_u64(sim_->phy_wr_be);
    phy.rd_ready = (sim_->phy_rd_ready != 0);

    if (r.rsp_valid[0] && drive_rsp_ready_[0]) {
      responses_.push_back(MemRsp{0, port_to_block(sim_->p0_rsp_data),
                                  static_cast<uint8_t>(sim_->p0_rsp_tag), cycle_});
    }
    if (r.rsp_valid[1] && drive_rsp_ready_[1]) {
      responses_.push_back(MemRsp{1, port_to_block(sim_->p1_rsp_data),
                                  static_cast<uint8_t>(sim_->p1_rsp_tag), cycle_});
    }

    if (sim_->e0_req_valid && drive_ext_req_ready_[0]) {
      ext_reqs_.push_back(ExtReq{0, sim_->e0_req_rw != 0,
                                 static_cast<uint32_t>(sim_->e0_req_addr),
                                 port_to_block(sim_->e0_req_data),
                                 port_to_u64(sim_->e0_req_byteen),
                                 static_cast<uint8_t>(sim_->e0_req_tag),
                                 port_to_u32(sim_->e0_req_attr), cycle_});
    }
    if (sim_->e1_req_valid && drive_ext_req_ready_[1]) {
      ext_reqs_.push_back(ExtReq{1, sim_->e1_req_rw != 0,
                                 static_cast<uint32_t>(sim_->e1_req_addr),
                                 port_to_block(sim_->e1_req_data),
                                 port_to_u64(sim_->e1_req_byteen),
                                 static_cast<uint8_t>(sim_->e1_req_tag),
                                 port_to_u32(sim_->e1_req_attr), cycle_});
    }

    const bool ext_rsp_fire[2] = {
        drive_ext_rsp_valid_[0] && (sim_->e0_rsp_ready != 0),
        drive_ext_rsp_valid_[1] && (sim_->e1_rsp_ready != 0),
    };

    ticks_ = sim_.step(ticks_, 2);
    model_.step(phy);

    for (int p = 0; p < 2; ++p) {
      if (ext_rsp_fire[p]) {
        drive_ext_rsp_valid_[p] = false;
      }
    }

    ++cycle_;
    return r;
  }

  void startup() {
    for (int i = 0; i < 1000; ++i) {
      if (tick().enabled) {
        return;
      }
    }
    fail("controller did not become ready after training and init");
  }

  void present_request(int port, bool write, uint32_t addr, const Block& data,
                       uint64_t byteen, uint8_t tag, uint32_t attr = 0) {
    drive_req_valid_[port] = true;
    drive_req_rw_[port] = write;
    drive_req_addr_[port] = addr;
    drive_req_data_[port] = data;
    drive_req_byteen_[port] = byteen;
    drive_req_tag_[port] = tag;
    drive_req_attr_[port] = attr;
  }

  void present_read(int port, uint32_t addr, uint8_t tag, uint32_t attr = 0) {
    Block zero{};
    present_request(port, false, addr, zero, 0, tag, attr);
  }

  void clear_request(int port) { drive_req_valid_[port] = false; }

  bool offer_request(int port, bool write, uint32_t addr, const Block& data,
                     uint64_t byteen, uint8_t tag, uint32_t attr = 0) {
    present_request(port, write, addr, data, byteen, tag, attr);
    TickResult r = tick();
    clear_request(port);
    return r.req_ready[port];
  }

  void submit(int port, bool write, uint32_t addr, const Block& data,
              uint64_t byteen, uint8_t tag, uint32_t attr = 0) {
    present_request(port, write, addr, data, byteen, tag, attr);
    bool accepted = false;
    for (int i = 0; i < 2000 && !accepted; ++i) {
      accepted = tick().req_ready[port];
    }
    clear_request(port);
    if (!accepted) {
      fail("upstream request was not accepted");
    }
  }

  void submit_write(int port, uint32_t addr, const Block& data,
                    uint64_t byteen, uint8_t tag, uint32_t attr = 0) {
    submit(port, true, addr, data, byteen, tag, attr);
  }

  void submit_read(int port, uint32_t addr, uint8_t tag, uint32_t attr = 0) {
    Block zero{};
    submit(port, false, addr, zero, 0, tag, attr);
  }

  MemRsp wait_response(int port, uint8_t tag, size_t from, const char* what) {
    for (int i = 0; i < 6000; ++i) {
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

  void set_rsp_ready(int port, bool ready) { drive_rsp_ready_[port] = ready; }
  void set_ext_req_ready(int port, bool ready) { drive_ext_req_ready_[port] = ready; }

  void provide_ext_response(int port, const Block& data, uint8_t tag) {
    drive_ext_rsp_valid_[port] = true;
    drive_ext_rsp_data_[port] = data;
    drive_ext_rsp_tag_[port] = tag;
  }

  bool ext_rsp_pending(int port) const { return drive_ext_rsp_valid_[port]; }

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

private:
  void drive_defaults() {
    for (int p = 0; p < 2; ++p) {
      drive_req_valid_[p] = false;
      drive_req_rw_[p] = false;
      drive_req_addr_[p] = 0;
      drive_req_data_[p] = {};
      drive_req_byteen_[p] = 0;
      drive_req_tag_[p] = 0;
      drive_req_attr_[p] = 0;
      drive_rsp_ready_[p] = true;
      drive_ext_req_ready_[p] = true;
      drive_ext_rsp_valid_[p] = false;
      drive_ext_rsp_data_[p] = {};
      drive_ext_rsp_tag_[p] = 0;
    }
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

  void apply_drive() {
    sim_->p0_req_valid = drive_req_valid_[0] ? 1 : 0;
    sim_->p0_req_rw = drive_req_rw_[0] ? 1 : 0;
    u32_to_port(sim_->p0_req_addr, drive_req_addr_[0]);
    block_to_port(sim_->p0_req_data, drive_req_data_[0]);
    u64_to_port(sim_->p0_req_byteen, drive_req_byteen_[0]);
    u32_to_port(sim_->p0_req_tag, drive_req_tag_[0]);
    u32_to_port(sim_->p0_req_attr, drive_req_attr_[0]);

    sim_->p1_req_valid = drive_req_valid_[1] ? 1 : 0;
    sim_->p1_req_rw = drive_req_rw_[1] ? 1 : 0;
    u32_to_port(sim_->p1_req_addr, drive_req_addr_[1]);
    block_to_port(sim_->p1_req_data, drive_req_data_[1]);
    u64_to_port(sim_->p1_req_byteen, drive_req_byteen_[1]);
    u32_to_port(sim_->p1_req_tag, drive_req_tag_[1]);
    u32_to_port(sim_->p1_req_attr, drive_req_attr_[1]);

    sim_->p0_rsp_ready = drive_rsp_ready_[0] ? 1 : 0;
    sim_->p1_rsp_ready = drive_rsp_ready_[1] ? 1 : 0;

    sim_->e0_req_ready = drive_ext_req_ready_[0] ? 1 : 0;
    sim_->e1_req_ready = drive_ext_req_ready_[1] ? 1 : 0;
    sim_->e0_rsp_valid = drive_ext_rsp_valid_[0] ? 1 : 0;
    block_to_port(sim_->e0_rsp_data, drive_ext_rsp_data_[0]);
    u32_to_port(sim_->e0_rsp_tag, drive_ext_rsp_tag_[0]);
    sim_->e1_rsp_valid = drive_ext_rsp_valid_[1] ? 1 : 0;
    block_to_port(sim_->e1_rsp_data, drive_ext_rsp_data_[1]);
    u32_to_port(sim_->e1_rsp_tag, drive_ext_rsp_tag_[1]);
  }

  vl_simulator<Device> sim_;
  uint64_t ticks_;
  uint64_t cycle_;
  AttachModel model_;

  std::vector<ExtReq> ext_reqs_;
  std::vector<MemRsp> responses_;

  bool drive_req_valid_[2] = {};
  bool drive_req_rw_[2] = {};
  uint32_t drive_req_addr_[2] = {};
  Block drive_req_data_[2] = {};
  uint64_t drive_req_byteen_[2] = {};
  uint8_t drive_req_tag_[2] = {};
  uint32_t drive_req_attr_[2] = {};

  bool drive_rsp_ready_[2] = {};
  bool drive_ext_req_ready_[2] = {};
  bool drive_ext_rsp_valid_[2] = {};
  Block drive_ext_rsp_data_[2] = {};
  uint8_t drive_ext_rsp_tag_[2] = {};
  bool saw_refresh_pending_ = false;
  bool saw_refresh_active_ = false;
};

uint32_t bank_addr(uint32_t bank, uint32_t row, uint32_t col) {
  return WINDOW_BASE_BLK
         + ((row << (COL_BITS + BANK_BITS))
            | (bank << COL_BITS)
            | col);
}

const ExtReq& last_ext_req(const Harness& h) {
  check(!h.ext_reqs().empty(), "no external request observed");
  return h.ext_reqs().back();
}

void check_dram_access(Harness& h, uint32_t bank, uint32_t row, uint32_t col,
                       uint8_t seed, uint8_t tag, const char* what) {
  const uint32_t addr = bank_addr(bank, row, col);
  const Block v = pattern_block(seed);
  const size_t ext_before = h.ext_reqs().size();
  const size_t cmd_before = h.model().commands().size();
  h.submit_write(0, addr, v, ALL_BE, 0);
  const MemRsp r = h.read_sync(0, addr, tag, what);
  check(block_eq(r.data, v), what);
  check(h.ext_reqs().size() == ext_before,
        "in-window request leaked to the external memory port");
  bool saw_wr = false;
  bool saw_rd = false;
  for (size_t i = cmd_before; i < h.model().commands().size(); ++i) {
    const CmdEntry& c = h.model().commands()[i];
    if (c.bank == bank && c.row == row && c.col == col) {
      saw_wr |= (c.type == CMD_WR);
      saw_rd |= (c.type == CMD_RD);
    }
  }
  check(saw_wr && saw_rd,
        "request did not decode to the expected bank, row, and column");
}

void check_invalid_column(Harness& h, uint32_t bank, uint32_t row,
                          uint32_t col, const char* what) {
  const uint32_t addr = bank_addr(bank, row, col);
  const Block v = pattern_block(static_cast<uint8_t>(bank + row + col));
  const size_t ext_before = h.ext_reqs().size();
  const size_t cmd_before = h.model().commands().size();
  const size_t rsp_before = h.responses().size();
  for (int i = 0; i < 8; ++i) {
    const bool write = (i & 1) == 0;
    const Block zero{};
    check(!h.offer_request(0, write, addr, write ? v : zero,
                            write ? ALL_BE : 0, 0),
          what);
  }
  check(h.ext_reqs().size() == ext_before,
        "invalid column request leaked to the external memory port");
  check(h.model().commands().size() == cmd_before,
        "invalid column request issued a DRAM command");
  check(h.responses().size() == rsp_before,
        "invalid column request produced a response");
}

void case_dram_window_decode() {
  Harness h;
  h.startup();

  const size_t ext_before = h.ext_reqs().size();
  const size_t cmd_before = h.model().commands().size();

  const Block base_v = pattern_block(0x11);
  const uint32_t base_addr = bank_addr(0, 0, 0);
  h.submit_write(0, base_addr, base_v, ALL_BE, 0);
  MemRsp r = h.read_sync(0, base_addr, 0x11, "DRAM base read timeout");
  check(block_eq(r.data, base_v), "DRAM window base read returned wrong data");
  check(h.ext_reqs().size() == ext_before,
        "DRAM-window request leaked to the external memory port");

  // Last valid block in the window still decodes as DRAM.
  const uint32_t high_addr = bank_addr(NUM_BANKS - 1, (1u << ROW_BITS) - 1,
                                       DATA_COLS - 1);
  const Block high_v = pattern_block(0x12);
  h.submit_write(0, high_addr, high_v, ALL_BE, 0);
  r = h.read_sync(0, high_addr, 0x12, "DRAM high-corner read timeout");
  check(block_eq(r.data, high_v),
        "DRAM window high-corner read returned wrong data");
  check(h.ext_reqs().size() == ext_before,
        "DRAM-window high corner leaked to the external memory port");
  check(h.model().commands().size() > cmd_before,
        "DRAM-window request issued no controller commands");

  // Just below the window and at the test-SRAM address are non-window.
  const Block below_v = pattern_block(0x13);
  h.submit_write(0, WINDOW_BASE_BLK - 1, below_v, ALL_BE, 0x21, 0x5a);
  const ExtReq& below = last_ext_req(h);
  check(h.ext_reqs().size() == ext_before + 1,
        "address below DRAM window did not use external port");
  check(below.port == 0 && below.rw && below.addr == WINDOW_BASE_BLK - 1
        && block_eq(below.data, below_v) && below.byteen == ALL_BE
        && below.tag == 0x21 && below.attr == 0x5a,
        "address below DRAM window changed request fields");

  const size_t cmd_after_below = h.model().commands().size();
  h.submit_write(0, TEST_SRAM_BLK, below_v, ALL_BE, 0x22, 0x5b);
  const ExtReq& above = last_ext_req(h);
  check(h.ext_reqs().size() == ext_before + 2,
        "test-SRAM address did not use external port");
  check(above.port == 0 && above.addr == TEST_SRAM_BLK,
        "test-SRAM address changed or used the wrong port");
  check(h.model().commands().size() == cmd_after_below,
        "non-window request issued a DRAM command");

  std::printf("DRAM-window decode: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void case_non_window_pass_through() {
  Harness h;
  h.startup();

  const Block write_v = pattern_block(0x31);
  const Block read_v = pattern_block(0x32);
  const Block zero{};

  // External backpressure must hold the upstream request and its fields.
  const size_t bp_base = h.ext_reqs().size();
  h.set_ext_req_ready(0, false);
  check(!h.offer_request(0, true, WINDOW_BASE_BLK - 2, write_v, ALL_BE, 0x93, 0x1b),
        "non-window request ignored external request backpressure");
  check(h.ext_reqs().size() == bp_base,
        "non-window request transferred while the external port was not ready");
  h.set_ext_req_ready(0, true);
  h.submit_write(0, WINDOW_BASE_BLK - 2, write_v, ALL_BE, 0x93, 0x1b);
  check(h.ext_reqs().size() == bp_base + 1,
        "non-window request did not resume after external backpressure");
  const ExtReq& bp_req = last_ext_req(h);
  check(bp_req.port == 0 && bp_req.rw && bp_req.addr == WINDOW_BASE_BLK - 2
        && block_eq(bp_req.data, write_v) && bp_req.byteen == ALL_BE
        && bp_req.tag == 0x93 && bp_req.attr == 0x1b,
        "backpressured non-window request changed fields");

  // A full non-window write must preserve every request field.
  const size_t ext_base = h.ext_reqs().size();
  const uint32_t write_addr = TEST_SRAM_BLK + 3;
  const uint64_t partial_be = 0x00000000f0f0f0f0ULL;
  h.submit_write(1, write_addr, write_v, partial_be, 0x91, 0x19);
  check(h.ext_reqs().size() == ext_base + 1,
        "non-window write did not reach the external port");
  const ExtReq& wreq = last_ext_req(h);
  check(wreq.port == 1 && wreq.rw && wreq.addr == write_addr
        && block_eq(wreq.data, write_v) && wreq.byteen == partial_be
        && wreq.tag == 0x91 && wreq.attr == 0x19,
        "non-window write changed request fields");

  // A non-window read gets its response and tag back unchanged.
  const size_t rsp_base = h.responses().size();
  h.submit_read(1, write_addr, 0x92, 0x1a);
  check(h.ext_reqs().size() == ext_base + 2,
        "non-window read did not reach the external port");
  const ExtReq& rreq = last_ext_req(h);
  check(rreq.port == 1 && !rreq.rw && rreq.addr == write_addr
        && rreq.tag == 0x92 && rreq.attr == 0x1a,
        "non-window read changed request fields");
  check(rreq.data == zero && rreq.byteen == 0,
        "non-window read sent payload fields");

  const uint64_t ext_cycle = rreq.cycle;
  h.provide_ext_response(1, read_v, 0x92);
  MemRsp r = h.wait_response(1, 0x92, rsp_base,
                             "non-window response timeout");
  check(block_eq(r.data, read_v) && r.port == 1 && r.tag == 0x92,
        "non-window response data or tag changed");
  check(r.cycle > ext_cycle, "non-window response arrived before its request");

  std::printf("non-window pass-through: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

void submit_ext_read(Harness& h, int port, uint32_t addr, uint8_t tag) {
  const size_t ext_base = h.ext_reqs().size();
  h.submit_read(port, addr, tag);
  check(h.ext_reqs().size() == ext_base + 1,
        "external read did not reach the external port");
}

void case_response_tag_routing() {
  Harness h;
  h.startup();

  const uint32_t addr_a = bank_addr(0, 2, 0);
  const uint32_t addr_b = bank_addr(NUM_BANKS - 1, 2, 0);
  const Block data_a = pattern_block(0x41);
  const Block data_b = pattern_block(0x42);
  h.submit_write(0, addr_a, data_a, ALL_BE, 0);
  h.submit_write(1, addr_b, data_b, ALL_BE, 0);

  // Leave a read to each port in flight together. The port index travels
  // beside the original tag and must not leak into the returned tag.
  size_t rsp_base = h.responses().size();
  h.submit_read(0, addr_a, 0x81);
  h.submit_read(1, addr_b, 0xfe);
  MemRsp ra = h.wait_response(0, 0x81, rsp_base,
                              "port 0 DRAM response timeout");
  MemRsp rb = h.wait_response(1, 0xfe, rsp_base,
                              "port 1 DRAM response timeout");
  check(block_eq(ra.data, data_a) && ra.port == 0 && ra.tag == 0x81,
        "port 0 DRAM response data or tag routing failed");
  check(block_eq(rb.data, data_b) && rb.port == 1 && rb.tag == 0xfe,
        "port 1 DRAM response data or tag routing failed");

  // Non-window traffic on both ports keeps independent responses and tags.
  const Block ext_a = pattern_block(0x43);
  const Block ext_b = pattern_block(0x44);
  const uint32_t ext_addr_a = TEST_SRAM_BLK + 5;
  const uint32_t ext_addr_b = WINDOW_BASE_BLK - 5;
  rsp_base = h.responses().size();
  submit_ext_read(h, 0, ext_addr_a, 0x55);
  submit_ext_read(h, 1, ext_addr_b, 0x66);
  h.provide_ext_response(0, ext_a, 0x55);
  h.provide_ext_response(1, ext_b, 0x66);
  MemRsp ea = h.wait_response(0, 0x55, rsp_base,
                              "port 0 external response timeout");
  MemRsp eb = h.wait_response(1, 0x66, rsp_base,
                              "port 1 external response timeout");
  check(block_eq(ea.data, ext_a) && ea.port == 0 && ea.tag == 0x55,
        "port 0 external response routing failed");
  check(block_eq(eb.data, ext_b) && eb.port == 1 && eb.tag == 0x66,
        "port 1 external response routing failed");

  // A DRAM response and an external response ready on the same port must
  // deliver both, starting with the DRAM response and preserving both tags.
  const uint32_t ext_addr = TEST_SRAM_BLK + 9;
  const Block ext_c = pattern_block(0x45);
  const size_t ext_before = h.ext_reqs().size();
  h.set_rsp_ready(0, false);
  h.submit_read(0, ext_addr, 0x71);
  check(h.ext_reqs().size() == ext_before + 1,
        "collision setup external request was not forwarded");

  rsp_base = h.responses().size();
  h.submit_read(0, addr_a, 0x72);
  bool dram_pending = false;
  for (int i = 0; i < 2000 && !dram_pending; ++i) {
    dram_pending = h.tick().rsp_valid[0];
  }
  check(dram_pending, "collision setup DRAM response did not arrive");
  h.provide_ext_response(0, ext_c, 0x71);
  h.set_rsp_ready(0, true);
  h.wait_response(0, 0x72, rsp_base, "collision DRAM response timeout");
  check(h.ext_rsp_pending(0),
        "external response was accepted while the DRAM response held the port");
  h.wait_response(0, 0x71, rsp_base, "collision external response timeout");
  check(!h.ext_rsp_pending(0),
        "external response was not consumed after the DRAM response");
  check(h.responses().size() == rsp_base + 2,
        "collision did not deliver exactly two responses");
  const MemRsp& first = h.responses()[rsp_base];
  const MemRsp& second = h.responses()[rsp_base + 1];
  check(first.port == 0 && first.tag == 0x72 && block_eq(first.data, data_a),
        "collision DRAM response data or tag routing failed");
  check(second.port == 0 && second.tag == 0x71 && block_eq(second.data, ext_c),
        "collision external response data or tag routing failed");
  std::printf("response and tag routing: ok (cycle %llu)\n",
              static_cast<unsigned long long>(second.cycle));
}

void case_simultaneous_requests() {
  Harness h;
  h.startup();

  struct ReadSpec {
    uint32_t addr;
    uint8_t tag;
  };
  const ReadSpec port0[3] = {
      {bank_addr(0, 0, 0), 0xd0},
      {bank_addr(1, 1, 1), 0xd1},
      {bank_addr(2, 2, 2), 0xd2},
  };
  const ReadSpec port1[3] = {
      {bank_addr(3, 0, 3), 0xe0},
      {bank_addr(4, 1, 4), 0xe1},
      {bank_addr(5, 2, 5), 0xe2},
  };
  int issued[2] = {0, 0};

  h.present_read(0, port0[0].addr, port0[0].tag);
  h.present_read(1, port1[0].addr, port1[0].tag);
  for (int cycle = 0; cycle < 6; ++cycle) {
    const TickResult r = h.tick();
    const bool accept0 = r.req_ready[0];
    const bool accept1 = r.req_ready[1];
    check(!(accept0 && accept1),
          "both DRAM ports were accepted in the same cycle");
    check(accept0 || accept1,
          "no DRAM port was accepted during the simultaneous request");
    const int accepted = accept0 ? 0 : 1;
    check(accepted == (cycle & 1),
          "round-robin arbitration did not alternate ports");
    check(issued[accepted] < 3,
          "round-robin arbitration accepted an extra request");
    ++issued[accepted];
    if (issued[accepted] < 3) {
      const ReadSpec& next = (accepted == 0 ? port0 : port1)[issued[accepted]];
      h.present_read(accepted, next.addr, next.tag);
    } else {
      h.clear_request(accepted);
    }
  }
  check(issued[0] == 3 && issued[1] == 3,
        "simultaneous requests did not complete on both ports");

  for (int p = 0; p < 2; ++p) {
    const ReadSpec* spec = (p == 0) ? port0 : port1;
    for (int i = 0; i < 3; ++i) {
      const MemRsp rsp = h.wait_response(
          p, spec[i].tag, 0, "simultaneous request response timeout");
      check(rsp.port == p && rsp.tag == spec[i].tag,
            "simultaneous request response or tag routing failed");
    }
  }
  check(h.responses().size() == 6,
        "simultaneous requests produced unexpected responses");
  std::printf("simultaneous two-port requests: ok\n");
}

void case_bank_geometry() {
  Harness h;
  h.startup();

  check(h.geom_bank_groups() == static_cast<uint32_t>(BANK_GROUPS)
        && h.geom_banks_per_group() == static_cast<uint32_t>(BANKS_PER_GROUP),
        "bank-group geometry does not match the configured part");
  check(h.geom_bank_bits() == static_cast<uint32_t>(BANK_BITS),
        "bank address bits do not derive from bank groups x banks per group");
  check(h.geom_num_banks() == static_cast<uint32_t>(NUM_BANKS),
        "DRAM bank count does not match the part geometry");
  check(h.geom_row_bits() == static_cast<uint32_t>(ROW_BITS)
        && h.geom_col_bits() == static_cast<uint32_t>(COL_BITS)
        && h.geom_addr_width() == static_cast<uint32_t>(ADDR_WIDTH),
        "DRAM row/column/address geometry does not match the part");
  check(h.geom_window_base() == WINDOW_BASE
        && h.geom_window_size() == WINDOW_SIZE,
        "DRAM window does not match the configured base and geometry");

  for (uint32_t bank = 0; bank < static_cast<uint32_t>(NUM_BANKS); ++bank) {
    check_dram_access(h, bank, 0, 0,
                      static_cast<uint8_t>(bank + 0x50),
                      static_cast<uint8_t>(bank + 0x60),
                      "bank geometry first column access failed");
    check_dram_access(h, bank, 0, DATA_COLS - 1,
                      static_cast<uint8_t>(bank + 0x70),
                      static_cast<uint8_t>(bank + 0x80),
                      "bank geometry last valid column access failed");
  }

  std::printf("part-derived bank geometry: ok (%d banks, %d bank bits)\n",
              NUM_BANKS, BANK_BITS);
}

void case_address_boundaries() {
  Harness h;
  h.startup();

  const uint32_t row_max = (1u << ROW_BITS) - 1;
  const uint32_t col_max = (1u << COL_BITS) - 1;

  // Just inside the lower edge (base + 1 block) and the first row boundary.
  check_dram_access(h, 0, 0, 1, 0x90, 0x41,
                    "first block after the DRAM window base failed");
  check_dram_access(h, 0, 1, 0, 0x91, 0x42,
                    "row 1 first block failed");
  check_dram_access(h, NUM_BANKS - 1, 1, 0, 0x92, 0x43,
                    "row 1 last bank failed");
  check_dram_access(h, 0, row_max, 0, 0x93, 0x44,
                    "last row first block failed");
  check_dram_access(h, NUM_BANKS - 1, row_max, DATA_COLS - 1, 0x94, 0x45,
                    "last valid block in the window failed");

  // Columns at and above the controller's valid column count must be
  // rejected in the window and must not reach the external memory port.
  check_invalid_column(h, 0, 0, DATA_COLS,
                       "first invalid column request was accepted");
  check_invalid_column(h, 0, 0, col_max,
                       "last physical column request was accepted");
  check_invalid_column(h, NUM_BANKS - 1, row_max, col_max,
                       "last block in the DRAM window was accepted");

  // A valid request after an invalid one must still complete.
  check_dram_access(h, 1, 1, DATA_COLS - 1, 0x95, 0x46,
                    "valid access after invalid column failed");

  std::printf("address boundaries: ok\n");
}

void case_refresh_and_ecc_wiring() {
  Harness h;
  h.startup();

  const uint32_t a = bank_addr(0, 0, 0);
  const Block v0 = pattern_block(0x57);
  h.submit_write(0, a, v0, ALL_BE, 0);
  MemRsp r = h.read_sync(0, a, 0x57, "attach ECC setup read failed");
  check(block_eq(r.data, v0), "attach ECC setup data mismatch");
  check(h.ecc_corrected_count() == 0 && h.ecc_uncorrected_count() == 0,
        "attach clean read reported ECC errors");

  // Pulse refresh through the attach port and check pending/active status and
  // request backpressure while the controller services it.
  const size_t cmd_base = h.model().commands().size();
  h.pulse_refresh();
  check(h.sim_refresh_pending() || h.saw_refresh_pending(),
        "attach refresh_req did not reach the controller");
  bool backpressured = false;
  const Block v1 = pattern_block(0x58);
  const uint32_t a1 = bank_addr(1, 0, 0);
  h.present_request(0, true, a1, v1, ALL_BE, 0);
  for (int i = 0; i < 1500; ++i) {
    const TickResult tr = h.tick();
    if (!tr.req_ready[0]) {
      backpressured = true;
    }
    if (tr.req_ready[0]) {
      break;
    }
  }
  h.clear_request(0);
  check(backpressured, "request during refresh was not backpressured");
  bool saw_ref = false;
  for (int i = 0; i < 1500; ++i) {
    for (size_t j = cmd_base; j < h.model().commands().size(); ++j) {
      if (h.model().commands()[j].type == CMD_REF) {
        saw_ref = true;
      }
    }
    if (saw_ref) {
      break;
    }
    h.tick();
  }
  check(saw_ref, "attach refresh_req did not issue REF");
  check(h.saw_refresh_pending() && h.saw_refresh_active(),
        "attach refresh status did not report pending and active");

  // ECC injection and status through the attach block.
  h.set_ecc_inject(true, 3, 17, false);
  r = h.read_sync(0, a, 0x59, "attach ECC single injection read failed");
  h.set_ecc_inject(false, 0, 0, false);
  check(block_eq(r.data, v0), "attach injected single error was not corrected");
  check(h.ecc_corrected_count() == 1 && h.ecc_uncorrected_count() == 0,
        "attach single error counters wrong");
  check(h.ecc_fault_sticky() && !h.ecc_fault_uncorrected()
        && h.ecc_last_syndrome() != 0,
        "attach single error status wrong");

  h.set_ecc_inject(true, 5, 10, true);
  r = h.read_sync(0, a, 0x5a, "attach ECC double injection read failed");
  h.set_ecc_inject(false, 0, 0, false);
  check(h.ecc_uncorrected_count() == 1, "attach double error counter wrong");
  check(h.ecc_fault_sticky() && h.ecc_fault_uncorrected()
        && h.ecc_last_syndrome() != 0,
        "attach double error status wrong");
  h.pulse_ecc_clear();
  check(!h.ecc_fault_sticky() && !h.ecc_fault_uncorrected()
        && h.ecc_last_syndrome() == 0,
        "attach ECC fault clear failed");

  std::printf("refresh and ECC wiring: ok (cycle %llu)\n",
              static_cast<unsigned long long>(r.cycle));
}

}  // namespace

int main() {
  case_dram_window_decode();
  case_non_window_pass_through();
  case_response_tag_routing();
  case_simultaneous_requests();
  case_bank_geometry();
  case_address_boundaries();
  case_refresh_and_ecc_wiring();
  std::printf("PASSED!\n");
  return 0;
}
