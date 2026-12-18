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

// Directed check of byte-counted barrier completion. The barrier releases on the
// cycle its declared bytes have all been credited, so the cases that matter are
// the near misses: one byte short (must stay blocked), thread arrivals without
// the data (must stay blocked), an over-credit (must clamp instead of wrapping
// into a release), and the transfer-count form (must still credit one transfer
// per completion, which is what vx_dxa's existing callers rely on).

#include "vl_simulator.h"
#include "VVX_bar_tx_top.h"
#include <VX_config.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr int NUM_WARPS = VX_CFG_NUM_WARPS;
constexpr uint32_t ALL_WARPS = (1u << NUM_WARPS) - 1u;

using Device = VVX_bar_tx_top;

class Harness {
 public:
  Harness() : sim_(), ticks_(0), cycle_(0) {
    ticks_ = sim_.reset(0);
    sim_->active_warps = ALL_WARPS;
    sim_->read_addr = 0;
    idle();
    tick();
  }

  void idle() {
    sim_->req_valid = 0;
    sim_->req_wid = 0;
    sim_->req_id = 0;
    sim_->req_is_event = 0;
    sim_->req_is_arrive = 0;
    sim_->req_is_sync = 0;
    sim_->req_phase = 0;
    sim_->req_is_global = 0;
    sim_->req_is_tx_bytes = 0;
    sim_->req_tx = 0;
    sim_->req_size_m1 = 0;
  }

  uint64_t tick() {
    ticks_ = sim_.step(ticks_, 2);
    ++cycle_;
    return cycle_;
  }

  bool unlocked() { return sim_->unlock_valid != 0; }

  uint32_t unlock_mask() { return sim_->unlock_mask; }

  uint32_t read_phase(uint32_t addr) {
    sim_->read_addr = addr;
    tick();
    return sim_->read_phase;
  }

  // Arm the barrier. bytes_mode selects the byte-count form; size_m1 = count-1
  // is the transfer-count form's operand.
  void attach(uint32_t bar, uint32_t bytes, bool bytes_mode) {
    present_event(bar, /*phase=*/1, bytes_mode, bytes, /*size_m1=*/0);
    tick();
    idle();
  }

  void attach_transfers(uint32_t bar, uint32_t count) {
    present_event(bar, /*phase=*/1, /*bytes_mode=*/false,
                  /*tx=*/0, static_cast<uint32_t>(count - 1));
    tick();
    idle();
  }

  // Every warp arrives; the last one completes the thread count.
  void arrive_all(uint32_t bar) {
    select_bar(bar);
    for (int w = 0; w < NUM_WARPS; ++w) {
      sim_->req_valid = 1;
      sim_->req_wid = w;
      sim_->req_id = bar;
      sim_->req_is_arrive = 1;
      sim_->req_is_sync = 1;
      sim_->req_size_m1 = NUM_WARPS - 1;
      tick();
    }
    idle();
    tick();
  }

  // Credit with one completion event, as the DXA path does on the last write.
  bool credit(uint32_t bar, uint32_t tx, bool bytes_mode) {
    present_event(bar, /*phase=*/0, bytes_mode, tx, 0);
    tick();
    idle();
    return unlocked();
  }

  void expect_no_unlock(const char* what, int cycles) {
    for (int i = 0; i < cycles; ++i) {
      idle();
      tick();
      if (unlocked()) {
        std::fprintf(stderr, "FAILED: %s released a warp\n", what);
        std::abort();
      }
      if ((unlock_mask() & ALL_WARPS) != 0 && unlocked()) {
        std::fprintf(stderr, "FAILED: %s released with a warp mask\n", what);
        std::abort();
      }
    }
  }

  void expect_unlock(const char* what, uint32_t addr) {
    if (!unlocked()) {
      std::fprintf(stderr, "FAILED: %s did not release (cycle %u)\n", what, cycle_);
      std::abort();
    }
    if (unlock_mask() != ALL_WARPS) {
      std::fprintf(stderr, "FAILED: %s released mask 0x%x, expected 0x%x (cycle %u)\n",
                   what, unlock_mask(), ALL_WARPS, cycle_);
      std::abort();
    }
    idle();
    tick();
    const uint32_t ph = read_phase(addr);
    if (ph != 1u) {
      std::fprintf(stderr, "FAILED: %s left phase %u, expected 1 (cycle %u)\n",
                   what, ph, cycle_);
      std::abort();
    }
  }

  uint32_t cycle() const { return cycle_; }

 private:
  // VX_bar_unit samples the barrier address on the cycle before the request
  // (the core presents read_addr one cycle ahead), so the bench must too or the
  // write lands on the previously selected slot.
  void select_bar(uint32_t bar) {
    sim_->read_addr = bar;
    idle();
    tick();
  }

  void present_event(uint32_t bar, uint32_t phase, bool bytes_mode,
                     uint32_t tx, uint32_t size_m1) {
    select_bar(bar);
    sim_->req_valid = 1;
    sim_->req_id = bar;
    sim_->req_is_event = 1;
    sim_->req_phase = phase;
    sim_->req_is_tx_bytes = bytes_mode ? 1 : 0;
    sim_->req_tx = tx;
    sim_->req_size_m1 = size_m1;
  }

  vl_simulator<Device> sim_;
  uint64_t ticks_;
  uint32_t cycle_;
};

}  // namespace

// An over-credit is a producer bug and the RTL assertion stops the simulation,
// so it runs as its own process: the caller checks that it died instead of
// wrapping into a release.
static int run_over_credit_case() {
  Harness h;
  h.attach(/*bar=*/3, /*bytes=*/8, /*bytes_mode=*/true);
  h.arrive_all(3);
  if (h.credit(3, /*tx=*/16, /*bytes_mode=*/true)) {
    std::fprintf(stderr, "FAILED: over-credit released (cycle %u)\n", h.cycle());
    return 0;
  }
  std::printf("FAILED: over-credit did not raise\n");
  return 0;
}

int main(int argc, char** argv) {
  Verilated::commandArgs(argc, argv);

  if (argc > 1 && std::strcmp(argv[1], "--over-credit") == 0) {
    return run_over_credit_case();
  }

  Harness h;

  std::printf("bar_tx: %d warps per core\n", NUM_WARPS);

  // 1) A tile declared in bytes releases on the credit that lands the last
  // byte, and not before.
  h.attach(/*bar=*/0, /*bytes=*/1024, /*bytes_mode=*/true);
  h.arrive_all(0);
  h.expect_no_unlock("half-credited tile", 4);
  if (h.credit(0, 512, true)) {
    std::fprintf(stderr, "FAILED: released after 512 of 1024 bytes (cycle %u)\n", h.cycle());
    std::abort();
  }
  if (!h.credit(0, 512, true)) {
    std::fprintf(stderr, "FAILED: second credit did not release (cycle %u)\n", h.cycle());
    std::abort();
  }
  h.expect_unlock("1024-byte tile", 0);
  std::printf("exact byte credit: ok (cycle %u)\n", h.cycle());

  // 2) One byte short must keep the barrier blocked indefinitely.
  h.attach(/*bar=*/1, /*bytes=*/1024, true);
  h.arrive_all(1);
  if (h.credit(1, 1023, true)) {
    std::fprintf(stderr, "FAILED: released one byte short (cycle %u)\n", h.cycle());
    std::abort();
  }
  h.expect_no_unlock("one byte short", 16);
  std::printf("one byte short: ok (blocked)\n");

  // 3) The thread arrival alone must not release a barrier with data pending.
  h.attach(/*bar=*/2, /*bytes=*/16, true);
  h.arrive_all(2);
  h.expect_no_unlock("threads arrived, data pending", 16);
  if (!h.credit(2, 16, true)) {
    std::fprintf(stderr, "FAILED: tile credit did not release (cycle %u)\n", h.cycle());
    std::abort();
  }
  h.expect_unlock("threads arrived then data", 2);
  std::printf("arrival does not release early: ok\n");

  // 4) Over-credit must raise rather than wrap into a release. The child is
  //    expected to die on the assertion.
  {
    std::string cmd = std::string(argv[0]) + " --over-credit";
    const int rc = std::system(cmd.c_str());
    if (rc == 0) {
      std::fprintf(stderr, "FAILED: over-credit did not raise\n");
      std::abort();
    }
  }
  std::printf("over-credit raises: ok\n");

  // 5) The transfer-count form is unchanged: each completion credits one
  //    transfer, regardless of the byte count riding on it.
  h.attach_transfers(/*bar=*/4, /*count=*/2);
  h.arrive_all(4);
  if (h.credit(4, 4096, false)) {
    std::fprintf(stderr, "FAILED: transfer-count form released after 1 of 2 (cycle %u)\n", h.cycle());
    std::abort();
  }
  if (!h.credit(4, 4096, false)) {
    std::fprintf(stderr, "FAILED: transfer-count form did not release after 2 (cycle %u)\n", h.cycle());
    std::abort();
  }
  h.expect_unlock("two-transfer tile", 4);
  std::printf("transfer-count form: ok\n");

  std::printf("PASSED!\n");
  std::printf("Simulation time: %u cycles\n", h.cycle());
  return 0;
}
