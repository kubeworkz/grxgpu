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

#include "processor.h"
#include "processor_impl.h"
#include "debug.h"
#include "types.h"
#include <VX_types.h>

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <execinfo.h>

using namespace vortex;

static void simx_print_backtrace() {
  void* addrs[64];
  int count = ::backtrace(addrs, int(std::size(addrs)));
  char** symbols = ::backtrace_symbols(addrs, count);
  if (symbols == nullptr)
    return;
  std::cerr << "Backtrace (" << count << " frames):" << std::endl;
  for (int i = 0; i < count; ++i) {
    std::cerr << "  " << symbols[i] << std::endl;
  }
  std::free(symbols);
}

ProcessorImpl::ProcessorImpl()
  : clusters_(VX_CFG_NUM_CLUSTERS)
  , gbarriers_(VX_CFG_NUM_BARRIERS)
{
  SimPlatform::instance().initialize();

	assert(VX_CFG_PLATFORM_MEMORY_DATA_SIZE == VX_CFG_MEM_BLOCK_SIZE);

  // create kernel management unit (SimObject)
  kmu_ = Kmu::Create("kmu");

  // create memory simulator
  memsim_ = Memory::Create("dram", Memory::Config{
    VX_CFG_PLATFORM_MEMORY_NUM_BANKS,
    VX_CFG_L3_MEM_PORTS,
    VX_CFG_MEM_BLOCK_SIZE,
    MEM_CLOCK_RATIO
  });

  char sname[100];

  // create clusters
  for (uint32_t i = 0; i < VX_CFG_NUM_CLUSTERS; ++i) {
    snprintf(sname, 100, "cluster%d", i);
    clusters_.at(i) = Cluster::Create(sname, i, this);
  }

  // Route KMU CTAs after the cores tick, matching the RTL arbiter output buffer.
  kmu_router_ = KmuRouter::Create("kmu_router", kmu_.get());

  this->init_tick_prefixes_();
  kmu_->set_cta_ready_hook([this](uint32_t core_id) { this->wake_core_socket_(core_id); });

  // create L3 cache; when L3 is enabled it is the LLC, otherwise it is a
  // transparent bypass arbiter and the L2 (or L1) is the LLC.
  l3cache_ = Cache::Create("l3cache", Cache::Config{
    !VX_CFG_L3_ENABLED,
    log2ceil(VX_CFG_L3_SIZE),  // C
    log2ceil(VX_CFG_L3_LINE_SIZE),   // L
    log2ceil(VX_CFG_L3_SECTOR_SIZE), // S
    log2ceil(VX_CFG_L2_SECTOR_SIZE), // W
    log2ceil(VX_CFG_L3_NUM_WAYS),    // A
    log2ceil(VX_CFG_L3_NUM_BANKS),   // B
    VX_CFG_XLEN,                     // address bits
    VX_CFG_L3_NUM_REQS,              // request size
    VX_CFG_L3_MEM_PORTS,             // memory ports
    VX_CFG_L3_WRITEBACK,             // write-back
    false,                    // write response
    VX_CFG_L3_MSHR_SIZE,             // mshr size
    VX_CFG_L3_LATENCY,               // pipeline latency
    VX_CFG_L3_REPL_POLICY,           // replacement policy
    VX_CFG_L3_ENABLED != 0,          // is_llc when L3 is the LLC
    }
  );

#if VX_CFG_EXT_A_ENABLED
  // Build-time invariant: every cache above the LLC must be write-through.
  // A write-back intermediate could absorb a store without the LLC seeing it;
  // a later SC on the same line would spuriously succeed (RVA permits
  // spurious failure, not spurious success).
#if VX_CFG_L3_ENABLED
  static_assert(!VX_CFG_DCACHE_WRITEBACK, "AMO requires write-through L1 (VX_CFG_DCACHE_WRITEBACK=0) when L3 is the LLC");
  static_assert(!VX_CFG_L2_WRITEBACK,     "AMO requires write-through L2 (VX_CFG_L2_WRITEBACK=0) when L3 is the LLC");
#elif VX_CFG_L2_ENABLED
  static_assert(!VX_CFG_DCACHE_WRITEBACK, "AMO requires write-through L1 (VX_CFG_DCACHE_WRITEBACK=0) when L2 is the LLC");
  // L1 is unconstrained when L1 itself is the LLC.
#endif

  // Non-LLC AMO passthrough: AmoProbe entries probe-and-invalidate the local
  // line then forward via mem_req_out tagged with AMO_PASSTHRU_TAG_FLAG so
  // the response routes back to core_rsp_out without installing a fill.
  // L1-only builds keep the dcache as the LLC and never enter this path.
#endif

  // connect L3 core interfaces
  for (uint32_t i = 0; i < VX_CFG_NUM_CLUSTERS; ++i) {
    for (uint32_t j = 0; j < VX_CFG_L2_MEM_PORTS; ++j) {
      clusters_.at(i)->mem_req_out.at(j).bind(&l3cache_->core_req_in.at(i * VX_CFG_L2_MEM_PORTS + j));
      l3cache_->core_rsp_out.at(i * VX_CFG_L2_MEM_PORTS + j).bind(&clusters_.at(i)->mem_rsp_in.at(j));
    }
  }

  // connect L3 memory interfaces
  for (uint32_t i = 0; i < VX_CFG_L3_MEM_PORTS; ++i) {
    l3cache_->mem_req_out.at(i).bind(&memsim_->mem_req_in.at(i));
    memsim_->mem_rsp_out.at(i).bind(&l3cache_->mem_rsp_in.at(i));
  }

  // set up memory profiling
  for (uint32_t i = 0; i < VX_CFG_L3_MEM_PORTS; ++i) {
    memsim_->mem_req_in.at(i).tx_callback([&](const MemReq& req, uint64_t cycle){
      __unused (cycle);
      perf_mem_reads_  += !req.is_write();
      perf_mem_writes_ += req.is_write();
      perf_mem_pending_reads_ += !req.is_write();
    });
    memsim_->mem_rsp_out.at(i).tx_callback([&](const MemRsp&, uint64_t cycle){
      __unused (cycle);
      --perf_mem_pending_reads_;
    });
  }

#ifndef NDEBUG
  // dump device configuration
  std::cout << "CONFIGS:"
            << " num_threads=" << VX_CFG_NUM_THREADS
            << ", num_warps=" << VX_CFG_NUM_WARPS
            << ", num_cores=" << VX_CFG_NUM_CORES
            << ", num_clusters=" << VX_CFG_NUM_CLUSTERS
            << ", socket_size=" << VX_CFG_SOCKET_SIZE
            << ", local_mem_base=0x" << std::hex << VX_MEM_LMEM_BASE_ADDR << std::dec
            << ", num_barriers=" << VX_CFG_NUM_BARRIERS
            << std::endl;
#endif
  // Park all clusters and sockets until a launch arms the ones it needs.
  this->set_all_disabled_();

  // reset the device
  this->reset();
}

ProcessorImpl::~ProcessorImpl() {
  SimPlatform::instance().finalize();
}

void ProcessorImpl::attach_ram(RAM* ram) {
  ram_ = ram;
  memsim_->attach_ram(ram);
}

void ProcessorImpl::flush_caches() {
  // Cache hierarchy is drained inside-out: issue all L1 flush_begin() calls
  // up-front so icache, dcache, and graphics caches flush in parallel, then
  // tick until all surfaces report flush_done().
  //
  // Only clusters that ran a CTA since the last reset can hold dirty lines;
  // parked clusters were reset empty and are skipped. Enable every socket of
  // an active cluster so its cluster-wide L1 flush walk can complete.
  for (size_t c = 0; c < clusters_.size(); ++c) {
    if (!active_clusters_.at(c)) continue;
    const size_t sockets_per_cluster = active_sockets_.at(c).size();
    for (size_t s = 0; s < sockets_per_cluster; ++s) {
      SimPlatform::instance().set_tick_enabled_prefix(
          socket_prefixes_.at(c * sockets_per_cluster + s), true);
    }
  }

  // L1 surfaces: dcache + icache + graphics caches.
  // Write-through surfaces early-exit in Cache::flush_begin().
  for (size_t c = 0; c < clusters_.size(); ++c) {
    if (!active_clusters_.at(c)) continue;
    auto& cluster = clusters_.at(c);
    cluster->dcache_flush_begin();
    cluster->icache_flush_begin();
#ifdef VX_CFG_EXT_TEX_ENABLE
    cluster->tcache_flush_begin();
#endif
#ifdef VX_CFG_EXT_RASTER_ENABLE
    cluster->rcache_flush_begin();
#endif
#ifdef VX_CFG_EXT_OM_ENABLE
    cluster->ocache_flush_begin();
#endif
#ifdef VX_CFG_EXT_RTU_ENABLE
    cluster->rtcache_flush_begin();
#endif
  }
  while (true) {
    bool all_done = true;
    for (size_t c = 0; c < clusters_.size(); ++c) {
      if (!active_clusters_.at(c)) continue;
      auto& cluster = clusters_.at(c);
      if (!cluster->dcache_flush_done()) { all_done = false; break; }
      if (!cluster->icache_flush_done()) { all_done = false; break; }
#ifdef VX_CFG_EXT_TEX_ENABLE
      if (!cluster->tcache_flush_done()) { all_done = false; break; }
#endif
#ifdef VX_CFG_EXT_RASTER_ENABLE
      if (!cluster->rcache_flush_done()) { all_done = false; break; }
#endif
#ifdef VX_CFG_EXT_OM_ENABLE
      if (!cluster->ocache_flush_done()) { all_done = false; break; }
#endif
#ifdef VX_CFG_EXT_RTU_ENABLE
      if (!cluster->rtcache_flush_done()) { all_done = false; break; }
#endif
    }
    if (all_done && SimChannelBase::inflight_count() == 0)
      break;
    SimPlatform::instance().tick();
  }

  // L2 caches.
  for (size_t c = 0; c < clusters_.size(); ++c) {
    if (!active_clusters_.at(c)) continue;
    clusters_.at(c)->l2_flush_begin();
  }
  while (true) {
    bool all_done = true;
    for (size_t c = 0; c < clusters_.size(); ++c) {
      if (!active_clusters_.at(c)) continue;
      if (!clusters_.at(c)->l2_flush_done()) { all_done = false; break; }
    }
    if (all_done && SimChannelBase::inflight_count() == 0)
      break;
    SimPlatform::instance().tick();
  }

  // L3 cache (single instance at processor level).
  l3cache_->flush_begin();
  while (!l3cache_->flush_done() || SimChannelBase::inflight_count() != 0) {
    SimPlatform::instance().tick();
  }

  // Park the clusters again: host DCR programming ticks the platform two
  // cycles per write and does not need any core or socket to tick.
  this->set_all_disabled_();
}

int ProcessorImpl::run() {
  this->launch_reset();
  // A KMU-walked grid only ticks the sockets and clusters that receive CTAs;
  // a delegated (grid-less) launch uses the raster engines and their fragment
  // dispatch, so keep every socket ticking there.
  this->set_launch_tick_gating_(kmu_->launch_delegated());
  kmu_->start();
  this->forward_delegated_launch();

  bool done;
  int exitcode = 0;
  do {
    SimPlatform::instance().tick();
    bool any_running = false;
    for (auto cluster : clusters_) {
      if (cluster->running()) {
        any_running = true;
      } else {
        exitcode |= cluster->get_exitcode();
      }
    }
    // Stop only when cores are idle AND no channel still carries an
    // undelivered packet. Cache pipelines wrap a SimChannel inside TFifo,
    // so cache-pipe state (and any in-flight cache→memory writethrough)
    // shows up in the same counter — no per-module busy reporting needed.
    done = !any_running && (SimChannelBase::inflight_count() == 0) && !memsim_->busy();
    perf_mem_latency_ += perf_mem_pending_reads_;
  } while (!done);

  // Keep the launch's gating state: flush_caches() only flushes the surfaces
  // this launch could have touched.
  return exitcode;
}

void ProcessorImpl::forward_delegated_launch() {
#ifdef VX_CFG_EXT_RASTER_ENABLE
  if (kmu_->launch_delegated()) {
    for (auto& cluster : clusters_) {
      cluster->raster_core()->frame_kick();
    }
  }
#endif
}

void ProcessorImpl::reset() {
  SimPlatform::instance().reset();
  for (auto& gbar : gbarriers_) {
    gbar.reset();
  }
  // Architectural counters clear only with the device; a kernel launch keeps
  // them, matching the RTL where minstret/mcycle count from reset.
  if (!preserve_perf_) {
    perf_mem_reads_ = 0;
    perf_mem_writes_ = 0;
    perf_mem_latency_ = 0;
  }
  perf_mem_pending_reads_ = 0;
  is_cycle_initialized_ = false;
}

void ProcessorImpl::launch_reset() {
  preserve_perf_ = true;
  this->reset();
  preserve_perf_ = false;
}

void ProcessorImpl::global_barrier_arrive(uint32_t bar_id, uint32_t count, uint32_t core_id) {
  auto& gbar = gbarriers_.at(bar_id % gbarriers_.size());
  gbar.mask.set(core_id);

  DT(4, "*** Global barrier arrive: core #" << core_id << " at barrier #" << bar_id
         << ", arrived=" << gbar.mask.count() << " of " << count);

  if (gbar.mask.count() == (size_t)count) {
    uint32_t cores_per_cluster = VX_CFG_NUM_CORES;
    for (uint32_t i = 0; i < VX_CFG_NUM_CLUSTERS * cores_per_cluster; ++i) {
      if (gbar.mask.test(i)) {
        clusters_.at(i / cores_per_cluster)->global_barrier_resume(bar_id, i % cores_per_cluster);
      }
    }
    gbar.mask.reset();
  }
}

bool ProcessorImpl::cycle() {
  // Lazy first-call init mirrors run()'s top-of-loop sequence so the
  // external driver doesn't need to choreograph reset + kmu start
  // separately. reset() clears is_cycle_initialized_ so a back-to-back
  // kernel launch re-dispatches.
  if (!is_cycle_initialized_) {
    this->launch_reset();
    this->set_launch_tick_gating_(kmu_->launch_delegated());
    kmu_->start();
    this->forward_delegated_launch();
    is_cycle_initialized_ = true;
  }
  SimPlatform::instance().tick();
  perf_mem_latency_ += perf_mem_pending_reads_;
  return this->any_running();
}

int ProcessorImpl::dcr_write(uint32_t addr, uint32_t value) {
  if (addr >= VX_DCR_DRAM_STATE_BEGIN && addr < VX_DCR_DRAM_STATE_END) {
    // SimX has no inline ECC fault source, so the DRAM status block is read as
    // zero; accept fault-clear writes without changing modeled state.
    return 0;
  }
  // KMU DCRs route to the KMU and are not broadcast to cores.
  bool is_kmu_dcr = (addr >= VX_DCR_KMU_STATE_BEGIN && addr < VX_DCR_KMU_STATE_END);
  if (is_kmu_dcr) {
    kmu_->dcr_write(addr, value);
  } else {
    for (auto& cluster : clusters_) {
      int ret = cluster->dcr_write(addr, value);
      if (ret != 0)
        return ret;
    }
  }
  // Match the RTL shim DCR transaction: two device clocks per write. This
  // lets background device state (notably DRAM training/init) advance while
  // the runtime programs a launch, before the kernel starts.
  SimPlatform::instance().tick();
  SimPlatform::instance().tick();
  return 0;
}

int ProcessorImpl::dcr_read(uint32_t addr, uint32_t tag, uint32_t* value) {
  if (addr >= VX_DCR_DRAM_STATE_BEGIN && addr < VX_DCR_DRAM_STATE_END) {
    *value = 0;
    return 0;
  }
  if (addr == VX_DCR_BASE_CACHE_FLUSH) {
    // Drain dirty cache lines to DRAM before the host reads back results.
    // After flush_caches() returns every dirty line has reached memsim_'s
    // backing RAM. flush_caches() sweeps the whole device, while the CP
    // issues one DCR read per core id; flush once for the first core of the
    // sweep instead of repeating the full walk for every core.
    if (tag == 0) {
      this->flush_caches();
    }
    *value = 0;
    return 0;
  }
  for (auto& cluster : clusters_) {
    int ret = cluster->dcr_read(addr, tag, value);
    if (ret != 0)
      return ret;
  }
  return 0;
}

Core* ProcessorImpl::get_first_core() const {
  if (clusters_.empty()) return nullptr;
  return clusters_.at(0)->get_core(0);
}

void ProcessorImpl::init_tick_prefixes_() {
  const uint32_t cores_per_socket = VX_CFG_SOCKET_SIZE;
  const uint32_t sockets_per_cluster = VX_CFG_NUM_CORES / cores_per_socket;
  socket_prefixes_.clear();
  cluster_prefixes_.clear();
  cluster_socket_excl_prefixes_.clear();
  active_clusters_.assign(VX_CFG_NUM_CLUSTERS, 0);
  active_sockets_.assign(VX_CFG_NUM_CLUSTERS,
                         std::vector<uint8_t>(sockets_per_cluster, 0));
  char buf[64];
  for (uint32_t c = 0; c < VX_CFG_NUM_CLUSTERS; ++c) {
    snprintf(buf, sizeof(buf), "cluster%u", c);
    cluster_prefixes_.emplace_back(buf);
    snprintf(buf, sizeof(buf), "cluster%u-socket", c);
    cluster_socket_excl_prefixes_.emplace_back(buf);
    for (uint32_t s = 0; s < sockets_per_cluster; ++s) {
      snprintf(buf, sizeof(buf), "cluster%u-socket%u", c, s);
      socket_prefixes_.emplace_back(buf);
    }
  }
}

void ProcessorImpl::set_all_sockets_enabled_(bool enabled) {
  for (const auto& prefix : socket_prefixes_) {
    SimPlatform::instance().set_tick_enabled_prefix(prefix, enabled);
  }
}

void ProcessorImpl::set_all_clusters_enabled_(bool enabled) {
  for (size_t c = 0; c < cluster_prefixes_.size(); ++c) {
    SimPlatform::instance().set_tick_enabled_prefix(
        cluster_prefixes_[c], enabled, cluster_socket_excl_prefixes_[c]);
  }
}

void ProcessorImpl::set_all_disabled_() {
  this->set_all_sockets_enabled_(false);
  this->set_all_clusters_enabled_(false);
  std::fill(active_clusters_.begin(), active_clusters_.end(), 0);
  for (auto& sockets : active_sockets_) {
    std::fill(sockets.begin(), sockets.end(), 0);
  }
}

void ProcessorImpl::set_launch_tick_gating_(bool delegated) {
  this->set_all_disabled_();
  if (delegated) {
    this->set_all_sockets_enabled_(true);
    this->set_all_clusters_enabled_(true);
    std::fill(active_clusters_.begin(), active_clusters_.end(), 1);
    for (auto& sockets : active_sockets_) {
      std::fill(sockets.begin(), sockets.end(), 1);
    }
  }
}

void ProcessorImpl::wake_core_socket_(uint32_t core_id) {
  const uint32_t sockets_per_cluster = VX_CFG_NUM_CORES / VX_CFG_SOCKET_SIZE;
  const uint32_t cluster_id = core_id / VX_CFG_NUM_CORES;
  const uint32_t socket_in_cluster =
      (core_id % VX_CFG_NUM_CORES) / VX_CFG_SOCKET_SIZE;
  if (cluster_id >= cluster_prefixes_.size()) return;
  if (socket_in_cluster < active_sockets_[cluster_id].size() &&
      active_sockets_[cluster_id][socket_in_cluster]) {
    return;  // this socket and its cluster are already awake
  }
  const size_t idx = size_t(cluster_id) * sockets_per_cluster + socket_in_cluster;
  if (idx < socket_prefixes_.size()) {
    SimPlatform::instance().set_tick_enabled_prefix(socket_prefixes_[idx], true);
  }
  SimPlatform::instance().set_tick_enabled_prefix(
      cluster_prefixes_[cluster_id], true,
      cluster_socket_excl_prefixes_[cluster_id]);
  active_clusters_[cluster_id] = 1;
  if (socket_in_cluster < active_sockets_[cluster_id].size()) {
    active_sockets_[cluster_id][socket_in_cluster] = 1;
  }
}

bool ProcessorImpl::any_running() const {
  for (auto& cluster : clusters_) {
    if (cluster->running()) return true;
  }
  return (SimChannelBase::inflight_count() != 0) || memsim_->busy();
}

ProcessorImpl::PerfStats ProcessorImpl::perf_stats() const {
  ProcessorImpl::PerfStats perf;
  perf.mem_reads   = perf_mem_reads_;
  perf.mem_writes  = perf_mem_writes_;
  perf.mem_latency = perf_mem_latency_;
  perf.l3cache     = l3cache_->perf_stats();
  perf.memsim      = memsim_->perf_stats();
  return perf;
}

///////////////////////////////////////////////////////////////////////////////

Processor::Processor()
  : impl_(new ProcessorImpl())
{}

Processor::~Processor() {
  delete impl_;
}

void Processor::attach_ram(RAM* mem) {
  impl_->attach_ram(mem);
}

void Processor::reset() {
  impl_->reset();
}

void Processor::start_kmu() {
  impl_->kmu().start();
}

bool Processor::any_running() const {
  return impl_->any_running();
}

Core* Processor::get_first_core() const {
  return impl_->get_first_core();
}

int Processor::run() {
  try {
    return impl_->run();
  } catch (const std::exception& e) {
    std::cerr << "Error: exception: " << e.what() << std::endl;
    if (std::getenv("SIMX_BACKTRACE") != nullptr) {
      simx_print_backtrace();
    }
  } catch (...) {
    std::cerr << "Error: unknown exception." << std::endl;
    if (std::getenv("SIMX_BACKTRACE") != nullptr) {
      simx_print_backtrace();
    }
  }
  return -1;
}

bool Processor::cycle() {
  return impl_->cycle();
}

void Processor::set_mem_telemetry_hook(std::function<void(const MemReq&)> hook) {
  impl_->set_mem_telemetry_hook(std::move(hook));
}

int Processor::dcr_write(uint32_t addr, uint32_t value) {
  return impl_->dcr_write(addr, value);
}

int Processor::dcr_read(uint32_t addr, uint32_t tag, uint32_t* value) {
  return impl_->dcr_read(addr, tag, value);
}
