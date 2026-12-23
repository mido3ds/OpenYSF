#include "tests/fixtures.h"
#include "tests/test.h"

TEST_SUITE(test_assets_network_names_fit) {
	TEST_NEEDS_ASSETS();
	const auto check = [](const auto& templates) {
		int wrong = 0;
		for (const auto& [name, _] : templates) {
			wrong += net_text_clean(name, NET_FILE_NAME_MAX) != name; // others couldn't find it
		}
		mu_test(!templates.empty() && wrong == 0);
	};
	check(aircraft_templates_from_dir(assets_path("aircraft")));
	check(scenery_templates_from_dir(assets_path("scenery")));
}

TEST_SUITE(test_assets_network_options) {
	TEST_NEEDS_ASSETS();
	const auto options = net_options_from_cfg(assets_path("config/network.cfg"));
	mu_test(options.port > 0 && !options.name.empty() && options.name != "USERNAME");
	mu_test(options.bind == "127.0.0.1"); // no file of others opens the door
}
