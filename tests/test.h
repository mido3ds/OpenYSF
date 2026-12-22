#pragma once

#include <mu/utils.h>

#include "src/assets_dir.h"

// A suite is one function full of mu_test(). A failing mu_test() ends the process,
// so ctest runs every suite in its own process.
int test_register(const char* name, void (*fn)());

#define TEST_SUITE(name) \
	static void name(); \
	static const int _registered_##name = test_register(#name, name); \
	static void name()

extern const char* test_skip_reason;

// leave the suite and report it as skipped, never as passed
#define TEST_SKIP(reason) { test_skip_reason = reason; return; }

// for suites that read the user's own YSFLIGHT files
#define TEST_NEEDS_ASSETS() { if (!assets_missing_message().empty()) TEST_SKIP("no YSFLIGHT files, set OPENYSF_ASSETS_DIR") }
