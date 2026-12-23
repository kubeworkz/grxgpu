#include "protocol_checker.h"
#include <cstdio>
#include <cstdlib>

namespace {

bool is_check_entry_be(uint64_t be) {
  for (int entry = 0; entry < CHECK_COL; ++entry) {
    if (be == (uint64_t(0xff) << (entry * 8))) {
      return true;
    }
  }
  return false;
}

}  // namespace

ProtocolChecker::ProtocolChecker(uint32_t weak_mask)
    : weak_mask_(weak_mask) {
}

static bool same_bank_group(int a, int b) {
  return (a >> BANKS_PER_GROUP_BITS) == (b >> BANKS_PER_GROUP_BITS);
}

void ProtocolChecker::fail(const Sample& s, const char* what) const {
  std::fprintf(stderr,
               "PROTOCOL ERROR at cycle %llu (cmd=%u bank=%u row=%u col=%u): %s\n",
               static_cast<unsigned long long>(s.cycle),
               static_cast<unsigned>(s.cmd_type),
               static_cast<unsigned>(s.cmd_bank),
               static_cast<unsigned>(s.cmd_row),
               static_cast<unsigned>(s.cmd_col), what);
  std::abort();
}

void ProtocolChecker::check_cycle(const Sample& s) {
  if (!(s.cmd_valid && s.cmd_ready)) {
    return;
  }

  const uint64_t now = s.cycle;
  const uint8_t type = s.cmd_type;

  if (type == CMD_WR) {
    if (!s.wr_valid && !weakened(RULE_WR_DATA)) {
      fail(s, "WR command without write data");
    }
    if (!(s.wr_valid && s.wr_ready)) {
      return;
    }
  }

  if (!s.training_complete && !weakened(RULE_TRAINING)) {
    fail(s, "command accepted before training completed");
  }

  if (type != CMD_REF && !init_ref_seen_ && !weakened(RULE_INIT_REF)) {
    fail(s, "access command before the init refresh");
  }

  if (last_ref_valid_
      && (now - static_cast<uint64_t>(last_ref_time_)) < static_cast<uint64_t>(T_RFC)
      && !weakened(RULE_TRFC)) {
    fail(s, "command accepted inside tRFC");
  }

  commands_.push_back(CmdLogEntry{now, type, s.cmd_bank, s.cmd_row, s.cmd_col});

  switch (type) {
  case CMD_ACT: {
    const int b = s.cmd_bank;
    if (bank_open_[b] && !weakened(RULE_ROW_STATE)) {
      fail(s, "ACT to an open bank");
    }
    if (pre_valid_[b]
        && (now - static_cast<uint64_t>(pre_time_[b])) < static_cast<uint64_t>(T_RP)
        && !weakened(RULE_TRP)) {
      fail(s, "ACT before tRP");
    }
    if (act_valid_[b]
        && (now - static_cast<uint64_t>(act_time_[b])) < static_cast<uint64_t>(T_RC)
        && !weakened(RULE_TRC)) {
      fail(s, "ACT before tRC");
    }
    if (last_act_valid_) {
      const uint64_t limit = static_cast<uint64_t>(
          same_bank_group(s.cmd_bank, last_act_bank_) ? T_RRD_L : T_RRD_S);
      if ((now - static_cast<uint64_t>(last_act_time_)) < limit
          && !weakened(RULE_TRRD)) {
        fail(s, "ACT before tRRD");
      }
    }
    if (act_hist_valid_[3]
        && (now - static_cast<uint64_t>(act_hist_time_[3])) < static_cast<uint64_t>(T_FAW)
        && !weakened(RULE_FAW)) {
      fail(s, "ACT violates tFAW");
    }
    bank_open_[b] = true;
    bank_row_[b] = s.cmd_row;
    act_valid_[b] = true;
    act_time_[b] = static_cast<int64_t>(now);
    last_act_valid_ = true;
    last_act_time_ = static_cast<int64_t>(now);
    last_act_bank_ = b;
    act_hist_time_[3] = act_hist_time_[2];
    act_hist_time_[2] = act_hist_time_[1];
    act_hist_time_[1] = act_hist_time_[0];
    act_hist_time_[0] = static_cast<int64_t>(now);
    act_hist_valid_[3] = act_hist_valid_[2];
    act_hist_valid_[2] = act_hist_valid_[1];
    act_hist_valid_[1] = act_hist_valid_[0];
    act_hist_valid_[0] = true;
    ++act_count_;
    break;
  }
  case CMD_PRE: {
    const int b = s.cmd_bank;
    if (!bank_open_[b] && !weakened(RULE_ROW_STATE)) {
      fail(s, "PRE to a closed bank");
    }
    if (!weakened(RULE_TRAS)
        && (!act_valid_[b]
            || (now - static_cast<uint64_t>(act_time_[b])) < static_cast<uint64_t>(T_RAS))) {
      fail(s, "PRE before tRAS");
    }
    if (wr_bank_valid_[b]
        && (now - static_cast<uint64_t>(wr_bank_time_[b])) < static_cast<uint64_t>(T_WR)
        && !weakened(RULE_TWR)) {
      fail(s, "PRE before tWR");
    }
    if (rd_bank_valid_[b]
        && (now - static_cast<uint64_t>(rd_bank_time_[b])) < static_cast<uint64_t>(T_RTP)
        && !weakened(RULE_TRTP)) {
      fail(s, "PRE before tRTP");
    }
    bank_open_[b] = false;
    pre_valid_[b] = true;
    pre_time_[b] = static_cast<int64_t>(now);
    ++pre_count_;
    break;
  }
  case CMD_RD: {
    const int b = s.cmd_bank;
    if (!bank_open_[b] && !weakened(RULE_ROW_STATE)) {
      fail(s, "RD to a closed bank");
    }
    if (bank_row_[b] != s.cmd_row && !weakened(RULE_ROW_STATE)) {
      fail(s, "RD row does not match the open row");
    }
    if ((!act_valid_[b]
         || (now - static_cast<uint64_t>(act_time_[b])) < static_cast<uint64_t>(T_RCD))
        && !weakened(RULE_TRCD)) {
      fail(s, "RD before tRCD");
    }
    if (last_wr_valid_
        && (now - static_cast<uint64_t>(last_wr_time_)) < static_cast<uint64_t>(
            same_bank_group(b, last_wr_bank_) ? T_WTR_L : T_WTR_S)
        && !weakened(RULE_TWTR)) {
      fail(s, "RD before tWTR");
    }
    if (last_rd_valid_
        && (now - static_cast<uint64_t>(last_rd_time_)) < static_cast<uint64_t>(
            same_bank_group(b, last_rd_bank_) ? T_CCD_L : T_CCD_S)
        && !weakened(RULE_TCCD)) {
      fail(s, "RD before tCCD");
    }
    last_rd_valid_ = true;
    last_rd_time_ = static_cast<int64_t>(now);
    last_rd_bank_ = b;
    rd_bank_valid_[b] = true;
    rd_bank_time_[b] = static_cast<int64_t>(now);
    ++rd_count_;
    break;
  }
  case CMD_WR: {
    const int b = s.cmd_bank;
    if (!bank_open_[b] && !weakened(RULE_ROW_STATE)) {
      fail(s, "WR to a closed bank");
    }
    if (bank_row_[b] != s.cmd_row && !weakened(RULE_ROW_STATE)) {
      fail(s, "WR row does not match the open row");
    }
    if ((!act_valid_[b]
         || (now - static_cast<uint64_t>(act_time_[b])) < static_cast<uint64_t>(T_RCD))
        && !weakened(RULE_TRCD)) {
      fail(s, "WR before tRCD");
    }
    if (!s.wr_valid && !weakened(RULE_WR_DATA)) {
      fail(s, "WR command without write data");
    }
    const uint64_t all_be = ~uint64_t(0);
    if (!weakened(RULE_WR_BE) && s.wr_be != all_be && !is_check_entry_be(s.wr_be)) {
      fail(s, "WR byte enable is neither full block nor one aligned check entry");
    }
    if (!weakened(RULE_CHECK_COL)) {
      if (s.cmd_col >= DATA_COLS && s.cmd_col != CHECK_COL) {
        fail(s, "WR targets an unused column");
      }
      if (s.cmd_col == CHECK_COL && s.wr_be == all_be) {
        fail(s, "check-column WR must enable one check entry");
      }
      if (s.cmd_col != CHECK_COL && s.wr_be != all_be) {
        fail(s, "partial WR must target the check column");
      }
    }
    if (!weakened(RULE_CHECK_LANE) && s.cmd_col == CHECK_COL) {
      const uint64_t expected_be =
          uint64_t(0xff) << (last_data_wr_col_ * 8);
      if (!last_data_wr_valid_) {
        fail(s, "check-column WR without a preceding data write");
      }
      if (s.wr_be != expected_be) {
        fail(s, "check-column WR lane does not match preceding data column");
      }
    }
    if (s.cmd_col < DATA_COLS) {
      last_data_wr_valid_ = true;
      last_data_wr_col_ = s.cmd_col;
    } else if (s.cmd_col == CHECK_COL) {
      last_data_wr_valid_ = false;
    }
    if (last_rd_valid_
        && (now - static_cast<uint64_t>(last_rd_time_)) < static_cast<uint64_t>(
            same_bank_group(b, last_rd_bank_) ? T_RTW_L : T_RTW_S)
        && !weakened(RULE_TRTW)) {
      fail(s, "WR before tRTW");
    }
    if (last_wr_valid_
        && (now - static_cast<uint64_t>(last_wr_time_)) < static_cast<uint64_t>(
            same_bank_group(b, last_wr_bank_) ? T_CCD_L : T_CCD_S)
        && !weakened(RULE_TCCD)) {
      fail(s, "WR before tCCD");
    }
    last_wr_valid_ = true;
    last_wr_time_ = static_cast<int64_t>(now);
    last_wr_bank_ = b;
    wr_bank_valid_[b] = true;
    wr_bank_time_[b] = static_cast<int64_t>(now);
    ++wr_count_;
    break;
  }
  case CMD_REF: {
    for (int b = 0; b < NUM_BANKS; ++b) {
      if (bank_open_[b] && !weakened(RULE_REF_CLOSED)) {
        fail(s, "REF with an open bank");
      }
      if (pre_valid_[b]
          && (now - static_cast<uint64_t>(pre_time_[b])) < static_cast<uint64_t>(T_RPAB)
          && !weakened(RULE_REF_TRP)) {
        fail(s, "REF before tRP");
      }
    }
    last_ref_valid_ = true;
    last_ref_time_ = static_cast<int64_t>(now);
    init_ref_seen_ = true;
    ++ref_count_;
    break;
  }
  case CMD_NOP:
    fail(s, "NOP accepted as a command");
    break;
  default:
    fail(s, "illegal command type");
    break;
  }
}
