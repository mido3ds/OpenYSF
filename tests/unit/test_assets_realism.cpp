// The files of realism/aircraft, which correct the original ones. See docs/realism.md.
#include <set>

#include "tests/log_counter.h"
#include "tests/test.h"

#include "src/realism.h"

// "REALPROP 0 CD" -> "REALPROP CD"
static mu::Str _without_engine(const mu::Str& key) {
	return key.starts_with("REALPROP ") ? "REALPROP" + key.substr(key.rfind(' ')) : key;
}

TEST_SUITE(test_assets_realism_files) {
	TEST_NEEDS_ASSETS();
	const auto templates = aircraft_templates_from_dir(assets_path("aircraft"));
	LogCounter logs;
	std::set<mu::Str> original_keys;
	for (const auto& [name, aircraft_template] : templates) {
		for (const auto& line : datmap_from_dat_file(aircraft_template.dat).lines) {
			original_keys.insert(_without_engine(line.key));
		}
		aircraft_dat(aircraft_template, true);
	}
	mu_test(logs.warnings == 0 && logs.errors == 0); // whatever is wrong with one of our files

	for (const auto& path : dir_files(realism_dir() + "/aircraft", "", ".dat")) {
		for (auto [key, value] : datmap_from_dat_file(path).lines) {
			_str_unquote(value);
			if (!key.starts_with('#') && (!original_keys.contains(_without_engine(key)) || (key == "IDENTIFY" && !templates.contains(value)))) {
				fmt::print(stderr, "{}: no original file has '{} {}'\n", path, key, key == "IDENTIFY" ? value : "");
				mu_test(false);
			}
		}
	}
}
