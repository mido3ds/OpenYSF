#include <filesystem>
#include <fstream>

#include "src/assets_dir.h"
#include "tests/test.h"

TEST_SUITE(test_assets_dir) {
	// other suites of this process need the original one
	mu::Str original = assets_path("");
	original.pop_back();
	mu_defer(assets_dir_set(original));

	const auto dir = std::filesystem::temp_directory_path() / "open-ysf-test-assets-dir";
	std::filesystem::remove_all(dir);
	mu_defer(std::filesystem::remove_all(dir));

	assets_dir_set(dir.string());
	mu_test(assets_path("misc/rwlight.png") == mu::Str(dir.string()) + "/misc/rwlight.png");

	// the message names the directory and both ways to choose another
	auto message = assets_missing_message();
	mu_test(message.find(dir.string()) != mu::Str::npos);
	mu_test(message.find("--assets") != mu::Str::npos);
	mu_test(message.find("OPENYSF_ASSETS_DIR") != mu::Str::npos);

	for (const char* subdir : {"aircraft", "ground", "misc", "scenery"}) {
		std::filesystem::create_directories(dir / subdir);
	}
	message = assets_missing_message();
	mu_test(message.find("sound") != mu::Str::npos); // one missing is enough

	// directories alone aren't enough, a missing picture used to abort the program later
	std::filesystem::create_directories(dir / "sound");
	mu_test(assets_missing_message().find("misc/groundtile.png") != mu::Str::npos);

	mu::Vec<mu::Str> files {"misc/groundtile.png", "misc/rwlight.png", "sound/burner.wav"};
	for (int i = 0; i < 10; i++) {
		files.push_back(mu::str_format("sound/engine{}.wav", i));
		files.push_back(mu::str_format("sound/prop{}.wav", i));
	}
	for (const auto& file : files) {
		mu_test(assets_missing_message().find(".") != mu::Str::npos);
		std::ofstream(dir / file.c_str()) << "x";
	}
	mu_test(assets_missing_message().empty());
}
