#include "tests/fixtures.h"
#include "tests/test.h"

TEST_SUITE(test_sim_without_window) {
	World world {};
	fixture_world_init(world);

	sim_advance(world, SIM_DT);

	const auto& plane = world.aircrafts[0];
	mu_test(plane.should_be_loaded == false);
	mu_test(plane.model.meshes.size() == 1);
	mu_test(plane.model.meshes[0].children.size() == 1);
	mu_test(plane.wing_area == 50);
	mu_test(plane.controls.gear.actual == 1);
	mu_test(glm::length(plane.translation - glm::vec3(0, -1, 0)) < 0.1f); // from starts.stp

	// the tank of the field is at the same place
	mu_test(world.ground_objs.size() == 1);
	mu_test(world.collisions.size() == 1);
	mu_test(world.collisions[0].aircraft == 0);
	mu_test(world.collisions[0].other == 0);
	mu_test(world.collisions[0].other_is_aircraft == false);

	// roll away from the tank
	world.aircrafts[0].controls.wheel_brake = false;
	world.aircrafts[0].controls.throttle = 1;
	sim_advance(world, 20);
	mu_test(glm::length(plane.velocity) > 1);
	mu_test(world.collisions.empty());
	mu_test(std::abs(world.sim.time - (20 + SIM_DT)) < 1e-6);

	// nothing was drawn or said
	mu_test(world.text_overlay_list.empty());
	mu_test(world.canvas.meshes.list_regular.empty());
}

static World& _fly(World& world, double dt, int count) {
	fixture_world_init(world);
	sim_advance(world, SIM_DT);

	auto& plane = world.aircrafts[0];
	plane.translation = {0, -1000, 0};
	plane.velocity = {0, 0, 150};
	plane.controls.throttle = 0.7f;
	world.events.rudder_left = world.events.stick_back = true;
	for (int i = 0; i < count; i++) {
		sim_advance(world, dt);
	}
	return world;
}

TEST_SUITE(test_sim_same_result_at_any_frame_rate) {
	World once {}, fps20 {}, fps60 {}, fps144 {};
	const auto& a = _fly(once, 3, 1).aircrafts[0];
	const auto& b = _fly(fps20, 1.0/20, 3*20).aircrafts[0];
	const auto& c = _fly(fps60, 1.0/60, 3*60).aircrafts[0];
	const auto& d = _fly(fps144, 1.0/144, 3*144).aircrafts[0];

	mu_test(glm::length(a.translation - glm::vec3(0, -1000, 0)) > 100);
	for (const auto* other : {&b, &c, &d}) {
		mu_test(a.translation == other->translation);
		mu_test(a.velocity == other->velocity);
		mu_test(a.orientation == other->orientation);
		mu_test(a.mass.fuel == other->mass.fuel);
	}
}

TEST_SUITE(test_sim_one_shot_events_handled_once) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	const auto& controls = world.aircrafts[0].controls;
	world.aircrafts[0].translation.y = -1000; // on the ground the gear stays down
	sim_advance(world, SIM_DT);

	// a frame shorter than a step doesn't lose the key press
	world.events.landing_gear_toggle = true;
	world.events.mouse_dx = 10;
	sim_advance(world, SIM_DT / 4);
	mu_test(world.events.landing_gear_toggle);
	mu_test(controls.gear.command == 1);

	// a frame of many steps doesn't handle it many times
	sim_advance(world, SIM_DT * 2);
	mu_test(world.events.landing_gear_toggle == false);
	mu_test(world.events.mouse_dx == 0);
	mu_test(controls.gear.command == 0);
	mu_test(controls.gear.actual < 1 && controls.gear.actual > 0);
	mu_test(controls.aileron == 10 * MOUSE_SENSITIVITY);
}
