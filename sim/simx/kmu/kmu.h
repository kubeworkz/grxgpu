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

#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <simobject.h>
#include <vector>
#include "VX_types.h"

namespace vortex {

struct kmu_req_t {
  uint64_t PC;
  uint64_t entry;
  uint64_t param;
  uint32_t cta_id;
  uint32_t block_idx[3];
  uint32_t block_dim[3];
  uint32_t grid_dim[3];
  uint32_t lmem_size;
  uint32_t block_size;
  uint32_t warp_step[3];
  uint32_t cluster_dim[3];
  bool     is_first_of_cluster;
};

// Kernel Management Unit. Holds the in-flight kernel descriptor and walks
// the grid producing one CTA per step().
class Kmu : public SimObject<Kmu> {
public:
  Kmu(const SimContext& ctx, const char* name);

  void dcr_write(uint32_t addr, uint32_t value);

  // Called by ProcessorImpl::run() to arm a kernel launch.
  void start();

  // True while CTAs remain to be issued.
  bool running() const { return running_; }

  // A grid-less launch is a delegated draw launch: the KMU walks no CTAs and
  // the processor forwards the frame kick to the raster engines.
  bool launch_delegated() const {
    return !(grid_dim_[0] && grid_dim_[1] && grid_dim_[2]);
  }

  // Program image base PC (KMU STARTUP_ADDR) — where every warp begins
  // executing (__vx_cta_entry). Persists across reset; the Fragment Work
  // Distributor reuses it as the launch PC for injected fragment warps.
  uint64_t startup_pc() const { return PC_; }

  // Per-core CTA queues model the RTL round-robin KMU arbiter and its
  // two-entry elastic output buffers.
  bool peek_cta(uint32_t core_id, kmu_req_t* req) const;
  void pop_cta(uint32_t core_id);
  bool has_cta(uint32_t core_id) const;

  // Called once per cycle by KmuRouter after the cores tick.
  void route_ctas();

  // Wakes an idle socket when a CTA is queued for one of its cores.
  void set_cta_ready_hook(std::function<void(uint32_t)> hook) {
    cta_ready_hook_ = std::move(hook);
  }

protected:
  void on_reset();

private:
  bool peek_req(kmu_req_t* req) const;
  void advance_req();

  uint64_t PC_;
  uint64_t entry_;
  uint64_t param_;
  uint32_t block_dim_[3];
  uint32_t grid_dim_[3];
  uint32_t lmem_size_;
  uint32_t block_size_;
  uint32_t warp_step_[3];
  uint32_t cluster_dim_[3];
  bool     running_;
  uint32_t cta_id_;
  // Nested counter: group_origin advances by cluster_dim per axis;
  // intra_offset walks within the cluster.
  uint32_t group_origin_[3];
  uint32_t intra_offset_[3];

  std::vector<std::deque<kmu_req_t>> queues_;
  std::vector<bool> pop_pending_;
  uint32_t rr_ = 0;
  uint32_t last_target_ = 0;
  std::function<void(uint32_t)> cta_ready_hook_;

  friend class SimObject<Kmu>;
};

// Ticks after the cores so a CTA pushed into a core queue in one cycle is
// visible to that core in the next cycle, matching the RTL elastic buffer.
class KmuRouter : public SimObject<KmuRouter> {
public:
  KmuRouter(const SimContext& ctx, const char* name, Kmu* kmu);

protected:
  void on_tick();

private:
  Kmu* kmu_;
  friend class SimObject<KmuRouter>;
};

} // namespace vortex
