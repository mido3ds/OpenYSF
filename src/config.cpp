#include "world.h"

#include <filesystem>
#include <variant>

#include "config.h"
#include "parser.h"
#ifdef __EMSCRIPTEN__
	#include "web.h"
#endif

///////////////////////////// files /////////////////////////////

mu::Str config_dir(const World& world) {
	if (const char* env = getenv("OPENYSF_CONFIG_DIR"); env && env[0]) {
		return env;
	}
	if (world.headless || world.controlled) {
		return {};
	}
	return mu::str_format("{}/openysf", mu::folder_config(mu::memory::tmp()));
}

mu::Str config_path(const World& world, mu::StrView file_name) {
	const auto dir = config_dir(world);
	return dir.empty() ? mu::Str() : mu::str_format("{}/{}", dir, file_name);
}

mu::Str config_write_file(mu::StrView path, mu::StrView content) {
	namespace fs = std::filesystem;
	const fs::path final_path(path);
	auto tmp_path = final_path;
	tmp_path += ".tmp";

	std::error_code err;
	fs::create_directories(final_path.parent_path(), err); // if that fails so does the next
	FILE* file = fopen(tmp_path.string().c_str(), "wb");
	if (file == nullptr) {
		return mu::str_format("can't write '{}': {}", path, strerror(errno));
	}
	const bool written = fwrite(content.data(), 1, content.size(), file) == content.size();
	const bool closed = fclose(file) == 0; // the disk may be full
	if (written && closed) {
		fs::rename(tmp_path, final_path, err);
		if (!err) {
			return {};
		}
	}
	const mu::Str why = err ? err.message().c_str() : strerror(errno);
	fs::remove(tmp_path, err);
	return mu::str_format("can't write '{}': {}", path, why);
}

mu::Str config_read_file(mu::StrView path) {
	std::error_code err;
	if (path.empty() || !std::filesystem::exists(std::filesystem::path(path), err)) {
		return {};
	}
	try {
		return file_read(path);
	} catch (const ParserError& e) {
		mu::log_warning("{}", e.what());
		return {};
	}
}

///////////////////////////// settings.cfg /////////////////////////////

// where a setting is, its type says how it's written
using SettingPlace = std::variant<bool* (*)(Settings&), int* (*)(Settings&), float* (*)(Settings&), mu::Str* (*)(Settings&)>;

struct SettingInfo {
	const char* name;
	SettingPlace place;
	double min = 0, max = 0; // of numbers
};

#define PLACE(member) +[](Settings& self) { return &self.member; }

static const SettingInfo SETTINGS[] = {
	{"fullscreen",          PLACE(fullscreen)},
	{"limit_fps",           PLACE(should_limit_fps)},
	{"fps",                 PLACE(fps_limit), 10, 1000},
	{"remember_window",     PLACE(remember_window)},
	{"window_x",            PLACE(window_pos.x), -100000, 100000},
	{"window_y",            PLACE(window_pos.y), -100000, 100000},
	{"window_width",        PLACE(window_size.x), 0, 100000},
	{"window_height",       PLACE(window_size.y), 0, 100000},
	{"window_maximized",    PLACE(window_maximized)},
	{"ui_scale",            PLACE(ui_scale), 0.5, 2},
	{"sound",               PLACE(sound)},
	{"volume",              PLACE(volume), 0, 1},
	{"opening_demo",        PLACE(opening_demo)},

	{"scenery",             PLACE(default_scenery)},
	{"start",               PLACE(default_start)},
	{"aircraft",            PLACE(default_aircraft)},
	{"hour",                PLACE(default_hour), 0, 24},
	{"visibility",          PLACE(default_visibility), 1, 1e6},

	{"realistic_flight",    PLACE(realistic_flight)},
	{"crashes",             PLACE(handle_collision)},
	{"mid_air_collision",   PLACE(mid_air_collision)},
	{"no_tail_strike",      PLACE(no_tail_strike)},
	{"land_anywhere",       PLACE(can_land_anywhere)},
	{"traffic",             PLACE(traffic)},
	{"overstress",          PLACE(overstress)},

	{"hud_always",          PLACE(hud.always)},
	{"hud_simple",          PLACE(hud.simple)},
	{"instrument_panel",    PLACE(hud.panel)},
	{"indicated_airspeed",  PLACE(hud.indicated_airspeed)},
	{"blackout",            PLACE(hud.blackout)},
	{"buffet_shake",        PLACE(buffet_shake)},
	{"vibration",           PLACE(vibration)},
	{"gunsight",            PLACE(hud.gunsight)},
	{"radar_altitude_min",  PLACE(hud.radar_altitude_min), 0, 1e5},

	{"antialiasing",        PLACE(rendering.samples), 0, 16},
	{"resolution",          PLACE(rendering.resolution), 0.5, 1},
	{"detail",              PLACE(rendering.detail), 0, 2},
	{"shadows",             PLACE(rendering.shadows)},
	{"clouds",              PLACE(rendering.clouds)},
	{"fog",                 PLACE(rendering.fog_enabled)},
	{"models",              PLACE(rendering.models), 0, 2},
	{"smoke_seconds",       PLACE(rendering.smoke_secs), 1, 300},
	{"smoke_steps",         PLACE(rendering.smoke_steps), 1, 100},
};

static mu::StrView _trimmed(mu::StrView str) {
	const auto is_space = [](char c) { return isspace((unsigned char) c); };
	while (!str.empty() && is_space(str.front())) { str.remove_prefix(1); }
	while (!str.empty() && is_space(str.back()))  { str.remove_suffix(1); }
	return str;
}

// f(name, value), the name is up to the first space
template<typename F>
static void _foreach_line(mu::StrView str, F f) {
	int number = 0;
	while (!str.empty()) {
		const size_t end = std::min(str.find('\n'), str.size());
		const auto line = _trimmed(str.substr(0, end));
		str.remove_prefix(std::min(end + 1, str.size()));
		number++;
		if (!line.empty()) {
			const auto space = std::min(line.find_first_of(" \t"), line.size());
			f(number, line.substr(0, space), _trimmed(line.substr(space)));
		}
	}
}

static bool _parse_number(mu::StrView value, double min, double max, double& out) {
	const mu::Str str(value); // ends with a zero
	char* end;
	out = strtod(str.c_str(), &end);
	return !str.empty() && *end == '\0' && out >= min && out <= max; // false for NaN too
}

// false if the value isn't one for this setting
static bool _setting_parse(Settings& self, const SettingInfo& info, mu::StrView value) {
	return std::visit([&](auto place) {
		auto& out = *place(self);
		using T = std::remove_reference_t<decltype(out)>;
		if constexpr (std::is_same_v<T, mu::Str>) {
			out = value;
			return true;
		} else if constexpr (std::is_same_v<T, bool>) {
			const bool ok = value == "true" || value == "false";
			out = ok ? value == "true" : out;
			return ok;
		} else {
			double number;
			const bool ok = _parse_number(value, info.min, info.max, number);
			out = ok ? (T) number : out;
			return ok;
		}
	}, info.place);
}

mu::Str settings_to_str(const Settings& self) {
	mu::Str out;
	for (const auto& info : SETTINGS) {
		std::visit([&](auto place) { mu::str_push(out, "{} {}\n", info.name, *place(const_cast<Settings&>(self))); }, info.place);
	}
	return out;
}

void settings_from_str(Settings& self, mu::StrView str, mu::StrView file_path) {
	_foreach_line(str, [&](int number, mu::StrView name, mu::StrView value) {
		for (const auto& info : SETTINGS) {
			if (name == info.name) {
				if (!_setting_parse(self, info, value)) {
					mu::log_warning("{}:{}: '{}' isn't a value for '{}', ignore it", file_path, number, value.substr(0, 80), name);
				}
				return;
			}
		}
		if (name == "night") { // of versions before there were hours
			self.default_hour = value == "true" ? 0 : 12;
			return;
		}
		if (name == "solid_clouds") { // all are now
			return;
		}
		mu::log_warning("{}:{}: no setting '{}', ignore it", file_path, number, name.substr(0, 80));
	});
}

///////////////////////////// files of YSFLIGHT /////////////////////////////

// TRUE or FALSE
struct YsflightFlag {
	mu::StrView keyword;
	bool* (*place)(Settings&);
	bool is_opposite;
};

static const YsflightFlag YSFLIGHT_FLAGS[] = {
	// flight.cfg
	{"DRWSHADOW", PLACE(rendering.shadows)},
	{"DRAWCLOUD", PLACE(rendering.clouds)},
	{"DRAWFOG__", PLACE(rendering.fog_enabled)},
	{"GBLACKOUT", PLACE(hud.blackout)},
	{"MIDAIRCOL", PLACE(mid_air_collision)},
	{"NOTAILSTK", PLACE(no_tail_strike)},
	{"LANDANWHR", PLACE(can_land_anywhere)},
	{"HUDALWAYS", PLACE(hud.always)},
	{"SIMPLEHUD", PLACE(hud.simple)},
	{"SHOWKIAS_", PLACE(hud.indicated_airspeed)},
	{"NOINSTPNL", PLACE(hud.panel), true},
	// option.cfg
	{"SOUND",     PLACE(sound)},
	{"OPENDEMO",  PLACE(opening_demo)},
	{"RMBRWSIZE", PLACE(remember_window)},
};

static const struct { mu::StrView keyword; mu::Str* (*place)(Settings&); } YSFLIGHT_NAMES[] = {
	{"DEFAIRPLN", PLACE(default_aircraft)},
	{"DEFFIELD_", PLACE(default_scenery)},
	{"DEFSTPOS_", PLACE(default_start)},
};

// "20000.00m", false if it's something else
static bool _parse_metres(mu::StrView value, float& out) {
	float metres = -1;
	try {
		auto parser = parser_from_str(value);
		metres = parser_token_float(parser);
		metres *= parser_accept_unit(parser);
	} catch (const ParserError&) {
		return false;
	}
	const bool ok = metres >= 0 && metres <= 1e6;
	out = ok ? metres : out;
	return ok;
}

// false if it's a keyword that means something to us, but the value doesn't
static bool _ysflight_line(Settings& self, mu::StrView keyword, mu::StrView value) {
	for (const auto& flag : YSFLIGHT_FLAGS) {
		if (keyword == flag.keyword) {
			const bool ok = value == "TRUE" || value == "FALSE";
			auto& out = *flag.place(self);
			out = ok ? (value == "TRUE") != flag.is_opposite : out;
			return ok;
		}
	}
	for (const auto& name : YSFLIGHT_NAMES) {
		if (keyword == name.keyword) {
			mu::Str str(value);
			_str_unquote(str);
			*name.place(self) = str;
			return true;
		}
	}

	double number;
	if (keyword == "VISIBILIT") {
		float metres;
		const bool ok = _parse_metres(value, metres) && metres >= 1;
		self.default_visibility = ok ? metres : self.default_visibility;
		return ok;
	} else if (keyword == "RADARALTI") {
		return _parse_metres(value, self.hud.radar_altitude_min);
	} else if (keyword == "ENVIRONME") {
		self.default_hour = value == "NIGHT" ? 0 : 12;
		return value == "DAY" || value == "NIGHT";
	} else if (keyword == "SMOKETIME" || keyword == "SMOKESTEP") {
		const bool ok = _parse_number(value, 1, 300, number);
		if (ok) {
			keyword == "SMOKETIME" ? self.rendering.smoke_secs = number : self.rendering.smoke_steps = number;
		}
		return ok;
	} else if (keyword == "AIRLVODTL") { // 3 is a paper airplane
		const bool ok = _parse_number(value, 0, 3, number);
		self.rendering.models = ok ? std::min((int) number, 2) : self.rendering.models;
		return ok;
	} else if (keyword == "SCREENMOD") { // a normal window, a maximized one, then resolutions of the full screen
		const bool ok = _parse_number(value, 0, 1e6, number);
		self.fullscreen = ok ? number >= 2 : self.fullscreen;
		return ok;
	} else if (keyword == "LIGHTSRCD") {
		glm::vec3 dir;
		const mu::Str str(value);
		const bool ok = sscanf(str.c_str(), "%f %f %f", &dir.x, &dir.y, &dir.z) == 3 && glm::length(dir) > 0.01f && glm::length(dir) < 100;
		self.rendering.light_dir = ok ? glm::normalize(glm::vec3{dir.x, -dir.y, dir.z}) : self.rendering.light_dir; // files have +y up
		return ok;
	}
	// ANTIALIAS isn't read: it's off in the file that everybody has, because it was slow when that was written
	return true;
}

void settings_from_ysflight_cfg(Settings& self, mu::StrView str, mu::StrView file_path) {
	_foreach_line(str, [&](int number, mu::StrView keyword, mu::StrView value) {
		if (!_ysflight_line(self, keyword, value)) {
			mu::log_warning("{}:{}: can't understand '{} {}', ignore it", file_path, number, keyword.substr(0, 80), value.substr(0, 80));
		}
	});
}

///////////////////////////// load and save /////////////////////////////

void config_load(World& world) {
	if (config_dir(world).empty()) {
		return;
	}
	for (const char* name : {"config/flight.cfg", "config/option.cfg"}) {
		const auto path = assets_path(name);
		settings_from_ysflight_cfg(world.settings, config_read_file(path), path);
	}
#ifdef __EMSCRIPTEN__
	if (const auto pixels = web_phone_pixels(); pixels.x > 0) {
		settings_for_phone(world.settings, pixels); // settings.cfg has all of these, so it wins
	}
#endif
	const auto path = config_path(world, "settings.cfg");
	settings_from_str(world.settings, config_read_file(path), path);
	records_load(world);
}

mu::Str config_save(World& world) {
	const auto path = config_path(world, "settings.cfg");
	if (path.empty()) {
		return {};
	}
	auto settings = net_settings_of_user(world);
#ifdef __EMSCRIPTEN__
	settings.fullscreen = web_wants_fullscreen(settings.fullscreen);
#endif
	const auto content = settings_to_str(settings);
	return content == config_read_file(path) ? mu::Str() : config_write_file(path, content);
}

void settings_set_graphics(Settings& self, GraphicsQuality quality) {
	auto& rendering = self.rendering;
	rendering.detail = (int) quality;
	rendering.samples = quality == GraphicsQuality::LOW ? 2 : 4;
	rendering.shadows = rendering.fog_enabled = true;
	rendering.clouds = true;
	rendering.models = quality == GraphicsQuality::HIGH ? 1 : 0;
}

void settings_for_phone(Settings& self, glm::ivec2 pixels) {
	constexpr float HEIGHT = 700; // fewer and the numbers of the HUD can't be read
	settings_set_graphics(self, GraphicsQuality::LOW);
	self.rendering.samples = 0;
	self.rendering.resolution = glm::clamp(HEIGHT / std::max(std::min(pixels.x, pixels.y), 1), 0.5f, 1.0f);
	self.ui_scale = 1.6f; // a finger has to hit the buttons
	self.fullscreen = true;
}
