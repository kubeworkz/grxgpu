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

#include <VX_types.h>
#include "processor.h"

#include "Vrtlsim_shim.h"

#ifdef VCD_OUTPUT
#include <verilated_vcd_c.h>
#endif

#ifdef SAIF_OUTPUT
#include <verilated_saif_c.h>
#endif

#if defined(VCD_OUTPUT) && defined(SAIF_OUTPUT)
#error "VCD_OUTPUT and SAIF_OUTPUT cannot both be defined"
#endif


#include <cstdlib>
#include <array>
#include <cstring>
#include <type_traits>
#include <iostream>
#include <fstream>
#include <iomanip>
#include <mem.h>
#include <host_monitor.h>
#include <cout_drainer.h>

#include <VX_config.h>
#include <ostream>
#include <list>
#include <queue>
#include <vector>
#include <sstream>
#include <unordered_map>

#include <dram_sim.h>
#include <util.h>

#ifndef MEM_CLOCK_RATIO
#define MEM_CLOCK_RATIO 1
#endif

#ifndef TRACE_START_TIME
#define TRACE_START_TIME 0ull
#endif

#ifndef TRACE_STOP_TIME
#define TRACE_STOP_TIME -1ull
#endif

#ifndef VERILATOR_RESET_VALUE
#define VERILATOR_RESET_VALUE 2
#endif

#if (VX_CFG_XLEN == 32)
typedef uint32_t Word;
#elif (VX_CFG_XLEN == 64)
typedef uint64_t Word;
#else
#error unsupported VX_CFG_XLEN
#endif

#define VL_WDATA_GETW(lwp, i, n, w) \
  VL_SEL_IWII(0, n * w, 0, 0, lwp, i * w, w)

using namespace vortex;

#if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED

using DramBlock = std::array<uint8_t, 64>;

enum DramCmdType : uint8_t {
  DRAM_CMD_NOP = 0,
  DRAM_CMD_ACT = 1,
  DRAM_CMD_PRE = 2,
  DRAM_CMD_RD  = 3,
  DRAM_CMD_WR  = 4,
  DRAM_CMD_REF = 5,
};

struct DramPhySample {
  bool train_req = false;
  bool cmd_valid = false;
  uint8_t cmd_type = DRAM_CMD_NOP;
  uint8_t cmd_bank = 0;
  uint16_t cmd_row = 0;
  uint8_t cmd_col = 0;
  bool wr_valid = false;
  DramBlock wr_data = {};
  uint64_t wr_be = 0;
  bool rd_ready = false;
  bool enabled = false;
};

template <typename Port>
DramBlock dram_port_to_block_at(const Port& port, int word_offset) {
  DramBlock b{};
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
void dram_block_to_port_at(Port& port, int word_offset, const DramBlock& b) {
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
uint64_t dram_port_to_u64_at(const Port& port, int word_offset) {
  if constexpr (std::is_integral_v<Port>) {
    (void)word_offset;
    return static_cast<uint64_t>(port);
  } else {
    return static_cast<uint64_t>(static_cast<uint32_t>(port[word_offset]))
           | (static_cast<uint64_t>(static_cast<uint32_t>(port[word_offset + 1])) << 32);
  }
}

template <typename Port>
uint32_t dram_port_get_u32(const Port& port, int index) {
  if constexpr (std::is_integral_v<Port>) {
    return static_cast<uint32_t>(static_cast<uint64_t>(port) >> (32 * index));
  } else {
    return static_cast<uint32_t>(port[index]);
  }
}

static constexpr int dram_clog2(int value) {
  int bits = 0;
  while ((1u << bits) < static_cast<unsigned>(value)) {
    ++bits;
  }
  return bits;
}

// Hsiao (64,72) encoder matching hw/rtl/libs/VX_ecc_secded.sv.
static uint8_t dram_ecc_encode64(uint64_t d) {
  static constexpr uint64_t masks[8] = {
    0xff000000001fffffull, 0xff00000fffe0003full,
    0xff003ff003e007c1ull, 0x0f0fc0f03c207842ull,
    0x7171c711c4438884ull, 0x92b65926488c9108ull,
    0xa4daaa4a91152210ull, 0x48ed348d221a4420ull,
  };
  uint8_t check = 0;
  for (int i = 0; i < 8; ++i) {
    uint64_t v = d & masks[i];
    v ^= v >> 32;
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    check |= static_cast<uint8_t>((v & 1ull) << i);
  }
  return check;
}

// Behavioral single-channel DRAM PHY backed by the simulator's RAM store.
// It models training, command handshake, read latency and ECC check-column
// storage in the same address layout as VX_dram_attach/VX_dram_ctrl.
class DramPhyModel {
public:
  static constexpr int TRAIN_CYCLES = 4;
  static constexpr int READ_LATENCY = 3;
  static constexpr int BANK_GROUPS = VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS;
  static constexpr int BANKS_PER_GROUP = VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP;
  static constexpr int ROW_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS;
  static constexpr int COL_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS;
  static constexpr int BANK_BITS = dram_clog2(BANK_GROUPS * BANKS_PER_GROUP);
  static constexpr int DATA_COLS = 8;
  static constexpr int DATA_COL_BITS = 3;
  static constexpr int CHECK_COL = 8;
  static constexpr int NUM_BANKS = 1 << BANK_BITS;
  static constexpr uint64_t BLOCK_BYTES = 64;
  static constexpr uint64_t BLOCK_BASE = static_cast<uint64_t>(VX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR);

  DramPhyModel() {
    // Test-only fault injection: flip N data bits on the first data-column
    // read of each selected channel. "single" (or 1) exercises ECC correction;
    // "double" (or 2) exercises ECC uncorrectable detection.
    if (const char* inject = std::getenv("VX_RTLSIM_DRAM_ECC_INJECT")) {
      if (std::strcmp(inject, "single") == 0) {
        ecc_inject_bits_ = 1;
      } else if (std::strcmp(inject, "double") == 0) {
        ecc_inject_bits_ = 2;
      } else {
        const int n = std::atoi(inject);
        if (n > 0) {
          ecc_inject_bits_ = (n > 64) ? 64 : n;
        }
      }
    }
    // Optional channel filter: a comma-separated list of channel indexes, or
    // "all". Default is all channels, matching the single-channel behavior.
    if (const char* channels = std::getenv("VX_RTLSIM_DRAM_ECC_INJECT_CH")) {
      if (std::strcmp(channels, "all") != 0 && std::strcmp(channels, "*") != 0) {
        ecc_inject_all_channels_ = false;
        const char* p = channels;
        while (*p != '\0') {
          while (*p == ',' || *p == ' ') {
            ++p;
          }
          if (*p == '\0') {
            break;
          }
          char* end = nullptr;
          const long value = std::strtol(p, &end, 10);
          if (end != p && value >= 0) {
            ecc_inject_channels_.push_back(static_cast<int>(value));
          }
          p = (end != p) ? end : p + 1;
        }
      }
    }
    if (const char* word = std::getenv("VX_RTLSIM_DRAM_ECC_INJECT_WORD")) {
      const int n = std::atoi(word);
      if (n >= 0 && n < 8) {
        ecc_inject_word_override_ = n;
      }
    }
    if (const char* lane = std::getenv("VX_RTLSIM_DRAM_ECC_INJECT_LANE")) {
      const int n = std::atoi(lane);
      if (n >= 0 && n < 64) {
        ecc_inject_lane_ = n;
      }
    }
  }

  void configure(int channel, int num_channels) {
    channel_ = channel;
    channel_bits_ = dram_clog2(num_channels);
  }

  void set_ram(RAM* ram) { ram_ = ram; }

  void reset() {
    train_count_ = 0;
    train_done_ = false;
    read_pending_ = false;
    read_delay_ = 0;
    rd_valid_ = false;
    write_commands_ = 0;
    read_commands_ = 0;
    ref_commands_ = 0;
    refs_in_active_window_ = 0;
    pending_ref_in_window_ = false;
    data_blocks_ = 0;
    check_blocks_ = 0;
    first_access_cycle_ = 0;
    last_access_cycle_ = 0;
  }

  bool cmd_ready() const { return true; }
  bool wr_ready() const { return true; }
  bool rd_valid() const { return rd_valid_; }
  const DramBlock& rd_data() const { return rd_data_; }
  bool train_done() const { return train_done_; }

  int write_commands() const { return write_commands_; }
  int read_commands() const { return read_commands_; }
  int ref_commands() const { return ref_commands_; }
  int refs_in_active_window() const { return refs_in_active_window_; }
  int data_blocks() const { return data_blocks_; }
  int check_blocks() const { return check_blocks_; }
  uint64_t access_bytes() const {
    return static_cast<uint64_t>(data_blocks_ + check_blocks_) * BLOCK_BYTES;
  }
  uint64_t active_cycles() const {
    return (data_blocks_ + check_blocks_)
        ? (last_access_cycle_ - first_access_cycle_ + 1) : 0;
  }
  bool has_access() const { return (data_blocks_ + check_blocks_) != 0; }
  uint64_t first_access_cycle() const { return first_access_cycle_; }
  uint64_t last_access_cycle() const { return last_access_cycle_; }

  void step(const DramPhySample& s, uint64_t cycle) {
    if (s.train_req) {
      if (train_count_ < TRAIN_CYCLES) {
        ++train_count_;
      }
      train_done_ = (train_count_ >= TRAIN_CYCLES);
    } else {
      train_count_ = 0;
      train_done_ = false;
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

    if (!s.cmd_valid || !cmd_ready()) {
      return;
    }

    if (s.cmd_bank >= NUM_BANKS) {
      std::cerr << "DRAM_PHY: controller issued bank "
                << static_cast<unsigned>(s.cmd_bank)
                << " outside geometry" << std::endl;
      std::exit(1);
    }

    switch (s.cmd_type) {
    case DRAM_CMD_WR: {
      if (!s.wr_valid || !wr_ready()) {
        std::cerr << "DRAM_PHY: write command without write data handshake" << std::endl;
        std::exit(1);
      }
      if (s.cmd_col < DATA_COLS) {
        DramBlock block;
        const uint64_t addr = address_of(s.cmd_bank, s.cmd_row, s.cmd_col);
        read_ram(addr, block);
        for (int i = 0; i < static_cast<int>(block.size()); ++i) {
          if ((s.wr_be >> i) & 1ull) {
            block[i] = s.wr_data[i];
          }
        }
        write_ram(addr, block);
      }
      ++write_commands_;
      record_access(cycle, s.cmd_col == CHECK_COL);
      break;
    }
    case DRAM_CMD_RD: {
      if (read_pending_ || rd_valid_) {
        std::cerr << "DRAM_PHY: read accepted while a read response was pending" << std::endl;
        std::exit(1);
      }
      const uint64_t addr = address_of(s.cmd_bank, s.cmd_row, s.cmd_col);
      if (s.cmd_col == CHECK_COL) {
        build_check_block(s.cmd_bank, s.cmd_row);
      } else {
        read_ram(addr, read_block_);
      }
      if (ecc_inject_bits_ > 0 && s.cmd_col < DATA_COLS && should_inject()) {
        // Default to a channel-dependent word so a multi-channel mixed case
        // injects errors at different 64-bit words and therefore syndromes.
        const int word = (ecc_inject_word_override_ >= 0)
            ? ecc_inject_word_override_ : (channel_ & 7);
        for (int bit = 0; bit < ecc_inject_bits_; ++bit) {
          const int lane = ecc_inject_lane_ + bit;
          if (lane >= 64) {
            break;
          }
          const int byte_index = word * 8 + (lane >> 3);
          read_block_[byte_index] ^= static_cast<uint8_t>(1u << (lane & 7));
        }
        ecc_inject_bits_ = 0;
      }
      read_pending_ = true;
      read_delay_ = READ_LATENCY;
      ++read_commands_;
      record_access(cycle, s.cmd_col == CHECK_COL);
      break;
    }
    case DRAM_CMD_REF:
      ++ref_commands_;
      if (data_blocks_ + check_blocks_ > 0) {
        pending_ref_in_window_ = true;
      }
      break;
    case DRAM_CMD_ACT:
    case DRAM_CMD_PRE:
    case DRAM_CMD_NOP:
      break;
    default:
      std::cerr << "DRAM_PHY: illegal DRAM command type "
                << static_cast<unsigned>(s.cmd_type) << std::endl;
      std::exit(1);
    }
  }

private:
  void record_access(uint64_t cycle, bool check_column) {
    if (pending_ref_in_window_) {
      ++refs_in_active_window_;
      pending_ref_in_window_ = false;
    }
    if (data_blocks_ + check_blocks_ == 0) {
      first_access_cycle_ = cycle;
    }
    last_access_cycle_ = cycle;
    if (check_column) {
      ++check_blocks_;
    } else {
      ++data_blocks_;
    }
  }

  uint64_t address_of(int bank, int row, int col) const {
    const uint64_t local_block =
        (static_cast<uint64_t>(row) << (BANK_BITS + DATA_COL_BITS))
        | (static_cast<uint64_t>(bank) << DATA_COL_BITS)
        | static_cast<uint64_t>(col);
    const uint64_t block = (local_block << channel_bits_)
        | static_cast<uint64_t>(channel_);
    return BLOCK_BASE + block * 64u;
  }

  void read_ram(uint64_t addr, DramBlock& block) {
    block.fill(0);
    if (ram_ != nullptr) {
      ram_->read(block.data(), addr, block.size());
    }
  }

  void write_ram(uint64_t addr, const DramBlock& block) {
    if (ram_ != nullptr) {
      ram_->write(block.data(), addr, block.size());
    }
  }

  // Host command-processor DMA writes the RAM backing store directly, so
  // derive the inline check column from the current data blocks on read.
  void build_check_block(int bank, int row) {
    read_block_.fill(0);
    DramBlock data_block;
    for (int col = 0; col < DATA_COLS; ++col) {
      read_ram(address_of(bank, row, col), data_block);
      for (int word = 0; word < 8; ++word) {
        uint64_t data = 0;
        for (int b = 0; b < 8; ++b) {
          data |= static_cast<uint64_t>(data_block[word * 8 + b]) << (8 * b);
        }
        read_block_[col * 8 + word] = dram_ecc_encode64(data);
      }
    }
  }

  bool should_inject() const {
    if (ecc_inject_all_channels_) {
      return true;
    }
    for (int c : ecc_inject_channels_) {
      if (c == channel_) {
        return true;
      }
    }
    return false;
  }

  RAM* ram_ = nullptr;
  int channel_ = 0;
  int channel_bits_ = 0;
  int train_count_ = 0;
  bool train_done_ = false;
  bool read_pending_ = false;
  int read_delay_ = 0;
  DramBlock read_block_ = {};
  bool rd_valid_ = false;
  DramBlock rd_data_ = {};
  int write_commands_ = 0;
  int read_commands_ = 0;
  int ref_commands_ = 0;
  int refs_in_active_window_ = 0;
  bool pending_ref_in_window_ = false;
  int data_blocks_ = 0;
  int check_blocks_ = 0;
  uint64_t first_access_cycle_ = 0;
  uint64_t last_access_cycle_ = 0;
  int ecc_inject_bits_ = 0;
  bool ecc_inject_all_channels_ = true;
  std::vector<int> ecc_inject_channels_;
  int ecc_inject_word_override_ = -1;
  int ecc_inject_lane_ = 0;
};

#endif

static uint32_t g_mem_bank_addr_width = (VX_CFG_PLATFORM_MEMORY_ADDR_WIDTH - log2ceil(VX_CFG_PLATFORM_MEMORY_NUM_BANKS));

static uint64_t timestamp = 0;

double sc_time_stamp() {
  return timestamp;
}

///////////////////////////////////////////////////////////////////////////////

static uint64_t trace_start_time = TRACE_START_TIME;
static uint64_t trace_stop_time  = TRACE_STOP_TIME;

bool sim_trace_enabled() {
  if (timestamp >= trace_start_time
   && timestamp < trace_stop_time)
    return true;
  return false;
}

///////////////////////////////////////////////////////////////////////////////

class Processor::Impl {
public:
  Impl() : dram_sim_(VX_CFG_PLATFORM_MEMORY_NUM_BANKS, VX_CFG_PLATFORM_MEMORY_DATA_SIZE, MEM_CLOCK_RATIO) {
  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      phy_[c].configure(c, VX_DRAM_CHANNELS);
    }
  #endif
    // force random values for uninitialized signals
    Verilated::randReset(VERILATOR_RESET_VALUE);
    Verilated::randSeed(50);

    // turn off assertion before reset
    Verilated::assertOn(false);

    // create device instance
    device_ = new Vrtlsim_shim();

  #ifdef VCD_OUTPUT
    Verilated::traceEverOn(true);
    tfp_ = new VerilatedVcdC();
    device_->trace(tfp_, 99);
    const char* vcd_file = std::getenv("VCD_FILE");
    tfp_->open(vcd_file ? vcd_file : "trace.vcd");
  #endif

  #ifdef SAIF_OUTPUT
    Verilated::traceEverOn(true);
    sfp_ = new VerilatedSaifC();
    device_->trace(sfp_, 99);
    const char* saif_file = std::getenv("SAIF_FILE");
    sfp_->open(saif_file ? saif_file : "trace.saif");
  #endif

    ram_ = nullptr;

    // reset the device
    this->reset();

    // Turn on assertion after reset
    Verilated::assertOn(true);
  }

  ~Impl() {
    this->cout_flush();

  #ifdef VCD_OUTPUT
    tfp_->close();
    delete tfp_;
  #endif
  #ifdef SAIF_OUTPUT
    sfp_->close();
    delete sfp_;
  #endif

    delete device_;
  }

  void cout_flush() {
    for (auto& buf : print_bufs_) {
      auto str = buf.second.str();
      if (!str.empty()) {
        std::cout << "#" << buf.first << ": " << str << std::endl;
      }
    }
  }

  void attach_ram(RAM* ram) {
    ram_ = ram;
  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      phy_[c].set_ram(ram);
    }
  #endif
  }

  void run(HostMonitor* monitor, CoutDrainer* cout_drainer) {
  #ifndef NDEBUG
    std::cout << std::dec << timestamp << ": [sim] run()" << std::endl;
  #endif
    constexpr uint32_t WAIT_TIMEOUT = 100000; // a launch without work never raises busy

    // Drain before the pulse so the level sampled after it belongs to the new
    // dispatch: busy is high from the pulse to the end of the frame, so a drain
    // after it would run the whole frame. Pending here is reset state or the
    // registered tail of the DCR writes that program the launch.
    uint32_t drain_i = 0;
    for (uint32_t i = 0; device_->busy && i < WAIT_TIMEOUT; ++i) {
      this->tick();
      drain_i = i + 1;
    }

    // pulse start for one cycle
    device_->start = 1;
    this->tick();
    device_->start = 0;

    // Only a dispatch that lands after the pulse leaves the device idle here.
    uint32_t wait_i = 0;
    for (uint32_t i = 0; !device_->busy && i < WAIT_TIMEOUT; ++i) {
      this->tick();
      wait_i = i + 1;
    }
#ifndef NDEBUG
    std::cout << std::dec << timestamp << ": [sim] launch drained=" << drain_i
              << ", dispatch wait=" << wait_i << std::endl;
#endif

    // wait for device to go idle, or for the HTIF tohost write.
    //
    // Standalone rtlsim has no host runtime, so a kernel that uses
    // vx_printf would back-pressure on a full COUT ring forever unless
    // it's drained here (cf. Device::drain_cout). Drainer is only wired
    // by sim/rtlsim/main.cpp — the runtime path leaves it null so the
    // runtime's own drainer is the sole COUT consumer.
    while (device_->busy) {
      this->tick();
      if (cout_drainer) cout_drainer->tick();
      if (monitor && monitor->enabled() && monitor->tick(*ram_))
        break;
    }
    if (cout_drainer) cout_drainer->tick(); // final flush

  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    // Host command-processor reads/writes go directly to the RAM backing
    // store. Let the DRAM controller drain queued writes to that store before
    // the launch reports completion to the runtime. With the refresh timer
    // enabled, also tick until at least one timer-driven REF has occurred.
    constexpr int DRAM_DRAIN_IDLE_CYCLES = 512;
    const bool require_timer_ref = (VX_DRAM_REFRESH_TIMER_ENABLE != 0)
                                   && (VX_DRAM_T_REFI > 1);
    const uint32_t wait_limit = 100000u
        + (require_timer_ref ? (2u * VX_DRAM_T_REFI + 1024u) : 0u);
    for (uint32_t i = 0; i < wait_limit && dram_saw_enabled_
         && (dram_idle_cycles_ < DRAM_DRAIN_IDLE_CYCLES
             || (require_timer_ref && !this->dram_channels_refreshed())); ++i) {
      this->tick();
    }
  #endif

    this->cout_flush();

  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    uint64_t phy_writes_total = 0;
    uint64_t phy_reads_total = 0;
    uint64_t phy_refs_total = 0;
    uint64_t refs_in_window_total = 0;
    uint64_t bw_bytes = 0;
    uint64_t bw_data_blocks = 0;
    uint64_t bw_check_blocks = 0;
    uint64_t phy_writes_ch[VX_DRAM_CHANNELS] = {};
    uint64_t phy_reads_ch[VX_DRAM_CHANNELS] = {};
    uint64_t phy_refs_ch[VX_DRAM_CHANNELS] = {};
    uint64_t timer_refs_ch[VX_DRAM_CHANNELS] = {};
    uint64_t refs_in_window_ch[VX_DRAM_CHANNELS] = {};
    uint32_t ecc_corrected_ch[VX_DRAM_CHANNELS] = {};
    uint32_t ecc_uncorrected_ch[VX_DRAM_CHANNELS] = {};
    uint32_t ecc_sticky_ch[VX_DRAM_CHANNELS] = {};
    uint32_t ecc_uncorr_ch[VX_DRAM_CHANNELS] = {};
    uint32_t ecc_syndrome_ch[VX_DRAM_CHANNELS] = {};
    uint64_t first_access = 0;
    uint64_t last_access = 0;
    bool has_access = false;
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      phy_writes_ch[c] = static_cast<uint64_t>(phy_[c].write_commands());
      phy_reads_ch[c] = static_cast<uint64_t>(phy_[c].read_commands());
      phy_refs_ch[c] = static_cast<uint64_t>(phy_[c].ref_commands());
      timer_refs_ch[c] = dram_channel_timer_refs_[c];
      refs_in_window_ch[c] = static_cast<uint64_t>(phy_[c].refs_in_active_window());
      phy_writes_total += phy_writes_ch[c];
      phy_reads_total += phy_reads_ch[c];
      phy_refs_total += phy_refs_ch[c];
      refs_in_window_total += refs_in_window_ch[c];
      bw_bytes += phy_[c].access_bytes();
      bw_data_blocks += static_cast<uint64_t>(phy_[c].data_blocks());
      bw_check_blocks += static_cast<uint64_t>(phy_[c].check_blocks());
      if (phy_[c].has_access()) {
        if (!has_access || phy_[c].first_access_cycle() < first_access) {
          first_access = phy_[c].first_access_cycle();
        }
        if (!has_access || phy_[c].last_access_cycle() > last_access) {
          last_access = phy_[c].last_access_cycle();
        }
        has_access = true;
      }
      ecc_corrected_ch[c] = dram_port_get_u32(device_->dram_ecc_corrected_count, c);
      ecc_uncorrected_ch[c] = dram_port_get_u32(device_->dram_ecc_uncorrected_count, c);
      ecc_sticky_ch[c] = static_cast<uint32_t>((device_->dram_ecc_fault_sticky >> c) & 1u);
      ecc_uncorr_ch[c] = static_cast<uint32_t>((device_->dram_ecc_fault_uncorrected >> c) & 1u);
      ecc_syndrome_ch[c] = static_cast<uint32_t>((device_->dram_ecc_last_syndrome >> (c * 8)) & 0xffu);
    }
    // Report each channel on its own line; never merge or OR ECC status.
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      std::cout << "DRAM_PHY: channel=" << c
                << " enabled=" << (dram_channel_saw_enabled_[c] ? 1 : 0)
                << " cycles=" << dram_cycles_
                << " phy_writes=" << phy_writes_ch[c]
                << " phy_reads=" << phy_reads_ch[c]
                << " phy_refs=" << phy_refs_ch[c]
                << " timer_refs=" << timer_refs_ch[c]
                << " refs_in_window=" << refs_in_window_ch[c]
                << " ecc_corrected=" << ecc_corrected_ch[c]
                << " ecc_uncorrected=" << ecc_uncorrected_ch[c]
                << " ecc_sticky=" << ecc_sticky_ch[c]
                << " ecc_uncorr_sticky=" << ecc_uncorr_ch[c]
                << " ecc_syndrome=0x" << std::hex << std::setw(2) << std::setfill('0')
                << ecc_syndrome_ch[c]
                << std::dec << std::setfill(' ') << std::endl;
    }
    const uint64_t bw_cycles = has_access ? (last_access - first_access + 1) : 0;
    const double bw_bpc = bw_cycles
        ? static_cast<double>(bw_bytes) / static_cast<double>(bw_cycles) : 0.0;
    const double bw_gbps = bw_bpc * VX_CFG_PLATFORM_CLOCK_RATE / 1000.0;
    const double bw_run_bpc = dram_cycles_
        ? static_cast<double>(bw_bytes) / static_cast<double>(dram_cycles_) : 0.0;
    const double bw_run_gbps = bw_run_bpc * VX_CFG_PLATFORM_CLOCK_RATE / 1000.0;
    std::cout << "DRAM_BW: source=rtlsim bytes=" << bw_bytes
              << " data_blocks=" << bw_data_blocks
              << " check_blocks=" << bw_check_blocks
              << " cycles=" << bw_cycles
              << " bytes_per_cycle=" << std::fixed << std::setprecision(3) << bw_bpc
              << " GBps=" << bw_gbps
              << " at " << VX_CFG_PLATFORM_CLOCK_RATE << " MHz"
              << " run_cycles=" << dram_cycles_
              << " run_GBps=" << bw_run_gbps
              << " (behavioral PHY, active command window)"
              << std::defaultfloat << std::endl;
  #if VX_DRAM_CHANNELS > 1
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      const uint64_t ch_bytes = phy_[c].access_bytes();
      const uint64_t ch_cycles = phy_[c].active_cycles();
      const double ch_gbps = ch_cycles
          ? (static_cast<double>(ch_bytes) / static_cast<double>(ch_cycles)
             * VX_CFG_PLATFORM_CLOCK_RATE / 1000.0) : 0.0;
      const double ch_run_gbps = dram_cycles_
          ? (static_cast<double>(ch_bytes) / static_cast<double>(dram_cycles_)
             * VX_CFG_PLATFORM_CLOCK_RATE / 1000.0) : 0.0;
      std::cout << "DRAM_BW_CH: channel=" << c
                << " bytes=" << ch_bytes
                << " data_blocks=" << phy_[c].data_blocks()
                << " check_blocks=" << phy_[c].check_blocks()
                << " cycles=" << ch_cycles
                << " GBps=" << std::fixed << std::setprecision(3) << ch_gbps
                << " run_cycles=" << dram_cycles_
                << " run_GBps=" << ch_run_gbps
                << " phy_writes=" << phy_[c].write_commands()
                << " phy_reads=" << phy_[c].read_commands()
                << " phy_refs=" << phy_[c].ref_commands()
                << " timer_refs=" << timer_refs_ch[c]
                << " refs_in_window=" << phy_[c].refs_in_active_window()
                << " enabled=" << (dram_channel_saw_enabled_[c] ? 1 : 0)
                << " ecc_corrected=" << ecc_corrected_ch[c]
                << " ecc_uncorrected=" << ecc_uncorrected_ch[c]
                << " ecc_sticky=" << ecc_sticky_ch[c]
                << " ecc_uncorr_sticky=" << ecc_uncorr_ch[c]
                << " ecc_syndrome=0x" << std::hex << std::setw(2) << std::setfill('0')
                << ecc_syndrome_ch[c]
                << std::dec << std::setfill(' ')
                << std::defaultfloat << std::endl;
    }
  #endif
  #endif
  }

  int dcr_write(uint32_t addr, uint32_t value) {
    device_->dcr_req_valid = 1;
    device_->dcr_req_rw    = 1;
    device_->dcr_req_addr  = addr;
    device_->dcr_req_data  = value;
    this->tick();
    device_->dcr_req_valid = 0;
    this->tick();
    return 0;
  }

  int dcr_read(uint32_t addr, uint32_t tag, uint32_t* value) {
    device_->dcr_req_valid = 1;
    device_->dcr_req_rw    = 0;
    device_->dcr_req_addr  = addr;
    device_->dcr_req_data  = tag;
    this->tick();
    device_->dcr_req_valid = 0;
    this->tick();
    // READ response is returned when dcr_rsp_valid is high
    while (!device_->dcr_rsp_valid) {
      this->tick();
    }
    *value = device_->dcr_rsp_data;
    return 0;
  }

private:

  void reset() {
    this->mem_bus_reset();
    this->dcr_bus_reset();
  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    this->dram_phy_reset();
  #endif

    print_bufs_.clear();

    for (auto& reqs : pending_mem_reqs_) {
      reqs.clear();
    }

    for (int b = 0; b < VX_CFG_PLATFORM_MEMORY_NUM_BANKS; ++b) {
      std::queue<mem_req_t*> empty;
      std::swap(dram_queue_[b], empty);
    }

    device_->start = 0;
    device_->reset = 1;

    // Hold reset high until all internal pipeline state are initialized.
    for (int i = 0; i < VX_CFG_RESET_DELAY; ++i) {
      device_->clk = 0;
      this->eval();
      device_->clk = 1;
      this->eval();
    }

    device_->reset = 0;

    // Pump clocks after reset drops to allow internal pipeline states to settle.
    for (int i = 0; i < VX_CFG_RESET_DELAY; ++i) {
      device_->clk = 0;
      this->eval();
      device_->clk = 1;
      this->eval();
    }

    for (int b = 0; b < VX_CFG_PLATFORM_MEMORY_NUM_BANKS; ++b) {
      device_->mem_req_ready[b] = 1;
    }
  }

  void tick() {
  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    this->apply_dram_inputs();
  #endif
    device_->clk = 0;
    this->eval();

    this->mem_bus_eval(0);

  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    std::array<DramPhySample, VX_DRAM_CHANNELS> dram_samples;
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      dram_samples[c] = this->sample_dram_outputs(c);
    }
  #endif

    device_->clk = 1;
    this->eval();

    this->mem_bus_eval(1);

  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
    this->dram_phy_eval(dram_samples);
  #endif

    dram_sim_.tick();

    for (int b = 0; b < VX_CFG_PLATFORM_MEMORY_NUM_BANKS; ++b) {
      if (!dram_queue_[b].empty()) {
        auto mem_req = dram_queue_[b].front();
        dram_sim_.send_request(mem_req->addr, mem_req->write, [](void* arg)->bool {
          // mark completed request as ready
          auto orig_req = reinterpret_cast<mem_req_t*>(arg);
          orig_req->ready = true;
          return true;
        }, mem_req);
        dram_queue_[b].pop();
      }
    }

  #ifndef NDEBUG
    fflush(stdout);
  #endif
  }

  void eval() {
    device_->eval();
  #ifdef VCD_OUTPUT
    if (sim_trace_enabled()) {
      tfp_->dump(timestamp);
    }
  #endif
  #ifdef SAIF_OUTPUT
    if (sim_trace_enabled()) {
      sfp_->dump(timestamp);
    }
  #endif
    ++timestamp;
  }

  void mem_bus_reset() {
    for (int b = 0; b < VX_CFG_PLATFORM_MEMORY_NUM_BANKS; ++b) {
      device_->mem_req_ready[b] = 0;
      device_->mem_rsp_valid[b] = 0;
    }
  }

  void mem_bus_eval(bool clk) {
    if (!clk) {
      for (int b = 0; b < VX_CFG_PLATFORM_MEMORY_NUM_BANKS; ++b) {
        mem_rd_rsp_ready_[b] = device_->mem_rsp_ready[b];
      }
      return;
    }

    for (int b = 0; b < VX_CFG_PLATFORM_MEMORY_NUM_BANKS; ++b) {
      // process memory responses
      if (device_->mem_rsp_valid[b] && mem_rd_rsp_ready_[b]) {
        device_->mem_rsp_valid[b] = 0;
      }
      if (device_->mem_rsp_valid[b] == 0) {
        if (!pending_mem_reqs_[b].empty()) {
          auto mem_rsp_it = pending_mem_reqs_[b].begin();
          auto mem_rsp = *mem_rsp_it;
          if (mem_rsp->ready) {
            if (!mem_rsp->write) {
              // return read responses
              device_->mem_rsp_valid[b] = 1;
              memcpy(VDataCast<void*, VX_CFG_PLATFORM_MEMORY_DATA_SIZE>::get(device_->mem_rsp_data[b]), mem_rsp->data.data(), VX_CFG_PLATFORM_MEMORY_DATA_SIZE);
              device_->mem_rsp_tag[b] = mem_rsp->tag;
            }
            // delete the request
            pending_mem_reqs_[b].erase(mem_rsp_it);
            delete mem_rsp;
          }
        }
      }

      // process memory requests
      if (device_->mem_req_valid[b] && device_->mem_req_ready[b]) {
      #if VX_CFG_PLATFORM_MEMORY_INTERLEAVE == 1
        uint64_t byte_addr = (uint64_t(device_->mem_req_addr[b]) * VX_CFG_PLATFORM_MEMORY_NUM_BANKS + b) * VX_CFG_PLATFORM_MEMORY_DATA_SIZE;
      #else
        uint64_t byte_addr = (uint64_t(device_->mem_req_addr[b]) + (b << g_mem_bank_addr_width)) * VX_CFG_PLATFORM_MEMORY_DATA_SIZE;
      #endif
        // check read/write
        if (device_->mem_req_rw[b]) {
          auto byteen = device_->mem_req_byteen[b];
          auto data = VDataCast<uint8_t*, VX_CFG_PLATFORM_MEMORY_DATA_SIZE>::get(device_->mem_req_data[b]);
          // Console output (VX_MEM_IO_COUT range) is now ordinary device
          // memory — Option C: the host runtime drains it. No tap here.
          {
            // process memory writes
            for (int i = 0; i < VX_CFG_PLATFORM_MEMORY_DATA_SIZE; i++) {
              if ((byteen >> i) & 0x1) {
                (*ram_)[byte_addr + i] = data[i];
              }
            }

            auto mem_req = new mem_req_t();
            mem_req->tag   = device_->mem_req_tag[b];
            mem_req->addr  = byte_addr;
            mem_req->write = true;
            mem_req->ready = false;

            // enqueue dram request
            dram_queue_[b].push(mem_req);

            // add to pending list
            pending_mem_reqs_[b].emplace_back(mem_req);
          }
        } else {
          // process memory reads
          auto mem_req = new mem_req_t();
          mem_req->tag   = device_->mem_req_tag[b];
          mem_req->addr  = byte_addr;
          mem_req->write = false;
          mem_req->ready = false;
          ram_->read(mem_req->data.data(), byte_addr, VX_CFG_PLATFORM_MEMORY_DATA_SIZE);

          // enqueue dram request
          dram_queue_[b].push(mem_req);

          // add to pending list
          pending_mem_reqs_[b].emplace_back(mem_req);
        }
      }
    }
  }

  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
  bool dram_channels_refreshed() const {
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      if (dram_channel_timer_refs_[c] == 0) {
        return false;
      }
    }
    return true;
  }

  void dram_phy_reset() {
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      phy_[c].reset();
      dram_channel_timer_refs_[c] = 0;
      dram_channel_saw_enabled_[c] = false;
    }
    dram_saw_enabled_ = false;
    dram_timer_refs_ = 0;
    dram_idle_cycles_ = 0;
    dram_cycles_ = 0;
    this->apply_dram_inputs();
  }

  void apply_dram_inputs() {
    uint32_t train_done_bits = 0;
    uint32_t rd_valid_bits = 0;
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      if (phy_[c].train_done()) {
        train_done_bits |= (1u << c);
      }
      if (phy_[c].rd_valid()) {
        rd_valid_bits |= (1u << c);
      }
      dram_block_to_port_at(device_->dram_phy_rd_data, c * 16, phy_[c].rd_data());
    }
    device_->dram_phy_train_done = train_done_bits;
    device_->dram_phy_cmd_ready = (1u << VX_DRAM_CHANNELS) - 1u;
    device_->dram_phy_wr_ready = (1u << VX_DRAM_CHANNELS) - 1u;
    device_->dram_phy_rd_valid = rd_valid_bits;
  }

  DramPhySample sample_dram_outputs(int c) {
    constexpr int kBankBits = dram_clog2(
        VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS
        * VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP);
    constexpr int kColBits = VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS;
    constexpr int kRowBits = VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS;
    DramPhySample sample;
    sample.train_req = ((device_->dram_phy_train_req >> c) & 1u) != 0;
    sample.cmd_valid = ((device_->dram_phy_cmd_valid >> c) & 1u) != 0;
    sample.cmd_type = static_cast<uint8_t>(
        (device_->dram_phy_cmd_type >> (c * 3)) & 0x7u);
    sample.cmd_bank = static_cast<uint8_t>(
        (device_->dram_phy_cmd_bank >> (c * kBankBits))
        & ((1u << kBankBits) - 1u));
    sample.cmd_row = static_cast<uint16_t>(
        (device_->dram_phy_cmd_row >> (c * kRowBits))
        & ((1ull << kRowBits) - 1ull));
    sample.cmd_col = static_cast<uint8_t>(
        (device_->dram_phy_cmd_col >> (c * kColBits))
        & ((1u << kColBits) - 1u));
    sample.wr_valid = ((device_->dram_phy_wr_valid >> c) & 1u) != 0;
    sample.wr_data = dram_port_to_block_at(device_->dram_phy_wr_data, c * 16);
    sample.wr_be = dram_port_to_u64_at(device_->dram_phy_wr_be, c * 2);
    sample.rd_ready = ((device_->dram_phy_rd_ready >> c) & 1u) != 0;
    sample.enabled = ((device_->dram_enabled >> c) & 1u) != 0;
    return sample;
  }

  void dram_phy_eval(const std::array<DramPhySample, VX_DRAM_CHANNELS>& samples) {
    ++dram_cycles_;
    bool any_cmd = false;
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      if (samples[c].enabled) {
        dram_saw_enabled_ = true;
        dram_channel_saw_enabled_[c] = true;
      }
      if (samples[c].cmd_valid && phy_[c].cmd_ready()) {
        any_cmd = true;
      }
      if (samples[c].enabled && samples[c].cmd_valid && phy_[c].cmd_ready()
          && samples[c].cmd_type == DRAM_CMD_REF) {
        ++dram_channel_timer_refs_[c];
        ++dram_timer_refs_;
      }
    }
    if (any_cmd) {
      dram_idle_cycles_ = 0;
    } else if (dram_idle_cycles_ < 1000000) {
      ++dram_idle_cycles_;
    }
    for (int c = 0; c < VX_DRAM_CHANNELS; ++c) {
      phy_[c].step(samples[c], dram_cycles_);
    }
  }
  #endif

  void dcr_bus_reset() {
    device_->dcr_req_valid = 0;
    device_->dcr_req_rw    = 0;
  }

  void wait(uint32_t cycles) {
    for (int i = 0; i < cycles; ++i) {
      this->tick();
    }
  }

private:

  typedef struct {
    Vrtlsim_shim* device;
    std::array<uint8_t, VX_CFG_PLATFORM_MEMORY_DATA_SIZE> data;
    uint64_t addr;
    uint64_t tag;
    bool write;
    bool ready;
  } mem_req_t;

  std::unordered_map<int, std::stringstream> print_bufs_;

  std::list<mem_req_t*> pending_mem_reqs_[VX_CFG_PLATFORM_MEMORY_NUM_BANKS];

  std::queue<mem_req_t*> dram_queue_[VX_CFG_PLATFORM_MEMORY_NUM_BANKS];

  std::array<bool, VX_CFG_PLATFORM_MEMORY_NUM_BANKS> mem_rd_rsp_ready_;

  DramSim dram_sim_;

  Vrtlsim_shim* device_;

  RAM* ram_;

  #if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
  std::array<DramPhyModel, VX_DRAM_CHANNELS> phy_;
  std::array<uint64_t, VX_DRAM_CHANNELS> dram_channel_timer_refs_{};
  std::array<bool, VX_DRAM_CHANNELS> dram_channel_saw_enabled_{};
  bool dram_saw_enabled_ = false;
  uint64_t dram_timer_refs_ = 0;
  int dram_idle_cycles_ = 0;
  uint64_t dram_cycles_ = 0;
  #endif

#ifdef VCD_OUTPUT
  VerilatedVcdC *tfp_;
#endif
#ifdef SAIF_OUTPUT
  VerilatedSaifC *sfp_;
#endif
};

///////////////////////////////////////////////////////////////////////////////

Processor::Processor()
  : impl_(new Impl())
{}

Processor::~Processor() {
  delete impl_;
}

void Processor::attach_ram(RAM* mem) {
  impl_->attach_ram(mem);
}

void Processor::run(HostMonitor* monitor, CoutDrainer* cout_drainer) {
  impl_->run(monitor, cout_drainer);
}

int Processor::dcr_write(uint32_t addr, uint32_t value) {
  return impl_->dcr_write(addr, value);
}

int Processor::dcr_read(uint32_t addr, uint32_t tag, uint32_t* value) {
  return impl_->dcr_read(addr, tag, value);
}