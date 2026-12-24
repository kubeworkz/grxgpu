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

#include "dram_sim.h"
#include "dram_configs.h"
#include "util.h"
#include <VX_config.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

DISABLE_WARNING_PUSH
DISABLE_WARNING_UNUSED_PARAMETER
DISABLE_WARNING_MISSING_FIELD_INITIALIZERS
#include <ramulator/base/config.h>
#include <ramulator/base/config_node.h>
#include <ramulator/base/factory.h>
#include <ramulator/base/request.h>
#include <ramulator/frontend/i_frontend.h>
#include <ramulator/memory_system/i_memory_system.h>
DISABLE_WARNING_POP

using namespace vortex;

namespace {

struct DramStandard {
	const char* name;
	const char* org_preset;
	const char* timing_preset;
	const char* config_yaml;
	uint32_t channel_width; // bits per channel
	uint32_t density;       // Mb
	uint32_t tx_bytes;      // bytes per DRAM transaction
};

const DramStandard kDramStandards[] = {
	{"HBM2",   "HBM2_8Gb",        "HBM2_2000Mbps", kHbm2ConfigYaml,   128, 8192, 32},
	{"HBM3",   "HBM3_8Gb_8hi",    "HBM3_6400Mbps", kHbm3ConfigYaml,    64, 8192, 32},
	{"LPDDR5", "LPDDR5_16Gb_x16", "LPDDR5_6400",   kLpddr5ConfigYaml,  16, 16384, 32},
	{"DDR4",   "DDR4_8Gb_x16",    "DDR4_1600J",    kDdr4ConfigYaml,    64, 8192, 64},
};

const DramStandard* find_standard(const char* name) {
	for (const auto& candidate : kDramStandards) {
		if (std::strcmp(candidate.name, name) == 0)
			return &candidate;
	}
	return nullptr;
}

const char* config_standard_name() {
#if defined(VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_HBM2)
	return "HBM2";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_HBM3)
	return "HBM3";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_LPDDR5)
	return "LPDDR5";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD_DDR4)
	return "DDR4";
#else
#error "VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD is not set"
#endif
}

const char* config_org_name() {
#if defined(VX_CFG_PLATFORM_MEMORY_DRAM_ORG_HBM2_8Gb)
	return "HBM2_8Gb";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_ORG_HBM3_8Gb_8hi)
	return "HBM3_8Gb_8hi";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_ORG_LPDDR5_16Gb_x16)
	return "LPDDR5_16Gb_x16";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_ORG_DDR4_8Gb_x16)
	return "DDR4_8Gb_x16";
#else
#error "VX_CFG_PLATFORM_MEMORY_DRAM_ORG is not set"
#endif
}

const char* config_refresh_profile_name() {
#if defined(VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE_ALL_BANK_TIMER)
	return "ALL_BANK_TIMER";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE_OFF)
	return "OFF";
#else
#error "VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE is not set"
#endif
}

const char* config_ecc_mode_name() {
#if defined(VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE_SECDED)
	return "SECDED";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE_OFF)
	return "OFF";
#else
#error "VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE is not set"
#endif
}

const char* config_timing_name() {
#if defined(VX_CFG_PLATFORM_MEMORY_DRAM_TIMING_HBM2_2000Mbps)
	return "HBM2_2000Mbps";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_TIMING_HBM3_6400Mbps)
	return "HBM3_6400Mbps";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_TIMING_LPDDR5_6400)
	return "LPDDR5_6400";
#elif defined(VX_CFG_PLATFORM_MEMORY_DRAM_TIMING_DDR4_1600J)
	return "DDR4_1600J";
#else
#error "VX_CFG_PLATFORM_MEMORY_DRAM_TIMING is not set"
#endif
}

[[noreturn]] void fail(const std::string& message) {
	std::cerr << message << std::endl;
	throw std::runtime_error(message);
}

} // namespace

class DramSim::Impl {
private:
	struct mem_req_t {
		uint64_t addr;
		bool is_write;
		ResponseCallback callback;
		void* arg;
	};

	struct mem_rsp_t {
		ResponseCallback callback;
		void* arg;
	};

	Ramulator::IFrontEnd* ramulator_frontend_;
	Ramulator::IMemorySystem* ramulator_memorysystem_;
	uint32_t cpu_channel_size_;
	uint32_t dram_tx_bytes_;
	uint64_t cpu_cycles_;
	uint32_t scaled_dram_cycles_;
	static const uint32_t tick_cycles_ = 1000;
	std::queue<mem_req_t> pending_reqs_;
	std::queue<mem_rsp_t> pending_rsps_;

	void handle_pending_responses() {
		if (pending_rsps_.empty())
			return;
		auto& rsp = pending_rsps_.front();
		if (rsp.callback(rsp.arg)) {
			pending_rsps_.pop();
		}
	}

	void handle_pending_requests() {
		if (pending_reqs_.empty())
			return;
		auto& req = pending_reqs_.front();
		auto req_type = req.is_write ? Ramulator::Request::Type::Write : Ramulator::Request::Type::Read;
		std::function<void(Ramulator::Request&)> callback = nullptr;
		if (req.callback) {
			callback = [this, req_callback = req.callback, req_arg = req.arg](Ramulator::Request& /*dram_req*/) {
				this->pending_rsps_.push({req_callback, req_arg});
			};
		}
		if (ramulator_frontend_->receive_external_requests(req_type, req.addr, 0, callback, dram_tx_bytes_)) {
			pending_reqs_.pop();
		}
	}

public:
	Impl(uint32_t num_channels, uint32_t channel_size, float clock_ratio) {
		if (num_channels == 0) {
			fail("DramSim: channel count must be at least 1");
		}
#if VX_CFG_PLATFORM_MEMORY_DRAM_ENABLED
		const uint32_t dram_channels = VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS;
		if (dram_channels != 1 && dram_channels != 2 && dram_channels != 4) {
			fail(std::string("DramSim: unsupported VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS='")
				+ std::to_string(dram_channels) + "' (supported: 1, 2, 4)");
		}
		if (num_channels != dram_channels) {
			fail(std::string("DramSim: channel count ") + std::to_string(num_channels)
				+ " must equal VX_CFG_PLATFORM_MEMORY_DRAM_CHANNELS="
				+ std::to_string(dram_channels));
		}
#endif
		const char* std_name = config_standard_name();
		const DramStandard* standard = find_standard(std_name);
		if (!standard) {
			fail(std::string("DramSim: unsupported VX_CFG_PLATFORM_MEMORY_DRAM_STANDARD='") + std_name
				+ "' (supported: HBM2, HBM3, LPDDR5, DDR4)");
		}
		const char* org_preset = config_org_name();
		if (std::strcmp(org_preset, standard->org_preset) != 0) {
			fail(std::string("DramSim: VX_CFG_PLATFORM_MEMORY_DRAM_ORG='") + org_preset + "' is not available for "
				+ std_name + " (expected: " + standard->org_preset + ")");
		}
		const char* timing_preset = config_timing_name();
		if (std::strcmp(timing_preset, standard->timing_preset) != 0) {
			fail(std::string("DramSim: VX_CFG_PLATFORM_MEMORY_DRAM_TIMING='") + timing_preset + "' is not available for "
				+ std_name + " (expected: " + standard->timing_preset + ")");
		}
		const uint32_t channel_width = VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH;
		if (channel_width != standard->channel_width) {
			fail(std::string("DramSim: VX_CFG_PLATFORM_MEMORY_DRAM_CHANNEL_WIDTH='") + std::to_string(channel_width)
				+ "' is not available for " + std_name + " (expected: " + std::to_string(standard->channel_width) + ")");
		}
		const uint32_t density = VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY;
		if (density != standard->density) {
			fail(std::string("DramSim: VX_CFG_PLATFORM_MEMORY_DRAM_DENSITY='") + std::to_string(density)
				+ "' is fixed by org preset '" + standard->org_preset + "' (expected "
				+ std::to_string(standard->density) + ")");
		}
		const char* refresh_profile = config_refresh_profile_name();
		if (std::strcmp(refresh_profile, "OFF") != 0
			&& std::strcmp(refresh_profile, "ALL_BANK_TIMER") != 0) {
			fail(std::string("DramSim: unsupported VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE='")
				+ refresh_profile + "' (supported: OFF, ALL_BANK_TIMER)");
		}
		if (std::strcmp(refresh_profile, "ALL_BANK_TIMER") == 0
			&& (VX_DRAM_T_REFI <= 0 || VX_DRAM_T_RFC <= 0)) {
			fail(std::string("DramSim: VX_CFG_PLATFORM_MEMORY_DRAM_REFRESH_PROFILE='")
				+ refresh_profile + "' needs a timing profile with T_REFI and T_RFC");
		}
		const char* ecc_mode = config_ecc_mode_name();
		if (std::strcmp(ecc_mode, "OFF") != 0
			&& std::strcmp(ecc_mode, "SECDED") != 0) {
			fail(std::string("DramSim: unsupported VX_CFG_PLATFORM_MEMORY_DRAM_ECC_MODE='")
				+ ecc_mode + "' (supported: OFF, SECDED)");
		}

		if (standard->tx_bytes == 0 || channel_size < standard->tx_bytes
			|| channel_size % standard->tx_bytes != 0) {
			fail(std::string("DramSim: channel_size=") + std::to_string(channel_size)
				+ " is not a multiple of the " + std_name + " transaction size "
				+ std::to_string(standard->tx_bytes));
		}
		const uint32_t tx_ratio = channel_size / standard->tx_bytes;
		if ((tx_ratio & (tx_ratio - 1)) != 0) {
			fail(std::string("DramSim: channel_size/transaction ratio ") + std::to_string(tx_ratio)
				+ " must be a power of two for block-interleaved channels");
		}
		uint32_t interleave_bits = 0;
		for (uint32_t n = tx_ratio; n > 1; n >>= 1) {
			++interleave_bits;
		}
		Ramulator::ConfigNode dram_config = Ramulator::Config::parse_config_string(standard->config_yaml);
		Ramulator::ConfigNode::Map root_map = dram_config.map();
		Ramulator::ConfigNode::Map ms_map = root_map["memory_system"].map();
		// Keep channel selection on block-index bits, matching VX_dram_attach
		// and the RTL behavioral PHY rather than splitting a block across channels.
		Ramulator::ConfigNode::Map mapper_map = ms_map["channel_mapper"].map();
		mapper_map["interleave_bits"] = Ramulator::ConfigNode(static_cast<int>(interleave_bits));
		ms_map["channel_mapper"] = Ramulator::ConfigNode(std::move(mapper_map));
		Ramulator::ConfigNode ctrls_node = ms_map["controllers"];
		Ramulator::ConfigNode::Map ctrl_map = ctrls_node.seq()[0].map();
		Ramulator::ConfigNode::Map dram_map = ctrl_map["dram"].map();
		dram_map["channel_width"] = Ramulator::ConfigNode(channel_width);
		ctrl_map["dram"] = Ramulator::ConfigNode(std::move(dram_map));
		// Per-command DRAM trace recording is a debugging aid only: it writes an
		// entry for every DRAM command and dominates simulation time (100s of MB
		// of I/O for even tiny workloads). Keep it opt-in via the DRAM_TRACE env
		// var so default simx/rtlsim runs stay fast.
		if (const char* trace_path = getenv("DRAM_TRACE")) {
			Ramulator::ConfigNode::Map plugin_map;
			plugin_map["impl"] = Ramulator::ConfigNode("CmdTraceRecorder");
			plugin_map["path"] = Ramulator::ConfigNode(trace_path[0] ? trace_path : "./trace/ramulator.log");
			Ramulator::ConfigNode::Seq plugins;
			plugins.push_back(Ramulator::ConfigNode(std::move(plugin_map)));
			ctrl_map["controller_plugins"] = Ramulator::ConfigNode(std::move(plugins));
		}
		Ramulator::ConfigNode::Seq controllers;
		for (uint32_t i = 0; i < num_channels; ++i) {
			controllers.push_back(Ramulator::ConfigNode(ctrl_map));
		}
		ms_map["controllers"] = Ramulator::ConfigNode(std::move(controllers));
		root_map["memory_system"] = Ramulator::ConfigNode(std::move(ms_map));
		dram_config = Ramulator::ConfigNode(std::move(root_map));

		ramulator_frontend_ = Ramulator::Factory::create_frontend(dram_config);
		ramulator_memorysystem_ = Ramulator::Factory::create_memory_system(dram_config);
		ramulator_frontend_->connect_memory_system(ramulator_memorysystem_);
		ramulator_memorysystem_->connect_frontend(ramulator_frontend_);

		const int tx_bytes = ramulator_memorysystem_->get_tx_bytes();
		if (tx_bytes <= 0 || channel_size % static_cast<uint32_t>(tx_bytes) != 0) {
			fail(std::string("DramSim: ") + std_name + " with channel_width="
				+ std::to_string(channel_width) + " gives a " + std::to_string(tx_bytes)
				+ " B transaction; DramSim needs a block size that is a multiple of it.");
		}
		if (static_cast<uint32_t>(tx_bytes) != standard->tx_bytes) {
			fail(std::string("DramSim: ") + std_name + " preset transaction size is "
				+ std::to_string(tx_bytes) + " B, expected " + std::to_string(standard->tx_bytes) + " B");
		}
		dram_tx_bytes_ = static_cast<uint32_t>(tx_bytes);
		std::cout << "DRAM: std=" << std_name << " org=" << org_preset << " timing=" << timing_preset
			<< " channel_width=" << channel_width << " density=" << density << "Mb tx=" << dram_tx_bytes_
			<< "B channels=" << num_channels << std::endl;

		cpu_channel_size_ = channel_size;
		scaled_dram_cycles_ = static_cast<uint64_t>(clock_ratio * tick_cycles_);
		this->reset();
	}

	~Impl() {
		std::ofstream nullstream("ramulator.stats.log");
		auto original_buf = std::cout.rdbuf();
		std::cout.rdbuf(nullstream.rdbuf());
		ramulator_frontend_->finalize();
		ramulator_memorysystem_->finalize();
		std::cout.rdbuf(original_buf);
	}

	void reset() {
		cpu_cycles_ = 0;
		pending_reqs_ = std::queue<mem_req_t>();
		pending_rsps_ = std::queue<mem_rsp_t>();
	}

	void tick() {
		cpu_cycles_ += tick_cycles_;
		this->handle_pending_responses();
		while (cpu_cycles_ >= scaled_dram_cycles_) {
			this->handle_pending_requests();
			ramulator_memorysystem_->tick();
			cpu_cycles_ -= scaled_dram_cycles_;
		}
	}

	void send_request(uint64_t addr, bool is_write, ResponseCallback response_cb, void* arg) {
		uint64_t block_addr = (addr / cpu_channel_size_) * cpu_channel_size_;
		uint32_t n = cpu_channel_size_ / dram_tx_bytes_;
		for (uint32_t i = 0; i < n; ++i) {
			uint64_t dram_byte_addr = block_addr + uint64_t(i) * dram_tx_bytes_;
			if (i == 0) {
				pending_reqs_.push({dram_byte_addr, is_write, response_cb, arg});
			} else {
				pending_reqs_.push({dram_byte_addr, is_write, nullptr, nullptr});
			}
		}
	}
};

///////////////////////////////////////////////////////////////////////////////

DramSim::DramSim(uint32_t num_channels, uint32_t channel_size, float clock_ratio)
	: impl_(new Impl(num_channels, channel_size, clock_ratio))
{}

DramSim::~DramSim() {
  delete impl_;
}

void DramSim::reset() {
  impl_->reset();
}

void DramSim::tick() {
  impl_->tick();
}

void DramSim::send_request(uint64_t addr, bool is_write, ResponseCallback callback, void* arg) {
  impl_->send_request(addr, is_write, callback, arg);
}
