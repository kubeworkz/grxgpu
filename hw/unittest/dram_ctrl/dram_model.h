#pragma once

#include "dram_types.h"
#include <cstdint>
#include <deque>
#include <unordered_map>

// Behavioural DRAM behind the PHY boundary. Each physical column is a 64 B
// block. Data columns 0..7 hold data blocks; the reserved check column 8 holds
// the eight 8-byte check entries for that row. ECC checking is the
// controller's job.
class DramModel {
public:
  static constexpr int READ_LATENCY = 3;
  static constexpr int TRAIN_CYCLES = 4;

  DramModel();

  bool cmd_ready() const { return true; }
  bool wr_ready() const {
    return !force_backpressure_ && ((cycle_count_ % 4) == 0);
  }
  void set_wr_backpressure(bool enable) { force_backpressure_ = enable; }
  uint64_t wr_stall_cycles() const { return wr_stall_cycles_; }
  uint64_t wr_accept_count() const { return wr_accept_count_; }
  bool rd_valid() const { return rd_valid_; }
  const Block& rd_data() const { return rd_data_; }
  bool phy_train_done() const { return phy_train_done_; }
  bool training_done() const { return training_complete_; }

  void step(const Sample& s);
  // Flip a bit in a data word's bit (0..63) or its stored check byte
  // (64..71) in the reserved check column.
  void corrupt(int bank, int row, int col, int word, int bit);
  Block data_block(int bank, int row, int col) const;
  Block check_block(int bank, int row) const;

private:
  static uint64_t index_of(int bank, int row, int col);
  [[noreturn]] void fail(const char* what) const;

  std::unordered_map<uint64_t, Block> mem_;

  int train_count_ = 0;
  bool phy_train_done_ = false;
  bool training_complete_ = false;

  struct PendingRead {
    Block block = {};
    int delay = 0;
  };
  std::deque<PendingRead> pending_reads_;

  bool rd_valid_ = false;
  Block rd_data_ = {};

  uint64_t cycle_count_ = 0;
  bool force_backpressure_ = false;
  bool wr_stall_active_ = false;
  uint8_t stall_bank_ = 0;
  uint16_t stall_row_ = 0;
  uint8_t stall_col_ = 0;
  Block stall_data_ = {};
  uint64_t stall_be_ = 0;
  uint64_t wr_stall_cycles_ = 0;
  uint64_t wr_accept_count_ = 0;
};
