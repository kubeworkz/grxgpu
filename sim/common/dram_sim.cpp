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
#include "util.h"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

DISABLE_WARNING_PUSH
DISABLE_WARNING_UNUSED_PARAMETER
DISABLE_WARNING_MISSING_FIELD_INITIALIZERS
#include <base/base.h>
#include <base/request.h>
#include <base/config.h>
#include <frontend/frontend.h>
#include <memory_system/memory_system.h>
DISABLE_WARNING_POP

using namespace vortex;

namespace {

struct DramStandard {
	const char* name;
	const char* org_preset;
	const char* timing_preset;
	uint32_t channel_width; // bits per channel
	uint32_t density;       // Mb
	uint32_t prefetch;      // columns per transaction
};

const DramStandard kDramStandards[] = {
	{"HBM2",   "HBM2_8Gb",        "HBM2_2Gbps",  64, 8192,  2},
	{"HBM3",   "HBM3_8Gb",        "HBM3_2Gbps",  64, 8192,  2},
	{"LPDDR5", "LPDDR5_16Gb_x16", "LPDDR5_6400", 16, 16384, 8},
	{"DDR4",   "DDR4_8Gb_x16",    "DDR4_1600J",  16, 8192,  8},
};

const DramStandard* find_standard(const char* name) {
	for (const auto& candidate : kDramStandards) {
		if (std::strcmp(candidate.name, name) == 0)
			return &candidate;
	}
	return nullptr;
}

const char* get_env(const char* name) {
	const char* value = std::getenv(name);
	return (value && value[0]) ? value : nullptr;
}

[[noreturn]] void fail(const std::string& message) {
	std::cerr << message << std::endl;
	throw std::runtime_error(message);
}

uint32_t get_env_u32(const char* name, uint32_t fallback) {
	const char* value = get_env(name);
	if (!value)
		return fallback;
	char* end = nullptr;
	unsigned long parsed = std::strtoul(value, &end, 0);
	if (end == value || *end != '\0') {
		fail(std::string("DramSim: invalid ") + name + "='" + value + "'");
	}
	return static_cast<uint32_t>(parsed);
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
	uint64_t cpu_cycles_;
	uint32_t scaled_dram_cycles_;
	static const uint32_t tick_cycles_ = 1000;
	static const uint32_t dram_channel_size_ = 16; // 128 bits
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
			callback = [this, req_callback = std::move(req.callback), req_arg = std::move(req.arg)](Ramulator::Request& /*dram_req*/) {
				this->pending_rsps_.push({req_callback, req_arg});
			};
		}
		if (ramulator_frontend_->receive_external_requests(req_type, req.addr, 0, callback)) {
			// Ramulator does not handle write responses, so we handle the callback ourselves.
			if (req.is_write && req.callback) {
				pending_rsps_.push({req.callback, req.arg});
			}
			pending_reqs_.pop();
		}
	}

public:
	Impl(uint32_t num_channels, uint32_t channel_size, float clock_ratio) {
		const char* std_name = get_env("VX_DRAM_STD");
		if (!std_name)
			std_name = "HBM2";
		const DramStandard* standard = find_standard(std_name);
		if (!standard) {
			fail(std::string("DramSim: unsupported VX_DRAM_STD='") + std_name
				+ "' (supported: HBM2, HBM3, LPDDR5, DDR4)");
		}
		const char* org_preset = get_env("VX_DRAM_ORG");
		if (!org_preset)
			org_preset = standard->org_preset;
		const char* timing_preset = get_env("VX_DRAM_TIMING");
		if (!timing_preset)
			timing_preset = standard->timing_preset;
		const uint32_t channel_width = get_env_u32("VX_DRAM_CHANNEL_WIDTH", standard->channel_width);
		const uint32_t density = get_env_u32("VX_DRAM_DENSITY", standard->density);

		const uint32_t tx_bytes = standard->prefetch * channel_width / 8;
		if (tx_bytes != dram_channel_size_) {
			fail(std::string("DramSim: ") + std_name
				+ " with channel_width=" + std::to_string(channel_width) + " gives a "
				+ std::to_string(tx_bytes) + " B transaction; DramSim splits blocks at "
				+ std::to_string(dram_channel_size_) + " B. Set VX_DRAM_CHANNEL_WIDTH to match.");
		}
		std::cout << "DRAM: std=" << std_name << " org=" << org_preset << " timing=" << timing_preset
			<< " channel_width=" << channel_width << " density=" << density << "Mb tx=" << tx_bytes << "B"
			<< " channels=" << num_channels << std::endl;

		YAML::Node dram_config;
		dram_config["Frontend"]["impl"] = "GEM5";
		dram_config["MemorySystem"]["impl"] = "GenericDRAM";
		dram_config["MemorySystem"]["clock_ratio"] = 1;
		dram_config["MemorySystem"]["DRAM"]["impl"] = std_name;
		dram_config["MemorySystem"]["DRAM"]["org"]["preset"] = org_preset;
		dram_config["MemorySystem"]["DRAM"]["org"]["density"] = density;
		dram_config["MemorySystem"]["DRAM"]["org"]["channel"] = num_channels;
		dram_config["MemorySystem"]["DRAM"]["org"]["channel_width"] = channel_width;
		dram_config["MemorySystem"]["DRAM"]["timing"]["preset"] = timing_preset;
		dram_config["MemorySystem"]["Controller"]["impl"] = "Generic";
		dram_config["MemorySystem"]["Controller"]["Scheduler"]["impl"] = "FRFCFS";
		dram_config["MemorySystem"]["Controller"]["RefreshManager"]["impl"] = "AllBank";
		dram_config["MemorySystem"]["Controller"]["RowPolicy"]["impl"] = "OpenRowPolicy";
		// Per-command DRAM trace recording is a debugging aid only: it writes an
		// entry for every DRAM command and dominates simulation time (100s of MB
		// of I/O for even tiny workloads). Keep it opt-in via the DRAM_TRACE env
		// var so default simx/rtlsim runs stay fast.
		if (const char* trace_path = getenv("DRAM_TRACE")) {
			YAML::Node draw_plugin;
			draw_plugin["ControllerPlugin"]["impl"] = "TraceRecorder";
			draw_plugin["ControllerPlugin"]["path"] = trace_path[0] ? trace_path : "./trace/ramulator.log";
			dram_config["MemorySystem"]["Controller"]["plugins"].push_back(draw_plugin);
		}
		dram_config["MemorySystem"]["AddrMapper"]["impl"] = "RoBaRaCoCh";

		ramulator_frontend_ = Ramulator::Factory::create_frontend(dram_config);
		ramulator_memorysystem_ = Ramulator::Factory::create_memory_system(dram_config);
		ramulator_frontend_->connect_memory_system(ramulator_memorysystem_);
		ramulator_memorysystem_->connect_frontend(ramulator_frontend_);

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
		if (cpu_channel_size_ > dram_channel_size_) {
			uint32_t n = cpu_channel_size_ / dram_channel_size_;
			for (uint32_t i = 0; i < n; ++i) {
				uint64_t dram_byte_addr = (addr / cpu_channel_size_) * dram_channel_size_ + (i * dram_channel_size_);
				if (i == 0) {
					pending_reqs_.push({dram_byte_addr, is_write, response_cb, arg});
				} else {
					pending_reqs_.push({dram_byte_addr, is_write, nullptr, nullptr});
				}
			}
		} else if (cpu_channel_size_ < dram_channel_size_) {
			uint64_t dram_byte_addr = (addr / cpu_channel_size_) * dram_channel_size_;
			pending_reqs_.push({dram_byte_addr, is_write, response_cb, arg});
		} else {
			uint64_t dram_byte_addr = addr;
			pending_reqs_.push({dram_byte_addr, is_write, response_cb, arg});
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