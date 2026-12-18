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

// ============================================================================
// Verilator testbench: boot sixteen cores and read sixteen result words over
// the SBA.
//
// The SBA sits on the memory side of the cluster's L1s, so a word is observable
// here only after it left the core that wrote it — which is why the readout is
// keyed on %coreid and each core owns its own 64 B line. The result words are
// read once, after the flags match: polling the result itself would accept a
// wrong word that a later store overwrote.
// ============================================================================

#include "VVX_t0_cluster_tb_top.h"
#include "verilated.h"
#include "VX_config.h"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#ifndef T0_CLUSTER_IMAGE_PATH
#error "T0_CLUSTER_IMAGE_PATH must name the toolchain-built readout image"
#endif

#define EXPECT(cond, msg) do {                                      \
    if (!(cond)) {                                                  \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        std::exit(1);                                               \
    }                                                               \
} while (0)

static VVX_t0_cluster_tb_top* dut = nullptr;

// The image writes one store pair per core from lane 0, and the readout map is
// sized from the core count, so a build at another shape must fail here rather
// than pass while measuring a smaller machine.
static_assert(VX_CFG_NUM_CLUSTERS == 1, "this bench is one 16-core cluster");
static_assert(VX_CFG_NUM_CORES == 16, "this bench reads back sixteen cores");
static_assert(VX_CFG_SOCKET_SIZE == 1, "one core per socket at this shape");
static_assert(VX_CFG_NUM_THREADS == 4, "the image's lane-0 guard assumes four threads");
static_assert(VX_CFG_DCACHE_WRITEBACK == 0,
              "an SBA read sees a core's write only through a write-through L1");

// Readout map: one 64 B line per core, a guard line past the last one.
static const uint32_t RESULT_BASE  = 0x80002000u;
static const uint32_t CORE_STRIDE  = 64u;
static const uint32_t GUARD_ADDR   = RESULT_BASE + CORE_STRIDE * 16u;
static const uint32_t SENTINEL     = 0xdeadbeefu;
static const uint32_t GUARD_VALUE  = 0xfeedfaceu;
static const uint32_t RESULT_TAG   = 0xc0de0000u;
static const uint32_t FLAG_TAG     = 0xc0de1000u;

// Correctness bounds, not performance claims: one single-outstanding SRAM
// serializes sixteen cores' fetch and write-through traffic.
//
// They are overridable so a slow host can be given a wider bound, or a
// regression a tighter one, without rebuilding the model: env wins over the
// default that the lane has always used.
static uint64_t CYCLE_BUDGET = 20000000ULL;
static uint64_t STAGE_BUDGET = 5000000ULL;

// A flat sixteen-core model runs at a few kHz and the driver is silent until it
// ends, so an hour of work is indistinguishable from a hang. One line per
// interval, on unbuffered stderr where the lane's log already catches failures,
// keeps the run observable; the phase name says which stage is slow.
static const uint64_t HEARTBEAT_INTERVAL = 1000000ULL;
static uint64_t heartbeat_next = HEARTBEAT_INTERVAL;
static const char* current_phase = "setup";
static std::chrono::steady_clock::time_point started;

static uint64_t cycles = 0;

static uint64_t budget_from_env(const char* name, uint64_t fallback) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') return fallback;

    errno = 0;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(raw, &end, 0);
    // A typo would otherwise silently become zero (no cycles) or ULLONG_MAX
    // (no bound at all), so an unusable value is a failure, not a fallback.
    if (errno != 0 || end == raw || *end != '\0' || parsed == 0) {
        std::fprintf(stderr, "FAIL %s:%d: %s=\"%s\" is not a positive cycle count\n",
                     __FILE__, __LINE__, name, raw);
        std::exit(1);
    }
    return (uint64_t)parsed;
}

static void heartbeat() {
    if (cycles < heartbeat_next) return;
    while (heartbeat_next <= cycles) heartbeat_next += HEARTBEAT_INTERVAL;

    const double secs =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::fprintf(stderr, "[hb] %llu cycles, %.1f s elapsed, %.2f kHz, phase: %s\n",
                 (unsigned long long)cycles, secs,
                 secs > 0.0 ? (double)cycles / secs / 1000.0 : 0.0, current_phase);
}

bool sim_trace_enabled() {
    return false;
}

// One core clock cycle (posedge included).
static void core_cycle() {
    dut->clk = 0;
    dut->eval();
    dut->clk = 1;
    dut->eval();
    dut->clk = 0;
    dut->eval();
    ++cycles;
    heartbeat();
}

static void core_cycles(int n) {
    for (int i = 0; i < n; ++i) core_cycle();
}

// Freezing the clock parks a DMI request in the DTM; the single-core bench uses
// that for the busy path, this one only needs a settled bus.
static bool core_frozen = false;

static void tck_settle() {
    if (core_frozen) {
        dut->eval();
    } else {
        core_cycles(8);
    }
}

// TCK is the slow clock: hold each phase for several core cycles so the
// two-flop synchronizers and the DM have time to settle.
static int tck_cycle(int tms, int tdi) {
    dut->jtag_tck = 0;
    dut->jtag_tms = tms;
    dut->jtag_tdi = tdi;
    dut->eval();
    tck_settle();

    dut->jtag_tck = 1;
    dut->eval();
    int tdo = dut->jtag_tdo;
    tck_settle();

    dut->jtag_tck = 0;
    dut->eval();
    tck_settle();
    return tdo;
}

static const uint8_t IR_IDCODE = 0x01;
static const uint8_t IR_BYPASS = 0x00;
static const uint8_t IR_DMI    = 0x11;

static const uint8_t DM_DMCONTROL  = 0x10;
static const uint8_t DM_DMSTATUS   = 0x11;
static const uint8_t DM_COMMAND    = 0x17;
static const uint8_t DM_ABSTRACTCS = 0x16;
static const uint8_t DM_SBCS       = 0x38;
static const uint8_t DM_SBADDRESS0 = 0x39;
static const uint8_t DM_SBDATA0    = 0x3c;

static void tap_reset() {
    dut->jtag_trst_n = 0;
    tck_cycle(1, 0);
    tck_cycle(1, 0);
    dut->jtag_trst_n = 1;
    for (int i = 0; i < 5; ++i) tck_cycle(1, 0);
    tck_cycle(0, 0);
}

static void ir_scan(uint8_t ir) {
    tck_cycle(1, 0); // Select-DR
    tck_cycle(1, 0); // Select-IR
    tck_cycle(0, 0); // Capture-IR
    tck_cycle(0, 0); // Shift-IR
    for (int i = 0; i < 5; ++i) {
        int tms = (i == 4) ? 1 : 0;
        tck_cycle(tms, (ir >> i) & 1);
    }
    tck_cycle(1, 0); // Update-IR
    tck_cycle(0, 0); // Run-Test/Idle
}

static uint64_t dr_scan(int bits, uint64_t din) {
    tck_cycle(1, 0); // Select-DR
    tck_cycle(0, 0); // Capture-DR
    tck_cycle(0, 0); // Shift-DR

    uint64_t dout = 0;
    for (int i = 0; i < bits; ++i) {
        int tms = (i == bits - 1) ? 1 : 0;
        int tdo = tck_cycle(tms, (int)((din >> i) & 1));
        dout |= (uint64_t)tdo << i;
    }
    tck_cycle(1, 0); // Update-DR
    tck_cycle(0, 0); // Run-Test/Idle
    return dout;
}

struct DmiRsp {
    int      op;
    int      addr;
    uint32_t data;
};

static DmiRsp decode_dmi(uint64_t v) {
    DmiRsp r;
    r.op = (int)(v & 3u);
    r.addr = (int)((v >> 34) & 0x7fu);
    r.data = (uint32_t)((v >> 2) & 0xffffffffu);
    return r;
}

static uint64_t dmi_scan(int op, int addr, uint32_t data) {
    ir_scan(IR_DMI);
    uint64_t din = ((uint64_t)(addr & 0x7f) << 34)
                 | ((uint64_t)data << 2)
                 | (uint64_t)(op & 3);
    return dr_scan(41, din);
}

static DmiRsp dmi_xfer(int op, int addr, uint32_t data) {
    (void)dmi_scan(op, addr, data);
    return decode_dmi(dmi_scan(0, 0, 0));
}

static void dmi_write(uint8_t addr, uint32_t data) {
    DmiRsp r = dmi_xfer(2, addr, data);
    EXPECT(r.op == 0, "DMI write failed");
    EXPECT(r.addr == addr, "DMI write response address mismatch");
}

static uint32_t dmi_read(uint8_t addr) {
    DmiRsp r = dmi_xfer(1, addr, 0);
    EXPECT(r.op == 0, "DMI read failed");
    EXPECT(r.addr == addr, "DMI read response address mismatch");
    return r.data;
}

static uint32_t poll_sba() {
    uint32_t sbcs = 0;
    for (int i = 0; i < 200; ++i) {
        sbcs = dmi_read(DM_SBCS);
        if (((sbcs >> 21) & 1u) == 0) break;
    }
    return sbcs;
}

static void sba_clear_errors() {
    uint32_t v = (2u << 17); // sbaccess = 32-bit
    v |= (7u << 12);         // clear sberror
    v |= (1u << 22);         // clear sbbusyerror
    dmi_write(DM_SBCS, v);

    uint32_t sbcs = dmi_read(DM_SBCS);
    EXPECT(((sbcs >> 12) & 7u) == 0, "sberror did not clear");
    EXPECT(((sbcs >> 21) & 1u) == 0, "sbbusy did not clear");
}

static void sba_set_readonaddr(bool on) {
    uint32_t v = (2u << 17) | (1u << 22);
    if (on) v |= (1u << 20);
    dmi_write(DM_SBCS, v);

    uint32_t sbcs = dmi_read(DM_SBCS);
    EXPECT(((sbcs >> 29) & 7u) == 1, "SBCS sbversion mismatch");
    EXPECT(((sbcs >> 17) & 7u) == 2, "SBCS sbaccess is not 32-bit");
    EXPECT(((sbcs >> 20) & 1u) == (on ? 1u : 0u), "SBCS sbreadonaddr mismatch");
    EXPECT(((sbcs >> 12) & 7u) == 0, "SBCS has a pending error");
}

static void sba_write(uint32_t addr, uint32_t data) {
    sba_set_readonaddr(false);
    dmi_write(DM_SBADDRESS0, addr);
    dmi_write(DM_SBDATA0, data);

    uint32_t sbcs = poll_sba();
    EXPECT(((sbcs >> 21) & 1u) == 0, "SBA write never completed");
    EXPECT(((sbcs >> 12) & 7u) == 0, "SBA write reported an error");
}

static uint32_t sba_read(uint32_t addr) {
    sba_set_readonaddr(true);
    dmi_write(DM_SBADDRESS0, addr);

    uint32_t sbcs = poll_sba();
    EXPECT(((sbcs >> 21) & 1u) == 0, "SBA read never completed");
    EXPECT(((sbcs >> 12) & 7u) == 0, "SBA read reported an error");
    return dmi_read(DM_SBDATA0);
}

// Loads a linked RV32I image at the core's startup PC. The SBA writes words,
// so the image is flattened here rather than padded with a stride.
static void load_boot_image(const char* path) {
    std::ifstream f(path, std::ios::binary);
    EXPECT(f.good(), "cannot open the T0 cluster image");
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                               std::istreambuf_iterator<char>());
    EXPECT(!bytes.empty(), "the T0 cluster image is empty");
    EXPECT(bytes.size() <= 0x1000u, "the T0 cluster image exceeds the boot window");

    for (size_t off = 0; off < bytes.size(); off += 4) {
        uint32_t word = 0;
        for (size_t b = 0; b < 4 && off + b < bytes.size(); ++b) {
            word |= (uint32_t)bytes[off + b] << (8 * b);
        }
        sba_write(0x80000000u + (uint32_t)off, word);
    }
}

static void wait_boot() {
    for (int i = 0; i < 200000; ++i) {
        if (dut->boot_done || dut->boot_error) return;
        core_cycle();
    }
    EXPECT(false, "boot sequencer did not finish");
}

static uint32_t expected_result(unsigned core) {
    return RESULT_TAG | core;
}

static uint32_t expected_flag(unsigned core) {
    return FLAG_TAG | core;
}

// Marks the map as untouched before a boot, and gives the guard a value that no
// core's store could produce.
static void clear_readout() {
    for (unsigned core = 0; core < VX_CFG_NUM_CORES; ++core) {
        sba_write(RESULT_BASE + CORE_STRIDE * core, SENTINEL);
        sba_write(RESULT_BASE + CORE_STRIDE * core + 4u, 0u);
    }
    sba_write(GUARD_ADDR, GUARD_VALUE);
}

// Polls flags only. A wrong flag never matches, so the budget expiring is
// itself the failure, and the dump below says which cores published what.
static void wait_flags(const char* phase, uint64_t* used) {
    const uint64_t start = cycles;
    for (;;) {
        bool all = true;
        for (unsigned core = 0; core < VX_CFG_NUM_CORES && all; ++core) {
            uint32_t flag = sba_read(RESULT_BASE + CORE_STRIDE * core + 4u);
            if (flag != expected_flag(core)) all = false;
        }
        if (all) break;
        if (cycles - start > STAGE_BUDGET) {
            for (unsigned core = 0; core < VX_CFG_NUM_CORES; ++core) {
                std::fprintf(stderr, "  %s core %2u flag=0x%08x result=0x%08x\n", phase,
                             core, sba_read(RESULT_BASE + CORE_STRIDE * core + 4u),
                             sba_read(RESULT_BASE + CORE_STRIDE * core));
            }
            EXPECT(false, "the sixteen flags did not appear inside the cycle budget");
        }
        core_cycles(500);
    }
    *used = cycles - start;
}

// Reads each result word exactly once. A core that never stored, a core that
// stored someone else's line and two cores aliased onto one address all fail
// as different comparisons.
static void check_readout(const char* phase) {
    uint32_t seen[VX_CFG_NUM_CORES];
    for (unsigned core = 0; core < VX_CFG_NUM_CORES; ++core) {
        seen[core] = sba_read(RESULT_BASE + CORE_STRIDE * core);
        if (seen[core] == SENTINEL) {
            std::fprintf(stderr, "FAIL %s: core %u still holds its sentinel\n", phase, core);
            std::exit(1);
        }
        if (seen[core] != expected_result(core)) {
            std::fprintf(stderr, "FAIL %s: core %u result 0x%08x, expected 0x%08x\n",
                         phase, core, seen[core], expected_result(core));
            std::exit(1);
        }
        for (unsigned prev = 0; prev < core; ++prev) {
            if (seen[prev] == seen[core]) {
                std::fprintf(stderr, "FAIL %s: cores %u and %u published the same word\n",
                             phase, prev, core);
                std::exit(1);
            }
        }
    }

    uint32_t guard = sba_read(GUARD_ADDR);
    if (guard != GUARD_VALUE) {
        std::fprintf(stderr, "FAIL %s: guard word 0x%08x, expected 0x%08x\n",
                     phase, guard, GUARD_VALUE);
        std::exit(1);
    }
}

static void boot_and_check(const char* phase, uint64_t* boot_cycles,
                           uint64_t* readout_cycles) {
    current_phase = phase;
    const uint64_t start = cycles;
    wait_boot();
    EXPECT(dut->boot_done == 1 && dut->boot_error == 0, "boot did not complete");
    EXPECT(dut->cluster_reset == 0, "the cluster stayed in reset after boot");
    *boot_cycles = cycles - start;

    wait_flags(phase, readout_cycles);
    check_readout(phase);
}

int main(int argc, char** argv) {
    started = std::chrono::steady_clock::now();
    CYCLE_BUDGET = budget_from_env("T0_CLUSTER_CYCLE_BUDGET", CYCLE_BUDGET);
    STAGE_BUDGET = budget_from_env("T0_CLUSTER_STAGE_BUDGET", STAGE_BUDGET);

    Verilated::commandArgs(argc, argv);
    dut = new VVX_t0_cluster_tb_top;

    std::fprintf(stderr, "[cfg] cycle budget %llu, stage budget %llu, heartbeat every %llu\n",
                 (unsigned long long)CYCLE_BUDGET, (unsigned long long)STAGE_BUDGET,
                 (unsigned long long)HEARTBEAT_INTERVAL);

    dut->clk = 0;
    dut->reset = 1;
    dut->jtag_tck = 0;
    dut->jtag_tms = 1;
    dut->jtag_tdi = 0;
    dut->jtag_trst_n = 1;
    dut->boot_en = 0;
    dut->kmu_stall = 0;
    dut->sram_stall = 0;

    core_cycles(20);
    dut->reset = 0;
    core_cycles(10);

    current_phase = "TAP/DM identification";
    tap_reset();

    // ---- TAP and DM identification ----------------------------------------
    ir_scan(IR_IDCODE);
    EXPECT((uint32_t)dr_scan(32, 0) == 0x00100001u, "IDCODE mismatch");

    ir_scan(IR_BYPASS);
    EXPECT(dr_scan(8, 0) == 0, "BYPASS is not zero");

    uint32_t dmstatus = dmi_read(DM_DMSTATUS);
    EXPECT((dmstatus & 0xfu) == 2, "DMSTATUS version mismatch");

    dmi_write(DM_DMCONTROL, 1);
    EXPECT(dmi_read(DM_DMCONTROL) == 1, "dmactive did not set");

    dmi_write(DM_COMMAND, 0);
    uint32_t abstractcs = dmi_read(DM_ABSTRACTCS);
    EXPECT(((abstractcs >> 8) & 7u) == 2, "COMMAND did not report not-supported");
    dmi_write(DM_ABSTRACTCS, 1u << 9);
    EXPECT(((dmi_read(DM_ABSTRACTCS) >> 8) & 7u) == 0, "cmderr did not clear");

    // ---- SBA contract, before any core runs -------------------------------
    current_phase = "SBA contract";
    sba_write(0x80020000u, 0x12345678u);
    EXPECT(sba_read(0x80020000u) == 0x12345678u, "SBA word round trip mismatch");

    sba_set_readonaddr(true);
    dmi_write(DM_SBADDRESS0, 0x80040000u);
    EXPECT(((poll_sba() >> 12) & 7u) == 2, "out-of-range did not return sberror=2");
    sba_clear_errors();

    sba_set_readonaddr(false);
    dmi_write(DM_SBADDRESS0, 0x80020002u);
    dmi_write(DM_SBDATA0, 1);
    EXPECT(((poll_sba() >> 12) & 7u) == 3, "misaligned did not return sberror=3");
    sba_clear_errors();

    {
        sba_set_readonaddr(false);
        dut->sram_stall = 1;
        dmi_write(DM_SBADDRESS0, 0x80020140u);
        dmi_write(DM_SBDATA0, 0xdeadbeefu);
        uint32_t sbcs = dmi_read(DM_SBCS);
        EXPECT(((sbcs >> 12) & 7u) == 1, "a stalled memory did not return sberror=1");
        dut->sram_stall = 0;
        core_cycles(10);
        EXPECT(((dmi_read(DM_SBCS) >> 21) & 1u) == 0, "sbbusy did not clear after drain");
        sba_clear_errors();
        sba_write(0x80020140u, 0x0badf00du);
        EXPECT(sba_read(0x80020140u) == 0x0badf00du, "SBA did not recover after a timeout");
    }

    // ---- boot sixteen cores ----------------------------------------------
    EXPECT(dut->cluster_reset == 1, "cluster is not held in reset while boot_en=0");
    EXPECT(dut->boot_busy == 0, "the boot sequencer ran while boot_en=0");

    current_phase = "first boot: image load";
    load_boot_image(T0_CLUSTER_IMAGE_PATH);
    clear_readout();

    dut->boot_en = 1;
    uint64_t boot_cycles = 0;
    uint64_t readout_cycles = 0;
    boot_and_check("first boot", &boot_cycles, &readout_cycles);

    // ---- re-boot after ndmreset ------------------------------------------
    // The second run catches tag routing and one-shot handshakes that a single
    // pass leaves untested: the reload stores the same image again, and the
    // cluster's L1s must have been invalidated or stale code would run.
    dut->boot_en = 0;
    dmi_write(DM_DMCONTROL, 1 | (1u << 1));
    core_cycles(4);
    EXPECT(dut->cluster_reset == 1, "ndmreset did not hold the cluster in reset");

    current_phase = "re-boot: image load";
    load_boot_image(T0_CLUSTER_IMAGE_PATH);
    clear_readout();
    dut->boot_en = 1;
    core_cycles(2);
    EXPECT(dut->cluster_reset == 1, "the cluster left reset under ndmreset");
    EXPECT(dut->boot_done == 0 && dut->boot_busy == 0, "boot ran under ndmreset");

    dmi_write(DM_DMCONTROL, 1);
    uint64_t reboot_cycles = 0;
    uint64_t rereadout_cycles = 0;
    boot_and_check("re-boot", &reboot_cycles, &rereadout_cycles);

    // ---- timeout when the cluster never accepts the launch ---------------
    current_phase = "kmu-stalled timeout";
    dut->kmu_stall = 1;
    dmi_write(DM_DMCONTROL, 1 | (1u << 1));
    core_cycles(4);
    dmi_write(DM_DMCONTROL, 1);
    for (int i = 0; i < 200000 && !dut->boot_error; ++i) core_cycle();
    EXPECT(dut->boot_error == 1, "boot did not time out with the KMU stalled");
    EXPECT(dut->boot_busy == 0, "the sequencer stayed busy after a timeout");
    EXPECT(dut->boot_done == 0, "a timeout reported a completed boot");

    // ---- recovery after the timeout --------------------------------------
    // boot_en is dropped before ndmreset is released: the sequencer re-arms on
    // reset, so releasing it first would dispatch the previous image while the
    // new one is still being loaded.
    dut->kmu_stall = 0;
    dut->boot_en = 0;
    dmi_write(DM_DMCONTROL, 1 | (1u << 1));
    core_cycles(4);
    current_phase = "post-timeout boot: image load";
    load_boot_image(T0_CLUSTER_IMAGE_PATH);
    clear_readout();
    dut->boot_en = 1;
    core_cycles(2);
    dmi_write(DM_DMCONTROL, 1);
    uint64_t recover_boot = 0;
    uint64_t recover_readout = 0;
    boot_and_check("post-timeout boot", &recover_boot, &recover_readout);

    EXPECT(cycles < CYCLE_BUDGET, "the run exceeded its stated cycle budget");

    current_phase = "done";
    std::printf("PASSED - T0 16-core boot: 16/16 result words over SBA\n");
    std::printf("  boot %llu cycles, readout %llu cycles (first)\n",
                (unsigned long long)boot_cycles, (unsigned long long)readout_cycles);
    std::printf("  boot %llu cycles, readout %llu cycles (re-boot)\n",
                (unsigned long long)reboot_cycles, (unsigned long long)rereadout_cycles);
    std::printf("  boot %llu cycles, readout %llu cycles (post-timeout)\n",
                (unsigned long long)recover_boot, (unsigned long long)recover_readout);
    std::printf("  total %llu cycles of a %llu cycle budget\n",
                (unsigned long long)cycles, (unsigned long long)CYCLE_BUDGET);

    delete dut;
    return 0;
}
