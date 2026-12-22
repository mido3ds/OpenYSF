#include "assets_dir.h"

#include <filesystem>
#include <stdlib.h>

static mu::Str& _assets_dir() {
	static mu::Str dir = [] {
		const char* env = getenv("OPENYSF_ASSETS_DIR");
		return mu::Str(env && env[0] ? env : OPENYSF_ASSETS_DIR);
	}();
	return dir;
}

void assets_dir_set(mu::StrView dir) {
	_assets_dir() = dir;
}

mu::Str assets_path(mu::StrView relative_path) {
	return mu::str_format("{}/{}", _assets_dir(), relative_path);
}

// all that the program can't start without
static mu::Str _first_missing_path() {
	std::error_code err;
	for (const char* subdir : {"aircraft", "ground", "misc", "scenery", "sound"}) {
		if (!std::filesystem::is_directory(assets_path(subdir).c_str(), err)) {
			return assets_path(subdir);
		}
	}

	mu::Vec<mu::Str> files {"misc/groundtile.png", "misc/rwlight.png", "sound/burner.wav"};
	for (int i = 0; i < 10; i++) {
		files.push_back(mu::str_format("sound/engine{}.wav", i));
		files.push_back(mu::str_format("sound/prop{}.wav", i));
	}
	for (const auto& file : files) {
		if (!std::filesystem::is_regular_file(assets_path(file).c_str(), err)) {
			return assets_path(file);
		}
	}
	return {};
}

mu::Str assets_missing_message() {
	const auto missing = _first_missing_path();
	if (missing.empty()) {
		return {};
	}
	return mu::str_format(
		"OpenYSF needs the data files of YSFLIGHT, but there is no '{}'.\n"
		"Get YSFLIGHT from https://ysflight.org/download/ and either:\n"
		"  - copy its files into '{}', so that it contains aircraft/, ground/, misc/, scenery/ and sound/\n"
		"  - or tell OpenYSF where they are: --assets <dir>, or environment variable OPENYSF_ASSETS_DIR=<dir>\n",
		missing, _assets_dir()
	);
}
