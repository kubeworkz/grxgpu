#pragma once

#include "dram_types.h"
#include <cstdint>
#include <vector>

// Behavioural DRAM behind the PHY boundary. It stores 72-bit codewords and
// returns the stored codeword on a read; ECC checking is the controller's job.
class DramModel {
public:
  struct Codeword {
    uint64_t data = 0;
    uint8_t ecc = 0;
  };

  static constexpr int READ_LATENCY = 3;
  static constexpr int TRAIN_CYCLES = 4;

  DramModel();

  bool cmd_ready() const { return true; }
  bool wr_ready() const {
    return !force_wr_backpressure_ && ((cycle_count_ % 4) == 0);
  }
  void set_wr_backpressure(bool enable) { force_wr_backpressure_ = enable; }
  uint64_t wr_stall_cycles() const { return wr_stall_cycles_; }
  uint64_t wr_accept_count() const { return wr_accept_count_; }
  bool rd_valid() const { return rd_valid_; }
  uint64_t rd_data() const { return rd_data_; }
  uint8_t rd_ecc() const { return rd_ecc_; }
  bool phy_train_done() const { return phy_train_done_; }
  bool training_done() const { return training_complete_; }

  void step(const Sample& s);
  void corrupt(int bank, int row, int col, int bit);
  Codeword stored(int bank, int row, int col) const;

private:
  static int index_of(int bank, int row, int col);
  [[noreturn]] void fail(const char* what) const;

  std::vector<Codeword> mem_;

  int train_count_ = 0;
  bool phy_train_done_ = false;
  bool training_complete_ = false;

  bool read_pending_ = false;
  int read_delay_ = 0;
  Codeword read_word_;

  bool rd_valid_ = false;
  uint64_t rd_data_ = 0;
  uint8_t rd_ecc_ = 0;

  uint64_t cycle_count_ = 0;
  bool force_wr_backpressure_ = false;
  bool wr_stall_active_ = false;
  uint8_t stall_bank_ = 0;
  uint16_t stall_row_ = 0;
  uint8_t stall_col_ = 0;
  uint64_t stall_data_ = 0;
  uint8_t stall_ecc_ = 0;
  uint64_t wr_stall_cycles_ = 0;
  uint64_t wr_accept_count_ = 0;
};
