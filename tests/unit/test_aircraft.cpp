#include "tests/fixtures.h"
#include "tests/test.h"

TEST_SUITE(test_aircraft_start_resets_motion) {
	Aircraft aircraft {};
	aircraft.velocity = {1, 2, 3};
	aircraft.angular_velocity = {4, 5, 6};

	aircraft_set_start(aircraft, StartInfo { .position = {0, -500, 0}, .speed = 100, .throttle = 0.5f });
	mu_test(aircraft.translation == glm::vec3(0, -500, 0));
	mu_test(almost_equal(aircraft.velocity, aircraft_angles(aircraft).front * 100.0f));
	mu_test(aircraft.angular_velocity == glm::vec3(0, 0, 0));
}

TEST_SUITE(test_aircraft_start_team) {
	Aircraft aircraft {};
	aircraft.iff = 2;
	const auto start = [&](int iff) {
		aircraft_set_start(aircraft, StartInfo { .iff = iff });
		return aircraft.iff;
	};
	mu_test(start(-1) == 2);
	mu_test(start(3) == 3);
	mu_test(start(1) == 1);
	mu_test(start(-1) == 2); // the team of a start ends with it
	start(3);
	aircraft.iff = 0; // somebody else gave it another one
	mu_test(start(-1) == 0);
}

TEST_SUITE(test_aircraft_add_keeps_player) {
	World world {};
	mu_test(player_index(world) == -1);

	fixture_world_init(world);
	mu_test(player_index(world) == 0);

	// enough of them to move the others in memory
	for (int i = 0; i < 20; i++) {
		aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	}
	mu_test(world.aircrafts.size() == 21);
	mu_test(player_index(world) == 0);

	// loads without simulated time
	sim_load(world);
	mu_test(world.sim.time == 0);
	mu_test(world.aircrafts[20].should_be_loaded == false);
	mu_test(world.aircrafts[20].wing_area == 50);
	mu_test(world.scenery.should_be_loaded == false);
	mu_test(world.ground_objs.size() == 1);
}

TEST_SUITE(test_templates_default) {
	mu::Map<mu::Str, int> map;
	mu_test(templates_default(map, "B") == nullptr);
	map["C"] = 3;
	map["B"] = 2;
	map["A"] = 1;
	mu_test(*templates_default(map, "B") == 2);
	mu_test(*templates_default(map, "missing") == 1);
}

// the camera stays on a viewpoint or an external camera that the next scenery or aircraft doesn't have
TEST_SUITE(test_camera_place_is_gone) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	mu_test(world.camera.tower_viewpoints.size() == 1);

	world.camera.mode = CameraMode::Tower;
	world.camera.camera_index = 0;
	sys::camera_update(world);
	mu_test(world.camera.mode == CameraMode::Tower);
	world.camera.camera_index = 1;
	sys::camera_update(world);
	mu_test(world.camera.mode == CameraMode::Orbit);

	mu_test(world.aircrafts[0].excameras.size() == 1);
	world.camera.mode = CameraMode::EXCAMERA;
	world.camera.camera_index = 1;
	sys::camera_update(world);
	mu_test(world.camera.mode == CameraMode::Orbit);
}
