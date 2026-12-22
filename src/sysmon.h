#pragma once

#include <cstdint>
#include <chrono>
#include <algorithm>

#include <mu/utils.h>

struct SysInfo {
	mu::Str name;
	bool enabled;
	uint64_t latency_micros, latency_micros_min, latency_micros_max, latency_micros_avg;
	uint64_t num_calls;
};

// systems performance monitor
struct SysMon {
	mu::Vec<SysInfo> systems;
};

#ifdef DEBUG
	// all systems that ran so far, a system has the same index in every World
	inline mu::Vec<const char*> _sysmon_names;

	// called once per system
	inline int _sysmon_register_system(const char* system_name) {
		_sysmon_names.push_back(system_name);
		return _sysmon_names.size()-1;
	}

	inline SysInfo& _sysmon_at(SysMon& self, int index) {
		while ((int) self.systems.size() <= index) {
			self.systems.push_back(SysInfo {
				.name = _sysmon_names[self.systems.size()],
				.enabled = true,
				.latency_micros_min = UINT64_MAX,
				.latency_micros_max = 0,
			});
		}
		return self.systems[index];
	}

	inline void _sysinfo_update(SysInfo& self, auto start_time) {
		self.latency_micros = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::high_resolution_clock::now() - start_time
		).count();

		self.latency_micros_avg = double(self.num_calls * self.latency_micros_avg + self.latency_micros) / (self.num_calls+1);
		self.num_calls++;

		self.latency_micros_max = std::max(self.latency_micros, self.latency_micros_max);
		self.latency_micros_min = std::min(self.latency_micros, self.latency_micros_min);
	}

	#ifndef __FUNCTION_NAME__
		#ifdef WIN32   // WINDOWS
			#define __FUNCTION_NAME__   __FUNCTION__
		#else          // OTHER
			#define __FUNCTION_NAME__   __func__
		#endif
	#endif

	#define DEF_SYSTEM																					\
		static const auto __sysmon_index = _sysmon_register_system(__FUNCTION_NAME__);					\
		if (_sysmon_at(world.sysmon, __sysmon_index).enabled == false) { return; }						\
		const auto __sysmon_start = std::chrono::high_resolution_clock::now();							\
		mu_defer(_sysinfo_update(_sysmon_at(world.sysmon, __sysmon_index), __sysmon_start));
#else
	#define DEF_SYSTEM
#endif
