#include <filesystem>
#include <fstream>

#include "tests/log_counter.h"
#include "tests/fixtures.h"
#include "tests/test.h"

static bool _is_finite(const Aircraft& self) {
	const auto finite = [](const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
	return finite(self.translation) && finite(self.velocity) && finite(self.acceleration) && finite(self.angular_velocity)
		&& finite(aircraft_angles(self).front) && finite(self.current_aabb.min) && finite(self.current_aabb.max)
		&& std::isfinite(aircraft_angle_of_attack(self));
}

// the plane of the fixtures, stands on its wheels with brakes on
static Aircraft& _parked(World& world) {
	fixture_world_init(world);
	world.camera.aircraft = nullptr; // nobody holds the stick, so it stays where a test puts it
	sim_advance(world, SIM_DT);
	return world.aircrafts[0];
}

// flies as in REFVCRUS, REFACRUS and REFTCRUS of plane.dat
static Aircraft& _cruising(World& world) {
	auto& plane = _parked(world);
	plane.translation = {0, -5000, 0};
	plane.velocity = {0, 0, 700 / 3.6f};
	plane.controls.gear = {0, 0};
	plane.controls.throttle = plane.engine.speed_percent = 0.8f;
	return plane;
}

// slower than sound and far from the ground
static float _drag_coeff(const Aircraft& plane, float angle_of_attack) {
	return aircraft_calc_drag_coeff(plane, angle_of_attack, 0, air_density_at(0), 1000);
}

TEST_SUITE_TWICE(test_physics_parked) {
	World world {};
	auto& plane = _parked(world);

	for (const float fuel : {plane.mass.fuel, 0.0f}) {
		plane.mass.fuel = fuel;
		const auto start = plane.translation;
		sim_advance(world, 5);
		mu_test(_is_finite(plane));
		mu_test(plane.velocity == glm::vec3(0, 0, 0));
		mu_test(plane.translation == start);
		mu_test(aircraft_on_ground(plane));
		mu_test(almost_equal(aircraft_load_factor(plane), 1));
	}

	// no brakes, no engine: still nothing that moves it
	plane.controls.wheel_brake = false;
	sim_advance(world, 5);
	mu_test(plane.velocity == glm::vec3(0, 0, 0));
}

TEST_SUITE_TWICE(test_physics_brakes_hold_full_throttle) {
	World world {};
	auto& plane = _parked(world);
	plane.controls.throttle = 1;
	sim_advance(world, 20);
	mu_test(plane.engine.speed_percent == 1);
	mu_test(glm::length(plane.velocity) == 0);

	// 5 t of thrust on 13 t, 5 seconds after it spins at full power
	plane.controls.wheel_brake = false;
	sim_advance(world, 5);
	const float expected = (plane.engine.thrust_mili / aircraft_mass_total(plane) - plane.friction_coeff * GRAVITY) * 5;
	mu_test(plane.velocity.z > expected * 0.8f);
	mu_test(plane.velocity.z < expected);
}

TEST_SUITE_TWICE(test_physics_landing_roll_without_fuel) {
	World world {};
	auto& plane = _parked(world);
	plane.mass.fuel = 0;
	plane.velocity = {0, 3, 60};

	sim_advance(world, 30);
	mu_test(_is_finite(plane));
	mu_test(plane.velocity == glm::vec3(0, 0, 0));
	mu_test(plane.translation.z > 100 && plane.translation.z < 1000);
}

// takes off when the stick is pulled, not before
TEST_SUITE_TWICE(test_physics_take_off) {
	World world {};
	auto& plane = _parked(world);
	plane.controls.wheel_brake = false;
	plane.controls.throttle = 1;

	int seconds = 0;
	for (; seconds < 60 && plane.velocity.z < 65; seconds++) {
		sim_advance(world, 1);
	}
	mu_test(seconds > 10 && seconds < 40);
	mu_test(aircraft_on_ground(plane));
	mu_test(almost_equal(aircraft_angles(plane).front, glm::vec3(0, 0, 1)));

	plane.controls.elevator = -0.6f;
	sim_advance(world, 5);
	mu_test(aircraft_on_ground(plane) == false);
	mu_test(plane.velocity.y < -1);
	mu_test(aircraft_angle_of_attack(plane) > 8 && aircraft_angle_of_attack(plane) < 13);
}

TEST_SUITE_TWICE(test_physics_level_flight) {
	World world {};
	auto& plane = _cruising(world);

	for (int i = 0; i < 20; i++) {
		sim_advance(world, 1);
		mu_test(std::abs(aircraft_load_factor(plane) - 1) < 0.05f);
		mu_test(std::abs(aircraft_angle_of_attack(plane)) < 0.5f);
	}
	mu_test(std::abs(plane.translation.y - -5000) < 50);
	mu_test(std::abs(glm::length(plane.velocity) - 700 / 3.6f) < 5);
}

TEST_SUITE_TWICE(test_physics_angle_of_attack) {
	Aircraft plane {};
	const auto aoa = [&](glm::vec3 degrees, glm::vec3 velocity) {
		plane.orientation = glm::quat_cast(transformation_matrix({}, glm::radians(degrees)));
		plane.velocity = velocity;
		return aircraft_angle_of_attack(plane);
	};
	const auto nose = [&](glm::vec3 degrees) {
		return glm::vec3(transformation_matrix({}, glm::radians(degrees)) * glm::vec4(0, 0, 100, 0));
	};

	mu_test(aoa({0, 0, 0}, {0, 0, 0}) == 0);
	mu_test(almost_equal(aoa({0, 30, 0}, {0, 0, 100}), 30)); // nose up, but flies level
	mu_test(almost_equal(aoa({0, 0, 0}, {0, 100, 100}), 45)); // nose level, but sinks
	mu_test(almost_equal(aoa({0, 0, 180}, {0, 100, 100}), -45)); // same on its back

	// flies to where the nose is, whatever that is
	for (const auto degrees : {glm::vec3{0, 30, 0}, {22, 90, 0}, {-22, -90, 0}, {200, 10, 170}, {90, 0, 90}}) {
		mu_test(almost_equal(aoa(degrees, nose(degrees)), 0));
	}
}

TEST_SUITE_TWICE(test_physics_air_density) {
	mu_test(almost_equal(air_density_at(0), 1.225f));
	mu_test(almost_equal(air_density_at(5000), 0.7361f));
	mu_test(almost_equal(air_density_at(11000), 0.3639f));
	mu_test(almost_equal(air_density_at(20000), 0.0880f));

	float previous = 2;
	for (int altitude = -100; altitude < 100'000; altitude += 100) {
		const float density = air_density_at(altitude);
		mu_test(density > 0 && density <= previous && density <= 1.225f);
		previous = density;
	}
}

// climbs where air is thin, falls back
TEST_SUITE_TWICE(test_physics_very_high) {
	World world {};
	auto& plane = _cruising(world);
	plane.translation.y = -30'000;
	sim_advance(world, 10);
	mu_test(_is_finite(plane));
	mu_test(plane.velocity.y > 50); // not enough air to carry it
	mu_test(plane.velocity.y < GRAVITY * 10);
}

TEST_SUITE_TWICE(test_physics_coefficients) {
	World world {};
	auto& plane = _cruising(world);

	// plane.dat fixes them by its cruise and its landing
	const float weight = aircraft_mass_total(plane) * GRAVITY;
	const float cruise = 0.5f * air_density_at(5000) * std::pow(700 / 3.6f, 2.0f) * plane.wing_area;
	mu_test(std::abs(aircraft_calc_lift_coeff(plane, 0) * cruise / weight - 1) < 0.01f);
	mu_test(std::abs(_drag_coeff(plane, 0) * cruise
		/ aircraft_calc_thrust(plane, 0.8f, false, 700 / 3.6f, air_density_at(5000)) - 1) < 0.01f);

	plane.controls.flap = plane.controls.gear = {1, 1};
	const float landing = 0.5f * air_density_at(0) * 60 * 60 * plane.wing_area;
	mu_test(std::abs(aircraft_calc_lift_coeff(plane, 10) * landing / weight - 1) < 0.01f);
	mu_test(std::abs(_drag_coeff(plane, 10) * landing / (0.4f * plane.engine.thrust_mili) - 1) < 0.01f);

	// stalls
	mu_test(aircraft_calc_lift_coeff(plane, 20) > aircraft_calc_lift_coeff(plane, 10));
	mu_test(aircraft_calc_lift_coeff(plane, 35) < aircraft_calc_lift_coeff(plane, 20));
	mu_test(std::abs(aircraft_calc_lift_coeff(plane, -90)) < 0.01f);
	mu_test(_drag_coeff(plane, 90) > _drag_coeff(plane, 20));

	// each part does something
	const float lift = aircraft_calc_lift_coeff(plane, 5), drag = _drag_coeff(plane, 5);
	plane.controls.flap = {0, 0};
	mu_test(aircraft_calc_lift_coeff(plane, 5) < lift);
	mu_test(_drag_coeff(plane, 5) < drag);
	plane.controls.gear = {0, 0};
	const float clean_drag = _drag_coeff(plane, 5);
	plane.controls.spoiler = {1, 1};
	mu_test(_drag_coeff(plane, 5) > 2 * clean_drag);
}

// it flies by the default coefficients then
TEST_SUITE_TWICE(test_physics_absurd_reference_values) {
	const auto dir = std::filesystem::temp_directory_path() / fmt::format("openysf_test_physics_{}", (long) time_now_millis());
	std::filesystem::create_directories(dir);
	mu_defer(std::filesystem::remove_all(dir));
	const auto file = (dir / "a.dat").string();

	for (const char* line : {"REFACRUS 3000000ft", "REFACRUS 1000000ft", "REFVCRUS 0.001km/h", "REFVLAND 0.001kt", "WEIGHCLN 1000000000t",
		"REFAOALD 11e-30", "WINGAREA 1e38m^2", "THRAFTBN 1e35t", "WEIGFUEL -10t", "CPITMANE 1e38",
		"WEIGHCLN 3e35t\nWINGAREA 1e38m^2"}) {
		std::ofstream(file) << std::ifstream(fixture_path("aircraft/plane.dat").c_str()).rdbuf() << "\n" << line << "\n";
		World world {};
		LogCounter log;
		auto& plane = _cruising(world);
		plane.aircraft_template.dat = file.c_str();
		plane.should_be_loaded = true;
		sim_load(world);
		plane.velocity = {0, 0, 200};
		plane.controls.throttle = 1;
		plane.controls.afterburner = true;
		bool finite = true;
		for (int i = 0; i < 20; i++) {
			sim_advance(world, 1);
			finite = finite && _is_finite(plane);
		}
		mu_test(finite);
		mu_test(log.warnings > 0);

		// nor does a start in the air find a trim that isn't a number
		aircraft_set_start(plane, StartInfo { .position = {0, -3000, 0}, .speed = 200 });
		sim_load(world);
		mu_test(std::isfinite(plane.controls.trim) && std::isfinite(glm::length(plane.orientation)));
	}
}

TEST_SUITE_TWICE(test_physics_thrust) {
	World world {};
	auto& plane = _parked(world);
	const float sea = air_density_at(0);

	mu_test(almost_equal(aircraft_calc_thrust(plane, 1, false, 0, sea), 5000 * GRAVITY));
	mu_test(almost_equal(aircraft_calc_thrust(plane, 1, true, 0, sea), 8000 * GRAVITY));
	mu_test(aircraft_calc_thrust(plane, 1, false, 0, air_density_at(8000)) < 3000 * GRAVITY);

	// a propeller pulls less the faster it flies
	plane.aircraft_template.dat = fixture_path("aircraft/light.dat");
	plane.should_be_loaded = true;
	sim_load(world);
	mu_test(plane.mass.fuel == 50);
	mu_test(std::abs(aircraft_calc_thrust(plane, 1, false, 30, sea) - 200 * 745.7f / 30) < 1);
	mu_test(std::abs(aircraft_calc_thrust(plane, 1, false, 60, sea) - 200 * 745.7f / 60) < 1);
	// below REFVLAND, the same here, it goes on getting stronger, but not without an end
	mu_test(std::abs(aircraft_calc_thrust(plane, 1, false, 0, sea) - 2 * 200 * 745.7f / 30) < 1);
	mu_test(std::abs(aircraft_calc_thrust(plane, 1, false, 29.9f, sea) - aircraft_calc_thrust(plane, 1, false, 30.1f, sea)) < 50);
	for (float speed = 0; speed < 90; speed += 5) {
		mu_test(aircraft_calc_thrust(plane, 1, false, speed, sea) > aircraft_calc_thrust(plane, 1, false, speed + 5, sea));
	}

	// and has no afterburner
	plane.controls.throttle = 1;
	plane.controls.afterburner = true;
	sim_advance(world, SIM_DT);
	mu_test(plane.controls.afterburner == false);

	// reverser and nozzle
	plane.engine.speed_percent = 1;
	plane.engine.reverser_efficiency = 0.4f;
	plane.controls.reverser = {1, 1};
	sim_advance(world, SIM_DT);
	mu_test(aircraft_thrust(plane).z < 0);
	plane.controls.reverser = {0, 0};
	plane.engine.nozzle_dirs[1] = {0, -1, 0};
	plane.controls.nozzle = {1, 1};
	sim_advance(world, SIM_DT);
	mu_test(aircraft_thrust(plane).y < 0);
	mu_test(std::abs(aircraft_thrust(plane).z) < 1);
}

TEST_SUITE_TWICE(test_physics_controls_turn_the_right_way) {
	const auto fly = [](World& world, auto set_controls) -> Aircraft& {
		auto& plane = _cruising(world);
		set_controls(plane.controls);
		sim_advance(world, 0.5);
		mu_test(_is_finite(plane));
		return plane;
	};

	World back {}, trimmed {}, rudder {}, aileron {};
	mu_test(aircraft_angles(fly(back,    [](auto& controls) { controls.elevator = -0.5f; })).front.y < -0.01f); // up
	mu_test(aircraft_angles(fly(trimmed, [](auto& controls) { controls.trim = -0.5f; })).front.y < -0.01f);
	mu_test(aircraft_angles(fly(rudder,  [](auto& controls) { controls.rudder = 1; })).front.x > 0.01f); // right

	const auto& rolled = fly(aileron, [](auto& controls) { controls.aileron = 1; });
	mu_test(aircraft_angles(rolled).up.x > 0.1f); // right wing down
	mu_test(aircraft_angles(rolled).front.x < 0); // and adverse yaw to the left
}

// holds the angle of attack that the stick asks for, and doesn't turn at all where air is too slow
TEST_SUITE_TWICE(test_physics_stick_asks_for_angle_of_attack) {
	World world {};
	auto& plane = _cruising(world);
	plane.controls.elevator = -0.25f;
	sim_advance(world, 4);
	mu_test(std::abs(aircraft_angle_of_attack(plane) - 18 * 0.25f) < 0.5f);

	// it only falls, the same with and without the stick
	glm::vec3 fronts[2];
	for (int i = 0; i < 2; i++) {
		plane.controls.elevator = -0.25f * i;
		plane.translation = {0, -5000, 0};
		plane.orientation = {1, 0, 0, 0};
		plane.angular_velocity = {0, 0, 0};
		plane.velocity = {0, 0, 5};
		sim_advance(world, 1);
		fronts[i] = aircraft_angles(plane).front;
	}
	mu_test(almost_equal(fronts[0], fronts[1]));
}
