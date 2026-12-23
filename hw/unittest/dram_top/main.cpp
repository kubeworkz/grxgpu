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

// Small end-to-end smoke test: boot the DRAM-enabled Vortex top, run a tiny
// RV32 program that writes and reads the DRAM window, and serve the DRAM
// command/data interface with a behavioral PHY model. The program reports its
// result through the external memory port so the whole top-level attach path is
// exercised beyond elaboration.

#include "VVX_dram_top_tb_top.h"
#include "verilated.h"
#include "VX_config.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iterator>
#include <type_traits>
#include <unordered_map>
#include <vector>

#ifndef DRAM_TOP_IMAGE_PATH
#error "DRAM_TOP_IMAGE_PATH must name the toolchain-built smoke image"
#endif

#define EXPECT(cond, msg) do {                                      \
    if (!(cond)) {                                                  \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        std::exit(1);                                               \
    }                                                               \
} while (0)

using Device = VVX_dram_top_tb_top;
using Block = std::array<uint8_t, 64>;
using Tag = std::array<uint32_t, 4>;

bool sim_trace_enabled() {
    return false;
}

constexpr int BLOCK_BYTES = 64;
constexpr uint32_t WINDOW_BASE = VX_CFG_PLATFORM_MEMORY_DRAM_BASE_ADDR;
constexpr uint32_t WINDOW_BASE_BLK = WINDOW_BASE >> 6;
constexpr uint32_t TEST_SRAM_BASE = 0x80000000u;
constexpr uint32_t RESULT_BASE = 0x80002000u;
constexpr uint32_t RESULT_MARKER = 0x600d0000u;

constexpr int BANK_GROUPS = VX_CFG_PLATFORM_MEMORY_DRAM_BANK_GROUPS;
constexpr int BANKS_PER_GROUP = VX_CFG_PLATFORM_MEMORY_DRAM_BANKS_PER_BANK_GROUP;
constexpr int ROW_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_ROW_BITS;
constexpr int COL_BITS = VX_CFG_PLATFORM_MEMORY_DRAM_COL_BITS;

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
    }
}

template <typename Port>
Tag port_to_tag(const Port& port) {
    Tag t{};
    for (int i = 0; i < 4; ++i) {
        t[i] = static_cast<uint32_t>(port[i]);
    }
    return t;
}

template <typename Port>
void tag_to_port(Port& port, const Tag& t) {
    for (int i = 0; i < 4; ++i) {
        port[i] = t[i];
    }
}

uint32_t block_word(const Block& b, int off) {
    return static_cast<uint32_t>(b[off + 0])
           | (static_cast<uint32_t>(b[off + 1]) << 8)
           | (static_cast<uint32_t>(b[off + 2]) << 16)
           | (static_cast<uint32_t>(b[off + 3]) << 24);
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

class PhyModel {
public:
    static constexpr int TRAIN_CYCLES = 4;
    static constexpr int READ_LATENCY = 3;

    bool cmd_ready() const { return true; }
    bool wr_ready() const { return true; }
    bool rd_valid() const { return rd_valid_; }
    const Block& rd_data() const { return rd_data_; }
    bool train_done() const { return train_done_; }

    int write_commands() const { return write_commands_; }
    int read_commands() const { return read_commands_; }

    Block block(int bank, int row, int col) const {
        const auto it = mem_.find(key_of(bank, row, col));
        return it == mem_.end() ? Block{} : it->second;
    }

    void step(const PhySample& s) {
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

        if (!(s.cmd_valid && s.cmd_ready)) {
            return;
        }

        if (s.cmd_bank >= NUM_BANKS) {
            std::fprintf(stderr, "FAIL: controller issued bank %u outside geometry\n",
                         s.cmd_bank);
            std::exit(1);
        }

        switch (s.cmd_type) {
        case CMD_WR: {
            EXPECT(s.wr_valid && s.wr_ready,
                   "write command without a write data handshake");
            Block& block = block_at(s.cmd_bank, s.cmd_row, s.cmd_col);
            for (int i = 0; i < BLOCK_BYTES; ++i) {
                if ((s.wr_be >> i) & 1ULL) {
                    block[i] = s.wr_data[i];
                }
            }
            ++write_commands_;
            break;
        }
        case CMD_RD:
            EXPECT(!read_pending_ && !rd_valid_,
                   "read accepted while a read response was pending");
            read_block_ = block_at(s.cmd_bank, s.cmd_row, s.cmd_col);
            read_pending_ = true;
            read_delay_ = READ_LATENCY;
            ++read_commands_;
            break;
        case CMD_ACT:
        case CMD_PRE:
        case CMD_REF:
        case CMD_NOP:
            break;
        default:
            std::fprintf(stderr, "FAIL: illegal DRAM command type %u\n", s.cmd_type);
            std::exit(1);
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

    int train_count_ = 0;
    bool train_done_ = false;

    bool read_pending_ = false;
    int read_delay_ = 0;
    Block read_block_ = {};
    bool rd_valid_ = false;
    Block rd_data_ = {};
    int write_commands_ = 0;
    int read_commands_ = 0;
};

struct ExtPending {
    Block data = {};
    Tag tag = {};
};

class ExtMemory {
public:
    static constexpr int MEM_PORTS = 2;

    void load_image(const char* path) {
        std::ifstream f(path, std::ios::binary);
        EXPECT(f.good(), "cannot open the DRAM top smoke image");
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                   std::istreambuf_iterator<char>());
        EXPECT(!bytes.empty(), "the DRAM top smoke image is empty");
        EXPECT(bytes.size() <= 0x1000u, "the smoke image exceeds the boot window");

        for (size_t off = 0; off < bytes.size(); ++off) {
            const uint32_t addr = TEST_SRAM_BASE + static_cast<uint32_t>(off);
            Block& block = block_at(addr >> 6);
            block[addr & 63u] = bytes[off];
        }
    }

    struct Sample {
        bool req_valid = false;
        bool req_rw = false;
        uint32_t req_addr = 0;
        Block req_data = {};
        uint64_t req_byteen = 0;
        Tag req_tag = {};
        bool rsp_ready = false;
    };

    Block block_copy(uint32_t byte_addr) const {
        const auto it = mem_.find(byte_addr >> 6);
        return it == mem_.end() ? Block{} : it->second;
    }

    uint32_t read_word(uint32_t byte_addr) const {
        const Block b = block_copy(byte_addr);
        return block_word(b, static_cast<int>(byte_addr & 63u));
    }

    void update(bool rsp_fire[MEM_PORTS], const Sample samples[MEM_PORTS]) {
        for (int p = 0; p < MEM_PORTS; ++p) {
            if (rsp_fire[p]) {
                rsp_valid_[p] = false;
                ++rsp_count_;
            }
        }

        for (int p = 0; p < MEM_PORTS; ++p) {
            const Sample& s = samples[p];
            if (!s.req_valid) {
                continue;
            }
            ++req_count_;
            last_addr_ = s.req_addr << 6;
            if (s.req_rw) {
                ++write_count_;
            } else {
                ++read_count_;
            }
            if (s.req_addr >= WINDOW_BASE_BLK
                && s.req_addr < WINDOW_BASE_BLK + WINDOW_BLOCKS) {
                std::fprintf(stderr,
                             "FAIL: DRAM-window request leaked to external port %d (addr 0x%x)\n",
                             p, s.req_addr);
                std::exit(1);
            }

            if (s.req_rw) {
                Block& block = block_at(s.req_addr);
                for (int i = 0; i < BLOCK_BYTES; ++i) {
                    if ((s.req_byteen >> i) & 1ULL) {
                        block[i] = s.req_data[i];
                    }
                }
            } else {
                pending_[p].push_back(ExtPending{block_at(s.req_addr), s.req_tag});
            }
        }

        for (int p = 0; p < MEM_PORTS; ++p) {
            if (!rsp_valid_[p] && !pending_[p].empty()) {
                const ExtPending rsp = pending_[p].front();
                pending_[p].pop_front();
                rsp_valid_[p] = true;
                rsp_data_[p] = rsp.data;
                rsp_tag_[p] = rsp.tag;
            }
        }
    }

    bool rsp_valid(int p) const { return rsp_valid_[p]; }
    const Block& rsp_data(int p) const { return rsp_data_[p]; }
    const Tag& rsp_tag(int p) const { return rsp_tag_[p]; }
    int req_count() const { return req_count_; }
    int read_count() const { return read_count_; }
    int write_count() const { return write_count_; }
    int rsp_count() const { return rsp_count_; }
    uint32_t last_addr() const { return last_addr_; }

private:
    Block& block_at(uint32_t block_addr) {
        auto it = mem_.find(block_addr);
        if (it == mem_.end()) {
            it = mem_.emplace(block_addr, Block{}).first;
        }
        return it->second;
    }

    std::unordered_map<uint32_t, Block> mem_;
    std::deque<ExtPending> pending_[MEM_PORTS];
    int req_count_ = 0;
    int read_count_ = 0;
    int write_count_ = 0;
    int rsp_count_ = 0;
    uint32_t last_addr_ = 0;
    bool rsp_valid_[MEM_PORTS] = {};
    Block rsp_data_[MEM_PORTS] = {};
    Tag rsp_tag_[MEM_PORTS] = {};
};

struct Harness {
    Device* dut = nullptr;
    ExtMemory ext;
    PhyModel phy;
    uint64_t cycle = 0;
    bool saw_enabled = false;

    Harness() {
        dut = new Device;
    }
    ~Harness() {
        delete dut;
    }

    void apply_model_inputs() {
        dut->p0_req_ready = 1;
        dut->p1_req_ready = 1;
        dut->p0_rsp_valid = ext.rsp_valid(0) ? 1 : 0;
        block_to_port(dut->p0_rsp_data, ext.rsp_data(0));
        tag_to_port(dut->p0_rsp_tag, ext.rsp_tag(0));
        dut->p1_rsp_valid = ext.rsp_valid(1) ? 1 : 0;
        block_to_port(dut->p1_rsp_data, ext.rsp_data(1));
        tag_to_port(dut->p1_rsp_tag, ext.rsp_tag(1));

        dut->dram_phy_train_done = phy.train_done() ? 1 : 0;
        dut->dram_phy_cmd_ready = phy.cmd_ready() ? 1 : 0;
        dut->dram_phy_wr_ready = phy.wr_ready() ? 1 : 0;
        dut->dram_phy_rd_valid = phy.rd_valid() ? 1 : 0;
        block_to_port(dut->dram_phy_rd_data, phy.rd_data());
    }

    void tick() {
        apply_model_inputs();
        dut->clk = 0;
        dut->eval();

        ExtMemory::Sample samples[2];
        bool rsp_fire[2] = {};
        const bool rsp_ready[2] = {
            dut->p0_rsp_ready != 0,
            dut->p1_rsp_ready != 0,
        };
        samples[0].req_valid = dut->p0_req_valid != 0;
        samples[0].req_rw = dut->p0_req_rw != 0;
        samples[0].req_addr = static_cast<uint32_t>(dut->p0_req_addr);
        samples[0].req_data = port_to_block(dut->p0_req_data);
        samples[0].req_byteen = port_to_u64(dut->p0_req_byteen);
        samples[0].req_tag = port_to_tag(dut->p0_req_tag);
        samples[1].req_valid = dut->p1_req_valid != 0;
        samples[1].req_rw = dut->p1_req_rw != 0;
        samples[1].req_addr = static_cast<uint32_t>(dut->p1_req_addr);
        samples[1].req_data = port_to_block(dut->p1_req_data);
        samples[1].req_byteen = port_to_u64(dut->p1_req_byteen);
        samples[1].req_tag = port_to_tag(dut->p1_req_tag);
        rsp_fire[0] = ext.rsp_valid(0) && rsp_ready[0];
        rsp_fire[1] = ext.rsp_valid(1) && rsp_ready[1];

        PhySample phy_sample;
        phy_sample.train_req = dut->dram_phy_train_req != 0;
        phy_sample.cmd_valid = dut->dram_phy_cmd_valid != 0;
        phy_sample.cmd_ready = phy.cmd_ready();
        phy_sample.cmd_type = static_cast<uint8_t>(dut->dram_phy_cmd_type);
        phy_sample.cmd_bank = static_cast<uint8_t>(dut->dram_phy_cmd_bank);
        phy_sample.cmd_row = static_cast<uint16_t>(dut->dram_phy_cmd_row);
        phy_sample.cmd_col = static_cast<uint8_t>(dut->dram_phy_cmd_col);
        phy_sample.wr_valid = dut->dram_phy_wr_valid != 0;
        phy_sample.wr_ready = phy.wr_ready();
        phy_sample.wr_data = port_to_block(dut->dram_phy_wr_data);
        phy_sample.wr_be = port_to_u64(dut->dram_phy_wr_be);
        phy_sample.rd_ready = dut->dram_phy_rd_ready != 0;

        if (dut->dram_enabled != 0) {
            saw_enabled = true;
        }

        dut->clk = 1;
        dut->eval();

        dut->clk = 0;
        dut->eval();

        ext.update(rsp_fire, samples);
        phy.step(phy_sample);
        ++cycle;
    }

    void reset_sequence() {
        dut->clk = 0;
        dut->reset = 1;
        dut->start = 0;
        dut->dcr_req_valid = 0;
        dut->dcr_req_rw = 0;
        dut->dcr_req_addr = 0;
        dut->dcr_req_data = 0;
        apply_model_inputs();

        for (int i = 0; i < 40; ++i) {
            tick();
        }
        dut->reset = 0;
        for (int i = 0; i < 10; ++i) {
            tick();
        }
    }

    void dcr_write(uint32_t addr, uint32_t data) {
        dut->dcr_req_valid = 1;
        dut->dcr_req_rw = 1;
        dut->dcr_req_addr = addr;
        dut->dcr_req_data = data;
        tick();
        dut->dcr_req_valid = 0;
        tick();
    }

    void boot_program() {
        const uint32_t entry = TEST_SRAM_BASE;

        // One active thread, as the standalone rtlsim driver launches a
        // single-thread kernel: block dim 1, block size 1, warp step = all
        // threads of the core.
        dcr_write(0x010, entry);                 // STARTUP_ADDR0
        dcr_write(0x011, 0);                     // STARTUP_ADDR1
        dcr_write(0x012, entry);                 // KERNEL_ENTRY0
        dcr_write(0x013, 0);                     // KERNEL_ENTRY1
        dcr_write(0x014, 0);                     // STARTUP_ARG0
        dcr_write(0x015, 0);                     // STARTUP_ARG1
        dcr_write(0x016, 1);                     // BLOCK_DIM_X
        dcr_write(0x017, 1);                     // BLOCK_DIM_Y
        dcr_write(0x018, 1);                     // BLOCK_DIM_Z
        dcr_write(0x019, 1);                     // GRID_DIM_X
        dcr_write(0x01a, 1);                     // GRID_DIM_Y
        dcr_write(0x01b, 1);                     // GRID_DIM_Z
        dcr_write(0x01c, 0);                     // LMEM_SIZE
        dcr_write(0x01d, 1);                     // BLOCK_SIZE
        dcr_write(0x01e, VX_CFG_NUM_THREADS);    // WARP_STEP_X
        dcr_write(0x01f, 0);                     // WARP_STEP_Y
        dcr_write(0x020, 0);                     // WARP_STEP_Z
        dcr_write(0x021, 1);                     // CLUSTER_DIM_X
        dcr_write(0x022, 1);                     // CLUSTER_DIM_Y
        dcr_write(0x023, 1);                     // CLUSTER_DIM_Z

        for (int i = 0; i < 100 && dut->busy; ++i) {
            tick();
        }

        dut->start = 1;
        tick();
        dut->start = 0;
        tick();
    }
};

static void check_block_word(const Block& block, int off, uint32_t expected,
                             const char* what) {
    const uint32_t got = block_word(block, off);
    if (got != expected) {
        std::fprintf(stderr, "FAIL: %s: got 0x%08x, expected 0x%08x\n",
                     what, got, expected);
        std::exit(1);
    }
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);

    Harness h;
    h.ext.load_image(DRAM_TOP_IMAGE_PATH);
    h.reset_sequence();
    h.boot_program();

    constexpr uint64_t CYCLE_BUDGET = 500000ULL;
    bool done = false;
    for (uint64_t i = 0; i < CYCLE_BUDGET; ++i) {
        if (h.ext.read_word(RESULT_BASE + 8) == RESULT_MARKER) {
            done = true;
            break;
        }
        h.tick();
    }

    if (!done) {
        std::fprintf(stderr,
                     "FAIL: timeout after %llu cycles: ext[0x%x]=0x%08x ext[0x%x]=0x%08x ext[0x%x]=0x%08x\n",
                     static_cast<unsigned long long>(h.cycle),
                     RESULT_BASE, h.ext.read_word(RESULT_BASE),
                     RESULT_BASE + 4, h.ext.read_word(RESULT_BASE + 4),
                     RESULT_BASE + 8, h.ext.read_word(RESULT_BASE + 8));
        std::fprintf(stderr,
                     "      phy writes=%d reads=%d enabled=%u ecc=%u/%u busy=%u\n",
                     h.phy.write_commands(), h.phy.read_commands(),
                     static_cast<unsigned>(h.dut->dram_enabled),
                     static_cast<unsigned>(h.dut->dram_ecc_corrected_count),
                     static_cast<unsigned>(h.dut->dram_ecc_uncorrected_count),
                     static_cast<unsigned>(h.dut->busy));
        std::fprintf(stderr, "      ext reqs=%d reads=%d writes=%d rsps=%d last_addr=0x%08x\n",
                     h.ext.req_count(), h.ext.read_count(), h.ext.write_count(),
                     h.ext.rsp_count(), h.ext.last_addr());
        return 1;
    }

    EXPECT(h.saw_enabled, "DRAM attach never reported enabled");
    EXPECT(h.dut->dram_ecc_corrected_count == 0,
           "behavioral DRAM traffic reported corrected ECC errors");
    EXPECT(h.dut->dram_ecc_uncorrected_count == 0,
           "behavioral DRAM traffic reported uncorrected ECC errors");

    const Block result_block = h.ext.block_copy(RESULT_BASE);
    check_block_word(result_block, 0, 0x11223344u,
                     "result word 0 from external test SRAM");
    check_block_word(result_block, 4, 0x5a5a1234u,
                     "result word 1 from external test SRAM");
    check_block_word(result_block, 8, RESULT_MARKER,
                     "result marker from external test SRAM");

    EXPECT(h.phy.write_commands() >= 2, "behavioral PHY saw fewer than two DRAM writes");
    EXPECT(h.phy.read_commands() >= 1, "behavioral PHY saw no DRAM read");

    check_block_word(h.phy.block(0, 0, 0), 0, 0x11223344u,
                     "first DRAM write reached behavioral PHY");
    check_block_word(h.phy.block(0, 0, 1), 0, 0x5a5a1234u,
                     "second DRAM write reached behavioral PHY");

    std::printf("PASSED - DRAM top smoke: Vortex write/read through attach and behavioral PHY\n");
    std::printf("  cycles=%llu phy writes=%d reads=%d\n",
                static_cast<unsigned long long>(h.cycle),
                h.phy.write_commands(), h.phy.read_commands());

    return 0;
}
