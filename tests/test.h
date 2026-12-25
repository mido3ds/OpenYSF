#pragma once

#include <algorithm>
#include <cstdlib>
#include <random>

#include <mu/utils.h>

#include "src/assets_dir.h"

// A suite is one function full of mu_test(). A failing mu_test() ends the process,
// so ctest runs every suite in its own process.
int test_register(const char* name, void (*fn)(), bool is_realistic = false);

#define TEST_SUITE(name) \
	static void name(); \
	static const int _registered_##name = test_register(#name, name); \
	static void name()

// for the realistic flight only
#define TEST_SUITE_REALISTIC(name) \
	static void name(); \
	static const int _registered_##name = test_register(#name, name, true); \
	static void name()

// Two suites, <name> and <name>_realistic: the flight of before has to pass it, and the realistic one too
#define TEST_SUITE_TWICE(name) \
	static void name(); \
	static const int _registered_##name = test_register(#name, name), \
		_registered_realistic_##name = test_register(#name "_realistic", name, true); \
	static void name()

// Settings::realistic_flight of the worlds that a suite makes. fixture_world_init() gives it to them, others have to do it.
extern bool test_is_realistic;

extern const char* test_skip_reason;

// leave the suite and report it as skipped, never as passed
#define TEST_SKIP(reason) { test_skip_reason = reason; return; }

// for suites that read the user's own YSFLIGHT files
#define TEST_NEEDS_ASSETS() { if (!assets_missing_message().empty()) TEST_SKIP("no YSFLIGHT files, set OPENYSF_ASSETS_DIR") }

// A browser has neither, and WebGL is only there on a page, not in node.
#ifdef __EMSCRIPTEN__
	#define TEST_NEEDS_THREADS() TEST_SKIP("a browser has no threads")
	#define TEST_NEEDS_SOCKETS() TEST_SKIP("a browser has no sockets")
#else
	#define TEST_NEEDS_THREADS()
	#define TEST_NEEDS_SOCKETS()
#endif
#ifdef OPENYSF_TESTS_IN_NODE
	#define TEST_NEEDS_GPU() TEST_SKIP("node has no WebGL")
#else
	#define TEST_NEEDS_GPU()
#endif

// For names of temporary files, suites run at the same time. No clock can do that: the one of node only counts milliseconds.
inline uint32_t test_unique_number() { return std::random_device {}(); }

// Tests that make random mistakes make the same ones each time, and others with these variables:
// OPENYSF_FUZZ=<n> makes n times as many, OPENYSF_FUZZ_SEED=<n> others.
inline int test_env_number(const char* name, int fallback) {
	const char* value = getenv(name);
	return value ? std::max(atoi(value), 0) : fallback;
}
inline int test_fuzz_factor() { return test_env_number("OPENYSF_FUZZ", 1); }
inline int test_fuzz_seed() { return test_env_number("OPENYSF_FUZZ_SEED", 1); }
