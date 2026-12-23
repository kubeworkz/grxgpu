#pragma once

#include "dram_types.h"
#include <cstdint>
#include <vector>

enum CheckRule : uint32_t {
  RULE_TRAINING    = 1u << 0,
  RULE_INIT_REF    = 1u << 1,
  RULE_TRFC        = 1u << 2,
  RULE_ROW_STATE   = 1u << 3,
  RULE_TRP         = 1u << 4,
  RULE_TRAS        = 1u << 5,
  RULE_TRCD        = 1u << 6,
  RULE_TWR         = 1u << 7,
  RULE_TWTR        = 1u << 8,
  RULE_TRTW        = 1u << 9,
  RULE_WR_DATA     = 1u << 10,
  RULE_REF_CLOSED  = 1u << 11,
  RULE_REF_TRP     = 1u << 12,
  RULE_WR_BE       = 1u << 13,
  RULE_CHECK_COL   = 1u << 14,
  RULE_CHECK_LANE  = 1u << 15,
  RULE_TRC         = 1u << 16,
  RULE_FAW         = 1u << 17,
  RULE_TCCD        = 1u << 18,
  RULE_TRRD        = 1u << 19,
  RULE_TRTP        = 1u << 20,
};

struct CmdLogEntry {
  uint64_t cycle = 0;
  uint8_t type = 0;
  uint8_t bank = 0;
  uint16_t row = 0;
  uint8_t col = 0;
};

// Protocol checker on the DRAM command bus. It tracks open rows, training and
// init ordering, and the access timings that the controller must respect.
class ProtocolChecker {
public:
  explicit ProtocolChecker(uint32_t weak_mask = 0);

  void check_cycle(const Sample& s);

  uint64_t act_count() const { return act_count_; }
  uint64_t pre_count() const { return pre_count_; }
  uint64_t rd_count() const { return rd_count_; }
  uint64_t wr_count() const { return wr_count_; }
  uint64_t ref_count() const { return ref_count_; }
  bool init_ref_seen() const { return init_ref_seen_; }
  const std::vector<CmdLogEntry>& commands() const { return commands_; }

private:
  [[noreturn]] void fail(const Sample& s, const char* what) const;
  bool weakened(uint32_t rule) const { return (weak_mask_ & rule) != 0; }

  uint32_t weak_mask_ = 0;

  bool bank_open_[NUM_BANKS] = {};
  uint16_t bank_row_[NUM_BANKS] = {};
  bool act_valid_[NUM_BANKS] = {};
  int64_t act_time_[NUM_BANKS] = {};
  bool pre_valid_[NUM_BANKS] = {};
  int64_t pre_time_[NUM_BANKS] = {};
  bool wr_bank_valid_[NUM_BANKS] = {};
  int64_t wr_bank_time_[NUM_BANKS] = {};
  bool rd_bank_valid_[NUM_BANKS] = {};
  int64_t rd_bank_time_[NUM_BANKS] = {};

  bool last_rd_valid_ = false;
  int64_t last_rd_time_ = 0;
  int last_rd_bank_ = 0;
  bool last_wr_valid_ = false;
  int64_t last_wr_time_ = 0;
  int last_wr_bank_ = 0;
  bool last_act_valid_ = false;
  int64_t last_act_time_ = 0;
  int last_act_bank_ = 0;
  bool act_hist_valid_[4] = {};
  int64_t act_hist_time_[4] = {};
  bool last_ref_valid_ = false;
  int64_t last_ref_time_ = 0;

  bool last_data_wr_valid_ = false;
  uint8_t last_data_wr_col_ = 0;

  bool init_ref_seen_ = false;
  uint64_t act_count_ = 0;
  uint64_t pre_count_ = 0;
  uint64_t rd_count_ = 0;
  uint64_t wr_count_ = 0;
  uint64_t ref_count_ = 0;
  std::vector<CmdLogEntry> commands_;
};
