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

#pragma once

#include <VX_config.h>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex {

constexpr int dram_ctrl_clog2(int value) {
  int bits = 0;
  while ((1u << bits) < static_cast<unsigned>(value)) {
    ++bits;
  }
  return bits;
}

// Timing-only model of hw/rtl/mem/VX_dram_ctrl.sv. It mirrors the RTL
// request queue, FR-FCFS scheduler, bank/bank-group timing, refresh timer,
// refresh drain/precharge sequence and inline-ECC check-column commands.
class DramCtrlChannel {
public:
  typedef bool (*ResponseCallback)(void* arg);

  struct Request {
    uint64_t addr = 0;
    bool is_write = false;
    bool partial = false;
    ResponseCallback cb = nullptr;
    void* arg = nullptr;
  };

private:
  static constexpr int BANK_GROUPS = VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS;
  static constexpr int BANKS_PER_GROUP = VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP;
  static constexpr int BANK_BITS = dram_ctrl_clog2(BANK_GROUPS * BANKS_PER_GROUP);
  static constexpr int BANKS_PER_GROUP_BITS = dram_ctrl_clog2(BANKS_PER_GROUP);
  static constexpr int NUM_BANKS = 1 << BANK_BITS;
  static constexpr int ROW_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS;
  static constexpr int COL_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS;
  static constexpr int DATA_COLS = 8;
  static constexpr int DATA_COL_BITS = 3;
  static constexpr int CHECK_COL = 8;
  static constexpr int ADDR_WIDTH = DATA_COL_BITS + BANK_BITS + ROW_BITS;
  static constexpr uint64_t BLOCK_BYTES = 64;
  static constexpr uint64_t WINDOW_BASE = VX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR;
  static constexpr uint64_t WINDOW_END =
      WINDOW_BASE + (uint64_t(1) << ADDR_WIDTH) * BLOCK_BYTES;

  static constexpr int REQ_DEPTH = 8;
  static constexpr int WRITE_DRAIN_THRESHOLD = 4;
  static constexpr int TRAIN_CYCLES = 4;
  static constexpr int READ_LATENCY = 3;

  static constexpr uint32_t T_RCD = VX_DRAM_T_RCD;
  static constexpr uint32_t T_RAS = VX_DRAM_T_RAS;
  static constexpr uint32_t T_RP = VX_DRAM_T_RP;
  static constexpr uint32_t T_RPAB = VX_DRAM_T_RPAB;
  static constexpr uint32_t T_RC = VX_DRAM_T_RC;
  static constexpr uint32_t T_RFC = VX_DRAM_T_RFC;
  static constexpr uint32_t T_WR = VX_DRAM_T_WR;
  static constexpr uint32_t T_RTP = VX_DRAM_T_RTP;
  static constexpr uint32_t T_CCD_S = VX_DRAM_T_CCD_S;
  static constexpr uint32_t T_CCD_L = VX_DRAM_T_CCD_L;
  static constexpr uint32_t T_WTR_S = VX_DRAM_T_WTR_S;
  static constexpr uint32_t T_WTR_L = VX_DRAM_T_WTR_L;
  static constexpr uint32_t T_RTW_S = VX_DRAM_T_RTW_S;
  static constexpr uint32_t T_RTW_L = VX_DRAM_T_RTW_L;
  static constexpr uint32_t T_RRD_S = VX_DRAM_T_RRD_S;
  static constexpr uint32_t T_RRD_L = VX_DRAM_T_RRD_L;
  static constexpr uint32_t T_FAW = VX_DRAM_T_FAW;
  static constexpr uint32_t T_REFI = VX_DRAM_T_REFI;
  static constexpr bool REFRESH_TIMER_ENABLE = VX_DRAM_REFRESH_TIMER_ENABLE != 0;
  static constexpr bool ECC_ENABLE = VX_DRAM_ECC_ENABLE != 0;

  static constexpr uint8_t CMD_NOP = 0;
  static constexpr uint8_t CMD_ACT = 1;
  static constexpr uint8_t CMD_PRE = 2;
  static constexpr uint8_t CMD_RD = 3;
  static constexpr uint8_t CMD_WR = 4;
  static constexpr uint8_t CMD_REF = 5;

  static constexpr uint8_t ST_TRAIN = 0;
  static constexpr uint8_t ST_INIT = 1;
  static constexpr uint8_t ST_RUN = 2;

  static constexpr uint8_t AK_QUEUE = 0;
  static constexpr uint8_t AK_RD_CHECK = 1;
  static constexpr uint8_t AK_TXN_DATA_WR = 2;
  static constexpr uint8_t AK_WR_CHECK = 3;

  struct QEntry {
    bool valid = false;
    bool write = false;
    bool partial = false;
    uint32_t bank = 0;
    uint32_t row = 0;
    uint32_t col = 0;
    uint32_t seq = 0;
    ResponseCallback cb = nullptr;
    void* arg = nullptr;
  };

  struct Sched {
    bool valid = false;
    uint8_t type = CMD_NOP;
    uint32_t bank = 0;
    uint32_t row = 0;
    uint32_t col = 0;
    int req_idx = 0;
    uint8_t aux = AK_QUEUE;
  };

  static uint32_t bank_group(uint32_t bank) {
    return bank >> BANKS_PER_GROUP_BITS;
  }

public:
  DramCtrlChannel() { reset(); }

  static bool contains(uint64_t addr) {
    return addr >= WINDOW_BASE && addr < WINDOW_END;
  }

  bool can_accept(uint64_t addr) const {
    int free_idx = -1;
    for (int i = 0; i < REQ_DEPTH; ++i) {
      if (!q_[i].valid) {
        free_idx = i;
        break;
      }
    }
    return state_ == ST_RUN && free_idx >= 0 && parse_col(addr) < DATA_COLS
        && !refresh_pending_r_;
  }

  void reset() {
    state_ = ST_TRAIN;
    cyc_ = 0;
    for (auto& entry : q_) {
      entry = QEntry{};
    }
    seq_next_ = 0;
    bank_open_.fill(false);
    bank_row_.fill(0);
    act_valid_.fill(false);
    act_time_.fill(0);
    pre_valid_.fill(false);
    pre_time_.fill(0);
    wr_bank_valid_.fill(false);
    wr_bank_time_.fill(0);
    rd_bank_valid_.fill(false);
    rd_bank_time_.fill(0);
    last_rd_valid_ = false;
    last_rd_time_ = 0;
    last_rd_bank_ = 0;
    last_wr_valid_ = false;
    last_wr_time_ = 0;
    last_wr_bank_ = 0;
    last_act_valid_ = false;
    last_act_time_ = 0;
    last_act_bank_ = 0;
    act_hist_valid_.fill(false);
    act_hist_time_.fill(0);
    last_ref_valid_ = false;
    last_ref_time_ = 0;
    refresh_pending_r_ = false;
    refresh_count_ = 0;
    refresh_req_r_ = false;
    cmd_valid_r_ = false;
    cmd_type_r_ = CMD_NOP;
    cmd_bank_r_ = 0;
    cmd_row_r_ = 0;
    cmd_col_r_ = 0;
    cmd_req_idx_ = 0;
    cmd_aux_r_ = AK_QUEUE;
    wr_valid_r_ = false;
    rd_stage_ = 0;
    rd_bank_r_ = 0;
    rd_row_r_ = 0;
    rd_col_r_ = 0;
    rd_is_rmw_r_ = false;
    rd_cb_ = nullptr;
    rd_arg_ = nullptr;
    wr_stage_ = 0;
    txn_bank_r_ = 0;
    txn_row_r_ = 0;
    txn_col_r_ = 0;
    txn_cb_ = nullptr;
    txn_arg_ = nullptr;
    rsp_valid_r_ = false;
    rsp_cb_ = nullptr;
    rsp_arg_ = nullptr;
    pending_cbs_.clear();
    train_count_ = 0;
    train_done_ = false;
    phy_read_pending_ = false;
    phy_read_delay_ = 0;
    phy_rd_valid_ = false;
  }

  void tick(const Request* incoming) {
    this->retry_pending_callbacks();

    const bool pre_state_train = (state_ == ST_TRAIN);
    const uint8_t pre_state = state_;
    const uint8_t pre_rd_stage = rd_stage_;
    const bool pre_cmd_valid = cmd_valid_r_;
    const uint8_t pre_cmd_type = cmd_type_r_;
    const uint32_t pre_cmd_bank = cmd_bank_r_;
    const uint32_t pre_cmd_row = cmd_row_r_;
    const uint32_t pre_cmd_col = cmd_col_r_;
    const int pre_cmd_req_idx = cmd_req_idx_;
    const uint8_t pre_cmd_aux = cmd_aux_r_;
    const bool pre_wr_valid = wr_valid_r_;
    const bool pre_rd_ready = (pre_rd_stage == 1) || (pre_rd_stage == 2);
    const bool pre_rd_valid = phy_rd_valid_;
    const bool pre_train_done = train_done_;
    const bool pre_refresh_req = refresh_req_r_;
    const bool pre_refresh_pending = refresh_pending_r_;
    const bool pre_rsp_valid = rsp_valid_r_;
    const uint32_t now = cyc_;

    bool rsp_ready = true;
    if (pre_rsp_valid) {
      rsp_ready = rsp_cb_ ? rsp_cb_(rsp_arg_) : true;
    }

    const Sched sched = this->compute_schedule();

    int accept_idx = -1;
    for (int i = 0; i < REQ_DEPTH; ++i) {
      if (!q_[i].valid) {
        accept_idx = i;
        break;
      }
    }
    bool req_col_ok = true;
    if (incoming) {
      req_col_ok = parse_col(incoming->addr) < DATA_COLS;
    }
    const bool req_ready = (pre_state == ST_RUN) && (accept_idx >= 0)
        && req_col_ok && !pre_refresh_pending;
    const bool accept_req = incoming && req_ready;

    // Capture the queue entry used by a command that fires this edge before
    // the queue is updated.
    const bool fire_cmd = pre_cmd_valid
        && ((pre_cmd_type != CMD_WR) || pre_wr_valid);
    bool fire_q_write = false;
    ResponseCallback fire_q_cb = nullptr;
    void* fire_q_arg = nullptr;
    if (fire_cmd && (pre_cmd_type == CMD_RD || pre_cmd_type == CMD_WR)) {
      if (pre_cmd_aux == AK_QUEUE) {
        fire_q_write = q_[pre_cmd_req_idx].write;
        fire_q_cb = q_[pre_cmd_req_idx].cb;
        fire_q_arg = q_[pre_cmd_req_idx].arg;
      }
    }

    cyc_ = now + 1;

    if (REFRESH_TIMER_ENABLE && pre_state == ST_RUN) {
      const uint32_t interval = (T_REFI > 1) ? T_REFI : 2;
      if (refresh_count_ >= interval - 1) {
        refresh_count_ = 0;
        refresh_req_r_ = true;
      } else {
        ++refresh_count_;
        refresh_req_r_ = false;
      }
    } else {
      refresh_count_ = 0;
      refresh_req_r_ = false;
    }

    if (pre_refresh_req && pre_state == ST_RUN) {
      refresh_pending_r_ = true;
    }

    if (pre_rsp_valid && rsp_ready) {
      rsp_valid_r_ = false;
    }

    if (pre_rd_stage == 4) {
      if (rd_is_rmw_r_) {
        txn_bank_r_ = rd_bank_r_;
        txn_row_r_ = rd_row_r_;
        txn_col_r_ = rd_col_r_;
        txn_cb_ = rd_cb_;
        txn_arg_ = rd_arg_;
        wr_stage_ = 1;
      } else {
        rsp_valid_r_ = true;
        rsp_cb_ = rd_cb_;
        rsp_arg_ = rd_arg_;
      }
      rd_stage_ = 0;
    } else if (pre_rd_ready && pre_rd_valid) {
      if (pre_rd_stage == 1) {
        rd_stage_ = ECC_ENABLE ? 3 : 4;
      } else if (pre_rd_stage == 2) {
        rd_stage_ = 4;
      }
    }

    if (fire_cmd) {
      cmd_valid_r_ = false;
      wr_valid_r_ = false;
      switch (pre_cmd_type) {
      case CMD_ACT:
        bank_open_[pre_cmd_bank] = true;
        bank_row_[pre_cmd_bank] = pre_cmd_row;
        act_valid_[pre_cmd_bank] = true;
        act_time_[pre_cmd_bank] = now;
        last_act_valid_ = true;
        last_act_time_ = now;
        last_act_bank_ = pre_cmd_bank;
        act_hist_time_[3] = act_hist_time_[2];
        act_hist_time_[2] = act_hist_time_[1];
        act_hist_time_[1] = act_hist_time_[0];
        act_hist_time_[0] = now;
        act_hist_valid_[3] = act_hist_valid_[2];
        act_hist_valid_[2] = act_hist_valid_[1];
        act_hist_valid_[1] = act_hist_valid_[0];
        act_hist_valid_[0] = true;
        break;
      case CMD_PRE:
        bank_open_[pre_cmd_bank] = false;
        pre_valid_[pre_cmd_bank] = true;
        pre_time_[pre_cmd_bank] = now;
        break;
      case CMD_RD:
        last_rd_valid_ = true;
        last_rd_time_ = now;
        last_rd_bank_ = pre_cmd_bank;
        rd_bank_valid_[pre_cmd_bank] = true;
        rd_bank_time_[pre_cmd_bank] = now;
        if (pre_cmd_aux == AK_RD_CHECK) {
          rd_stage_ = 2;
        } else {
          q_[pre_cmd_req_idx].valid = false;
          rd_is_rmw_r_ = fire_q_write;
          rd_bank_r_ = pre_cmd_bank;
          rd_row_r_ = pre_cmd_row;
          rd_col_r_ = pre_cmd_col;
          rd_cb_ = fire_q_cb;
          rd_arg_ = fire_q_arg;
          rd_stage_ = 1;
        }
        break;
      case CMD_WR:
        last_wr_valid_ = true;
        last_wr_time_ = now;
        last_wr_bank_ = pre_cmd_bank;
        wr_bank_valid_[pre_cmd_bank] = true;
        wr_bank_time_[pre_cmd_bank] = now;
        if (pre_cmd_aux == AK_WR_CHECK) {
          wr_stage_ = 0;
          this->finish_write(txn_cb_, txn_arg_);
        } else if (pre_cmd_aux == AK_TXN_DATA_WR) {
          wr_stage_ = ECC_ENABLE ? 2 : 0;
          if (!ECC_ENABLE) {
            this->finish_write(txn_cb_, txn_arg_);
          }
        } else {
          q_[pre_cmd_req_idx].valid = false;
          txn_bank_r_ = pre_cmd_bank;
          txn_row_r_ = pre_cmd_row;
          txn_col_r_ = pre_cmd_col;
          txn_cb_ = fire_q_cb;
          txn_arg_ = fire_q_arg;
          wr_stage_ = ECC_ENABLE ? 2 : 0;
          if (!ECC_ENABLE) {
            this->finish_write(txn_cb_, txn_arg_);
          }
        }
        break;
      case CMD_REF:
        last_ref_valid_ = true;
        last_ref_time_ = now;
        if (pre_state == ST_INIT) {
          state_ = ST_RUN;
        } else {
          refresh_pending_r_ = false;
        }
        break;
      default:
        break;
      }
    }

    if (pre_state_train && pre_train_done) {
      state_ = ST_INIT;
    }

    if (accept_req) {
      QEntry& entry = q_[accept_idx];
      entry = QEntry{};
      entry.valid = true;
      entry.write = incoming->is_write;
      entry.partial = incoming->partial;
      const uint64_t block = (incoming->addr - WINDOW_BASE) / BLOCK_BYTES;
      entry.col = static_cast<uint32_t>(block) & ((1u << DATA_COL_BITS) - 1);
      entry.bank = static_cast<uint32_t>(block >> DATA_COL_BITS) & (NUM_BANKS - 1);
      entry.row = static_cast<uint32_t>(block >> (DATA_COL_BITS + BANK_BITS))
          & ((1u << ROW_BITS) - 1);
      entry.seq = seq_next_;
      entry.cb = incoming->cb;
      entry.arg = incoming->arg;
      ++seq_next_;
    }

    if (!pre_cmd_valid && sched.valid) {
      cmd_valid_r_ = true;
      cmd_type_r_ = sched.type;
      cmd_bank_r_ = sched.bank;
      cmd_row_r_ = sched.row;
      cmd_col_r_ = sched.col;
      cmd_req_idx_ = sched.req_idx;
      cmd_aux_r_ = sched.aux;
      wr_valid_r_ = (sched.type == CMD_WR);
    }

    // Behavioral PHY step, matching DramPhyModel in sim/rtlsim/processor.cpp.
    if (pre_state_train) {
      if (train_count_ < TRAIN_CYCLES) {
        ++train_count_;
      }
      train_done_ = (train_count_ >= TRAIN_CYCLES);
    } else {
      train_count_ = 0;
      train_done_ = false;
    }
    if (phy_rd_valid_ && pre_rd_ready) {
      phy_rd_valid_ = false;
    }
    if (phy_read_pending_) {
      if (phy_read_delay_ > 0) {
        --phy_read_delay_;
      }
      if (phy_read_delay_ == 0) {
        phy_rd_valid_ = true;
        phy_read_pending_ = false;
      }
    }
    if (pre_cmd_valid) {
      if (pre_cmd_type == CMD_RD) {
        phy_read_pending_ = true;
        phy_read_delay_ = READ_LATENCY;
      }
    }
  }

private:
  uint32_t parse_col(uint64_t addr) const {
    if (!contains(addr)) {
      return DATA_COLS;
    }
    const uint64_t block = (addr - WINDOW_BASE) / BLOCK_BYTES;
    return static_cast<uint32_t>(block) & ((1u << DATA_COL_BITS) - 1);
  }

  bool rd_check_issue_ok(uint32_t now) const {
    const uint32_t bank = rd_bank_r_;
    if (!bank_open_[bank] || bank_row_[bank] != rd_row_r_) {
      return false;
    }
    if (!act_valid_[bank] || (now - act_time_[bank] < T_RCD)) {
      return false;
    }
    if (last_wr_valid_) {
      const uint32_t wait = bank_group(bank) == bank_group(last_wr_bank_)
          ? T_WTR_L : T_WTR_S;
      if (now - last_wr_time_ < wait) {
        return false;
      }
    }
    if (last_rd_valid_) {
      const uint32_t wait = bank_group(bank) == bank_group(last_rd_bank_)
          ? T_CCD_L : T_CCD_S;
      if (now - last_rd_time_ < wait) {
        return false;
      }
    }
    return rd_is_rmw_r_ || !rsp_valid_r_;
  }

  bool txn_wr_issue_ok(uint32_t now) const {
    const uint32_t bank = txn_bank_r_;
    if (!bank_open_[bank] || bank_row_[bank] != txn_row_r_) {
      return false;
    }
    if (!act_valid_[bank] || (now - act_time_[bank] < T_RCD)) {
      return false;
    }
    if (last_rd_valid_) {
      const uint32_t wait = bank_group(bank) == bank_group(last_rd_bank_)
          ? T_RTW_L : T_RTW_S;
      if (now - last_rd_time_ < wait) {
        return false;
      }
    }
    if (last_wr_valid_) {
      const uint32_t wait = bank_group(bank) == bank_group(last_wr_bank_)
          ? T_CCD_L : T_CCD_S;
      if (now - last_wr_time_ < wait) {
        return false;
      }
    }
    return true;
  }

  Sched compute_schedule() const {
    Sched sched;
    bool blocked = false;
    bool read_hit_valid = false;
    bool read_miss_valid = false;
    bool write_hit_valid = false;
    bool write_miss_valid = false;
    int read_hit_idx = 0;
    int read_miss_idx = 0;
    int write_hit_idx = 0;
    int write_miss_idx = 0;
    uint32_t read_hit_seq = 0xffffffffu;
    uint32_t read_miss_seq = 0xffffffffu;
    uint32_t write_hit_seq = 0xffffffffu;
    uint32_t write_miss_seq = 0xffffffffu;
    int write_count = 0;

    for (int i = 0; i < REQ_DEPTH; ++i) {
      if (!q_[i].valid) {
        continue;
      }
      blocked = false;
      for (int j = 0; j < REQ_DEPTH; ++j) {
        if (q_[j].valid && q_[j].seq < q_[i].seq
            && q_[j].bank == q_[i].bank
            && q_[j].row == q_[i].row
            && q_[j].col == q_[i].col) {
          blocked = true;
        }
      }
      if (q_[i].write) {
        ++write_count;
      }
      if (blocked) {
        continue;
      }
      const bool open_hit = bank_open_[q_[i].bank]
          && bank_row_[q_[i].bank] == q_[i].row;
      if (q_[i].write) {
        if (open_hit) {
          if (!write_hit_valid || q_[i].seq < write_hit_seq) {
            write_hit_valid = true;
            write_hit_idx = i;
            write_hit_seq = q_[i].seq;
          }
        } else if (!write_miss_valid || q_[i].seq < write_miss_seq) {
          write_miss_valid = true;
          write_miss_idx = i;
          write_miss_seq = q_[i].seq;
        }
      } else if (open_hit) {
        if (!read_hit_valid || q_[i].seq < read_hit_seq) {
          read_hit_valid = true;
          read_hit_idx = i;
          read_hit_seq = q_[i].seq;
        }
      } else if (!read_miss_valid || q_[i].seq < read_miss_seq) {
        read_miss_valid = true;
        read_miss_idx = i;
        read_miss_seq = q_[i].seq;
      }
    }

    const bool sel_read_valid = read_hit_valid || read_miss_valid;
    const int sel_read_idx = read_hit_valid ? read_hit_idx : read_miss_idx;
    const bool sel_write_valid = write_hit_valid || write_miss_valid;
    const int sel_write_idx = write_hit_valid ? write_hit_idx : write_miss_idx;
    const bool drain_mode = (write_count >= WRITE_DRAIN_THRESHOLD) || !sel_read_valid;

    bool pick_valid = false;
    bool pick_write = false;
    int pick_idx = 0;
    if (drain_mode && sel_write_valid) {
      pick_valid = true;
      pick_write = true;
      pick_idx = sel_write_idx;
    } else if (sel_read_valid) {
      pick_valid = true;
      pick_write = false;
      pick_idx = sel_read_idx;
    } else if (sel_write_valid) {
      pick_valid = true;
      pick_write = true;
      pick_idx = sel_write_idx;
    }

    const uint32_t pick_bank = q_[pick_idx].bank;
    const uint32_t pick_row = q_[pick_idx].row;
    const uint32_t pick_col = q_[pick_idx].col;
    const bool pick_partial = q_[pick_idx].partial;
    const uint32_t pick_group = bank_group(pick_bank);
    const uint32_t now = cyc_;

    if (state_ == ST_INIT && !cmd_valid_r_) {
      sched.valid = true;
      sched.type = CMD_REF;
    } else if (state_ == ST_RUN && !cmd_valid_r_) {
      if (rd_stage_ == 3) {
        if (this->rd_check_issue_ok(now)) {
          sched.valid = true;
          sched.type = CMD_RD;
          sched.bank = rd_bank_r_;
          sched.row = rd_row_r_;
          sched.col = CHECK_COL;
          sched.aux = AK_RD_CHECK;
        }
      } else if (wr_stage_ != 0) {
        if (this->txn_wr_issue_ok(now)) {
          sched.valid = true;
          sched.type = CMD_WR;
          sched.bank = txn_bank_r_;
          sched.row = txn_row_r_;
          if (wr_stage_ == 1) {
            sched.col = txn_col_r_;
            sched.aux = AK_TXN_DATA_WR;
          } else {
            sched.col = CHECK_COL;
            sched.aux = AK_WR_CHECK;
          }
        }
      } else if (rd_stage_ == 0 && wr_stage_ == 0) {
        if (refresh_pending_r_) {
          bool ref_bank_found = false;
          uint32_t ref_bank = 0;
          for (int b = 0; b < NUM_BANKS; ++b) {
            if (bank_open_[b] && !ref_bank_found) {
              ref_bank_found = true;
              ref_bank = b;
            }
          }
          if (ref_bank_found) {
            if (act_valid_[ref_bank] && (now - act_time_[ref_bank] >= T_RAS)
                && (!rd_bank_valid_[ref_bank]
                    || (now - rd_bank_time_[ref_bank] >= T_RTP))
                && (!wr_bank_valid_[ref_bank]
                    || (now - wr_bank_time_[ref_bank] >= T_WR))) {
              sched.valid = true;
              sched.type = CMD_PRE;
              sched.bank = ref_bank;
            }
          } else {
            bool pre_ok = true;
            for (int b = 0; b < NUM_BANKS; ++b) {
              if (pre_valid_[b] && (now - pre_time_[b] < T_RPAB)) {
                pre_ok = false;
              }
            }
            const bool ref_ok = !last_ref_valid_ || (now - last_ref_time_ >= T_RFC);
            if (pre_ok && ref_ok) {
              sched.valid = true;
              sched.type = CMD_REF;
            }
          }
        } else if (pick_valid) {
          if (bank_open_[pick_bank]) {
            if (bank_row_[pick_bank] == pick_row) {
              if (pick_write && !pick_partial) {
                if (act_valid_[pick_bank]
                    && (now - act_time_[pick_bank] >= T_RCD)
                    && (!last_rd_valid_
                        || (now - last_rd_time_ >=
                            (pick_group == bank_group(last_rd_bank_) ? T_RTW_L : T_RTW_S)))
                    && (!last_wr_valid_
                        || (now - last_wr_time_ >=
                            (pick_group == bank_group(last_wr_bank_) ? T_CCD_L : T_CCD_S)))) {
                  sched.valid = true;
                  sched.type = CMD_WR;
                  sched.bank = pick_bank;
                  sched.row = pick_row;
                  sched.col = pick_col;
                  sched.req_idx = pick_idx;
                  sched.aux = AK_QUEUE;
                }
              } else {
                if (!rsp_valid_r_ && act_valid_[pick_bank]
                    && (now - act_time_[pick_bank] >= T_RCD)
                    && (!last_wr_valid_
                        || (now - last_wr_time_ >=
                            (pick_group == bank_group(last_wr_bank_) ? T_WTR_L : T_WTR_S)))
                    && (!last_rd_valid_
                        || (now - last_rd_time_ >=
                            (pick_group == bank_group(last_rd_bank_) ? T_CCD_L : T_CCD_S)))) {
                  sched.valid = true;
                  sched.type = CMD_RD;
                  sched.bank = pick_bank;
                  sched.row = pick_row;
                  sched.col = pick_col;
                  sched.req_idx = pick_idx;
                  sched.aux = AK_QUEUE;
                }
              }
            } else if (act_valid_[pick_bank]
                       && (now - act_time_[pick_bank] >= T_RAS)
                       && (!rd_bank_valid_[pick_bank]
                           || (now - rd_bank_time_[pick_bank] >= T_RTP))
                       && (!wr_bank_valid_[pick_bank]
                           || (now - wr_bank_time_[pick_bank] >= T_WR))) {
              sched.valid = true;
              sched.type = CMD_PRE;
              sched.bank = pick_bank;
            }
          } else if ((!pre_valid_[pick_bank]
                      || (now - pre_time_[pick_bank] >= T_RP))
                     && (!act_valid_[pick_bank]
                         || (now - act_time_[pick_bank] >= T_RC))
                     && (!last_ref_valid_ || (now - last_ref_time_ >= T_RFC))
                     && (!last_act_valid_
                         || (now - last_act_time_ >=
                             (pick_group == bank_group(last_act_bank_) ? T_RRD_L : T_RRD_S)))
                     && (!act_hist_valid_[3]
                         || (now - act_hist_time_[3] >= T_FAW))) {
            sched.valid = true;
            sched.type = CMD_ACT;
            sched.bank = pick_bank;
            sched.row = pick_row;
          }
        }
      }
    }
    return sched;
  }

  void finish_write(ResponseCallback cb, void* arg) {
    if (!cb) {
      return;
    }
    if (!cb(arg)) {
      pending_cbs_.emplace_back(cb, arg);
    }
  }

  void retry_pending_callbacks() {
    for (size_t i = 0; i < pending_cbs_.size();) {
      if (pending_cbs_[i].first(pending_cbs_[i].second)) {
        pending_cbs_.erase(pending_cbs_.begin() + i);
      } else {
        ++i;
      }
    }
  }

  uint8_t state_ = ST_TRAIN;
  uint32_t cyc_ = 0;
  QEntry q_[REQ_DEPTH];
  uint32_t seq_next_ = 0;
  std::array<bool, NUM_BANKS> bank_open_{};
  std::array<uint32_t, NUM_BANKS> bank_row_{};
  std::array<bool, NUM_BANKS> act_valid_{};
  std::array<uint32_t, NUM_BANKS> act_time_{};
  std::array<bool, NUM_BANKS> pre_valid_{};
  std::array<uint32_t, NUM_BANKS> pre_time_{};
  std::array<bool, NUM_BANKS> wr_bank_valid_{};
  std::array<uint32_t, NUM_BANKS> wr_bank_time_{};
  std::array<bool, NUM_BANKS> rd_bank_valid_{};
  std::array<uint32_t, NUM_BANKS> rd_bank_time_{};
  bool last_rd_valid_ = false;
  uint32_t last_rd_time_ = 0;
  uint32_t last_rd_bank_ = 0;
  bool last_wr_valid_ = false;
  uint32_t last_wr_time_ = 0;
  uint32_t last_wr_bank_ = 0;
  bool last_act_valid_ = false;
  uint32_t last_act_time_ = 0;
  uint32_t last_act_bank_ = 0;
  std::array<bool, 4> act_hist_valid_{};
  std::array<uint32_t, 4> act_hist_time_{};
  bool last_ref_valid_ = false;
  uint32_t last_ref_time_ = 0;
  bool refresh_pending_r_ = false;
  uint32_t refresh_count_ = 0;
  bool refresh_req_r_ = false;
  bool cmd_valid_r_ = false;
  uint8_t cmd_type_r_ = CMD_NOP;
  uint32_t cmd_bank_r_ = 0;
  uint32_t cmd_row_r_ = 0;
  uint32_t cmd_col_r_ = 0;
  int cmd_req_idx_ = 0;
  uint8_t cmd_aux_r_ = AK_QUEUE;
  bool wr_valid_r_ = false;
  uint8_t rd_stage_ = 0;
  uint32_t rd_bank_r_ = 0;
  uint32_t rd_row_r_ = 0;
  uint32_t rd_col_r_ = 0;
  bool rd_is_rmw_r_ = false;
  ResponseCallback rd_cb_ = nullptr;
  void* rd_arg_ = nullptr;
  uint8_t wr_stage_ = 0;
  uint32_t txn_bank_r_ = 0;
  uint32_t txn_row_r_ = 0;
  uint32_t txn_col_r_ = 0;
  ResponseCallback txn_cb_ = nullptr;
  void* txn_arg_ = nullptr;
  bool rsp_valid_r_ = false;
  ResponseCallback rsp_cb_ = nullptr;
  void* rsp_arg_ = nullptr;
  std::vector<std::pair<ResponseCallback, void*>> pending_cbs_;
  int train_count_ = 0;
  bool train_done_ = false;
  bool phy_read_pending_ = false;
  int phy_read_delay_ = 0;
  bool phy_rd_valid_ = false;
};

// Multi-channel wrapper around one timing model per DRAM channel. The low
// block-address bits select the channel and are stripped before the channel
// model sees its local 512 MiB block address, matching VX_dram_attach.
class DramCtrlModel {
public:
  typedef DramCtrlChannel::Request Request;
  typedef DramCtrlChannel::ResponseCallback ResponseCallback;

  static constexpr int NUM_CHANNELS = VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS;
  static constexpr int DATA_COLS = 8;
  static constexpr int DATA_COL_BITS = 3;
  static constexpr int BANK_BITS = dram_ctrl_clog2(
      VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS
      * VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP);
  static constexpr int ROW_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS;
  static constexpr int ADDR_WIDTH = DATA_COL_BITS + BANK_BITS + ROW_BITS;
  static constexpr int CHANNEL_BITS = dram_ctrl_clog2(NUM_CHANNELS);
  static constexpr uint64_t BLOCK_BYTES = 64;
  static constexpr uint64_t WINDOW_BASE = VX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR;
  static constexpr uint64_t WINDOW_END =
      WINDOW_BASE + (uint64_t(1) << (ADDR_WIDTH + CHANNEL_BITS)) * BLOCK_BYTES;

  DramCtrlModel() { reset(); }

  static bool contains(uint64_t addr) {
    return addr >= WINDOW_BASE && addr < WINDOW_END;
  }

  static uint32_t channel_of(uint64_t addr) {
    const uint64_t block = (addr - WINDOW_BASE) / BLOCK_BYTES;
    return static_cast<uint32_t>(block & (NUM_CHANNELS - 1));
  }

  static uint64_t local_addr(uint64_t addr) {
    const uint64_t block = (addr - WINDOW_BASE) / BLOCK_BYTES;
    return WINDOW_BASE + ((block >> CHANNEL_BITS) * BLOCK_BYTES);
  }

  bool can_accept(uint64_t addr) const {
    if (!contains(addr)) {
      return false;
    }
    return channels_[channel_of(addr)].can_accept(local_addr(addr));
  }

  void reset() {
    for (auto& channel : channels_) {
      channel.reset();
    }
  }

  void tick(const Request* const* incoming) {
    for (int i = 0; i < NUM_CHANNELS; ++i) {
      channels_[i].tick(incoming ? incoming[i] : nullptr);
    }
  }

private:
  std::array<DramCtrlChannel, NUM_CHANNELS> channels_;
};

} // namespace vortex
