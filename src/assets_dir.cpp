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

mu::Str assets_missing_message() {
	for (const char* subdir : {"aircraft", "ground", "misc", "scenery", "sound"}) {
		std::error_code err;
		if (!std::filesystem::is_directory(assets_path(subdir).c_str(), err)) {
			return mu::str_format(
				"OpenYSF needs the data files of YSFLIGHT, but there is no directory '{}'.\n"
				"Get YSFLIGHT from https://ysflight.org/download/ and either:\n"
				"  - copy its files into '{}', so that it contains aircraft/, ground/, misc/, scenery/ and sound/\n"
				"  - or tell OpenYSF where they are: --assets <dir>, or environment variable OPENYSF_ASSETS_DIR=<dir>\n",
				assets_path(subdir), _assets_dir()
			);
		}
	}
	return {};
}
