#include "dram_model.h"
#include <cstdio>
#include <cstdlib>

DramModel::DramModel() = default;

uint64_t DramModel::index_of(int bank, int row, int col) {
  return (static_cast<uint64_t>(bank) * NUM_ROWS + row) * NUM_COLS + col;
}

void DramModel::fail(const char* what) const {
  std::fprintf(stderr, "DRAM MODEL ERROR: %s\n", what);
  std::abort();
}

Block DramModel::data_block(int bank, int row, int col) const {
  const auto it = mem_.find(index_of(bank, row, col));
  return it == mem_.end() ? Block{} : it->second;
}

Block DramModel::check_block(int bank, int row) const {
  const auto it = mem_.find(index_of(bank, row, CHECK_COL));
  return it == mem_.end() ? Block{} : it->second;
}

void DramModel::corrupt(int bank, int row, int col, int word, int bit) {
  if (col < 0 || col >= DATA_COLS || word < 0 || word >= NUM_WORDS) {
    fail("corrupt block/word out of range");
  }
  if (bit < WORD_WIDTH) {
    Block& data = mem_[index_of(bank, row, col)];
    data[word * 8 + (bit / 8)] ^= static_cast<uint8_t>(1u << (bit % 8));
  } else if (bit < WORD_WIDTH + WORD_ECC) {
    Block& check = mem_[index_of(bank, row, CHECK_COL)];
    const int byte_index = col * NUM_WORDS + word;
    check[byte_index] ^= static_cast<uint8_t>(
        1u << (bit - WORD_WIDTH));
  } else {
    fail("corrupt bit out of range");
  }
}

void DramModel::step(const Sample& s) {
  ++cycle_count_;

  if (s.phy_train_req) {
    if (train_count_ < TRAIN_CYCLES) {
      ++train_count_;
    }
    phy_train_done_ = (train_count_ >= TRAIN_CYCLES);
    if (phy_train_done_) {
      training_complete_ = true;
    }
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

  const bool cmd_hs = s.cmd_valid && cmd_ready();
  const bool wr_cmd = cmd_hs && s.cmd_type == CMD_WR;

  if (wr_stall_active_) {
    if (!(wr_cmd && s.wr_valid)) {
      fail("stalled write was dropped before wr_ready");
    }
    if (s.cmd_bank != stall_bank_ || s.cmd_row != stall_row_ ||
        s.cmd_col != stall_col_ || s.wr_data != stall_data_ ||
        s.wr_be != stall_be_) {
      fail("write command/data changed while wr_ready was low");
    }
  }

  if (wr_cmd && s.wr_valid && !s.wr_ready) {
    if (!wr_stall_active_) {
      wr_stall_active_ = true;
      stall_bank_ = s.cmd_bank;
      stall_row_ = s.cmd_row;
      stall_col_ = s.cmd_col;
      stall_data_ = s.wr_data;
      stall_be_ = s.wr_be;
    }
    ++wr_stall_cycles_;
    return;
  }

  if (wr_stall_active_ && wr_cmd && s.wr_valid && s.wr_ready) {
    wr_stall_active_ = false;
  }

  if (!cmd_hs) {
    return;
  }

  switch (s.cmd_type) {
  case CMD_WR:
    if (s.wr_valid && s.wr_ready) {
      Block& block = mem_[index_of(s.cmd_bank, s.cmd_row, s.cmd_col)];
      for (int i = 0; i < BLOCK_BYTES; ++i) {
        if ((s.wr_be >> i) & 1ULL) {
          block[i] = s.wr_data[i];
        }
      }
      ++wr_accept_count_;
    }
    break;
  case CMD_RD: {
    const auto it = mem_.find(index_of(s.cmd_bank, s.cmd_row, s.cmd_col));
    const Block block = it == mem_.end() ? Block{} : it->second;
    pending_reads_.push_back(PendingRead{block, READ_LATENCY});
    break;
  }
  case CMD_ACT:
  case CMD_PRE:
  case CMD_REF:
  case CMD_NOP:
    break;
  default:
    fail("illegal command type");
  }
}
