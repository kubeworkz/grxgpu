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

#include "memory.h"
#include "cache.h"
#include "constants.h"
#include "cluster.h"
#include "kmu.h"

namespace vortex {

class ProcessorImpl {
public:
  struct PerfStats {
    Cache::PerfStats l3cache;
    Memory::PerfStats memsim;
    uint64_t mem_reads = 0;
    uint64_t mem_writes = 0;
    uint64_t mem_latency = 0;
  };

  ProcessorImpl();
  ~ProcessorImpl();

  void attach_ram(RAM* mem);

  void reset();

  // Re-arm the model for a kernel launch. Clears microarchitectural state but
  // preserves the architectural perf counters, which in the RTL clear only
  // with the core.
  void launch_reset();

  bool preserve_perf() const { return preserve_perf_; }

  int run();

  // Single-cycle step; see Processor::cycle() doc. Lazily initializes
  // (resets + starts KMU) on the first call after construction or
  // after reset() has been invoked.
  bool cycle();

  int dcr_write(uint32_t addr, uint32_t value);

  int dcr_read(uint32_t addr, uint32_t tag, uint32_t* value);

  PerfStats perf_stats() const;

  Kmu& kmu()       { return *kmu_; }

  void set_mem_telemetry_hook(Memory::PreSendHook hook) {
    memsim_->set_pre_send_hook(std::move(hook));
  }

  // Functional backing store (device physical memory). Exposed so the raster
  // early-Z stage can read the committed depth buffer synchronously during its
  // walk (a peek, not a substitute for the cycle-modeled ocache path).
  RAM* ram() const { return ram_; }

  bool any_running() const;

  class Core* get_first_core() const;

  // A core's arrival at a global barrier (core_id is device-wide). When
  // `count` cores have arrived, every one of them is resumed: the barrier
  // spans all clusters, as VX_gbar_unit does at the top of the RTL.
  void global_barrier_arrive(uint32_t bar_id, uint32_t count, uint32_t core_id);

  // Drain dirty data from caches (write-back path) all the way to DRAM.
  // Walks L1 dcaches → L2 → L3, ticking the simulator between phases so
  // each level's evictions reach the next before that level itself flushes.
  void flush_caches();

private:

  // A grid-less launch is a delegated draw launch: the KMU walks no CTAs and
  // the frame kick is forwarded to every cluster's raster engine instead.
  void forward_delegated_launch();

  // Clock-gate idle clusters and sockets so a small grid only ticks the cores
  // (and cluster-level engines) that own its CTAs. KMU wakes a socket and its
  // cluster when it queues a CTA for one of the socket's cores.
  void init_tick_prefixes_();
  void set_all_sockets_enabled_(bool enabled);
  void set_all_clusters_enabled_(bool enabled);
  void set_all_disabled_();
  void set_launch_tick_gating_(bool delegated);
  void wake_core_socket_(uint32_t core_id);
  std::vector<std::string> socket_prefixes_;
  std::vector<std::string> cluster_prefixes_;
  std::vector<std::string> cluster_socket_excl_prefixes_;
  std::vector<uint8_t> active_clusters_;
  std::vector<std::vector<uint8_t>> active_sockets_;

  Kmu::Ptr      kmu_;
  KmuRouter::Ptr kmu_router_;
  std::vector<Cluster::Ptr> clusters_;
  std::vector<core_barrier_t> gbarriers_;
  Memory::Ptr memsim_;
  RAM*        ram_ = nullptr;   // functional backing store (set by attach_ram)
  Cache::Ptr l3cache_;
  uint64_t perf_mem_reads_;
  uint64_t perf_mem_writes_;
  uint64_t perf_mem_latency_;
  uint64_t perf_mem_pending_reads_;
  // Tracks whether cycle() has done its first-call init (reset +
  // kmu_->start()). reset() clears it so a back-to-back kernel launch
  // via cycle() re-dispatches the KMU.
  bool is_cycle_initialized_;
  bool preserve_perf_ = false;
};

}
