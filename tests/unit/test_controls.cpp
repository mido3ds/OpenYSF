#include "src/aircraft.h"
#include "src/imgui.h"
#include <backends/imgui_impl_sdl3.h>
#include "tests/fixtures.h"
#include "tests/test.h"

TEST_SUITE(test_controls_devices_travel) {
	AircraftControls controls {};
	mu_test(controls.gear.actual == 1); // parked aircraft stand on their gear

	controls.gear.command = 0;
	controls.flap.command = 0.4f;
	controls.bomb_bay.command = 7; // out of range commands stop at the end of travel
	aircraft_controls_advance(controls, 0.5f);
	mu_test(controls.gear.actual < 1 && controls.gear.actual > 0);
	mu_test(controls.flap.actual > 0 && controls.flap.actual < 0.4f);
	mu_test(controls.spoiler.actual == 0);

	// arrives and stays, whatever the size of dt
	aircraft_controls_advance(controls, 1000);
	aircraft_controls_advance(controls, 0.5f);
	mu_test(controls.gear.actual == 0);
	mu_test(controls.flap.actual == 0.4f);
	mu_test(controls.bomb_bay.actual == 1);

	controls.gear.command = 1;
	aircraft_controls_advance(controls, 1000);
	mu_test(controls.gear.actual == 1);
}

// what buttons on the picture do, no key or joystick has to have the function
TEST_SUITE(test_functions_without_a_key) {
	World world {};
	mu_test(SDL_Init(SDL_INIT_EVENTS));
	ImGui::CreateContext();
	fixture_world_init(world);
	world.headless = true;
	world.input.assignment = {};
	auto& events = world.events;
	const auto& fire = *button_function_find("FIREWEAPON");
	const auto& gear = *button_function_find("LANDINGGEAR");
	const auto& aileron = *axis_function_find("AILERON");
	const auto& throttle = *axis_function_find("THROTTLE");
	const auto next = [&] {
		events_clear_once(events);
		sys::events_collect(world);
	};

	input_function_press(world, fire, true);
	for (int i = 0; i < 3; i++) {
		next();
		mu_test(events.fire_weapon); // as long as somebody holds it
	}
	input_function_press(world, fire, false);
	next();
	mu_test(!events.fire_weapon);

	input_function_press(world, fire, true); // between two frames
	input_function_press(world, fire, false);
	next();
	mu_test(events.fire_weapon);
	next();
	mu_test(!events.fire_weapon);

	input_function_press(world, gear, true);
	mu_test(events.landing_gear_toggle);
	next();
	mu_test(!events.landing_gear_toggle); // once, however long it's held

	input_function_axis(world, aileron, 0.5f);
	next();
	mu_test(events.aileron_axis == 0.5f);
	next();
	mu_test(events.aileron_axis == 0.5f);
	input_function_axis(world, aileron, 0);
	next();
	mu_test(!events.aileron_axis); // then keys have the stick

	input_function_axis(world, throttle, -1); // front
	mu_test(events.throttle_lever == 1.0f);
	next();
	mu_test(!events.throttle_lever); // it only says that it moved

	// a menu opens
	input_function_press(world, fire, true);
	input_function_axis(world, aileron, -1);
	input_release_all(world);
	next();
	mu_test(!events.fire_weapon && !events.aileron_axis);

	ImGui::DestroyContext();
}

// Browsers make a mouse out of each finger. It's for the menus, and must not fly.
TEST_SUITE(test_finger_is_not_the_stick) {
	World world {};
	mu_test(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen,dummy") && SDL_Init(SDL_INIT_VIDEO)); // ImGui asks for its name
	ImGui::CreateContext();
	fixture_world_init(world);
	world.headless = true;
	world.input.assignment = control_assignment_default();
	mu_test(ImGui_ImplSDL3_InitForOther(nullptr));
	const auto drag = [&](SDL_MouseID which) {
		SDL_Event motion { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .which = which, .x = 50, .y = 50, .xrel = 30, .yrel = 20 } };
		SDL_Event down { .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN, .which = which, .button = SDL_BUTTON_LEFT, .down = true } };
		mu_test(SDL_PushEvent(&motion) && SDL_PushEvent(&down));
		events_clear_once(world.events);
		sys::events_collect(world);
	};
	drag(SDL_TOUCH_MOUSEID);
	mu_test(world.events.mouse_dx == 30 && world.events.fire_weapon); // the touch screen of a computer has nothing else to fly with

	world.input.uses_touch = true; // the page has shown its controls
	input_release_all(world);
	events_clear_once(world.events);
	sys::events_collect(world);
	drag(SDL_TOUCH_MOUSEID);
	mu_test(world.events.mouse_dx == 0 && world.events.mouse_dy == 0 && !world.events.fire_weapon);
	drag(0);
	mu_test(world.events.mouse_dx == 30 && world.events.mouse_dy == 20 && world.events.fire_weapon);

	ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext();
}
