#pragma once

#include <array>
#include <cstdint>

// Must match the parameters of VX_dram_ctrl_top and VX_dram_ctrl.
constexpr int COL_BITS = 4;
constexpr int BANK_BITS = 2;
constexpr int ROW_BITS = 8;
constexpr int NUM_BANKS = 1 << BANK_BITS;
constexpr int NUM_ROWS = 1 << ROW_BITS;
constexpr int NUM_COLS = 1 << COL_BITS;
constexpr int DATA_COLS = 8;
constexpr int CHECK_COL = 8;
constexpr int ADDR_WIDTH = COL_BITS + BANK_BITS + ROW_BITS;
constexpr int DATA_WIDTH = 512;
constexpr int ECC_WIDTH = 64;
constexpr int WORD_WIDTH = 64;
constexpr int WORD_ECC = 8;
constexpr int NUM_WORDS = DATA_WIDTH / WORD_WIDTH;
constexpr int BLOCK_BYTES = DATA_WIDTH / 8;
constexpr int BYTE_EN_WIDTH = BLOCK_BYTES;
constexpr int TAG_WIDTH = 4;
constexpr int REQ_DEPTH = 8;
constexpr int WRITE_DRAIN_THRESHOLD = 4;

constexpr int T_RCD = 3;
constexpr int T_RAS = 6;
constexpr int T_RP = 2;
constexpr int T_RFC = 6;
constexpr int T_WR = 4;
constexpr int T_WTR = 2;
constexpr int T_RTW = 2;

using Block = std::array<uint8_t, BLOCK_BYTES>;

enum CmdType : uint8_t {
  CMD_NOP = 0,
  CMD_ACT = 1,
  CMD_PRE = 2,
  CMD_RD = 3,
  CMD_WR = 4,
  CMD_REF = 5,
};

inline uint32_t make_addr(int bank, int row, int col) {
  return (static_cast<uint32_t>(row) << (COL_BITS + BANK_BITS))
         | (static_cast<uint32_t>(bank) << COL_BITS)
         | static_cast<uint32_t>(col);
}

inline uint64_t all_bytes_mask() {
  return ~uint64_t(0);
}

struct Sample {
  uint64_t cycle = 0;
  bool dut_ready = false;

  bool phy_train_req = false;
  bool training_complete = false;

  bool cmd_valid = false;
  bool cmd_ready = false;
  uint8_t cmd_type = 0;
  uint8_t cmd_bank = 0;
  uint16_t cmd_row = 0;
  uint8_t cmd_col = 0;

  bool wr_valid = false;
  bool wr_ready = false;
  Block wr_data = {};
  uint64_t wr_be = 0;

  bool rd_ready = false;

  bool req_valid = false;
  bool req_ready = false;

  bool rsp_valid = false;
  bool rsp_ready = false;
  Block rsp_rdata = {};
  uint8_t rsp_tag = 0;
  bool rsp_ecc_corrected = false;
  bool rsp_ecc_uncorrected = false;
};
