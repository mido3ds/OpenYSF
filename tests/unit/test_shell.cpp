#include "tests/test.h"
#include "tests/fixtures.h"

#include <filesystem>
#include <fstream>
#include <set>

#include "src/config.h"
#include "src/imgui.h"
#include "src/realism.h"
#include <imgui_internal.h>
#include "src/shell.h"

// The menus over a flight in tests/fixtures, without window and pictures.
struct ShellTest {
	World world {};
	std::filesystem::path config_dir;

	ShellTest() {
		config_dir = std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-shell-{}", test_unique_number()).c_str();
		SDL_setenv_unsafe("OPENYSF_CONFIG_DIR", config_dir.string().c_str(), 1);
		assets_dir_set(OPENYSF_FIXTURES_DIR);
		ImGui::CreateContext();
		ImGui::GetIO().IniFilename = nullptr;
		ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures; // nobody has to build the letters
		fixture_world_init(world);
		signal_listen(world.signals.quit);
		world.headless = true;
		world.headless_size = {1080, 720};
		sim_load(world);
	}

	~ShellTest() {
		ImGui::DestroyContext();
		std::filesystem::remove_all(config_dir);
	}

	void frame() {
		auto& io = ImGui::GetIO();
		io.DisplaySize = {(float) world.headless_size.x, (float) world.headless_size.y};
		io.DeltaTime = 1.0f / 60;
		shell_before_imgui_frame(world);
		ImGui::NewFrame();
		shell_draw(world);
		ImGui::EndFrame();
		shell_update(world);
	}

	// as control.cpp does it, returns what went wrong
	mu::Str act(const char* label, std::optional<mu::Str> value = {}) {
		auto& action = world.shell.ui.action;
		action = {.is_waiting = true, .label = label, .value = value.value_or(""), .has_value = value.has_value()};
		frame();
		return action.error;
	}

	const ShellWidget* widget(mu::StrView label) {
		for (const auto& widget : world.shell.ui.widgets) {
			if (widget.label == label) {
				return &widget;
			}
		}
		return nullptr;
	}

	void escape() {
		SDL_Event event {};
		event.type = SDL_EVENT_KEY_DOWN;
		event.key.key = SDLK_ESCAPE;
		mu_test(shell_handle_event(world, event));
		shell_update(world);
	}

	ShellScreen screen() const { return world.shell.screen; }
};

TEST_SUITE(test_shell_draws_all_screens) {
	ShellTest test;
	auto& shell = test.world.shell;
	const auto check = [&](mu::StrView where) {
		test.frame();
		test.frame();
		mu_test(!shell.ui.widgets.empty());
		std::set<mu::Str> labels;
		for (const auto& widget : shell.ui.widgets) {
			// ImGui and scripts tell them apart by that
			if (widget.kind != ShellWidgetKind::LABEL && !labels.insert(widget.label).second) {
				mu::log_error("two '{}' in {}", widget.label, where);
				mu_test(false);
			}
		}
	};
	const auto check_tabs = [&](mu::StrView where) {
		mu::Vec<mu::Str> tabs;
		for (const auto& widget : shell.ui.widgets) {
			if (widget.kind == ShellWidgetKind::TAB) {
				tabs.push_back(widget.label);
			}
		}
		for (const auto& tab : tabs) {
			mu_test(test.act(tab.c_str()).empty());
			check(mu::str_format("{} {}", where, tab));
		}
	};

	// the ones of a flight first, the others end it
	for (int i = (int) ShellScreen::COUNT - 1; i > 0; i--) {
		const auto name = shell_screen_name((ShellScreen) i);
		mu_test(shell_screen_find(name) == (ShellScreen) i);
		shell_open(test.world, (ShellScreen) i);
		mu_test(shell_is_open(shell));
		check(name);
		check_tabs(name);
	}
	mu_test(shell_screen_find("nothing") == ShellScreen::COUNT);
	mu_test(shell_screen_find("") == ShellScreen::COUNT);
}

TEST_SUITE(test_shell_widgets_by_scripts) {
	ShellTest test;
	auto& settings = test.world.settings;
	shell_open(test.world, ShellScreen::OPTIONS);
	mu_test(test.act("Sound").empty());
	mu_test(test.act("Volume", "30").empty());
	mu_test(std::abs(settings.volume - 0.3f) < 0.001f);
	mu_test(!test.act("Volume", "101").empty());
	mu_test(!test.act("Volume", "loud").empty());
	mu_test(!test.act("Volume", "nan").empty());
	mu_test(!test.act("Volume").empty());
	mu_test(std::abs(settings.volume - 0.3f) < 0.001f);

	mu_test(test.act("Graphics").empty());
	mu_test(test.act("Shadows", "false").empty());
	mu_test(!settings.rendering.shadows);
	mu_test(test.act("Shadows").empty()); // a press
	mu_test(settings.rendering.shadows);
	mu_test(!test.act("Shadows", "maybe").empty());
	mu_test(test.act("Anti-aliasing", "8x").empty());
	mu_test(settings.rendering.samples == 8);
	mu_test(!test.act("Anti-aliasing", "3x").empty());
	mu_test(test.act("Clouds", "false").empty());
#ifdef __EMSCRIPTEN__
	mu_test(test.act("Resolution", "75").empty());
	mu_test(settings.rendering.resolution == 0.75f);
#else
	mu_test(!test.act("Resolution", "75").empty());
#endif
	mu_test(!test.act("Nobody").empty());

	// Escape saves
	test.escape();
	mu_test(test.screen() == ShellScreen::PAUSE);
	const auto saved = config_read_file(config_path(test.world, "settings.cfg"));
	mu_test(saved == settings_to_str(settings));
	mu_test(saved.find("antialiasing 8") != mu::Str::npos);
}

TEST_SUITE(test_shell_from_menu_to_flight_and_back) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.frame();
	mu_test(test.screen() == ShellScreen::MAIN);
	mu_test(shell_shows_demo(world));
	mu_test(world.aircrafts.size() == 3); // that fly next to the menu
	mu_test(world.camera.mode == CameraMode::Orbit);
	test.escape();
	mu_test(test.screen() == ShellScreen::MAIN); // nowhere to go

	mu_test(test.act("Create new flight").empty());
	mu_test(test.act("Air combat").empty());
	test.escape();
	mu_test(test.screen() == ShellScreen::MODES); // Escape goes back by one screen, and by the next one to the main menu
	test.escape();
	mu_test(test.screen() == ShellScreen::MAIN);
	test.act("Create new flight");
	mu_test(test.act("Free flight").empty());
	test.frame();
	mu_test(test.screen() == ShellScreen::NEW_FLIGHT);
	mu_test(test.act("Start position", "PARKED").empty());
	mu_test(test.act("Wingmen").empty());
	mu_test(test.act("Wingman 1", "TEST_PLANE").empty());
	mu_test(test.act("Weather").empty());
	mu_test(test.act("Time", "18:30").empty());
	mu_test(test.act("Fly").empty());

	mu_test(test.screen() == ShellScreen::NONE);
	mu_test(!shell_shows_demo(world));
	mu_test(world.aircrafts.size() == 2);
	mu_test(world.camera.aircraft->start.name == "PARKED");
	mu_test(world.environment.hour == 18.5f && environment_is_night(world.environment));
	mu_test(world.settings.default_start == "PARKED" && world.settings.default_hour == 18.5f); // for the next time
	const auto id = world.camera.aircraft->id;

	// pause, and everything that leads out of it
	test.escape();
	mu_test(test.screen() == ShellScreen::PAUSE);
	mu_test(world.sim.paused);
	mu_test(test.act("Options").empty());
	mu_test(test.screen() == ShellScreen::OPTIONS);
	test.escape();
	mu_test(test.screen() == ShellScreen::PAUSE);
	mu_test(test.act("Resume").empty());
	mu_test(test.screen() == ShellScreen::NONE);
	mu_test(!world.sim.paused);
	mu_test(world.camera.aircraft->id == id);

	test.escape();
	test.escape(); // again
	mu_test(test.screen() == ShellScreen::RESULT);
	mu_test(test.act("Fly again").empty());
	mu_test(test.screen() == ShellScreen::NONE);
	mu_test(world.camera.aircraft->id != id);
	mu_test(world.aircrafts.size() == 2);

	test.escape();
	mu_test(test.act("End flight").empty());
	test.frame();
	mu_test(test.widget("Time") && !test.widget("Score")); // nobody judged it
	mu_test(test.act("Main menu").empty());
	test.frame();
	mu_test(test.screen() == ShellScreen::MAIN);
	mu_test(world.aircrafts.size() == 3);
	mu_test(world.camera.mode == CameraMode::Orbit);
	mu_test(world.shell.setup.wingmen[0].aircraft == "TEST_PLANE"); // the setup is as he left it

#ifndef __EMSCRIPTEN__
	mu_test(test.act("Exit").empty());
	mu_test(signal_handle(world.signals.quit));
#endif
}

// as the game does it for that long
static void _run(World& world, double seconds) {
	for (int i = 0; i < seconds / SIM_DT; i++) {
		world.loop_timer.delta_time = SIM_DT;
		shell_update(world);
		sim_advance(world, SIM_DT);
		sys::network_update(world);
	}
}

static void _add_base(World& world) {
	_aircraft_templates_from_lst_file(fixture_path("modes/air_modes.lst"), world.aircraft_templates);
	_ground_obj_templates_from_lst_file(fixture_path("modes/ground_modes.lst"), world.ground_obj_templates);
	_scenery_templates_from_lst_file(fixture_path("modes/scenery_modes.lst"), world.scenery_templates);
	world.scenery_templates["TEST_BASE"].is_airrace = true;
}

TEST_SUITE(test_shell_begins_game_modes) {
	ShellTest test;
	auto& world = test.world;
	_add_base(world);
	shell_begin(world);
	constexpr struct { ShellScreen screen; ModeKind kind; } MODES[] {
		{ShellScreen::ENDURANCE, ModeKind::ENDURANCE}, {ShellScreen::INTERCEPT, ModeKind::INTERCEPT},
		{ShellScreen::CLOSE_AIR_SUPPORT, ModeKind::CLOSE_AIR_SUPPORT}, {ShellScreen::AIR_RACE, ModeKind::RACE},
		{ShellScreen::GROUND_TO_AIR, ModeKind::GROUND_TO_AIR}, {ShellScreen::LANDING, ModeKind::LANDING},
	};
	for (const auto& [screen, kind] : MODES) {
		shell_open(world, screen);
		test.frame();
		mu_test(test.act("Field", "TEST_BASE").empty());
		if (kind == ModeKind::GROUND_TO_AIR) {
			mu_test(test.widget("Vehicle")->value == "TEST_FLAK"); // the only one with a gun
		} else {
			mu_test(test.act("Aircraft", "TEST_JET").empty());
		}
		if (kind == ModeKind::INTERCEPT) {
			mu_test(test.act("Enemies at once", "2").empty());
			mu_test(test.act("Fighter escort", "false").empty());
		}
		if (kind == ModeKind::LANDING) {
			mu_test(!test.widget("Wingmen") && !test.widget("Enemies at once") && !test.widget("Level of enemies"));
			_run(world, 0.1f); // the runways are those of the field that was chosen
			mu_test(test.act("Runway", "No name, heading 180, 2900 m").empty());
		}
		mu_test(test.act("Time", "18:30").empty());
		mu_test(test.act("Fly").empty());
		mu_test(test.screen() == ShellScreen::NONE && world.shell.error.empty());
		const auto& mode = world.mode;
		mu_test(mode.is_running && !mode.should_be_placed && mode.settings.kind == kind);
		mu_test(world.environment.hour == 18.5f && world.camera.mode == CameraMode::Cockpit);
		mu_test((world.camera.aircraft == nullptr) == (kind == ModeKind::GROUND_TO_AIR));
		if (kind == ModeKind::INTERCEPT) {
			mu_test(mode.settings.opponents == 2 && !mode.settings.attackers.escort && mode.settings.attackers.bombs);
			mu_test(mode.settings.wingmen == 1);
		}
		if (kind == ModeKind::LANDING) {
			mu_test(mode.settings.wingmen == 0 && world.aircrafts.size() == 1);
			mu_test(world.camera.aircraft->translation.z > 5000 && world.camera.aircraft->velocity.z < -40);
		}
		if (kind == ModeKind::RACE) {
			mu_test(mode.settings.wingmen == 0 && !test.widget("Wingmen")); // nobody could have asked for one
		}
		_run(world, 1);
		mu_test(mode.is_running);

		// once more, and then nobody judges what flies behind the menu
		test.escape();
		mu_test(test.screen() == ShellScreen::PAUSE);
		mu_test(test.act("Begin again").empty());
		mu_test(mode.is_running && test.screen() == ShellScreen::NONE);
		test.escape();
		test.escape();
		mu_test(test.screen() == ShellScreen::RESULT);
		mu_test(test.act("Go on flying").empty() && test.screen() == ShellScreen::NONE); // in a vehicle too
		test.escape();
		test.escape();
		mu_test(test.act("Main menu").empty());
		mu_test(!mode.is_running && world.vehicle.id == 0);
		_run(world, 1);
		mu_test(shell_shows_demo(world) && world.camera.aircraft != nullptr);
	}
}

TEST_SUITE(test_shell_map) {
	ShellTest test;
	auto& world = test.world;
	auto& shell = world.shell;
	const auto& map = shell.map;
	auto& io = ImGui::GetIO();
	world.scenery.start_infos.push_back({.name = "WEST", .position = {-5000, 0, 1000}});
	world.scenery.start_infos.push_back({.name = "EAST", .position = {5000, 0, -1000}});
	world.scenery.start_infos.push_back({.name = "ABOVE_EAST", .position = {5000, -900, -1000}});
	world.scenery.start_infos.push_back({.name = "ENEMY", .position = {5000, 0, -1000}, .iff = 1});
	const auto at_east = [&](float radius, mu::StrView chosen) { return map_start_at(world.scenery.start_infos, {4900, -900}, radius, chosen); };
	mu_test(at_east(200, "")->name == "EAST" && at_east(200, "WEST")->name == "EAST");
	mu_test(at_east(200, "EAST")->name == "ABOVE_EAST" && at_east(200, "ABOVE_EAST")->name == "EAST"); // one after the other, but never the enemy's
	mu_test(at_east(100, "") == nullptr);
	mu_test(map_start_at({}, {0, 0}, INFINITY, "") == nullptr);

	const auto point = [&](glm::vec2 pos) { // of the window
		const auto from_middle = (pos - map.center) / map.scale;
		return map.corner + map.seen / map.scale / 2.0f + glm::vec2{from_middle.x, -from_middle.y};
	};
	const auto drag = [&](glm::vec2 from, glm::vec2 to) {
		io.AddMousePosEvent(from.x, from.y);
		test.frame();
		io.AddMouseButtonEvent(0, true);
		test.frame();
		for (int i = 1; i <= 10; i++) {
			const auto pos = glm::mix(from, to, i / 10.0f);
			io.AddMousePosEvent(pos.x, pos.y);
			test.frame();
		}
		io.AddMouseButtonEvent(0, false);
		test.frame();
	};

	// before a flight: a click on a start chooses it
	shell_open(world, ShellScreen::MODES);
	shell_open(world, ShellScreen::NEW_FLIGHT);
	mu_test(test.act("Map").empty());
	test.frame();
	mu_test(test.screen() == ShellScreen::MAP);
	for (const auto& start : world.scenery.start_infos) { // all are to be seen
		const auto away = glm::abs(glm::vec2{start.position.x, start.position.z} - map.center);
		mu_test(away.x < map.seen.x / 2 && away.y < map.seen.y / 2);
	}
	const auto east = point({5000, -1000}), west = point({-5000, 1000});
	mu_test(east.x > west.x && east.y > west.y); // north is up
	drag(east, east);
	mu_test(shell.setup.player.start == "EAST");
	drag(east, east);
	mu_test(shell.setup.player.start == "ABOVE_EAST");
	drag(west, west + glm::vec2{2, -1}); // nobody holds it quite still
	mu_test(shell.setup.player.start == "WEST");

	// what is below the mouse goes with it, and chooses nothing
	const auto center = map.center;
	drag(east, east - glm::vec2{100, 50});
	mu_test(shell.setup.player.start == "WEST");
	mu_test(glm::distance(map.center, center + glm::vec2{100, -50} * map.scale) < 1);
	mu_test(glm::distance(point({5000, -1000}), east - glm::vec2{100, 50}) < 0.1f);

	// the wheel brings it nearer, and it stays there
	const float scale = map.scale;
	const auto below = point({5000, -1000});
	io.AddMousePosEvent(below.x, below.y);
	io.AddMouseWheelEvent(0, 1);
	test.frame(); // the mouse, then the wheel
	test.frame();
	mu_test(map.scale < scale && glm::distance(point({5000, -1000}), below) < 1); // ImGui rounds the place of the mouse
	mu_test(test.act("Zoom out").empty());
	for (int i = 0; i < 100; i++) {
		mu_test(test.act("Zoom out").empty() && std::isfinite(map.scale) && map.seen.x < 3e6f);
	}
	for (int i = 0; i < 100; i++) {
		mu_test(test.act("Zoom in").empty() && map.scale > 0);
	}

	for (int i = 0; i < 3; i++) {
		mu_test(test.act("Zoom out").empty());
	}
	test.frame();

	// the picture of the land is there after some frames, and as fine as it gets
	const auto wait = [&] {
		for (int i = 0; i < 10000 && !map.land.is_done; i++) {
			test.frame();
		}
		mu_test(map.land.is_done && map.land.pixel > 0);
	};
	wait();
	mu::Vec<uint32_t> pixels((uint32_t*) map.picture->GetPixels(), (uint32_t*) map.picture->GetPixels() + map.picture->Width * map.picture->Height);
	const auto finest = [&] { return std::count(map.squares.begin(), map.squares.end(), 4); };
	const auto known = [&] { return map.squares.size() - std::count(map.squares.begin(), map.squares.end(), 0); };

	// it keeps what it has when it moves, and has the same pixels as one that was made there
	shell.map.center += map.seen * 0.2f;
	const auto first = map.land.first;
	const float pixel = map.land.pixel;
	test.frame();
	mu_test(map.land.first != first && finest() > (long) map.squares.size() / 2);
	wait();
	const mu::Vec<uint32_t> moved((uint32_t*) map.picture->GetPixels(), (uint32_t*) map.picture->GetPixels() + pixels.size());
	shell.map.land = {};
	test.frame();
	wait();
	mu_test(map.land.pixel == pixel && std::equal(moved.begin(), moved.end(), (uint32_t*) map.picture->GetPixels()));

	// in another scale there is something everywhere at once
	mu_test(test.act("Zoom in").empty());
	test.frame();
	mu_test(map.land.pixel < pixel && known() == map.squares.size());
	mu_test(map.squares[map.squares.size() / 2 + 60] > 1);
	wait();
	mu_test(finest() == (long) map.squares.size());

	// a picture that nobody sees isn't drawn
	mu_test(shell_hides_picture(world));

	mu_test(test.act("Back").empty());
	mu_test(test.screen() == ShellScreen::NEW_FLIGHT && shell.setup.player.start == "WEST" && !shell_hides_picture(world));
	test.escape();
	mu_test(test.screen() == ShellScreen::MODES); // as if nobody had seen a map

	// another field is loaded to be seen
	_add_base(world);
	shell_open(world, ShellScreen::NEW_FLIGHT);
	shell.setup.scenery = "TEST_BASE";
	mu_test(test.act("Map").empty());
	test.frame();
	sim_load(world);
	test.frame();
	mu_test(world.scenery.scenery_template.name == "TEST_BASE" && map.seen.x > 0);
	test.frame();
	mu_test(world.camera.aircraft != nullptr); // what flies behind the menu is there again

	// in a flight it's about where the user is
	shell.request = ShellRequest::FLY;
	test.frame();
	test.frame();
	mu_test(!shell_is_open(shell) && shell.in_flight);
	world.camera.aircraft->translation = {3000, -100, 4000};
	shell_open(world, ShellScreen::PAUSE);
	mu_test(test.act("Map").empty());
	test.frame();
	mu_test(map.center == (glm::vec2{3000, 4000}) && test.widget("Start position") == nullptr);
	mu_test(test.widget("Runway to land on") != nullptr);
	world.camera.aircraft->translation.x += 100; // it isn't paused when others play too
	test.frame();
	mu_test(map.center == (glm::vec2{3100, 4000}));
	world.camera.aircraft->translation.x -= 100;
	test.frame();
	drag(point({3000, 4000}), point({3000, 4000}));
	test.escape();
	mu_test(test.screen() == ShellScreen::PAUSE && shell.in_flight);
}

TEST_SUITE(test_shell_begins_lessons) {
	ShellTest test;
	auto& world = test.world;
	_add_base(world);
	world.settings.default_scenery = "TEST_BASE";
	world.settings.default_aircraft = "TEST_PLANE";
	shell_begin(world);
	const auto before = flight_setup_default(world);
	const auto is_as_before = [&] {
		const auto& setup = world.shell.setup;
		return setup.mode == before.mode && setup.scenery == before.scenery && setup.player.aircraft == before.player.aircraft;
	};
	const char *LESSONS = "Lessons, step by step", *LABEL = "First flight";
	world.scenery_templates["HAWAII"] = world.scenery_templates["TEST_FIELD"];
	mu_test(test.act(LESSONS).empty() && test.screen() == ShellScreen::LESSONS);
	test.act(LABEL);
	mu_test(!world.shell.error.empty() && !world.mode.is_running && is_as_before()); // no runway there
	test.escape();
	mu_test(test.screen() == ShellScreen::MAIN && test.act(LESSONS).empty());

	world.scenery_templates["HAWAII"] = world.scenery_templates["TEST_BASE"];
	world.scenery_templates["HAWAII"].name = "HAWAII";
	mu_test(test.act(LABEL).empty());
	mu_test(test.screen() == ShellScreen::NONE && world.shell.error.empty());
	mu_test(world.mode.is_running && world.mode.settings.kind == ModeKind::LESSON && world.scenery.scenery_template.name == "HAWAII");
	mu_test(world.camera.mode == CameraMode::Orbit && world.wind == glm::vec3{});
	test.escape();
	mu_test(test.act("Begin again").empty());
	mu_test(world.mode.is_running && world.mode.settings.kind == ModeKind::LESSON);
	test.escape();
	test.escape();
	mu_test(test.act("Main menu").empty());
	mu_test(!world.mode.is_running && is_as_before()); // "Fly now" has nothing of it

	// the others, and each of them again
	for (const auto& [label, lesson] : {std::pair{"Landing", LessonKind::LANDING}, {"Stall and spin", LessonKind::STALL}, {"Dogfight", LessonKind::DOGFIGHT}}) {
		mu_test(test.act(LESSONS).empty() && test.act(label).empty());
		mu_test(world.shell.error.empty() && world.mode.is_running && world.mode.lesson.kind == lesson);
		mu_test((world.camera.mode == CameraMode::Cockpit) == (lesson == LessonKind::DOGFIGHT));
		world.mode.lesson = {};
		test.escape();
		mu_test(test.act("Begin again").empty());
		mu_test(world.mode.is_running && world.mode.lesson.kind == lesson && world.aircrafts.size() == (lesson == LessonKind::DOGFIGHT ? 2 : 1));
		test.escape();
		test.escape();
		mu_test(test.act("Main menu").empty() && is_as_before());
	}
}

TEST_SUITE(test_shell_air_combat_is_judged) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	shell_open(world, ShellScreen::AIR_COMBAT);
	mu_test(test.act("Enemies").empty());
	mu_test(test.act("Enemy 2", "TEST_PLANE").empty());
	mu_test(test.act("Fly").empty());
	mu_test(world.aircrafts.size() == 3 && world.mode.is_running && mode_opponents_left(world) == 2);
	pilot_command(*world.camera.aircraft, {.task = PilotTask::CIRCLE, .altitude = 2000});
	const auto player = world.camera.aircraft->id;
	_run(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
	for (int i = 1; i < 3; i++) {
		aircraft_damage(world, i, 1000, DamageCause::WEAPON, {}, player);
	}
	_run(world, 6);
	mu_test(test.screen() == ShellScreen::RESULT);
	test.frame();
	mu_test(test.widget("Result")->value == "SUCCESS, SILVER MEDAL" && test.widget("Kills")->value == "2 in the air, 0 on the ground"
		&& test.widget("Score")->value == "899, your best"
		&& test.widget("Points")->value == "500 success, 200 kills, 199 time");
	world.camera.aircraft->forces.ground = 0; // in the air he can still land
	test.frame();
	mu_test(test.widget("Points")->value == "500 success, 200 kills, 199 time, and more when you land");
	mu_test(test.act("Main menu").empty());
	shell_open(world, ShellScreen::AIR_COMBAT);
	test.frame();
	mu_test(test.widget("Your best score")->value == "899, silver medal");
}

TEST_SUITE(test_shell_saves_and_opens_flights) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	mu_test(test.act("Open flight").empty());
	mu_test(test.act("Flight", "tank.yfs").empty());
	mu_test(test.act("Open").empty());
	mu_test(test.screen() == ShellScreen::BRIEFING && !world.mission.is_running);
	mu_test(test.act("Fly").empty());
	mu_test(test.screen() == ShellScreen::NONE && world.mission.is_running && world.aircrafts.size() == 2);
	mu_test(world.camera.aircraft == &world.aircrafts[0] && world.camera.mode == CameraMode::Cockpit);
	const auto id = world.camera.aircraft->id;
	_run(world, 1);

	test.escape();
	mu_test(test.act("Save flight").empty());
	mu_test(test.act("Name", "../mine").empty());
	mu_test(test.act("Save").empty());
	mu_test(test.screen() == ShellScreen::PAUSE && world.shell.error.empty());
	mu_test(test.act("Begin again").empty());
	mu_test(world.mission.is_running && world.camera.aircraft->id != id && world.sim.time - world.mission.start_time < 0.1);

	test.escape();
	test.escape();
	test.act("Main menu");
	mu_test(!world.mission.is_running);
	test.act("Open flight");
	mu_test(test.act("Flight", "My flights/___mine.yfs").empty());
	mu_test(test.act("Open").empty() && test.act("Fly").empty()); // still a mission
	mu_test(test.screen() == ShellScreen::NONE && world.mission.is_running && world.mission.data.goals.size() == 1);

	// what is no flight says so, and the menu stays
	config_write_file(config_path(world, "flights") + "/broken.yfs", "nothing");
	test.escape();
	test.escape();
	test.act("Main menu");
	test.act("Open flight");
	test.act("Flight", "My flights/broken.yfs");
	test.act("Open");
	mu_test(test.screen() == ShellScreen::OPEN && !world.shell.error.empty());
}

// writes it to the flights of the user, and opens it from the main menu
static void _open_mission(ShellTest& test, const mu::Str& content) {
	config_write_file(config_path(test.world, "flights") + "/mine.yfs", content);
	shell_open(test.world, ShellScreen::MAIN);
	test.frame();
	mu_test(test.act("Open flight").empty() && test.act("Flight", "My flights/mine.yfs").empty() && test.act("Open").empty());
	test.frame();
	test.frame(); // the focus and the end of the scroll bar come a frame later
}

constexpr const char* MINE = "SIMTITLE \"Mine\"\nFIELDNAM TEST_FIELD 0 0 0 0 0 0 FALSE\nAIRPLANE TEST_PLANE TRUE\nSTARTPOS 0 PARKED\nIDENTIFY 0\n";

TEST_SUITE(test_shell_briefing) {
	ShellTest test;
	auto& world = test.world;
	const auto value = [&](mu::StrView label) {
		const auto* widget = test.widget(label);
		return widget ? widget->value : mu::Str("nothing");
	};
	shell_begin(world);
	test.frame();
	record_offer(world, "score mission tank", 700);
	record_offer(world, "medal mission tank", 2);
	test.act("Open flight");
	mu_test(world.shell.files.size() == 1 && world.shell.records[0] == "700, silver medal");
	test.act("Open");
	test.frame();
	test.frame(); // the focus comes a frame later
	mu_test(world.shell.briefing.data.title == "Tank Hunt" && value("Briefing") == "DESTROY THE TANK" && value("Your task") == "DESTROY TANK_1");
	mu_test(value("Aircraft") == "TEST_PLANE" && value("Weapons") == "None" && value("Fuel") == "50%, 1000 kg");
	mu_test(value("You begin at") == "TEST_FIELD, in the air at 3281 ft and 292 kt");
	mu_test(value("Time") == "Day" && value("Wind") == "None" && value("Clouds") == "None" && value("Visibility") == "4.3 miles");
	mu_test(value("Your best score") == "700, silver medal" && test.widget("Fly")->focused);
	mu_test(shell_shows_demo(world) && !world.mission.is_running);
	test.escape();
	mu_test(test.screen() == ShellScreen::OPEN && world.shell.file_name == "tank.yfs");
	test.escape();
	mu_test(test.screen() == ShellScreen::MAIN);

	// all that a file can say
	auto& airfield = world.scenery_templates["TEST_AIRFIELD"];
	airfield = {.name = "TEST_AIRFIELD", .fld = fixture_path("pilots/airfield.fld"), .stp = fixture_path("scenery/starts.stp")};
	_open_mission(test, config_read_file(fixture_path("missions/all_tokens.yfs")));
	mu_test(value("Briefing") == "for all\nin English");
	const auto task = value("Your task");
	mu_test(task.starts_with("DESTROY TANK_1\nDESTROY 3 PRIMARY TARGETS\nSHOOT DOWN ALL ENEMIES\n") && task.find("FRIEND HAS TO LAND\nLAND AND STOP") != mu::Str::npos);
	mu_test(task.ends_with("You have only one aircraft, without it the mission is lost"));
	mu_test(value("You begin at") == "TEST_AIRFIELD, PARKED, before take-off" && value("Wind") == "10 kt from 323");
	mu_test(value("Clouds") == "Overcast, 656 to 984 ft" && value("Weapons") == "SMOKE 25");
	mu_test(test.widget("Fly")->enabled && !test.widget("Your best score"));

	// without goals there may be enemies
	const mu::Str enemy = "AIRPLANE TEST_PLANE FALSE\nSTARTPOS 0 PARKED\nIDENTIFY 1\n";
	_open_mission(test, MINE);
	mu_test(value("Your task") == "Fly as long as you like, there is nothing to win" && value("Briefing") == "nothing");
	_open_mission(test, mu::Str(MINE) + "MSSNGOAL ITEXT en \"\u516B\u6238: Overcast\"\nMSSNGOAL ITEXT en \"Caf\u00E9 \u2013 5 miles\"\n");
	mu_test(value("Briefing") == "Caf\u00E9 \u2013 5 miles"); // the font has no Japanese
	_open_mission(test, MINE + enemy);
	mu_test(value("Your task") == "SHOOT DOWN ALL ENEMIES");
	test.act("Fly");
	mu_test(world.mission.is_running && world.mission.data.goals.size() == 1);

	// who can't fly it hears of it here
	for (const auto& [content, error] : std::initializer_list<std::pair<mu::Str, mu::Str>> {
		{"SIMTITLE x\nFIELDNAM NOWHERE\nAIRPLANE TEST_PLANE TRUE\n", "You don't have its field 'NOWHERE'"},
		{"SIMTITLE x\nFIELDNAM TEST_FIELD\nAIRPLANE NOTHING TRUE\n", "You don't have its aircraft 'NOTHING'"},
		{"SIMTITLE x\nFIELDNAM TEST_FIELD\nAIRPLANE TEST_PLANE FALSE\n", "This flight has no aircraft for you"},
	}) {
		_open_mission(test, content);
		mu_test(test.screen() == ShellScreen::BRIEFING && value("error") == error);
		mu_test(!test.act("Fly").empty());
		mu_test(test.screen() == ShellScreen::BRIEFING && test.widget("Back")->focused);
	}

	// a free flight of the user has nothing to read
	const mu::Str free_flight = mu::Str(MINE).substr(mu::Str(MINE).find("FIELDNAM"));
	_open_mission(test, free_flight);
	mu_test(test.screen() == ShellScreen::NONE && world.mission.is_running);
	_open_mission(test, "FIELDNAM NOWHERE\nAIRPLANE TEST_PLANE TRUE\n");
	mu_test(test.screen() == ShellScreen::OPEN && value("error") == "You don't have its field 'NOWHERE'");
}

// a long one is below the end of the panel, and keys, game controllers, fingers and a wheel get there
TEST_SUITE(test_shell_briefing_scrolls) {
	ShellTest test;
	auto& world = test.world;
	// 4x2 and 1024x64 red pixels
	const mu::Str small = "MSSNGOAL BASE64PNG 0 iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAIAAADwyuo0AAAAEElEQVR42mP4z8AARwzIHABvqgf5aN2vpwAAAABJRU5ErkJggg==\n";
	const mu::Str big = "MSSNGOAL BASE64PNG 0 iVBORw0KGgoAAAANSUhEUgAABAAAAABACAIAAAALaJKrAAABMklEQVR42u3XMQ0AAAjAsPk3DS54aFIF+9YUAADwhAQAAGAAAAAAAwAAABgAAADAAAAAAAYAAAAwAAAAgAEA"
		"AAAMAAAAYAAAAAADAAAAGAAAADAAAACAAQAAAAwAAABgAAAAAAMAAAAYAAAAwAAAAAAGAAAAMAAAAIABAAAADAAAABgAAADAAAAAAAYAAAAwAAAAgAEAAAAMAAAAYAAAAAADAAAAGAAAAMAAAAAABgAAAAwAAABgAAAAAAMAAAAYAAAAwAAAAAAGAAAA"
		"MAAAAIABAAAADAAAAGAAAAAAAwAAAAYAAAAwAAAAgAEAAAAMAAAAYAAAAAADAAAAGAAAAMAAAAAABgAAADAAAACAAQAAAAwAAAAYAAAAwAAAAAAGAAAAMAAAAIABAAAADAAAAHBgAb3SDvKp5KhzAAAAAElFTkSuQmCC\n";
	mu::Str text;
	for (int i = 0; i < 60; i++) {
		text += mu::str_format("MSSNGOAL TEXT \"line {} OF A LONG BRIEFING, WITH MORE LETTERS THAN SOME PANELS ARE WIDE FOR\"\n", i);
	}
	const auto content = []() -> ImGuiWindow* {
		for (auto* window : GImGui->Windows) {
			if (window->Active && strstr(window->Name, "content")) {
				return window;
			}
		}
		return nullptr;
	};
	shell_begin(world);
	for (const auto size : {glm::ivec2{1080, 720}, {1280, 720}, {844, 390}, {640, 480}}) {
		world.headless_size = size;
		_open_mission(test, MINE + small);
		mu_test(content() && content()->ScrollMax.y == 0); // a short one fits
		mu_test(world.shell.briefing.picture_part.x * 512 == 4 && world.shell.briefing.picture_part.y * 512 == 2);
		mu_test(((uint32_t*) world.shell.briefing.texture->GetPixels())[1] == IM_COL32(255, 0, 0, 255));

		_open_mission(test, MINE + big + text);
		mu_test(world.shell.briefing.picture_part == glm::vec2(1, 32 / 512.0f));
		for (const auto [down, up] : {std::pair{ImGuiKey_DownArrow, ImGuiKey_UpArrow}, {ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadUp}}) {
			auto& io = ImGui::GetIO();
			io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
			io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
			const auto press = [&](ImGuiKey key) {
				for (const bool is_down : {true, false}) {
					io.AddKeyEvent(key, is_down);
					test.frame();
				}
			};
			mu_test(content()->Scroll.y == 0 && content()->ScrollMax.y > 100);
			for (int i = 0; i < 60 && content()->Scroll.y < content()->ScrollMax.y; i++) {
				press(down);
			}
			mu_test(content()->Scroll.y == content()->ScrollMax.y && test.widget("Fly")->focused);
			for (int i = 0; i < 60 && content()->Scroll.y > 0; i++) {
				press(up);
			}
		}
		auto& io = ImGui::GetIO();
		const auto middle = content()->Rect().GetCenter();
		io.AddMousePosEvent(middle.x, middle.y);
		io.AddMouseWheelEvent(0, -1);
		test.frame();
		test.frame();
		mu_test(content()->Scroll.y > 0);
		const float by_wheel = content()->Scroll.y;
		io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
		io.AddMouseButtonEvent(0, true);
		test.frame();
		io.AddMousePosEvent(middle.x, middle.y - 80);
		test.frame();
		test.frame();
		io.AddMouseButtonEvent(0, false);
		test.frame();
		mu_test(std::abs(content()->Scroll.y - by_wheel - 80) < 1 && test.screen() == ShellScreen::BRIEFING);
		io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
		_open_mission(test, MINE + big + text); // another one begins at its first line
		mu_test(content()->Scroll.y == 0);
	}
	_open_mission(test, mu::Str(MINE) + "MSSNGOAL BASE64PNG 0 AAAA\n"); // that is no picture
	mu_test(world.shell.briefing.picture_is_loaded && world.shell.briefing.picture_part.x == 0);
	_open_mission(test, mu::Str(MINE) + "MSSNGOAL BASE64PNG 0 iVBORw0KGgoAAAANSUhEUgAAE4gAAAABCAAAAAAXehtUAAAAHElEQVR42u3BMQEAAADCoPVPbQo/oAAAAACAuwETiQABoJhm3QAAAABJRU5ErkJggg==\n"); // a good one, 5000 pixels wide
	mu_test(world.shell.briefing.picture_is_loaded && world.shell.briefing.picture_part.x == 0);
	test.act("Fly");
	mu_test(test.screen() == ShellScreen::NONE);
}

TEST_SUITE(test_shell_shows_the_replay) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.act("Fly now");
	_run(world, 5);
	const double time = world.sim.time;
	test.escape();
	test.escape();
	mu_test(test.act("Replay").empty());
	mu_test(world.replay.is_on && test.screen() == ShellScreen::NONE && !world.sim.paused);
	_run(world, 1);
	mu_test(world.sim.time < time - 3);
	test.escape(); // leads back to where it began
	mu_test(!world.replay.is_on && test.screen() == ShellScreen::RESULT && std::abs(world.sim.time - time) < 0.1);
	mu_test(test.act("Go on flying").empty());
	_run(world, 1);
	mu_test(world.sim.time > time + 0.5); // no pause is left
}

// what went wrong is there until the user does something else
TEST_SUITE(test_shell_errors_stay) {
	ShellTest test;
	auto& world = test.world;
	_add_base(world);
	const auto shows_error = [&] {
		for (int i = 0; i < 30; i++) {
			test.frame();
		}
		return test.widget("error") != nullptr;
	};
	shell_begin(world);
	config_write_file(config_path(world, "flights") + "/broken.yfs", "nothing");
	test.act("Open flight");
	mu_test(!shows_error());
	test.act("Flight", "My flights/broken.yfs");
	test.act("Open");
	mu_test(shows_error() && test.widget("error")->value == "This file is no flight");
	test.escape();
	mu_test(!shows_error());

	// a field where nobody can play that
	world.scenery_templates["TEST_SEA"] = {.name = "TEST_SEA", .fld = fixture_path("scenery/hills.fld"), .stp = fixture_path("modes/base.stp")};
	test.act("Create new flight");
	test.act("Intercept mission");
	test.frame();
	mu_test(test.act("Field", "TEST_SEA").empty());
	test.act("Fly");
	mu_test(test.screen() == ShellScreen::INTERCEPT && shows_error() && !world.mode.is_running);
	mu_test(shell_shows_demo(world) && world.camera.aircraft);
	mu_test(test.act("Field", "TEST_BASE").empty() && test.act("Aircraft", "TEST_JET").empty());
	test.act("Fly");
	mu_test(test.screen() == ShellScreen::NONE && world.mode.is_running);

	// waves of enemies are in no file, and the button says so before anybody writes a name
	test.escape();
	mu_test(!shows_error() && !test.widget("Save flight")->enabled);
	mu_test(!test.act("Save flight").empty() && test.screen() == ShellScreen::PAUSE);

	// the options can't be saved
	test.act("Options");
	test.frame();
	std::filesystem::remove_all(test.config_dir);
	std::ofstream(test.config_dir) << "a file in the place of the directory";
	test.escape();
	mu_test(test.screen() == ShellScreen::PAUSE && shows_error());
	std::filesystem::remove(test.config_dir);
}

TEST_SUITE(test_shell_drives_a_vehicle) {
	ShellTest test;
	auto& world = test.world;
	_add_base(world);
	shell_begin(world);
	test.act("Create new flight");
	test.act("Free flight");
	test.frame();
	mu_test(test.act("Field", "TEST_BASE").empty());
	mu_test(test.act("Drive a vehicle", "TEST_FUEL_TRUCK").empty()); // without any weapon
	test.act("Fly");
	const int index = vehicle_index(world);
	mu_test(test.screen() == ShellScreen::NONE && index != -1 && world.camera.aircraft == nullptr && !world.mode.is_running);
	mu_test(world.ground_objs[index].ground_obj_template.short_name == "TEST_FUEL_TRUCK" && world.vehicle.drives);
	_run(world, 1);
	test.escape();
	test.escape();
	mu_test(test.act("Fly again").empty() && vehicle_index(world) != -1);
	test.escape();
	test.escape();
	test.act("Main menu");
	test.act("Create new flight");
	test.act("Free flight");
	test.frame();
	mu_test(test.act("Drive a vehicle", "No, fly").empty());
	test.act("Fly");
	mu_test(vehicle_index(world) == -1 && world.camera.aircraft != nullptr);
}

// nothing of the result is below the end of its panel, whatever the reason
TEST_SUITE(test_shell_result_fits) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.act("Fly now");
	world.flight_result = {.outcome = FlightOutcome::FAILURE, .reason = "THE BASE STANDS, BUT YOU STOPPED NOBODY AND THEN SOME MORE WORDS", .time = 65,
		.record = "score intercept TEST_FIELD"};
	record_offer(world, world.flight_result.record, 700);
	aircraft_damage(world, 0, 1e6f, DamageCause::GROUND, {});
	test.escape();
	test.escape();
	mu_test(test.screen() == ShellScreen::RESULT);
	test.act("Replay");
	world.shell.error = "There is no recording of this flight";
	world.landing.text = "far too hard, 1234 ft/min, 3 bounces, not on a runway";
	for (const bool success : {false, true}) {
		if (success) { // the longest that one can have together
			auto& result = world.flight_result;
			result.outcome = FlightOutcome::SUCCESS;
			result.reason = "THE BASE IS SAFE, ALL ATTACKERS ARE GONE";
			world.landing.text = "very soft, 100 ft/min, 1 bounce, not on a runway";
			result.kills = {15, 2};
			result.points = {.success = 500, .time = 120, .landing = 150, .undamaged = 100};
			result.medal = Medal::SILVER;
		}
		for (const auto size : {glm::ivec2{1080, 720}, {800, 600}, {1920, 1080}, {640, 480}}) {
			world.headless_size = size;
			for (int i = 0; i < 3; i++) {
				test.frame();
			}
			mu_test(test.widget("Score")->value == "0, your best 700" && test.widget("Landing") && success == (test.widget("Points") != nullptr));
			mu_test(test.widget("Reason") && !test.widget("Save flight")->enabled); // of a wreck
			for (const auto* window : GImGui->Windows) {
				mu_test(!window->Active || window->ScrollMax.y == 0);
			}
		}
	}
}

// that nobody listens to
static int _free_port() {
	NetSocket socket;
	mu_test(net_socket_open(socket, {NET_IP_LOOPBACK, 0}).empty());
	const int port = net_socket_port(socket);
	net_socket_close(socket);
	return port;
}

TEST_SUITE(test_shell_network) {
	TEST_NEEDS_SOCKETS();
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.act("Network play");
	test.frame();
	mu_test(test.widget("Your name") != nullptr && !world.shell.network.user_name.empty());
	mu_test(test.act("Your name", "Anna").empty());
	world.shell.network.port = _free_port();
	mu_test(test.act("Team", "4").empty());
	mu_test(test.act("Start position", "PARKED").empty());
	mu_test(test.act("Host").empty());
	mu_test(test.screen() == ShellScreen::NONE && net_is_server(world.network));
	mu_test(world.camera.aircraft->iff == 3 && world.camera.aircraft->start.name == "PARKED");
	mu_test(world.network.options.bind == "127.0.0.1" && world.network.options.name == "Anna"); // nobody else unless he says so

	// the others don't wait
	test.escape();
	mu_test(test.screen() == ShellScreen::PAUSE && !world.sim.paused);
	mu_test(test.act("Players").empty());
	test.frame();
	mu_test(test.widget("Anna") != nullptr && test.widget("Host") == nullptr);
	mu_test(test.act("Nobody else can join", "true").empty());
	mu_test(world.network.server.is_locked);
	test.escape();
	test.act("End flight");
	test.act("Replay");
	mu_test(!world.replay.is_on && !world.shell.error.empty());
	test.act("Main menu");
	mu_test(world.network.role == NetRole::NONE);

	// a mission for all
	test.act("Open flight");
	test.act("Flight", "tank.yfs");
	test.act("Open");
	test.act("Fly");
	test.escape();
	test.act("Players");
	world.shell.network.port = _free_port();
	mu_test(test.act("Host").empty());
	mu_test(net_is_server(world.network) && world.mission.is_running);
	net_leave(world);
}

TEST_SUITE(test_rules_of_a_server_are_not_saved) {
	ShellTest test;
	auto& world = test.world;
	auto& settings = world.settings;
	settings.can_land_anywhere = false;
	settings.traffic = true;
	settings.hud.radar_altitude_min = 100;
	auto& network = world.network;
	network.client.environment = net_environment_of(world);
	network.client.traffic = settings.traffic;
	network.role = NetRole::CLIENT;
	settings.can_land_anywhere = true; // what the server wants
	settings.traffic = false;
	settings.hud.radar_altitude_min = 0;
	settings.volume = 0.25f; // what the user wants
	shell_open(world, ShellScreen::OPTIONS);
	test.act("Game");
	test.frame();
	mu_test(!test.widget("Land anywhere")->enabled);
	test.escape();
	const auto saved = config_read_file(config_path(world, "settings.cfg"));
	mu_test(saved.find("land_anywhere false") != mu::Str::npos && saved.find("traffic true") != mu::Str::npos);
	mu_test(saved.find("radar_altitude_min 100") != mu::Str::npos && saved.find("volume 0.25") != mu::Str::npos);
	mu_test(settings.can_land_anywhere && !settings.traffic);
	network.role = NetRole::NONE;
}

TEST_SUITE(test_shell_realistic_flight) {
	ShellTest test;
	auto& world = test.world;
	const auto shows_note = [&] {
		const auto* note = test.widget("note");
		return note && note->value.find("next flight") != mu::Str::npos;
	};
	shell_open(world, ShellScreen::OPTIONS);
	test.act("Game");
	test.frame();
	mu_test(test.widget("Realistic flight")->enabled && test.widget("Realistic flight")->value == "false" && !shows_note());
	mu_test(test.act("Realistic flight", "true").empty());
	mu_test(world.settings.realistic_flight && !world.is_realistic); // not in this flight
	test.frame();
	mu_test(test.widget("Realistic flight")->value == "true" && shows_note());

	// a client sees what the server has, and keeps what he wants himself
	world.network.client.environment = net_environment_of(world);
	world.network.role = NetRole::CLIENT;
	test.frame();
	mu_test(!test.widget("Realistic flight")->enabled && test.widget("Realistic flight")->value == "false" && !shows_note());
	mu_test(!test.act("Realistic flight", "true").empty() && world.settings.realistic_flight && !world.is_realistic);
	test.escape();
	mu_test(config_read_file(config_path(world, "settings.cfg")).find("realistic_flight true") != mu::Str::npos);
	world.network.role = NetRole::NONE;
}

// the page "Loading" takes its numbers from the aircraft beside the menu, so that one flies as the next flight will
TEST_SUITE(test_shell_menu_follows_realistic_flight) {
	realism_dir_set(fixture_path("realism"));
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.frame();
	for (const bool wanted : {true, false}) {
		shell_open(world, ShellScreen::OPTIONS);
		test.act("Game");
		mu_test(test.act("Realistic flight", wanted ? "true" : "false").empty());
		test.escape();
		mu_test(test.screen() == ShellScreen::MAIN);
		test.act("Create new flight");
		test.act("Free flight");
		test.frame();
		mu_test(world.is_realistic == wanted && world.camera.aircraft->is_realistic == wanted);
		mu_test(world.camera.aircraft->mass.clean == (wanted ? 12000 : 10000));
		const auto id = world.camera.aircraft->id;
		test.frame();
		mu_test(world.camera.aircraft->id == id); // once is enough
		test.escape();
		test.escape();
	}
}

TEST_SUITE(test_shell_result_opens_by_itself) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.act("Fly now");
	mu_test(test.screen() == ShellScreen::NONE);
	const auto run = [&](float seconds) { _run(world, seconds); };
	run(6);
	mu_test(test.screen() == ShellScreen::NONE);
	world.flight_result = {.outcome = FlightOutcome::SUCCESS, .reason = "ALL GOALS", .score = 300, .kills = {.aircraft = 2, .ground_objs = 1}, .time = 65};
	run(2);
	mu_test(test.screen() == ShellScreen::NONE); // a moment to see it
	run(4);
	mu_test(test.screen() == ShellScreen::RESULT);
	test.frame();
	mu_test(test.widget("Result")->value == "SUCCESS");
	mu_test(test.widget("Reason")->value == "ALL GOALS");
	mu_test(test.widget("Time")->value == "1:05");
	mu_test(test.widget("Kills")->value == "2 in the air, 1 on the ground");
	mu_test(test.widget("Score")->value == "300");

	mu_test(test.act("Go on flying").empty());
	run(10);
	mu_test(test.screen() == ShellScreen::NONE); // once is enough
}

TEST_SUITE(test_shell_supply) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	world.shell.setup.player.start = "PARKED";
	test.act("Fly now");
	sim_advance(world, 1);
	auto& player = *world.camera.aircraft;
	player.mass.fuel = 10;
	world.events.supply = true;
	shell_update(world);
	mu_test(test.screen() == ShellScreen::NONE); // nobody is there who has some
	auto truck = world.ground_obj_templates["TEST_TANK"];
	truck.dat = fixture_path("modes/fuel_truck.dat");
	world.ground_objs.push_back(ground_obj_new(truck, transformation_matrix(player.translation, {})));
	world.ground_objs.back().spawn.iff = player.iff;
	sim_load(world);
	world.events.supply = true;
	shell_update(world);
	mu_test(test.screen() == ShellScreen::SUPPLY);
	mu_test(world.sim.paused);
	mu_test(test.act("Fuel", "50").empty());
	mu_test(player.mass.fuel == 10); // not before OK
	test.act("OK");
	mu_test(test.screen() == ShellScreen::NONE);
	mu_test(!world.sim.paused);
	mu_test(player.mass.fuel == 1000);

	player.velocity = {0, 0, 50};
	world.events.supply = true;
	shell_update(world);
	mu_test(test.screen() == ShellScreen::NONE); // it has to stand still
	mu_test(!world.events.supply);
}

TEST_SUITE(test_quick_menu) {
	ShellTest test;
	auto& world = test.world;
	const auto before = settings_to_str(world.settings);
	const auto press = [&](int digit) {
		mu_test(menu_takes_digit(world, digit));
		world.events.menu_digit = digit;
		shell_update(world);
		mu_test(!world.events.menu_digit);
	};
	world.events.quick_menu = true;
	shell_update(world);
	mu_test(menu_shown(world).title == "QUICK CONFIG");
	press(1);
	mu_test(world.settings.rendering.samples == 2);
	const bool simple = world.settings.hud.simple;
	press(8);
	mu_test(world.settings.hud.simple != simple);
	press(0);
	mu_test(menu_shown(world).rows.empty());

	// one key more closes it, and another menu closes it too
	for (int i = 0; i < 2; i++) {
		world.events.quick_menu = true;
		shell_update(world);
		mu_test(menu_shown(world).rows.empty() == (i == 1));
	}

	quick_settings_end(world); // with the flight
	mu_test(settings_to_str(world.settings) == before);
}

TEST_SUITE(test_control_labels) {
	std::set<mu::StrView> labels;
	for (const auto& function : button_functions()) {
		const char* label = control_function_label(function.name, false);
		if (label == nullptr) {
			mu::log_error("no label for '{}'", function.name);
		}
		mu_test(label && labels.insert(label).second);
	}
	labels.clear();
	for (const auto& function : axis_functions()) {
		const char* label = control_function_label(function.name, true);
		mu_test(label && labels.insert(label).second);
	}
	mu_test(control_function_label("NOTHING", false) == nullptr);
}

TEST_SUITE(test_shell_assigns_keys) {
	ShellTest test;
	auto& world = test.world;
	world.input.assignment = control_assignment_default();
	const auto key = [&](SDL_Keycode code) {
		SDL_Event event {};
		event.type = SDL_EVENT_KEY_DOWN;
		event.key.key = code;
		return shell_capture_event(world, event);
	};
	const auto function_of = [](const ControlAssignment& assignment, int device, int code) {
		mu::Str names;
		for (const auto& button : assignment.buttons) {
			if (button.device == device && button.code == code) {
				names += button.function->name;
			}
		}
		return names;
	};
	const auto& editing = world.shell.assignment;

	shell_open(world, ShellScreen::CONTROLS);
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_G) == "LANDINGGEAR");
	mu_test(!key(SDLK_G)); // nobody asked for one
	mu_test(test.act("Devices").empty());
	mu_test(test.act("Flaps").empty());
	mu_test(key(SDLK_G));
	mu_test(!key(SDLK_H)); // that was all
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_G) == "FLAP");
	mu_test(function_of(world.input.assignment, INPUT_KEYBOARD, SDLK_G) == "LANDINGGEAR"); // not before Save

	mu_test(test.act("Landing gear").empty());
	mu_test(key(SDLK_ESCAPE)); // changed his mind
	mu_test(test.screen() == ShellScreen::CONTROLS);
	mu_test(!key(SDLK_H));

	mu_test(test.act("Landing gear").empty());
	SDL_Event wheel {};
	wheel.type = SDL_EVENT_MOUSE_WHEEL;
	wheel.wheel.y = 1;
	mu_test(shell_capture_event(world, wheel));
	mu_test(function_of(editing, INPUT_WHEEL, 1) == "LANDINGGEAR");
	mu_test(test.act("Clear Landing gear").empty());
	mu_test(function_of(editing, INPUT_WHEEL, 1).empty());

	mu_test(test.act("Landing gear").empty());
	mu_test(key(SDLK_LSHIFT)); // the file knows only SHIFT, so both are the same
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_RSHIFT) == "LANDINGGEAR");

	mu_test(test.act("Save").empty());
	mu_test(test.screen() == ShellScreen::PAUSE);
	mu_test(function_of(world.input.assignment, INPUT_KEYBOARD, SDLK_G) == "FLAP");
	const auto path = config_path(world, "ctlassign.cfg");
	const auto saved = control_assignment_from_str(config_read_file(path), "test");
	mu_test(function_of(saved, INPUT_KEYBOARD, SDLK_G) == "FLAP");
	mu_test(function_of(saved, INPUT_KEYBOARD, SDLK_LSHIFT) == "LANDINGGEAR");

	// default, and Cancel leaves everything as it was
	shell_open(world, ShellScreen::CONTROLS);
	mu_test(test.act("Joysticks").empty());
	mu_test(test.act("Rudder dead zone", "20").empty());
	mu_test(std::abs(editing.dead_zone_rudder - 0.2f) < 0.001f);
	mu_test(test.act("Default keys and buttons").empty());
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_G) == "LANDINGGEAR");
	mu_test(test.act("Cancel").empty());
	mu_test(function_of(world.input.assignment, INPUT_KEYBOARD, SDLK_G) == "FLAP");
}

TEST_SUITE(test_shell_size_of_letters) {
	ShellTest test;
	auto& world = test.world;
	auto& ui = world.shell.ui;
	shell_open(world, ShellScreen::MAIN);
	test.frame();
	mu_test(ui.scale == 1);
	mu_test(ui.font != ImGui::GetIO().Fonts->Fonts[0]); // that of the debug windows is another one
	world.headless_size = {2160, 1440};
	test.frame();
	mu_test(ui.scale == 2);
	world.settings.ui_scale = 0.5f; // the user wants them small
	test.frame();
	mu_test(ui.scale == 1);

	world.settings.ui_scale = 1;
	for (const glm::ivec2 size : {glm::ivec2{1, 1}, {100, 2000}, {8000, 100}, {16000, 12000}, {0, 0}}) {
		world.headless_size = size;
		test.frame();
		mu_test(ui.scale >= 0.5f && ui.scale <= 8);
	}
}

// a row has its label on the left, and what the player changes never covers it
TEST_SUITE(test_shell_labels_and_titles_fit) {
	ShellTest test;
	auto& ui = test.world.shell.ui;
	shell_open(test.world, ShellScreen::MAIN);
	for (const float scale : {0.5f, 1.0f, 2.0f}) {
		test.world.settings.ui_scale = scale;
		test.frame();
		ImGui::NewFrame();
		ui_panel_begin(ui, "test", "A title that is too long for any panel", {0, 0}, {0.4f, 1}, false);
		mu_test(ImGui::GetCurrentWindow()->ParentWindow->DC.CursorMaxPos.x <= 0.4f * test.world.headless_size.x);
		bool on = false;
		float value = 1;
		for (const char* label : {"Short", "A label of an option that needs more"}) {
			const float left = ImGui::GetCursorScreenPos().x;
			ui_toggle(ui, label, on);
			mu_test(ImGui::GetItemRectMin().x > left + ImGui::CalcTextSize(label).x);
			ui_number(ui, label, value, 0, 2, "%.0f");
			mu_test(ImGui::GetItemRectMin().x > left + ImGui::CalcTextSize(label).x);
		}
		ui_panel_end(ui, false);
		ImGui::EndFrame();
	}
}

TEST_SUITE(test_shell_search) {
	mu_test(ui_matches("F-15C_EAGLE", ""));
	mu_test(ui_matches("F-15C_EAGLE", "eagle"));
	mu_test(ui_matches("F-15C_EAGLE", "eag 15"));
	mu_test(ui_matches("F-15C_EAGLE", "  f-15  "));
	mu_test(!ui_matches("F-15C_EAGLE", "eagle 16"));
	mu_test(!ui_matches("", "a"));
}

// what a finger does to the menus, which has no wheel
TEST_SUITE(test_shell_scrolls_by_finger) {
	ShellTest test;
	test.world.headless_size = {852, 393};
	test.world.settings.ui_scale = 3; // the menu of a page is shorter, and has to scroll too
	auto& io = ImGui::GetIO();
	const auto content = [] {
		for (auto* window : ImGui::GetCurrentContext()->Windows) {
			if (window->WasActive && mu::StrView(window->Name).find("/content_") != mu::StrView::npos) {
				return window;
			}
		}
		return (ImGuiWindow*) nullptr;
	};
	const auto drag = [&](ImVec2 from, ImVec2 to) {
		io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
		io.AddMousePosEvent(from.x, from.y);
		test.frame();
		io.AddMouseButtonEvent(0, true);
		test.frame();
		for (int i = 1; i <= 10; i++) {
			io.AddMousePosEvent(from.x + (to.x - from.x) * i / 10, from.y + (to.y - from.y) * i / 10);
			test.frame();
		}
		io.AddMouseButtonEvent(0, false);
		test.frame();
		test.frame();
	};

	shell_open(test.world, ShellScreen::MAIN);
	test.frame();
	test.frame();
	const auto* list = content();
	mu_test(list != nullptr && list->ScrollMax.y > 100); // not all buttons have room
	const ImVec2 middle {list->Pos.x + list->Size.x / 3, list->Pos.y + list->Size.y - 20};

	drag(middle, {middle.x, middle.y - 100});
	mu_test(std::abs(content()->Scroll.y - 100) < 1);
	mu_test(test.screen() == ShellScreen::MAIN); // what was below the finger isn't pressed

	drag(middle, {middle.x, middle.y + 60});
	mu_test(std::abs(content()->Scroll.y - 40) < 1);
	mu_test(test.screen() == ShellScreen::MAIN);

	drag(middle, {middle.x + 2, middle.y - 1}); // nobody holds it quite still
	mu_test(test.screen() != ShellScreen::MAIN);

	// a slider goes with the finger, and nothing scrolls
	auto& ui = test.world.shell.ui;
	float value = 0, scroll = 0;
	ImVec2 slider;
	const auto frame = [&] {
		ImGui::NewFrame();
		ui_begin(ui);
		ui_panel_begin(ui, "sliders", "Sliders", {0, 0}, {1, 1}, false);
		ui_number(ui, "Slider", value, 0, 100, "%.0f");
		slider = ImGui::GetItemRectMin();
		for (int i = 0; i < 30; i++) {
			ui_button(ui, mu::str_tmpf("Button {}", i));
		}
		scroll = ImGui::GetScrollY();
		ui_panel_end(ui, false);
		ui_end(ui);
		ImGui::EndFrame();
	};
	frame();
	frame();
	io.AddMousePosEvent(slider.x + 10, slider.y + 5);
	frame();
	io.AddMouseButtonEvent(0, true);
	frame();
	io.AddMousePosEvent(slider.x + 60, slider.y - 80);
	frame();
	const float first = value;
	io.AddMousePosEvent(slider.x + 200, slider.y - 80);
	frame();
	mu_test(value > first && first > 0);
	mu_test(scroll == 0);
	io.AddMouseButtonEvent(0, false);
	frame();
}
