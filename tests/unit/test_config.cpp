#include "tests/test.h"

#include <filesystem>

#include "src/config.h"
#include "src/world.h"

static Settings _parsed(mu::StrView str) {
	Settings self;
	settings_from_str(self, str, "test");
	return self;
}

static Settings _ysflight(mu::StrView str) {
	Settings self;
	settings_from_ysflight_cfg(self, str, "test");
	return self;
}

TEST_SUITE(test_settings_file) {
	Settings self;
	self.fullscreen = !self.fullscreen;
	self.volume = 0.1f; // isn't exact in decimal
	self.default_scenery = "NAME WITH SPACES";
	self.default_start = "";
	self.window_pos = {-1200, 30}; // a screen to the left
	self.hud.simple = !self.hud.simple;
	self.rendering.samples = 8;
	const auto str = settings_to_str(self);
	const auto read = _parsed(str);
	mu_test(settings_to_str(read) == str);
	mu_test(read.volume == self.volume);
	mu_test(read.default_scenery == "NAME WITH SPACES");
	mu_test(read.default_start.empty());
	mu_test(read.window_pos == glm::ivec2(-1200, 30));
	mu_test(settings_to_str(Settings {}) != str);

	// one line that is wrong doesn't take the others with it, and what isn't there stays as it is
	const auto defaults = Settings {};
	const auto mixed = _parsed("volume loud\r\n\r\n  sound   false  \r\nvolume 2\nnobody knows\nfps nan\nfps\nantialiasing 1e99\nshadows FALSE");
	mu_test(!mixed.sound);
	mu_test(mixed.volume == defaults.volume);
	mu_test(mixed.fps_limit == defaults.fps_limit);
	mu_test(mixed.rendering.samples == defaults.rendering.samples);
	mu_test(mixed.rendering.shadows == defaults.rendering.shadows);

	mu_test(_parsed("volume 0.5").realistic_flight); // also for who has the file of an older version
	mu_test(!_parsed("realistic_flight false").realistic_flight);
	mu_test(_parsed("volume 0.5").buffet_shake && !_parsed("buffet_shake false").buffet_shake);
	mu_test(_parsed("night true").default_hour == 0 && _parsed("night false").default_hour == 12); // of an older version

	mu_test(settings_to_str(_parsed(mu::Str(100000, 'x'))) == settings_to_str(defaults));
	mu_test(settings_to_str(_parsed(mu::StrView("\0\0sound false\0", 14))) == settings_to_str(defaults));
}

TEST_SUITE(test_settings_from_ysflight) {
	const auto self = _ysflight(
		"DRWSHADOW FALSE\r\n"
		"NOINSTPNL TRUE\r\n"
		"DEFAIRPLN \"MY PLANE\"\r\n"
		"DEFFIELD_ \"MY FIELD\"\r\n"
		"DEFSTPOS_ \"RW10\"\r\n"
		"VISIBILIT 5000.00m\r\n"
		"RADARALTI 1000ft\r\n"
		"ENVIRONME NIGHT\r\n"
		"CLOUDTYPE FLAT\r\n" // there are only solid ones
		"SMOKETIME 20\r\n"
		"LIGHTSRCD 0.0 2.0 0.0\r\n"
		"JSWARNING TRUE\r\n" // means nothing to us
	);
	mu_test(!self.rendering.shadows);
	mu_test(!self.hud.panel);
	mu_test(self.default_aircraft == "MY PLANE");
	mu_test(self.default_scenery == "MY FIELD");
	mu_test(self.default_start == "RW10");
	mu_test(self.default_visibility == 5000);
	mu_test(std::abs(self.hud.radar_altitude_min - 304.8f) < 0.01f);
	mu_test(self.default_hour == 0);
	mu_test(self.rendering.smoke_secs == 20);
	mu_test(self.rendering.light_dir == glm::vec3(0, -1, 0)); // up is -y here

	const auto defaults = settings_to_str(Settings {});
	for (const mu::StrView line : {"VISIBILIT", "VISIBILIT far", "VISIBILIT -3m", "VISIBILIT 0m", "LIGHTSRCD 0 0 0", "LIGHTSRCD nan 1 1", "LIGHTSRCD 1",
		"DRWSHADOW", "DRWSHADOW 7", "SMOKETIME 1e99", "AIRLVODTL -1", "SCREENMOD x", "\"", "DEFAIRPLN"}) {
		const bool names_nothing = line == "DEFAIRPLN";
		auto broken = _ysflight(line);
		broken.default_aircraft = names_nothing ? Settings {}.default_aircraft : broken.default_aircraft;
		mu_test(settings_to_str(broken) == defaults);
	}
}

TEST_SUITE(test_config_dir) {
	World world {};
	world.headless = true;
	SDL_setenv_unsafe("OPENYSF_CONFIG_DIR", "", 1);
	mu_test(config_dir(world).empty());
	mu_test(config_path(world, "settings.cfg").empty());
	world.settings.volume = 0.5f;
	config_load(world);
	mu_test(config_save(world).empty()); // nowhere, and that isn't an error
	mu_test(world.settings.volume == 0.5f);

	namespace fs = std::filesystem;
	const auto dir = fs::temp_directory_path() / mu::str_tmpf("openysf-test-config-{}", test_unique_number()).c_str();
	mu_defer(fs::remove_all(dir));
	SDL_setenv_unsafe("OPENYSF_CONFIG_DIR", (dir / "new").string().c_str(), 1);

	const auto path = config_path(world, "settings.cfg");
	mu_test(config_save(world).empty()); // makes the directory
	mu_test(config_read_file(path) == settings_to_str(world.settings));
	const auto written = fs::last_write_time(path.c_str());
	mu_test(config_save(world).empty());
	mu_test(fs::last_write_time(path.c_str()) == written); // nothing is new

	World other {};
	other.headless = true;
	config_load(other);
	mu_test(other.settings.volume == 0.5f);

	// a directory is in the place of the file: an error to show, and nothing is lost or left there
	const auto blocked = mu::str_format("{}/blocked", config_dir(world));
	fs::create_directories(fs::path(blocked.c_str()) / "something");
	mu_test(!config_write_file(blocked, "x").empty());
	mu_test(!fs::exists((blocked + ".tmp").c_str()));
	mu_test(fs::exists(fs::path(blocked.c_str()) / "something"));
	mu_test(config_read_file(blocked).empty());
}

TEST_SUITE(test_settings_for_phone) {
	const auto phone = [](int width, int height) {
		Settings self;
		settings_for_phone(self, {width, height});
		return self;
	};
	const auto self = phone(2556, 1179);
	mu_test(std::abs(self.rendering.resolution - 0.59f) < 0.01f);
	mu_test(self.rendering.samples == 0);
	mu_test(self.rendering.detail == 0);
	mu_test(self.ui_scale > 1);
	mu_test(self.fullscreen);
	mu_test(_parsed(settings_to_str(self)).rendering.resolution == self.rendering.resolution);

	mu_test(std::abs(phone(1334, 750).rendering.resolution - 0.93f) < 0.01f);
	mu_test(phone(750, 1334).rendering.resolution == phone(1334, 750).rendering.resolution); // the user will turn it
	mu_test(phone(4000, 3000).rendering.resolution == 0.5f);
	mu_test(phone(640, 360).rendering.resolution == 1);
	mu_test(phone(0, 0).rendering.resolution == 1);

	mu_test(Settings {}.rendering.resolution == 1);
	mu_test(_parsed("resolution 0.1").rendering.resolution == 1); // isn't one
}

TEST_SUITE(test_graphics_quality) {
	Settings self;
	settings_set_graphics(self, GraphicsQuality::LOW);
	mu_test(self.rendering.detail == 0 && self.rendering.samples == 2 && coarse_model_size(self) == COARSE_MODEL_SIZE);
	settings_set_graphics(self, GraphicsQuality::HIGH);
	mu_test(self.rendering.detail == 2 && self.rendering.samples == 4 && self.rendering.shadows && coarse_model_size(self) == 0);
	settings_set_graphics(self, GraphicsQuality::MEDIUM);
	mu_test(settings_to_str(self) == settings_to_str(Settings {})); // what a new user gets
}

TEST_SUITE(test_frame_limit) {
	World world {};
	world.settings.should_limit_fps = true;
	world.settings.fps_limit = 10;
	world.loop_timer._last_time_millis = time_now_millis();
	time_delay_millis(20);
	sys::loop_timer_update(world);
#ifdef __EMSCRIPTEN__ // the browser paces the frames, a limit near that of the screen would leave out every second one
	mu_test(world.loop_timer.ready);
#else
	mu_test(!world.loop_timer.ready);
#endif
}
