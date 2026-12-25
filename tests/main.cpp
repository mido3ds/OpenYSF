#include <SDL3/SDL.h>
#include <filesystem>
#include <stdio.h>

#include "src/assets_dir.h"
#include "src/memory.h"
#include "src/realism.h"
#include "test.h"

constexpr int EXIT_SKIPPED = 77; // the same convention as automake and ctest's SKIP_RETURN_CODE

struct TestSuite {
	const char* name;
	void (*fn)();
	bool is_realistic;
};

// function static, because suites register before main() in any order
static mu::Vec<TestSuite>& _suites() {
	static mu::Vec<TestSuite> suites;
	return suites;
}

const char* test_skip_reason = nullptr;
bool test_is_realistic = false;

int test_register(const char* name, void (*fn)(), bool is_realistic) {
	_suites().push_back(TestSuite { .name = name, .fn = fn, .is_realistic = is_realistic });
	return 0;
}

// tell ctest about each suite, runs after every build of this executable
static int _write_ctest_file(const char* exe, const char* out_path) {
	FILE* file = fopen(out_path, "w");
	if (file == nullptr) {
		fmt::print(stderr, "failed to write '{}'\n", out_path);
		return 1;
	}
	mu_defer(fclose(file));

#ifdef __EMSCRIPTEN__
	constexpr auto RUN_BY = "node ";
#else
	constexpr auto RUN_BY = "";
#endif
	for (const auto& suite : _suites()) {
		fmt::print(file, "add_test([==[{0}]==] {2}[==[{1}]==] [==[{0}]==])\n", suite.name, std::filesystem::absolute(exe).generic_string(), RUN_BY);
		// only for one that hangs, those that fly all the original aircraft take more than a minute
		fmt::print(file, "set_tests_properties([==[{}]==] PROPERTIES SKIP_RETURN_CODE {} TIMEOUT 600)\n", suite.name, EXIT_SKIPPED);
	}
	return 0;
}

// open-ysf-tests [filter], filter is the name of one suite or a part of the names of many
int main(int argc, char* argv[]) {
	if (argc == 3 && mu::StrView(argv[1]) == "--ctest") {
		return _write_ctest_file(argv[0], argv[2]);
	}

	const mu::StrView filter = argc > 1 ? argv[1] : "";
	bool exact = false;
	for (const auto& suite : _suites()) {
		exact = exact || suite.name == filter;
	}

	const auto assets_dir = assets_path("."), realism = realism_dir();
	int passed = 0, skipped = 0;
	for (const auto& suite : _suites()) {
		const mu::StrView name = suite.name;
		if (exact ? name != filter : name.find(filter) == mu::StrView::npos) {
			continue;
		}

		test_skip_reason = nullptr;
		assets_dir_set(assets_dir); // suites with fixtures change it
		realism_dir_set(realism);
		test_is_realistic = suite.is_realistic;
		SDL_setenv_unsafe("OPENYSF_CONFIG_DIR", "", 1); // the options of the user stay out of the tests
		suite.fn();
		if (test_skip_reason) {
			fmt::print(stderr, "[SKIP] {}: {}\n", name, test_skip_reason);
			skipped++;
		} else {
			fmt::print(stderr, "[PASS] {}\n", name);
			passed++;
		}
		memory_reset_tmp();
	}

	fmt::print(stderr, "{} passed, {} skipped\n", passed, skipped);
	if (passed + skipped == 0) {
		fmt::print(stderr, "no suite matches '{}'\n", filter);
		return 1;
	}
	return passed == 0 ? EXIT_SKIPPED : 0;
}
