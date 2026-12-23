#include "dram_model.h"
#include <cstdio>
#include <cstdlib>

DramModel::DramModel()
    : mem_(static_cast<size_t>(NUM_BANKS) * NUM_ROWS * NUM_COLS) {
}

int DramModel::index_of(int bank, int row, int col) {
  return (bank * NUM_ROWS + row) * NUM_COLS + col;
}

void DramModel::fail(const char* what) const {
  std::fprintf(stderr, "DRAM MODEL ERROR: %s\n", what);
  std::abort();
}

DramModel::Codeword DramModel::stored(int bank, int row, int col) const {
  return mem_[index_of(bank, row, col)];
}

void DramModel::corrupt(int bank, int row, int col, int bit) {
  Codeword& cw = mem_[index_of(bank, row, col)];
  if (bit < DATA_WIDTH) {
    cw.data ^= (uint64_t(1) << bit);
  } else if (bit < DATA_WIDTH + ECC_WIDTH) {
    cw.ecc ^= static_cast<uint8_t>(1u << (bit - DATA_WIDTH));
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

  if (read_pending_) {
    if (read_delay_ > 0) {
      --read_delay_;
    }
    if (read_delay_ == 0) {
      rd_valid_ = true;
      rd_data_ = read_word_.data;
      rd_ecc_ = read_word_.ecc;
      read_pending_ = false;
    }
  }

  const bool cmd_hs = s.cmd_valid && cmd_ready();
  const bool wr_cmd = cmd_hs && s.cmd_type == CMD_WR;

  if (wr_stall_active_) {
    if (!(wr_cmd && s.wr_valid)) {
      fail("stalled write was dropped before wr_ready");
    }
    if (s.cmd_bank != stall_bank_ || s.cmd_row != stall_row_ ||
        s.cmd_col != stall_col_ || s.wr_data != stall_data_ ||
        s.wr_ecc != stall_ecc_) {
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
      stall_ecc_ = s.wr_ecc;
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
      mem_[index_of(s.cmd_bank, s.cmd_row, s.cmd_col)].data = s.wr_data;
      mem_[index_of(s.cmd_bank, s.cmd_row, s.cmd_col)].ecc = s.wr_ecc;
      ++wr_accept_count_;
    }
    break;
  case CMD_RD:
    if (read_pending_ || rd_valid_) {
      fail("read accepted while a read response is pending");
    }
    read_word_ = mem_[index_of(s.cmd_bank, s.cmd_row, s.cmd_col)];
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
