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

// Smoke test for the DRAM-enabled Vortex top: a tiny RV32 program writes and
// reads the DRAM window while C++ drives external SRAM and a behavioral PHY.

#include "VVX_dram_top_tb_top.h"
#include "verilated.h"
#include "VX_config.h"
#include "VX_types.h"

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
constexpr int DATA_COL_BITS = 3;

constexpr int clog2(uint32_t value) {
    int bits = 0;
    while ((uint32_t(1) << bits) < value) {
        ++bits;
    }
    return bits;
}

constexpr int BANK_BITS = clog2(BANK_GROUPS * BANKS_PER_GROUP);
constexpr int NUM_BANKS = 1 << BANK_BITS;
constexpr int ADDR_WIDTH = DATA_COL_BITS + BANK_BITS + ROW_BITS;
constexpr uint32_t WINDOW_BLOCKS = uint32_t(1) << ADDR_WIDTH;
constexpr uint64_t LPDDR5_T_REFI = 3124;

#ifndef VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE_ALL_BANK_TIMER
#error "dram_top bench requires the all-bank refresh timer profile"
#endif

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
    uint8_t cmd_type = CMD_NOP;
    uint8_t cmd_bank = 0;
    uint16_t cmd_row = 0;
    uint8_t cmd_col = 0;
    bool wr_valid = false;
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
    int ref_commands() const { return ref_commands_; }
    size_t pending_corruptions() const { return corruptions_.size(); }

    void corrupt_on_read(int bank, int row, int col, int bit, int skip_reads = 0) {
        corruptions_.push_back(Corruption{key_of(bank, row, col), bit, skip_reads});
    }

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

        if (!s.cmd_valid || !cmd_ready()) {
            return;
        }

        if (s.cmd_bank >= NUM_BANKS) {
            std::fprintf(stderr, "FAIL: controller issued bank %u outside geometry\n",
                         s.cmd_bank);
            std::exit(1);
        }

        switch (s.cmd_type) {
        case CMD_WR: {
            EXPECT(s.wr_valid && wr_ready(),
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
        case CMD_RD: {
            const uint32_t key = key_of(s.cmd_bank, s.cmd_row, s.cmd_col);
            for (auto it = corruptions_.begin(); it != corruptions_.end(); ++it) {
                if (it->key != key) {
                    continue;
                }
                if (it->skip_reads > 0) {
                    --it->skip_reads;
                    continue;
                }
                Block& stored = block_at(s.cmd_bank, s.cmd_row, s.cmd_col);
                stored[it->bit >> 3] ^= static_cast<uint8_t>(1u << (it->bit & 7));
                corruptions_.erase(it);
                break;
            }
            pending_reads_.push_back(PendingRead{
                block_at(s.cmd_bank, s.cmd_row, s.cmd_col), READ_LATENCY});
            ++read_commands_;
            break;
        }
        case CMD_REF:
            ++ref_commands_;
            break;
        case CMD_ACT:
        case CMD_PRE:
        case CMD_NOP:
            break;
        default:
            std::fprintf(stderr, "FAIL: illegal DRAM command type %u\n", s.cmd_type);
            std::exit(1);
        }
    }

private:
    struct Corruption {
        uint32_t key;
        int bit;
        int skip_reads;
    };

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

    struct PendingRead {
        Block block = {};
        int delay = 0;
    };
    std::deque<PendingRead> pending_reads_;
    bool rd_valid_ = false;
    Block rd_data_ = {};
    int write_commands_ = 0;
    int read_commands_ = 0;
    int ref_commands_ = 0;
    std::vector<Corruption> corruptions_;
};

struct ExtPending {
    Block data = {};
    uint32_t tag = 0;
};

class ExtMemory {
public:
    static constexpr int MEM_PORTS = 2;

    struct Request {
        bool valid = false;
        bool rw = false;
        uint32_t addr = 0;
        Block data = {};
        uint64_t byteen = 0;
        uint32_t tag = 0;
    };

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

    uint32_t read_word(uint32_t byte_addr) const {
        const auto it = mem_.find(byte_addr >> 6);
        if (it == mem_.end()) {
            return 0;
        }
        return block_word(it->second, static_cast<int>(byte_addr & 63u));
    }

    void update(const bool rsp_fire[MEM_PORTS],
                const Request requests[MEM_PORTS]) {
        for (int p = 0; p < MEM_PORTS; ++p) {
            if (rsp_fire[p]) {
                rsp_valid_[p] = false;
            }
        }

        for (int p = 0; p < MEM_PORTS; ++p) {
            const Request& req = requests[p];
            if (!req.valid) {
                continue;
            }
            if (req.addr >= WINDOW_BASE_BLK
                && req.addr < WINDOW_BASE_BLK + WINDOW_BLOCKS) {
                std::fprintf(stderr,
                             "FAIL: DRAM-window request leaked to external port %d (addr 0x%x)\n",
                             p, req.addr);
                std::exit(1);
            }

            if (req.rw) {
                Block& block = block_at(req.addr);
                for (int i = 0; i < BLOCK_BYTES; ++i) {
                    if ((req.byteen >> i) & 1ULL) {
                        block[i] = req.data[i];
                    }
                }
            } else {
                pending_[p].push_back(ExtPending{block_at(req.addr), req.tag});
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
    uint32_t rsp_tag(int p) const { return rsp_tag_[p]; }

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
    bool rsp_valid_[MEM_PORTS] = {};
    Block rsp_data_[MEM_PORTS] = {};
    uint32_t rsp_tag_[MEM_PORTS] = {};
};

struct Harness {
    Device* dut = nullptr;
    ExtMemory ext;
    PhyModel phy;
    uint64_t cycle = 0;
    bool saw_enabled = false;
    uint64_t enable_cycle = 0;
    std::vector<uint64_t> timer_ref_cycles;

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
        u32_to_port(dut->p0_rsp_tag, ext.rsp_tag(0));
        dut->p1_rsp_valid = ext.rsp_valid(1) ? 1 : 0;
        block_to_port(dut->p1_rsp_data, ext.rsp_data(1));
        u32_to_port(dut->p1_rsp_tag, ext.rsp_tag(1));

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

        ExtMemory::Request requests[2];
        requests[0] = ExtMemory::Request{
            dut->p0_req_valid != 0,
            dut->p0_req_rw != 0,
            static_cast<uint32_t>(dut->p0_req_addr),
            port_to_block(dut->p0_req_data),
            port_to_u64(dut->p0_req_byteen),
            port_to_u32(dut->p0_req_tag),
        };
        requests[1] = ExtMemory::Request{
            dut->p1_req_valid != 0,
            dut->p1_req_rw != 0,
            static_cast<uint32_t>(dut->p1_req_addr),
            port_to_block(dut->p1_req_data),
            port_to_u64(dut->p1_req_byteen),
            port_to_u32(dut->p1_req_tag),
        };
        const bool rsp_fire[2] = {
            ext.rsp_valid(0) && (dut->p0_rsp_ready != 0),
            ext.rsp_valid(1) && (dut->p1_rsp_ready != 0),
        };

        PhySample phy_sample;
        phy_sample.train_req = dut->dram_phy_train_req != 0;
        phy_sample.cmd_valid = dut->dram_phy_cmd_valid != 0;
        phy_sample.cmd_type = static_cast<uint8_t>(dut->dram_phy_cmd_type);
        phy_sample.cmd_bank = static_cast<uint8_t>(dut->dram_phy_cmd_bank);
        phy_sample.cmd_row = static_cast<uint16_t>(dut->dram_phy_cmd_row);
        phy_sample.cmd_col = static_cast<uint8_t>(dut->dram_phy_cmd_col);
        phy_sample.wr_valid = dut->dram_phy_wr_valid != 0;
        phy_sample.wr_data = port_to_block(dut->dram_phy_wr_data);
        phy_sample.wr_be = port_to_u64(dut->dram_phy_wr_be);
        phy_sample.rd_ready = dut->dram_phy_rd_ready != 0;

        if (dut->dram_enabled != 0) {
            if (!saw_enabled) {
                saw_enabled = true;
                enable_cycle = cycle;
            }
        }
        if (phy_sample.cmd_valid && phy.cmd_ready()
            && phy_sample.cmd_type == CMD_REF && saw_enabled) {
            timer_ref_cycles.push_back(cycle);
        }

        dut->clk = 1;
        dut->eval();
        dut->clk = 0;
        dut->eval();

        ext.update(rsp_fire, requests);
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

    uint32_t dcr_read(uint32_t addr) {
        dut->dcr_req_valid = 1;
        dut->dcr_req_rw = 0;
        dut->dcr_req_addr = addr;
        dut->dcr_req_data = 0;
        tick();
        dut->dcr_req_valid = 0;
        uint32_t value = 0;
        bool got = false;
        for (int i = 0; i < 16 && !got; ++i) {
            if (dut->dcr_rsp_valid != 0) {
                value = static_cast<uint32_t>(dut->dcr_rsp_data);
                got = true;
            } else {
                tick();
            }
        }
        EXPECT(got, "DRAM status DCR read returned no response");
        tick();
        return value;
    }

    void boot_program() {
        const uint32_t writes[][2] = {
            {VX_DCR_KMU_STARTUP_ADDR0, TEST_SRAM_BASE},
            {VX_DCR_KMU_STARTUP_ADDR1, 0},
            {VX_DCR_KMU_KERNEL_ENTRY0, TEST_SRAM_BASE},
            {VX_DCR_KMU_KERNEL_ENTRY1, 0},
            {VX_DCR_KMU_STARTUP_ARG0, 0},
            {VX_DCR_KMU_STARTUP_ARG1, 0},
            {VX_DCR_KMU_BLOCK_DIM_X, 1},
            {VX_DCR_KMU_BLOCK_DIM_Y, 1},
            {VX_DCR_KMU_BLOCK_DIM_Z, 1},
            {VX_DCR_KMU_GRID_DIM_X, 1},
            {VX_DCR_KMU_GRID_DIM_Y, 1},
            {VX_DCR_KMU_GRID_DIM_Z, 1},
            {VX_DCR_KMU_LMEM_SIZE, 0},
            {VX_DCR_KMU_BLOCK_SIZE, 1},
            {VX_DCR_KMU_WARP_STEP_X, VX_CFG_NUM_THREADS},
            {VX_DCR_KMU_WARP_STEP_Y, 0},
            {VX_DCR_KMU_WARP_STEP_Z, 0},
            {VX_DCR_KMU_CLUSTER_DIM_X, 1},
            {VX_DCR_KMU_CLUSTER_DIM_Y, 1},
            {VX_DCR_KMU_CLUSTER_DIM_Z, 1},
        };
        for (const auto& write : writes) {
            dcr_write(write[0], write[1]);
        }

        for (int i = 0; i < 100 && dut->busy; ++i) {
            tick();
        }
        dut->start = 1;
        tick();
        dut->start = 0;
        tick();
    }
};

static void check_word(uint32_t got, uint32_t expected, const char* what) {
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
    // The first read of block 0 is the partial-write RMW. Flip one data bit
    // before the first software read (corrected) and a second bit before the
    // second software read (uncorrected).
    h.phy.corrupt_on_read(0, 0, 0, 0, 1);
    h.phy.corrupt_on_read(0, 0, 0, 9, 1);
    h.reset_sequence();
    h.boot_program();

    constexpr uint64_t CYCLE_BUDGET = 500000ULL;
    uint64_t cycles = 0;
    for (; cycles < CYCLE_BUDGET; ++cycles) {
        if (h.ext.read_word(RESULT_BASE + 8) == RESULT_MARKER) {
            break;
        }
        h.tick();
    }
    if (cycles == CYCLE_BUDGET) {
        std::fprintf(stderr,
                     "FAIL: timeout after %llu cycles: output 0x%08x 0x%08x 0x%08x\n",
                     static_cast<unsigned long long>(h.cycle),
                     h.ext.read_word(RESULT_BASE),
                     h.ext.read_word(RESULT_BASE + 4),
                     h.ext.read_word(RESULT_BASE + 8));
        std::fprintf(stderr,
                     "      phy writes=%d reads=%d enabled=%u ecc=%u/%u busy=%u\n",
                     h.phy.write_commands(), h.phy.read_commands(),
                     static_cast<unsigned>(h.dut->dram_enabled),
                     static_cast<unsigned>(h.dut->dram_ecc_corrected_count),
                     static_cast<unsigned>(h.dut->dram_ecc_uncorrected_count),
                     static_cast<unsigned>(h.dut->busy));
        return 1;
    }

    EXPECT(h.saw_enabled, "DRAM attach never reported enabled");

    // Keep the idle top running long enough to observe three timer-driven
    // refreshes after the program completes. The first refresh closes open
    // banks; the next two are idle and must be spaced by T_REFI.
    const size_t base_refs = h.timer_ref_cycles.size();
    const uint64_t refresh_budget = 4 * LPDDR5_T_REFI + 1000;
    const uint64_t refresh_start = h.cycle;
    while (h.timer_ref_cycles.size() < base_refs + 3
           && (h.cycle - refresh_start) < refresh_budget) {
        h.tick();
    }
    EXPECT(h.timer_ref_cycles.size() >= base_refs + 3,
           "timer through Vortex did not issue periodic REF commands");
    const uint64_t ref_gap = h.timer_ref_cycles[base_refs + 2]
                             - h.timer_ref_cycles[base_refs + 1];
    EXPECT(ref_gap + 8 >= LPDDR5_T_REFI && ref_gap <= LPDDR5_T_REFI + 8,
           "top-level refresh interval is not T_REFI");
    EXPECT(h.phy.ref_commands() > static_cast<int>(h.timer_ref_cycles.size()),
           "controller initialization did not issue the first REF");

    EXPECT(h.phy.pending_corruptions() == 0,
           "behavioral PHY did not consume both scheduled ECC corruptions");
    EXPECT(h.dut->dram_ecc_corrected_count == 1,
           "top-level corrected ECC counter is wrong");
    EXPECT(h.dut->dram_ecc_uncorrected_count == 1,
           "top-level uncorrected ECC counter is wrong");
    EXPECT(h.dut->dram_ecc_fault_sticky != 0,
           "top-level sticky ECC fault was not reported");
    EXPECT(h.dut->dram_ecc_fault_uncorrected != 0,
           "top-level uncorrected ECC fault was not reported");
    EXPECT(h.dut->dram_ecc_last_syndrome != 0,
           "top-level ECC syndrome was not reported");
    const uint32_t top_ecc_sticky = static_cast<uint32_t>(h.dut->dram_ecc_fault_sticky);
    const uint32_t top_ecc_uncorr = static_cast<uint32_t>(h.dut->dram_ecc_fault_uncorrected);
    const uint32_t top_ecc_syndrome = static_cast<uint32_t>(h.dut->dram_ecc_last_syndrome);

    const uint32_t dcr_ch0 = VX_DCR_DRAM_STATE_BEGIN;
    EXPECT(h.dcr_read(dcr_ch0 + VX_DCR_DRAM_CORRECTED_OFF) == 1,
           "DCR corrected ECC counter is wrong");
    EXPECT(h.dcr_read(dcr_ch0 + VX_DCR_DRAM_UNCORRECTED_OFF) == 1,
           "DCR uncorrected ECC counter is wrong");
    const uint32_t dcr_fault = h.dcr_read(dcr_ch0 + VX_DCR_DRAM_FAULT_OFF);
    EXPECT((dcr_fault & 1u) != 0,
           "DCR sticky ECC flag is not set");
    EXPECT((dcr_fault & 2u) != 0,
           "DCR uncorrected ECC flag is not set");
    EXPECT(((dcr_fault >> 8) & 0xffu) == (top_ecc_syndrome & 0xffu),
           "DCR ECC syndrome does not match top-level status");
    EXPECT(h.dcr_read(dcr_ch0 + VX_DCR_DRAM_CH_STRIDE + VX_DCR_DRAM_CORRECTED_OFF) == 0,
           "DCR read of an absent DRAM channel was not zero");

    h.dcr_write(dcr_ch0 + VX_DCR_DRAM_CLEAR_OFF, 0);
    EXPECT((h.dcr_read(dcr_ch0 + VX_DCR_DRAM_FAULT_OFF) & 3u) == 3u,
           "DCR clear write of zero changed fault state");
    h.dcr_write(dcr_ch0 + VX_DCR_DRAM_CLEAR_OFF, 1);
    EXPECT(h.dcr_read(dcr_ch0 + VX_DCR_DRAM_FAULT_OFF) == 0,
           "DCR clear did not clear fault flags and syndrome");
    EXPECT(h.dcr_read(dcr_ch0 + VX_DCR_DRAM_CORRECTED_OFF) == 1,
           "DCR clear changed the corrected counter");
    EXPECT(h.dcr_read(dcr_ch0 + VX_DCR_DRAM_UNCORRECTED_OFF) == 1,
           "DCR clear changed the uncorrected counter");
    EXPECT(h.dut->dram_ecc_fault_sticky == 0
               && h.dut->dram_ecc_fault_uncorrected == 0
               && h.dut->dram_ecc_last_syndrome == 0,
           "DCR clear did not clear top-level fault outputs");

    check_word(h.ext.read_word(RESULT_BASE), 0x11223344u,
               "result word 0 from external test SRAM");
    check_word(h.ext.read_word(RESULT_BASE + 4), 0x5a5a1234u,
               "result word 1 from external test SRAM");
    check_word(h.ext.read_word(RESULT_BASE + 12), 0x11223344u,
               "corrected result word from external test SRAM");
    check_word(h.ext.read_word(RESULT_BASE + 8), RESULT_MARKER,
               "result marker from external test SRAM");

    EXPECT(h.phy.write_commands() >= 2, "behavioral PHY saw fewer than two DRAM writes");
    EXPECT(h.phy.read_commands() >= 1, "behavioral PHY saw no DRAM read");

    check_word(block_word(h.phy.block(0, 0, 1), 0), 0x5a5a1234u,
               "second DRAM write reached behavioral PHY");

    std::printf("PASSED - DRAM top smoke: Vortex write/read through attach and behavioral PHY\n");
    std::printf("  cycles=%llu phy writes=%d reads=%d refs=%d timer_refs=%zu\n",
                static_cast<unsigned long long>(h.cycle),
                h.phy.write_commands(), h.phy.read_commands(),
                h.phy.ref_commands(), h.timer_ref_cycles.size());
    std::printf("  ecc corrected=%u uncorrected=%u sticky=%u uncorr_sticky=%u syndrome=0x%02x\n",
                static_cast<unsigned>(h.dut->dram_ecc_corrected_count),
                static_cast<unsigned>(h.dut->dram_ecc_uncorrected_count),
                top_ecc_sticky, top_ecc_uncorr, top_ecc_syndrome);
    return 0;
}
