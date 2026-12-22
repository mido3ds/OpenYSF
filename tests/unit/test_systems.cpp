// Devices of aircraft: what the pilot can do with them, and how their parts move.
#include <filesystem>

#include "tests/fixtures.h"
#include "tests/test.h"
#include "src/parser.h"

// TEST_SYSTEMS of tests/fixtures/systems, it has every device and a part of every animation class
static Aircraft& _systems_world(World& world) {
	fixture_world_init(world);
	auto& plane = world.aircrafts[0];
	plane.aircraft_template.dat = fixture_path("systems/aircraft/systems.dat");
	plane.aircraft_template.dnm = fixture_path("systems/aircraft/systems.dnm");
	sim_advance(world, SIM_DT);
	return plane;
}

static const Mesh& _part(const Aircraft& plane, mu::StrView name) {
	for (const auto& mesh : plane.model.meshes) {
		if (mesh.name == name) {
			return mesh;
		}
	}
	mu::panic("no part '{}'", name);
}

// where the part moved to from POS, files have y up but this is down
static glm::vec3 _moved(const Aircraft& plane, mu::StrView name) {
	return glm::vec3(_part(plane, name).animation[3]);
}

// degrees that the part turned around the axis, right-handed
static float _turned(const Aircraft& plane, mu::StrView name, glm::vec3 axis) {
	const auto q = glm::quat_cast(_part(plane, name).animation);
	return glm::degrees(2 * std::atan2(glm::dot(glm::vec3(q.x, q.y, q.z), axis), q.w));
}

static bool _near(float a, float b, float tolerance = 0.02f) {
	return std::abs(a - b) < tolerance;
}

// what CTL* of the .dat file say, but for gear and throttle the start of the scenery wins
TEST_SUITE(test_systems_initial_controls) {
	World world {};
	auto& plane = _systems_world(world);
	const auto& controls = plane.controls;
	mu_test(controls.wheel_brake == false);
	mu_test(controls.afterburner == false);
	mu_test(controls.spoiler.command == 0.5f);
	mu_test(controls.spoiler.actual == 0.5f);
	mu_test(controls.flap.actual == 0.4f);
	mu_test(controls.variable_wing.actual == 1);
	mu_test(controls.gear.actual == 1);
	mu_test(controls.throttle == 0);

	auto without_start = aircraft_new(plane.aircraft_template);
	aircraft_load(without_start);
	mu_test(without_start.controls.gear.command == 0);
	mu_test(without_start.controls.gear.actual == 0);
	mu_test(without_start.controls.throttle == 0.3f);
	mu_test(without_start.engine.speed_percent == 0.3f);
}

// who gives the command doesn't matter
TEST_SUITE(test_systems_only_what_the_file_has) {
	World world {};
	auto& plane = _systems_world(world);
	const auto command_all = [&](float value) {
		auto& controls = plane.controls;
		controls.gear.command = controls.spoiler.command = controls.variable_wing.command = value;
		controls.nozzle.command = controls.reverser.command = controls.bomb_bay.command = value;
		sim_advance(world, 6);
	};

	command_all(0);
	command_all(1);
	mu_test(plane.controls.gear.actual == 1 && plane.controls.spoiler.actual == 1 && plane.controls.variable_wing.actual == 1);
	mu_test(plane.controls.nozzle.actual == 1 && plane.controls.reverser.actual == 1 && plane.controls.bomb_bay.actual == 1);

	command_all(0);
	plane.has = {.retractable_gear = false, .spoiler = false};
	plane.controls.gear = {1, 1};
	command_all(1);
	command_all(0);
	mu_test(plane.controls.gear.actual == 1);
	mu_test(plane.controls.spoiler.actual == 0 && plane.controls.variable_wing.actual == 0);
	command_all(1);
	mu_test(plane.controls.spoiler.actual == 0 && plane.controls.variable_wing.actual == 0);
	mu_test(plane.controls.nozzle.actual == 0 && plane.controls.reverser.actual == 0 && plane.controls.bomb_bay.actual == 0);

	// a start in the air doesn't take it either
	aircraft_set_start(plane, StartInfo { .landing_gear_is_out = false });
	mu_test(plane.controls.gear.actual == 1);

	// B-52 moves its wings by speed, although it has no variable wing for the pilot
	plane.auto_variable_wing = true;
	plane.translation.y = -3000;
	plane.velocity = {0, 0, 10};
	sim_advance(world, SIM_DT);
	mu_test(plane.controls.variable_wing.command == 1);
}

TEST_SUITE(test_systems_flap_positions) {
	World world {};
	auto& plane = _systems_world(world);
	const auto step = [&](bool Events::* event) {
		world.events.*event = true;
		sim_advance(world, SIM_DT);
		return plane.controls.flap.command;
	};
	mu_test(step(&Events::flap_step_down) == 1);
	mu_test(step(&Events::flap_step_down) == 1);
	mu_test(step(&Events::flap_step_up) == 0.4f);
	mu_test(step(&Events::flap_step_up) == 0);
	mu_test(step(&Events::flap_step_up) == 0);
	mu_test(step(&Events::flap_step_down) == 0.4f);
	mu_test(step(&Events::flap_to_down) == 1);
	mu_test(step(&Events::flap_to_up) == 0);
	world.events.flap_lever = 0.7f;
	sim_advance(world, SIM_DT);
	mu_test(plane.controls.flap.command == 0.7f);
	mu_test(!world.events.flap_lever);
}

TEST_SUITE(test_systems_throttle_and_afterburner) {
	World world {};
	auto& plane = _systems_world(world);
	auto& events = world.events;
	const auto& controls = plane.controls;

	events.afterburner_toggle = true;
	sim_advance(world, SIM_DT);
	mu_test(controls.afterburner);
	mu_test(controls.throttle == AFTERBURNER_THROTTLE_THRESHOLD);

	// less throttle turns it off
	events.throttle_decrease = true;
	sim_advance(world, 0.5);
	events.throttle_decrease = false;
	mu_test(controls.afterburner == false);
	mu_test(controls.throttle < 0.4f);

	events.throttle_to_max = true;
	sim_advance(world, SIM_DT);
	mu_test(controls.throttle == 1);
	events.throttle_half_step_down = true;
	sim_advance(world, SIM_DT);
	mu_test(almost_equal(controls.throttle, 0.975f));
	events.throttle_lever = 0.25f;
	sim_advance(world, SIM_DT);
	mu_test(controls.throttle == 0.25f);
	events.throttle_to_idle = true;
	sim_advance(world, SIM_DT);
	mu_test(controls.throttle == 0);
}

TEST_SUITE(test_systems_brakes) {
	World world {};
	auto& plane = _systems_world(world);
	auto& events = world.events;
	const auto& controls = plane.controls;
	const auto step = [&] { sim_advance(world, SIM_DT); };

	// hold
	events.wheel_brake_on = true;
	step();
	mu_test(controls.wheel_brake);
	events.wheel_brake_off = true;
	step();
	mu_test(controls.wheel_brake == false);
	events.wheel_brake_on = events.wheel_brake_off = true; // a short press
	step();
	mu_test(controls.wheel_brake == false);

	events.spoiler_extend = true;
	step();
	mu_test(controls.spoiler.command == 1);
	mu_test(controls.wheel_brake == false);
	events.spoiler_brake_lever = 0.9f;
	step();
	mu_test(controls.spoiler.command == 0.9f);
	mu_test(controls.wheel_brake);
	events.spoiler_retract = true;
	step();
	mu_test(controls.spoiler.command == 0);
}

TEST_SUITE(test_systems_doors_and_lights) {
	World world {};
	auto& plane = _systems_world(world);
	auto& events = world.events;
	auto& controls = plane.controls;
	const auto fire = [&](bool Events::* event) {
		events.*event = true;
		sim_advance(world, SIM_DT);
	};

	fire(&Events::left_door_toggle);
	mu_test(controls.left_door.command == 1);
	mu_test(controls.right_door.command == 0);
	fire(&Events::doors_toggle); // one is open, so close all
	mu_test(controls.left_door.command == 0);
	fire(&Events::doors_toggle);
	mu_test(controls.left_door.command == 1 && controls.right_door.command == 1 && controls.rear_door.command == 1);

	const auto& lights = controls.lights;
	mu_test(lights.nav && lights.beacon && lights.strobe && lights.landing);
	fire(&Events::strobe_toggle);
	mu_test(lights.nav && !lights.strobe);
	fire(&Events::lights_toggle);
	mu_test(!lights.nav && !lights.beacon && !lights.strobe && !lights.landing);
	fire(&Events::lights_toggle);
	mu_test(lights.nav && lights.beacon && lights.strobe && lights.landing);
}

TEST_SUITE(test_systems_stick) {
	World world {};
	auto& plane = _systems_world(world);
	auto& events = world.events;
	const auto& controls = plane.controls;

	// a joystick is where it is, pulled back lifts the nose
	events.elevator_axis = 0.5f;
	events.aileron_axis = -0.25f;
	events.rudder_axis = 1;
	sim_advance(world, SIM_DT);
	mu_test(controls.elevator == -0.5f);
	mu_test(controls.aileron == -0.25f);
	mu_test(controls.rudder == 1);

	// sensitivity makes its travel shorter
	events.sensitivity_down = true;
	sim_advance(world, SIM_DT);
	mu_test(world.input.stick_sensitivity == 0.75f);
	mu_test(controls.elevator == -0.375f);
	events.elevator_axis = events.aileron_axis = events.rudder_axis = {};
	events.stick_right = true;
	sim_advance(world, 2);
	mu_test(controls.aileron == 0.75f);
	events.stick_right = false;
	events.aileron_center = true;
	sim_advance(world, SIM_DT);
	mu_test(controls.aileron == 0);

	// a key that was released, all the way and not further
	events.stick_right = true;
	sim_advance(world, 0.2);
	events.stick_right = false;
	float previous = controls.aileron;
	mu_test(previous > 0.2f);
	for (int i = 0; i < 30; i++) {
		sim_advance(world, SIM_DT);
		mu_test(controls.aileron < previous || controls.aileron == 0);
		mu_test(controls.aileron >= 0);
		previous = controls.aileron;
	}
	mu_test(controls.aileron == 0);

	for (const float expected : {1.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
		events.sensitivity_cycle = true;
		sim_advance(world, SIM_DT);
		mu_test(world.input.stick_sensitivity == expected);
	}
	for (int i = 0; i < 9; i++) {
		events.sensitivity_down = true;
		sim_advance(world, SIM_DT);
	}
	mu_test(world.input.stick_sensitivity == STICK_SENSITIVITY_STEP);
}

// the stick is where the mouse is, as slow as it moves, and stays there
TEST_SUITE(test_systems_mouse_is_the_stick) {
	World world {};
	auto& plane = _systems_world(world);
	auto& events = world.events;
	const auto& controls = plane.controls;
	const auto move = [&](int dx, int dy) {
		events.mouse_dx = dx;
		events.mouse_dy = dy;
		sim_advance(world, SIM_DT);
	};

	for (int i = 1; i <= 120; i++) {
		move(0, 1); // pulls
		mu_test(almost_equal(controls.elevator, -i * MOUSE_SENSITIVITY));
	}
	const float pulled = controls.elevator;
	mu_test(pulled < -0.2f && pulled > -0.8f);
	mu_test(controls.aileron == 0);
	sim_advance(world, 10);
	mu_test(controls.elevator == pulled);
	move(-30, 0);
	mu_test(controls.elevator == pulled && almost_equal(controls.aileron, -30 * MOUSE_SENSITIVITY));
	move(0, -10000);
	mu_test(controls.elevator == 1);
	move(0, 1); // what is further than the end doesn't count
	mu_test(controls.elevator < 1);

	// a key has it from then on, but only what it moves
	const float aileron = controls.aileron;
	events.stick_back = true;
	sim_advance(world, 0.1);
	events.stick_back = false;
	sim_advance(world, 2);
	mu_test(controls.elevator == 0);
	mu_test(controls.aileron == aileron);

	// and so does a joystick, until it's gone
	events.aileron_axis = 0.5f;
	sim_advance(world, SIM_DT);
	events.aileron_axis = {};
	sim_advance(world, 2);
	mu_test(controls.aileron == 0);
}

TEST_SUITE(test_systems_turrets) {
	World world {};
	auto& plane = _systems_world(world);
	auto& events = world.events;
	mu_test(plane.turrets.size() == 2);
	auto& gun = plane.turrets[0];
	auto& gunner = plane.turrets[1];
	mu_test(gun.by_pilot && !gunner.by_pilot);
	mu_test(gun.heading_mesh == "GUN" && gun.pitch_mesh == "GUN");
	mu_test(gunner.heading_mesh == "BASE" && gunner.pitch_mesh == "BARREL");
	mu_test(almost_equal(gun.actual, glm::radians(glm::vec2(0, 5))));

	// to the end of its travel, but no further, and it takes a while
	events.turret_right = events.turret_up = true;
	sim_advance(world, 0.1);
	mu_test(gun.actual.x < 0 && gun.actual.x > glm::radians(-20.0f));
	sim_advance(world, 5);
	mu_test(almost_equal(gun.actual, glm::radians(glm::vec2(-90, 60))));
	mu_test(gunner.actual == glm::vec2(0, 0));

	// the mesh points to the right and up
	const auto direction = glm::vec3(_part(plane, "GUN").transformation * glm::vec4(0, 0, 1, 0));
	mu_test(almost_equal(direction, glm::vec3(std::cos(glm::radians(60.0f)), -std::sin(glm::radians(60.0f)), 0)));

	events = {};
	events.turret_center = true;
	sim_advance(world, 2);
	mu_test(almost_equal(gun.actual, glm::radians(glm::vec2(0, 5))));
	events.turret_mouse_dx = -100;
	sim_advance(world, 2);
	mu_test(gun.actual.x > 0.1f);
	events.turret_heading_axis = -1;
	sim_advance(world, 2);
	mu_test(almost_equal(gun.actual.x, glm::radians(45.0f)));

	// a gunner moves the base and the barrel
	gunner.command = glm::radians(glm::vec2(30, 100));
	sim_advance(world, 2);
	mu_test(_near(_turned(plane, "BASE", {0, -1, 0}), 30, 0.1f)); // counterclockwise from above
	mu_test(_near(_turned(plane, "BARREL", {1, 0, 0}), 45, 0.1f)); // up
}

TEST_SUITE(test_systems_malformed_turrets) {
	const auto path = fixture_path("systems/aircraft/systems.dat");
	auto plane = aircraft_new({.dat = path});
	aircraft_load(plane); // without a model
	mu_test(plane.turrets.size() == 2);

	const auto dir = std::filesystem::temp_directory_path() / fmt::format("openysf_test_turrets_{}", (long) time_now_millis());
	std::filesystem::create_directories(dir);
	mu_defer(std::filesystem::remove_all(dir));
	const auto write_and_load = [&](const char* content) {
		const auto file = (dir / "a.dat").string();
		FILE* f = fopen(file.c_str(), "wb");
		fputs(content, f);
		fclose(f);
		auto self = aircraft_new({.dat = file.c_str()});
		aircraft_load(self);
		return self;
	};
	mu_test(write_and_load("NMTURRET 1000000000\nTURRETNM 0 A\n").turrets.empty());
	mu_test(write_and_load("NMTURRET -1\nTURRETNM 0 A\n").turrets.empty());
	mu_test(write_and_load("TURRETNM 0 A\nTURRETHD\n").turrets.empty());
	const auto self = write_and_load("NMTURRET 1\nTURRETNM 1 A\nTURRETNM -1 A\nTURRETNM x A\nTURRETHD 0 5deg\nTURRETPT 0 9deg -9deg 0deg\nTURRETCT 0\nRETRGEAR YES\nFLAPPOSI x\nCTLIFLAP 7\n");
	mu_test(self.turrets.size() == 1);
	mu_test(self.turrets[0].max == glm::vec2(0, 0));
	mu_test(self.turrets[0].heading_mesh.empty());
	mu_test(self.has.retractable_gear);
	mu_test(self.flap_positions.size() == 5);
	mu_test(self.controls.flap.actual == 1);
}

TEST_SUITE(test_systems_animation_of_devices) {
	World world {};
	auto& plane = _systems_world(world);
	auto& controls = plane.controls;
	const auto animate = [&] { sys::_aircrafts_animate(world); };

	// linear between the STAs, and around one axis all the way
	controls.flap.actual = 0.5f;
	controls.variable_wing.actual = 0.5f;
	controls.spoiler.actual = controls.bomb_bay.actual = controls.nozzle.actual = controls.reverser.actual = controls.arrester.actual = 0.25f;
	controls.left_door.actual = controls.right_door.actual = controls.rear_door.actual = 0.5f;
	animate();
	mu_test(_near(_turned(plane, "FLAP", {1, 0, 0}), -45));
	mu_test(_near(_turned(plane, "WING", {0, -1, 0}), 22.5f));
	for (const auto name : {"AIRBRAKE", "BOMB_BAY", "NOZZLE", "REVERSER", "HOOK"}) {
		mu_test(_near(_moved(plane, name).y, -0.25f));
	}
	mu_test(_near(_turned(plane, "LEFT_DOOR", {0, -1, 0}), 22.5f));
	mu_test(_near(_turned(plane, "RIGHT_DOOR", {0, -1, 0}), -22.5f));
	mu_test(_near(_turned(plane, "REAR_DOOR", {1, 0, 0}), 22.5f));

	// the visor goes before the nose
	mu_test(_near(_moved(plane, "VISOR").y, -0.5f));
	mu_test(_near(_moved(plane, "NOSE").y, 0));
	controls.nozzle.actual = 0.75f;
	animate();
	mu_test(_near(_moved(plane, "VISOR").y, -1));
	mu_test(_near(_moved(plane, "NOSE").y, -0.5f));
}

TEST_SUITE(test_systems_animation_of_control_surfaces) {
	World world {};
	auto& plane = _systems_world(world);
	auto& controls = plane.controls;
	const auto animate = [&] { sys::_aircrafts_animate(world); };

	controls.elevator = -0.5f;
	controls.aileron = 0.5f;
	controls.rudder = -1;
	animate();
	mu_test(_near(_moved(plane, "ELEVATOR").y, -0.5f));
	mu_test(_near(_moved(plane, "AILERON").y, 0.5f));
	mu_test(_near(_moved(plane, "RUDDER").y, -1));
	mu_test(_near(_turned(plane, "STEERING", {0, -1, 0}), 22.5f)); // to the left

	controls.trim = -0.25f; // moves the elevator as well, but not further than it goes
	animate();
	mu_test(_near(_moved(plane, "ELEVATOR").y, -0.75f));
	controls.trim = -1;
	animate();
	mu_test(_near(_moved(plane, "ELEVATOR").y, -1));
}

TEST_SUITE(test_systems_animation_of_gear) {
	World world {};
	auto& plane = _systems_world(world);
	auto& gear = plane.controls.gear.actual;
	const auto at = [&](float value) {
		gear = value;
		sys::_aircrafts_animate(world);
	};

	at(0);
	for (const auto name : {"GEAR", "GEAR_BAY", "WHEEL", "GEAR_LIGHT"}) {
		mu_test(_part(plane, name).visible == false);
	}
	mu_test(_near(_moved(plane, "GEAR_DOOR").y, 0) && _near(_moved(plane, "DOOR_TRANSITION").y, 0));

	at(0.25f); // doors are open before the gear is far, everything is visible as soon as it moves
	mu_test(_part(plane, "GEAR").visible && _part(plane, "GEAR_BAY").visible && _part(plane, "WHEEL").visible);
	mu_test(_part(plane, "GEAR_LIGHT").visible == false);
	mu_test(_near(_moved(plane, "GEAR").y, -0.75f));
	mu_test(_near(_moved(plane, "GEAR_DOOR").y, -1) && _near(_moved(plane, "DOOR_TRANSITION").y, -1));
	at(0.001f);
	mu_test(_part(plane, "GEAR").visible);

	at(1);
	mu_test(_part(plane, "GEAR").visible && _part(plane, "GEAR_LIGHT").visible);
	mu_test(_near(_moved(plane, "GEAR").y, 0));
	mu_test(_near(_moved(plane, "GEAR_DOOR").y, -1) && _near(_moved(plane, "DOOR_TRANSITION").y, 0)); // closed again
}

TEST_SUITE(test_systems_animation_of_wheels) {
	World world {};
	auto& plane = _systems_world(world);
	mu_test(almost_equal(_part(plane, "WHEEL").wheel_radius, 0.5f));

	// a quarter turn, the lowest point goes back
	plane.wheel_distance = 0.5f * RADIANS_MAX / 4;
	sys::_aircrafts_animate(world);
	const auto lowest = glm::vec3(_part(plane, "WHEEL").animation * glm::vec4(0, 0.5f, 0, 1));
	mu_test(almost_equal(lowest, glm::vec3(0, 0, -0.5f)));

	// only on the ground
	plane.wheel_distance = 0;
	plane.controls.throttle = plane.engine.speed_percent = 1;
	plane.controls.spoiler = {0, 0};
	const auto start = plane.translation;
	sim_advance(world, 5);
	mu_test(plane.wheel_distance > 1);
	mu_test(_near(plane.wheel_distance, plane.translation.z - start.z, 1));
	plane.translation.y = -500;
	const float distance = plane.wheel_distance;
	sim_advance(world, 1);
	mu_test(plane.wheel_distance == distance);
}

TEST_SUITE(test_systems_animation_of_engines) {
	World world {};
	auto& plane = _systems_world(world);
	const auto visible = [&](mu::StrView name) {
		sys::_aircrafts_animate(world);
		return _part(plane, name).visible;
	};

	plane.engine.speed_percent = 0.2f;
	mu_test(visible("BLADES_SLOW") && !visible("BLADES_FAST"));
	const float angle = plane.engine.propeller_angle;
	sys::_aircrafts_animate(world);
	mu_test(plane.engine.propeller_angle != angle);
	mu_test(_near(_moved(plane, "PROPELLER").y, 0));

	plane.engine.speed_percent = 0.9f;
	mu_test(!visible("BLADES_SLOW") && visible("BLADES_FAST"));
	plane.has_high_throttle_mesh = false; // then the slow ones have to do
	mu_test(visible("BLADES_SLOW"));

	mu_test(!visible("BURNER"));
	plane.controls.afterburner = true;
	mu_test(visible("BURNER"));
	plane.engine.cutoff = true;
	mu_test(!visible("BURNER"));
}

TEST_SUITE(test_systems_animation_of_lights) {
	World world {};
	auto& plane = _systems_world(world);
	int beacon = 0, strobe = 0, steps = 0;
	const double start = world.sim.time;
	while (world.sim.time < start + 20) {
		sim_advance(world, SIM_DT);
		steps++;
		beacon += _part(plane, "BEACON").visible;
		strobe += _part(plane, "STROBE").visible;
		mu_test(_part(plane, "NAV").visible && _part(plane, "LANDING_LIGHT").visible);
	}
	mu_test(_near((float) beacon / steps, BEACON_FLASH / BEACON_PERIOD));
	mu_test(_near((float) strobe / steps, STROBE_FLASH / STROBE_PERIOD, 0.03f));

	plane.controls.lights = {false, false, false, false};
	for (int i = 0; i < 120; i++) {
		sim_advance(world, SIM_DT);
		for (const auto name : {"NAV", "BEACON", "STROBE", "LANDING_LIGHT", "GEAR_LIGHT"}) {
			mu_test(_part(plane, name).visible == false);
		}
	}
}

// REL DEP and N are optional, cessna172r.dnm has none of them
TEST_SUITE(test_systems_model_without_optional_lines) {
	const auto model = model_from_dnm_file(fixture_path("systems/aircraft/systems.dnm"));
	mu_test(model.meshes.size() == 33);
	const auto& face = model.meshes[0].faces[0]; // no N
	mu_test(almost_equal(face.center, glm::vec3(0, 0, 0)));
	mu_test(model.meshes[0].zls.size() == 1);

	auto parser = parser_from_str("SURF\nV 1 2 3\nV 3 2 3\nV 3 4 3\nV 1 4 3\nF\nC 1 2 3\nV 0 1 2 3\nE\nZL 0\n");
	const auto mesh = _mesh_from_srf_str(parser, "test");
	mu_test(almost_equal(mesh.faces[0].center, glm::vec3(2, -3, 3))); // of its vertices, and not 0 0 0
}

TEST_SUITE(test_systems_ground_objects) {
	World world {};
	fixture_world_init(world);
	world.ground_obj_templates["TEST_TANK"].main = fixture_path("systems/aircraft/systems.dnm");
	sim_advance(world, SIM_DT);
	auto& tank = world.ground_objs[0];
	const auto part = [&](mu::StrView name) -> const Mesh& {
		for (const auto& mesh : tank.model.meshes) {
			if (mesh.name == name) {
				return mesh;
			}
		}
		mu::panic("no part '{}'", name);
	};
	const auto turned = [&](mu::StrView name, glm::vec3 axis) {
		const auto q = glm::quat_cast(part(name).animation);
		return glm::degrees(2 * std::atan2(glm::dot(glm::vec3(q.x, q.y, q.z), axis), q.w));
	};

	// classes 10 and 11 are radars there
	world.sim.time = 0;
	sim_advance(world, 0.5 + SIM_DT);
	mu_test(_near(turned("NOZZLE", {0, 1, 0}), 60, 0.5f));
	mu_test(_near(turned("REVERSER", {0, 1, 0}), 90, 0.5f));

	mu_test(part("HOOK").visible == false); // brake lights
	mu_test(part("LANDING_LIGHT").visible == false);
	mu_test(part("LEFT_DOOR").visible);

	tank.speed = 1;
	tank.wheel_distance = 0;
	sim_advance(world, 0.25);
	mu_test(_near(turned("WHEEL", {1, 0, 0}), glm::degrees(-0.25f / 0.5f), 1));
}

TEST_SUITE(test_sim_paused) {
	World world {};
	auto& plane = _systems_world(world);
	plane.translation = {0, -1000, 0};
	plane.velocity = {0, 0, 100};
	const auto time = world.sim.time;

	world.sim.paused = true;
	world.events.landing_gear_toggle = true;
	sim_advance(world, 10);
	mu_test(world.sim.time == time);
	mu_test(plane.translation == glm::vec3(0, -1000, 0));
	mu_test(world.events.landing_gear_toggle == false);

	// aircraft can still be added
	const auto aircraft_template = plane.aircraft_template;
	aircraft_add(world, aircraft_template);
	sim_advance(world, 1);
	mu_test(world.aircrafts[1].should_be_loaded == false);

	// and removed, then nobody may look for it by an old index
	world.collisions.push_back(Collision { .aircraft = 1, .other = 0, .other_is_aircraft = true });
	world.aircrafts[1].should_be_removed = true;
	sim_advance(world, 1);
	mu_test(world.aircrafts.size() == 1 && world.collisions.empty());

	// a wreck can start again
	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, {});
	world.events.respawn = true;
	sim_advance(world, 1);
	mu_test(world.aircrafts[0].damage.destroyed == false);
	mu_test(world.sim.time == time);

	// nothing of the pause is left when it ends
	world.sim.paused = false;
	sim_advance(world, SIM_DT);
	mu_test(world.sim.time - time < 2 * SIM_DT);
	mu_test(world.aircrafts[0].controls.gear.command == 1);

	// what is whole doesn't
	world.aircrafts[0].translation = {0, -700, 0};
	world.events.respawn = true;
	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts[0].translation.y < -600);
	mu_test(world.events.respawn == false);
}

// the sound of the engine: silent in a pause, and only one for each aircraft
TEST_SUITE(test_systems_engine_sound) {
	SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
	mu_test(SDL_Init(SDL_INIT_AUDIO) == 0);
	World world {};
	auto& plane = _systems_world(world);
	uint8_t data[4] {};
	for (int i = 0; i < 10; i++) {
		for (const char* kind : {"engine", "prop"}) {
			world.audio_buffers[mu::str_format("{}{}", kind, i)] = AudioBuffer { .file_path = "a.wav", .data = data, .len = 4 };
		}
	}
	audio_device_init(&world.audio_device);
	mu_test(world.audio_device.id != 0);
	const auto& sounds = world.audio_device.looped_playbacks;

	world.camera.position = plane.translation;
	sys::aircrafts_update_audio(world);
	mu_test(sounds.size() == 1 && sounds[0].gain == 1);
	world.sim.paused = true;
	sys::aircrafts_update_audio(world);
	mu_test(sounds.size() == 1 && sounds[0].gain == 0);
	world.sim.paused = false;
	sys::aircrafts_update_audio(world);
	mu_test(sounds[0].gain == 1);

	aircraft_respawn(world, 0);
	mu_test(sounds.empty());
	sys::aircrafts_update_audio(world);
	mu_test(sounds.size() == 1);
	audio_device_free(world.audio_device);
}

TEST_SUITE(test_dat_repeated_keys) {
	const auto dat = datmap_from_dat_file(fixture_path("systems/aircraft/systems.dat"));
	const auto positions = datmap_get_all(dat, "FLAPPOSI");
	mu_test(positions.size() == 3);
	mu_test(positions[0] == "1.0" && positions[2] == "0.4");
	mu_test(datmap_get_all(dat, "NOSUCHKEY").empty());
	mu_test(datmap_get_bool(dat, "VARGEOMW", false));
	mu_test(datmap_get_bool(dat, "CTLATVGW", true) == false);
	mu_test(datmap_get_bool(dat, "NOSUCHKEY", true));
	mu_test(datmap_get_bool(dat, "WINGAREA", true)); // malformed
}

// without a device, everything works but silently
TEST_SUITE(test_audio_without_device) {
	AudioDevice device {};
	uint8_t data[4] {};
	const AudioBuffer audio { .file_path = "a.wav", .data = data, .len = 4 };
	audio_device_play(device, audio);
	mu_test(audio_device_play_looped(device, audio) == 0);
	audio_device_set_gain(device, 0, 1);
	audio_device_stop_by_id(device, 0);
	mu_test(audio_device_is_playing(device, audio) == false);
	audio_device_free(device);
}
