#include "tests/test.h"
#include "tests/fixtures.h"

#include <filesystem>
#include <set>

#include "src/config.h"
#include "src/imgui.h"
#include "src/shell.h"

// The menus over a flight in tests/fixtures, without window and pictures.
struct ShellTest {
	World world {};
	std::filesystem::path config_dir;

	ShellTest() {
		config_dir = std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-shell-{}", SDL_GetPerformanceCounter()).c_str();
		SDL_setenv("OPENYSF_CONFIG_DIR", config_dir.string().c_str(), 1);
		assets_dir_set(OPENYSF_FIXTURES_DIR);
		ImGui::CreateContext();
		ImGui::GetIO().IniFilename = nullptr;
		ImGui::GetIO().KeyMap[ImGuiKey_Space] = SDL_SCANCODE_SPACE; // ImGui wants to know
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
		if (!io.Fonts->IsBuilt()) {
			io.Fonts->Build();
		}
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
		event.type = SDL_KEYDOWN;
		event.key.keysym.sym = SDLK_ESCAPE;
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
	mu_test(!test.act("Solid clouds", "false").empty()); // can't be used without clouds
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
	test.frame();
	mu_test(test.screen() == ShellScreen::NEW_FLIGHT);
	mu_test(test.act("Start position", "PARKED").empty());
	mu_test(test.act("Wingmen").empty());
	mu_test(test.act("Wingman 1", "TEST_PLANE").empty());
	mu_test(test.act("Weather").empty());
	mu_test(test.act("Time", "Night").empty());
	mu_test(test.act("Fly").empty());

	mu_test(test.screen() == ShellScreen::NONE);
	mu_test(!shell_shows_demo(world));
	mu_test(world.aircrafts.size() == 2);
	mu_test(world.camera.aircraft->start.name == "PARKED");
	mu_test(world.environment.night);
	mu_test(world.settings.default_start == "PARKED" && world.settings.default_night); // for the next time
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

	mu_test(test.act("Exit").empty());
	mu_test(signal_handle(world.signals.quit));
}

TEST_SUITE(test_shell_without_other_lanes) {
	// what isn't there says so, and the menu stays
	ShellTest test;
	shell_begin(test.world);
	auto& world = test.world;
	world.scenery_templates["TEST_RACE"] = world.scenery_templates["TEST_FIELD"];
	world.scenery_templates["TEST_RACE"].name = "TEST_RACE";
	world.scenery_templates["TEST_RACE"].is_airrace = true;
	for (const auto screen : {ShellScreen::ENDURANCE, ShellScreen::INTERCEPT, ShellScreen::CLOSE_AIR_SUPPORT, ShellScreen::AIR_RACE, ShellScreen::GROUND_TO_AIR}) {
		shell_open(world, screen);
		test.frame();
		mu_test(test.widget("Field")->value == (screen == ShellScreen::AIR_RACE ? "TEST_RACE" : "TEST_FIELD"));
		test.act("Fly");
		mu_test(test.screen() == ShellScreen::NONE || !world.shell.error.empty());
	}
	for (const char* button : {"Join", "Host"}) {
		shell_open(world, ShellScreen::MAIN);
		shell_open(world, ShellScreen::NETWORK);
		test.act("Address of the server", "127.0.0.1");
		test.act(button);
		mu_test(test.screen() == ShellScreen::NONE || !world.shell.error.empty() || world.shell.is_joining);
	}
	test.frame();
	mu_test(test.screen() == ShellScreen::NONE || shell_shows_demo(world));
}

TEST_SUITE(test_shell_result_opens_by_itself) {
	ShellTest test;
	auto& world = test.world;
	shell_begin(world);
	test.act("Fly now");
	mu_test(test.screen() == ShellScreen::NONE);
	const auto run = [&](float seconds) {
		for (int i = 0; i < seconds * 60; i++) {
			shell_update(world);
			sim_advance(world, SIM_DT);
		}
	};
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
	mu_test(test.widget("Air kills")->value == "2");
	mu_test(test.widget("Ground kills")->value == "1");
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
	mu_test(world.settings.rendering.samples == 0);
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
		event.type = SDL_KEYDOWN;
		event.key.keysym.sym = code;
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
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_g) == "LANDINGGEAR");
	mu_test(!key(SDLK_g)); // nobody asked for one
	mu_test(test.act("Devices").empty());
	mu_test(test.act("Flaps").empty());
	mu_test(key(SDLK_g));
	mu_test(!key(SDLK_h)); // that was all
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_g) == "FLAP");
	mu_test(function_of(world.input.assignment, INPUT_KEYBOARD, SDLK_g) == "LANDINGGEAR"); // not before Save

	mu_test(test.act("Landing gear").empty());
	mu_test(key(SDLK_ESCAPE)); // changed his mind
	mu_test(test.screen() == ShellScreen::CONTROLS);
	mu_test(!key(SDLK_h));

	mu_test(test.act("Landing gear").empty());
	SDL_Event wheel {};
	wheel.type = SDL_MOUSEWHEEL;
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
	mu_test(function_of(world.input.assignment, INPUT_KEYBOARD, SDLK_g) == "FLAP");
	const auto path = config_path(world, "ctlassign.cfg");
	const auto saved = control_assignment_from_str(config_read_file(path), "test");
	mu_test(function_of(saved, INPUT_KEYBOARD, SDLK_g) == "FLAP");
	mu_test(function_of(saved, INPUT_KEYBOARD, SDLK_LSHIFT) == "LANDINGGEAR");

	// default, and Cancel leaves everything as it was
	shell_open(world, ShellScreen::CONTROLS);
	mu_test(test.act("Joysticks").empty());
	mu_test(test.act("Dead zone of the rudder", "20").empty());
	mu_test(std::abs(editing.dead_zone_rudder - 0.2f) < 0.001f);
	mu_test(test.act("Default keys and buttons").empty());
	mu_test(function_of(editing, INPUT_KEYBOARD, SDLK_g) == "LANDINGGEAR");
	mu_test(test.act("Cancel").empty());
	mu_test(function_of(world.input.assignment, INPUT_KEYBOARD, SDLK_g) == "FLAP");
}

TEST_SUITE(test_shell_size_of_letters) {
	ShellTest test;
	auto& world = test.world;
	auto& ui = world.shell.ui;
	shell_open(world, ShellScreen::MAIN);
	test.frame();
	const float usual = ui.font->FontSize;
	mu_test(ui.scale == 1);
	mu_test(ImGui::GetIO().Fonts->Fonts[0]->FontSize < usual); // that of the debug windows stays as it was

	// letters are made for the picture that they are on, not stretched
	world.headless_size = {2160, 1440};
	test.frame();
	mu_test(ui.scale == 2);
	mu_test(ui.font->FontSize == 2 * usual);
	world.settings.ui_scale = 0.5f; // the user wants them small
	test.frame();
	mu_test(ui.font->FontSize == usual);

	world.settings.ui_scale = 1;
	for (const glm::ivec2 size : {glm::ivec2{1, 1}, {100, 2000}, {8000, 100}, {16000, 12000}, {0, 0}}) {
		world.headless_size = size;
		test.frame();
		mu_test(ui.scale >= 0.5f && ui.scale <= 8);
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
