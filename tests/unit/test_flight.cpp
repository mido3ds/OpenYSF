// The flight model against what can be calculated by hand, and what wheels do.
#include "tests/fixtures.h"
#include "tests/test.h"

constexpr float DEGREE = RADIANS_MAX / 360;

// dat: file in tests/fixtures/aircraft. It's parked and nobody holds the stick, so it stays where a test puts it
static Aircraft& _parked(World& world, const char* dat = "jet.dat") {
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircrafts[0].aircraft_template.dat = fixture_path(mu::str_format("aircraft/{}", dat));
	sim_advance(world, SIM_DT);
	return world.aircrafts[0];
}

// flies level to the front, without wheels and engine
static Aircraft& _flying(World& world, float altitude, float speed, const char* dat = "jet.dat") {
	auto& self = _parked(world, dat);
	self.translation = {0, -altitude, 0};
	self.orientation = {1, 0, 0, 0};
	self.velocity = {0, 0, speed};
	self.controls.gear = {0, 0};
	return self;
}

static void _remove_air_forces(Aircraft& self) {
	self.cl_consts.zero = self.cl_consts.slope = 0;
	self.cd_consts.zero = self.cd_consts.induced = 0;
	self.cd_consts.wave_speed_from = self.cd_consts.wave_speed_to = 0;
}

static float _energy(const Aircraft& self) { // J for each kg
	return glm::length2(self.velocity) / 2 - GRAVITY * self.translation.y;
}

static float _pitch(const Aircraft& self) { // degrees, +ve -> nose up
	return glm::degrees(std::asin(clamp(-(self.orientation * glm::vec3{0, 0, 1}).y, -1.0f, 1.0f)));
}

// y of the lowest wheel, the ground is at 0
static float _lowest_wheel(const Aircraft& self) {
	float lowest = -1e6;
	for (int i = 0; i < 3; i++) {
		lowest = std::max(lowest, self.translation.y + (self.orientation * self.landing_gear.wheels[i]).y);
	}
	return lowest;
}

TEST_SUITE_TWICE(test_flight_free_fall) {
	World world {};
	auto& self = _flying(world, 5000, 0);
	_remove_air_forces(self);
	sim_advance(world, 10);
	mu_test(std::abs(self.velocity.y / (GRAVITY * 10) - 1) < 0.001f);
	mu_test(std::abs((self.translation.y + 5000) / (GRAVITY * 100 / 2) - 1) < 0.003f);
	mu_test(std::abs(self.velocity.x) + std::abs(self.velocity.z) < 0.001f);
}

// falls as fast as drag is the weight
TEST_SUITE_TWICE(test_flight_terminal_speed) {
	for (const float start_speed : {0.0f, 200.0f}) {
		World world {};
		auto& self = _flying(world, 6000, 0);
		_remove_air_forces(self);
		self.cd_consts.zero = 0.5f;
		self.velocity = {0, start_speed, 0};
		sim_advance(world, 40);
		const float expected = std::sqrt(2 * aircraft_mass_total(self) * GRAVITY
			/ (air_density_at(-self.translation.y) * 0.5f * self.wing_area));
		// a bit faster, because air gets denser on the way down
		mu_test(self.velocity.y > expected && self.velocity.y < 1.04f * expected);
	}
}

TEST_SUITE_TWICE(test_flight_energy) {
	for (const bool has_drag : {false, true}) {
		World world {};
		auto& self = _flying(world, 5000, 200);
		if (has_drag == false) {
			self.cd_consts.zero = self.cd_consts.induced = 0;
			self.cd_consts.wave_speed_from = self.cd_consts.wave_speed_to = 0;
		}

		// lift only changes the direction, so speed becomes height and the other way around
		const float start = _energy(self);
		float previous = start, highest = 0, lowest = 1e6;
		for (int i = 0; i < 200; i++) {
			self.controls.elevator = 0.4f * std::sin(i * 0.05f) - 0.1f;
			sim_advance(world, 0.1);
			const float energy = _energy(self);
			if (has_drag) {
				mu_test(energy < previous);
			} else {
				mu_test(std::abs(energy / start - 1) < 0.005f);
			}
			previous = energy;
			highest = std::max(highest, -self.translation.y);
			lowest = std::min(lowest, -self.translation.y);
		}
		mu_test(highest - lowest > 100);
	}
}

TEST_SUITE_TWICE(test_flight_same_at_30_60_and_240_hz) {
	const auto take_off = [](World& world, int fps) -> Aircraft& {
		auto& self = _parked(world);
		self.controls.wheel_brake = false;
		self.controls.throttle = 1;
		self.controls.trim = -0.5f;
		const int seconds = test_is_realistic ? 32 : 30; // the thrust of a real jet gets less when it moves
		for (int i = 0; i < seconds * fps; i++) {
			sim_advance(world, 1.0 / fps);
		}
		return self;
	};
	World fps30 {}, fps60 {}, fps240 {};
	const auto& a = take_off(fps30, 30);
	mu_test(a.translation.y < -10);
	for (const auto* other : {&take_off(fps60, 60), &take_off(fps240, 240)}) {
		// one step may be missing or too much, by rounding
		mu_test(glm::distance(a.translation, other->translation) < 1.1f * glm::length(a.velocity) * SIM_DT);
		mu_test(glm::distance(a.velocity, other->velocity) < 0.2f);
	}
}

TEST_SUITE_TWICE(test_flight_parked) {
	for (const char* dat : {"jet.dat", "tail_wheel.dat", "plane.dat", "light.dat"}) {
		World world {};
		auto& self = _parked(world, dat);
		for (int i = 0; i < 3; i++) {
			mu_test(std::abs((self.orientation * self.landing_gear.wheels[i]).y + self.translation.y) < 0.001f);
		}
		mu_test(self.current_aabb.min != self.current_aabb.max);

		self.controls.wheel_brake = false;
		self.controls.elevator = -1;
		self.controls.rudder = 1;
		const auto start = self.translation;
		const auto orientation = self.orientation;
		sim_advance(world, 10);
		mu_test(self.velocity == glm::vec3{});
		mu_test(self.angular_velocity == glm::vec3{});
		mu_test(glm::distance(self.translation, start) < 0.001f);
		mu_test(std::abs(glm::dot(self.orientation, orientation)) > 0.99999f);
		mu_test(self.should_be_parked == false);
	}

	World jet {}, tail_wheel {};
	mu_test(std::abs(_pitch(_parked(jet)) - glm::degrees(std::atan(-0.2f / 6))) < 0.01f); // short nose wheel
	mu_test(std::abs(_pitch(_parked(tail_wheel, "tail_wheel.dat")) - glm::degrees(std::atan(1 / 5.5f))) < 0.01f);
}

TEST_SUITE_TWICE(test_flight_touch_down) {
	for (const char* dat : {"jet.dat", "tail_wheel.dat"}) {
		for (const float sink : {0.5f, 2.0f, 20.0f}) {
			World world {};
			auto& self = _flying(world, 0, 0, dat);
			world.settings.handle_collision = sink <= 2; // more breaks it
			self.controls.gear = {1, 1};
			self.orientation = glm::angleAxis(self.landing_gear.rest_pitch, glm::vec3{1, 0, 0});
			self.translation.y = -self.landing_gear.rest_height - 0.2f;
			self.velocity = {0, sink, 0};

			float deepest = -10, bounce = 0;
			for (int i = 0; i < 600; i++) {
				sim_advance(world, SIM_DT);
				deepest = std::max(deepest, _lowest_wheel(self));
				bounce = std::max(bounce, deepest > 0 ? -_lowest_wheel(self) : 0);
			}
			mu_test(deepest > 0);
			mu_test(deepest < 0.5f + sink * SIM_DT); // TRAVEL of the suspension, and what a step moves
			mu_test(sink > 2 || bounce < 0.1f);
			mu_test(bounce < 1);
			mu_test(self.damage.taken == 0);
			mu_test(self.velocity == glm::vec3{});
			mu_test(std::abs(_lowest_wheel(self)) < 0.01f);
		}
	}
}

// falls on its wheels, whatever way it starts
TEST_SUITE_TWICE(test_flight_falls_on_wheels) {
	for (const char* dat : {"jet.dat", "tail_wheel.dat"}) {
		for (const float pitch : {-20.0f, 30.0f}) {
			for (const float bank : {-20.0f, 0.0f, 20.0f}) {
				World world {};
				auto& self = _flying(world, 3, 0, dat);
				world.settings.handle_collision = false; // some of these break it
				self.controls.gear = {1, 1};
				self.orientation = glm::angleAxis(pitch * DEGREE, glm::vec3{1, 0, 0}) * glm::angleAxis(bank * DEGREE, glm::vec3{0, 0, 1});
				sim_advance(world, 30);
				mu_test(self.velocity == glm::vec3{});
				mu_test(std::abs(_pitch(self) - glm::degrees(self.landing_gear.rest_pitch)) < 1);
				mu_test(std::abs(_lowest_wheel(self)) < 0.02f);
			}
		}
	}
}

// it breaks, but that's for others to decide, here it only has to stay above the ground
TEST_SUITE_TWICE(test_flight_crash) {
	for (const glm::vec3 degrees : {glm::vec3{0, 0, 180}, {0, -80, 0}, {30, -30, 90}, {0, 80, 0}, {0, -20, 150}}) {
		World world {};
		auto& self = _flying(world, 100, 0);
		world.settings.handle_collision = false;
		self.orientation = glm::quat_cast(transformation_matrix({}, degrees * DEGREE));
		self.velocity = {0, 60, 100};
		for (int i = 0; i < 90; i++) {
			sim_advance(world, 1);
			mu_test(self.translation.y < 0.5f);
		}
		mu_test(self.velocity == glm::vec3{});
	}
}

TEST_SUITE_TWICE(test_flight_belly_landing) {
	World wheels {}, belly {}, crash {};
	const auto slide = [](World& world, float gear, bool can_crash) -> Aircraft& {
		auto& self = _parked(world);
		world.settings.handle_collision = can_crash;
		self.controls.gear = {gear, gear};
		self.controls.wheel_brake = false;
		self.velocity = {0, 0, 50};
		sim_advance(world, 40);
		return self;
	};
	const auto& a = slide(wheels, 1, true);
	const auto& b = slide(belly, 0, false);
	mu_test(a.velocity.z > 5); // still rolls
	mu_test(b.velocity == glm::vec3{});
	mu_test(b.translation.z > 100 && b.translation.z < a.translation.z / 2);
	mu_test(b.translation.y > a.translation.y + 0.5f && b.translation.y < 0);

	const auto& c = slide(crash, 0, true);
	mu_test(c.damage.destroyed && c.damage.cause == DamageCause::GEAR_UP);
	mu_test(c.translation.z < 20); // it falls from its wheels first
}

TEST_SUITE_TWICE(test_flight_brakes) {
	World braked {}, rolling {};
	const auto land = [](World& world, bool brake) -> Aircraft& {
		auto& self = _parked(world);
		self.velocity = {0, 0, 60}; // REFVLAND
		self.controls.wheel_brake = brake;
		sim_advance(world, 60);
		return self;
	};
	const auto& a = land(braked, true);
	mu_test(a.velocity == glm::vec3{});
	mu_test(a.translation.z > 400 && a.translation.z < 800); // REFLNRWY
	mu_test(land(rolling, false).translation.z > 1.3f * a.translation.z);
}

TEST_SUITE_TWICE(test_flight_nose_wheel_steers) {
	World world {};
	auto& self = _parked(world);
	self.controls.wheel_brake = false;
	self.controls.throttle = 0.12f; // a bit more than what rolling needs
	self.velocity = {0, 0, 5};
	self.controls.rudder = 0.5f;
	sim_advance(world, 1);

	const float speed = glm::length(self.velocity);
	mu_test(speed > 3);
	const float turn_rate = speed * std::tan(0.5f * MAX_WHEEL_STEER_ANGLE) / 6; // 6 m between the wheels
	mu_test(std::abs(self.angular_velocity.y / turn_rate - 1) < 0.05f);
	const auto front = aircraft_angles(self).front;
	mu_test(front.x > 0.1f);
	mu_test(glm::dot(normalize_or_zero(self.velocity), front) > 0.99f); // rolls to where it looks, doesn't drift
	mu_test(std::abs(self.orientation.z) < 0.01f); // stays level

	// a standing aircraft doesn't turn
	self.velocity = {};
	self.controls.throttle = self.engine.speed_percent = 0;
	sim_advance(world, 1);
	const auto orientation = self.orientation;
	sim_advance(world, 5);
	mu_test(self.orientation == orientation);
}

// pulls from the beginning, the nose comes up when the air is fast enough
TEST_SUITE_TWICE(test_flight_take_off_by_trim) {
	for (const char* dat : {"jet.dat", "tail_wheel.dat"}) {
		World world {};
		auto& self = _parked(world, dat);
		self.controls.wheel_brake = false;
		self.controls.throttle = 1;
		self.controls.trim = -0.5f;
		const float landing_speed = dat[0] == 'j' ? 60 : 30;

		sim_advance(world, 2);
		mu_test(std::abs(_pitch(self) - glm::degrees(self.landing_gear.rest_pitch)) < 0.5f);
		int seconds = 0;
		for (; seconds < 60 && _lowest_wheel(self) > -10; seconds++) {
			for (int i = 0; i < 60; i++) {
				fixture_hold_pedals(self);
				sim_advance(world, SIM_DT);
			}
		}
		mu_test(seconds < 60);
		mu_test(aircraft_airspeed(self) > 0.7f * landing_speed && aircraft_airspeed(self) < 1.8f * landing_speed);
		mu_test(self.translation.z > 50 && self.translation.z < 1500);
		// the propeller pulls it to the left when the tail comes up, and these pedals follow one step later
		mu_test(std::abs(self.translation.x) < (self.is_realistic && dat[0] == 't' ? 10 : 0.1f));
	}
}

TEST_SUITE_TWICE(test_flight_wind) {
	// who flies in the wind only notices that the ground moves
	const glm::vec3 wind {7, 0, -12};
	World calm {}, windy {};
	windy.wind = wind;
	const auto fly = [](World& world, const glm::vec3& wind) -> Aircraft& {
		auto& self = _flying(world, 3000, 150);
		self.velocity += wind;
		self.controls.throttle = 0.8f;
		self.controls.elevator = -0.2f;
		self.controls.aileron = 0.1f;
		sim_advance(world, 10);
		return self;
	};
	const auto& a = fly(calm, {});
	const auto& b = fly(windy, wind);
	mu_test(glm::distance(a.velocity + wind, b.velocity) < 0.05f);
	mu_test(glm::distance(a.translation + wind * 10.0f, b.translation) < 0.5f);
	mu_test(std::abs(aircraft_airspeed(a) - aircraft_airspeed(b)) < 0.05f);
	mu_test(std::abs(aircraft_angle_of_attack(a) - aircraft_angle_of_attack(b)) < 0.05f);

	// brakes hold a parked one, and its speedometer shows the wind
	World parked {};
	parked.wind = {0, 0, -10};
	auto& c = _parked(parked);
	const auto start = c.translation;
	sim_advance(parked, 10);
	mu_test(c.velocity == glm::vec3{});
	mu_test(glm::distance(c.translation, start) < 0.001f);
	mu_test(std::abs(aircraft_airspeed(c) - (c.is_realistic ? glm::length(wind_at_height(parked, 0)) : 10)) < (c.is_realistic ? 2 : 0.001f)); // it's weaker near the ground, with gusts

	// head wind makes the way to take off shorter
	const auto distance = [](float wind) {
		World world {};
		world.wind = {0, 0, wind};
		auto& self = _parked(world);
		self.controls.wheel_brake = false;
		self.controls.throttle = 1;
		self.controls.trim = -0.5f;
		for (int i = 0; i < 600 && _lowest_wheel(self) > -1; i++) {
			sim_advance(world, 0.1);
		}
		return self.wheel_distance; // nobody steers, and near the ground the wind turns
	};
	mu_test(distance(-15) < (test_is_realistic ? 0.9f : 0.8f) * distance(0)); // of which 7 are left near the ground
	mu_test(distance(5) > distance(0));
}

TEST_SUITE(test_flight_ground_effect) {
	World world {};
	auto& self = _flying(world, 100, 60);
	mu_test(self.half_span == 5); // VAPORPO1
	const auto drag_at = [&](float altitude) { return aircraft_calc_drag_coeff(self, 10, 60, air_density_at(0), altitude); };
	const float zero = aircraft_calc_drag_coeff(self, 0, 60, air_density_at(0), 100);
	const float high = drag_at(1000) - zero;

	// half of the span above the ground -> (16h/b)^2/(1+(16h/b)^2) = 64/65
	mu_test(std::abs((drag_at(5) - zero) / high - 64 / 65.0f) < 0.001f);
	// b/16 above the ground -> 1/2
	mu_test(std::abs((drag_at(10 / 16.0f) - zero) / high - 0.5f) < 0.001f);
	mu_test(aircraft_calc_drag_coeff(self, 0, 60, air_density_at(0), 0) == zero);
}

// the same, but the wings make drag at 0 degrees already, because they lift there
TEST_SUITE_REALISTIC(test_flight_ground_effect_realistic) {
	World world {};
	auto& self = _flying(world, 100, 60);
	const auto drag_at = [&](float aoa, float altitude) { return aircraft_calc_drag_coeff(self, aoa, 60, air_density_at(0), altitude); };
	const float no_lift = aircraft_no_lift_aoa(self);
	const float zero = drag_at(no_lift, 100);
	mu_test(no_lift < -0.5f && drag_at(no_lift, 0) == zero && drag_at(0, 1000) > zero);
	for (const float aoa : {0.0f, 10.0f}) {
		const float high = drag_at(aoa, 1000) - zero;
		mu_test(std::abs((drag_at(aoa, 5) - zero) / high - 64 / 65.0f) < 0.002f);
		mu_test(std::abs((drag_at(aoa, 10 / 16.0f) - zero) / high - 0.5f) < 0.002f);
	}
}

// drag is all that the engine can do at MAXSPEED, and nothing else changes below CRITSPED. See test_realism_drag for the realistic one
TEST_SUITE(test_flight_max_speed) {
	World world {};
	auto& self = _flying(world, 5000, 200);
	const auto drag_at = [&](float speed) {
		return aircraft_calc_drag_coeff(self, 0, speed, air_density_at(5000), 5000) * 0.5f * air_density_at(5000) * speed * speed * self.wing_area;
	};
	const float critical = 850 / 3.6f, max = 1200 / 3.6f;
	mu_test(std::abs(drag_at(critical) / drag_at(100) - std::pow(critical / 100, 2.0f)) < 0.01f);
	mu_test(std::abs(drag_at(max) / aircraft_calc_thrust(self, 1, true, max, air_density_at(5000)) - 1) < 0.01f);
	for (float speed = 100; speed < 600; speed += 1) {
		mu_test(drag_at(speed + 1) > drag_at(speed));
	}

	self.controls.throttle = self.engine.speed_percent = 1;
	self.controls.afterburner = true;
	for (int i = 0; i < 3000; i++) {
		// weightless, so it doesn't need a pilot
		self.velocity = {0, 0, glm::length(self.velocity)};
		self.orientation = {1, 0, 0, 0};
		self.translation.y = -5000;
		self.mass.fuel = 1000;
		sim_advance(world, 0.1);
	}
	mu_test(std::abs(glm::length(self.velocity) / max - 1) < 0.02f);
}

TEST_SUITE_TWICE(test_flight_stall) {
	World world {};
	auto& self = _flying(world, 3000, 100);
	const auto lift = [&](float aoa) { return aircraft_calc_lift_coeff(self, aoa); };

	// CRITAOAP 20, FLATCLR1 5, CLDECAY1 10
	mu_test(lift(20) > lift(19));
	mu_test(almost_equal(lift(25), lift(20)));
	mu_test(almost_equal(lift(30), lift(20) / 2));
	mu_test(lift(35) == 0 && lift(90) == 0);
	// CRITAOAM -15, FLATCLR2 2, CLDECAY2 8
	mu_test(lift(-15) < lift(-14));
	mu_test(almost_equal(lift(-17), lift(-15)));
	mu_test(almost_equal(lift(-21), lift(-15) / 2));
	mu_test(lift(-25) == 0);
	// MAXCDAOA 45
	const auto drag = [&](float aoa) { return aircraft_calc_drag_coeff(self, aoa, 100, air_density_at(3000), 3000); };
	mu_test(drag(45) > drag(40));
	mu_test(drag(45) == drag(80));

	// falls flat, but the tail turns the nose to the wind, and then it flies again
	self.velocity = {0, 30, 1};
	mu_test(aircraft_angle_of_attack(self) > 80);
	sim_advance(world, 20);
	mu_test(std::abs(aircraft_angle_of_attack(self)) < 20);
	mu_test(aircraft_airspeed(self) > 60);
}

// PSTMSPD1 20, PSTMSPD2 60, PSTMPWR1 0.2, PSTMPWR2 0.8, PSTMPTCH 40
TEST_SUITE_TWICE(test_flight_thrust_turns) {
	const auto turn_rates = [](float speed, float power, float AircraftControls::* control, float position) { // degrees/s
		World world {};
		auto& self = _flying(world, 3000, speed);
		self.maneuver.speed_min = 1000; // controls do nothing
		self.maneuver.speed_full = 2000;
		self.controls.throttle = self.engine.speed_percent = power;
		self.controls.*control = position;
		for (int i = 0; i < 60; i++) {
			self.velocity = {0, 0, speed};
			self.orientation = {1, 0, 0, 0};
			sim_advance(world, SIM_DT);
		}
		return glm::degrees(self.angular_velocity);
	};
	const auto turn_rate = [&](float speed, float power) {
		return turn_rates(speed, power, &AircraftControls::elevator, -1).x;
	};
	mu_test(std::abs(turn_rate(10, 1) - 40) < 3);
	mu_test(std::abs(turn_rate(10, 0.5f) - 20) < 2);
	mu_test(std::abs(turn_rate(40, 1) - 20) < 2);
	mu_test(std::abs(turn_rate(10, 0.1f)) < 0.1f);
	mu_test(std::abs(turn_rate(70, 1)) < 0.1f);

	// PSTMYAW_ and PSTMROLL of jet.dat, to the right
	World world {};
	const auto rates = glm::degrees(_parked(world).maneuver.hover_omega);
	mu_test(rates.y > 5 && rates.z > 5);
	mu_test(std::abs(turn_rates(10, 1, &AircraftControls::rudder, 1).y / rates.y - 1) < 0.1f);
	mu_test(std::abs(turn_rates(10, 1, &AircraftControls::aileron, 1).z / rates.z - 1) < 0.1f);
}

// Straight up, as a Harrier with its nozzles down. The air comes from above then, and the tail must not turn it over.
TEST_SUITE_TWICE(test_flight_vertical_take_off) {
	const auto take_off = [](World& world) -> Aircraft& {
		auto& self = _parked(world);
		self.engine.nozzle_dirs[1] = {0, -1, 0};
		self.controls.nozzle = {1, 1};
		self.engine.thrust_mili = 1.25f * aircraft_mass_total(self) * GRAVITY;
		self.engine.thrust_abrn = 0;
		self.maneuver.hover_omega = glm::vec3{10 * DEGREE};
		self.maneuver.hover_speeds = self.maneuver.hover_powers = {};
		self.controls.throttle = self.engine.speed_percent = 1;
		return self;
	};

	World alone {}, flown {};
	auto& a = take_off(alone);
	const float pitch = _pitch(a);
	for (int i = 0; i < 40; i++) {
		sim_advance(alone, 1);
		mu_test(std::abs(_pitch(a) - pitch) < 3);
	}
	mu_test(a.translation.y < -200);

	// the stick still turns it, both ways
	auto& b = take_off(flown);
	sim_advance(flown, 20);
	b.controls.elevator = 1;
	sim_advance(flown, 1);
	const float nose_down = _pitch(b);
	mu_test(nose_down < pitch - 5 && nose_down > pitch - 11);
	b.controls.elevator = -1;
	sim_advance(flown, 1.5);
	mu_test(_pitch(b) > nose_down + 7);

	// nozzles to the back again, then it flies on its wings
	b.controls.elevator = 0;
	b.orientation = {1, 0, 0, 0};
	b.angular_velocity = {};
	b.velocity = {0, 0, 80};
	b.controls.nozzle.command = 0;
	sim_advance(flown, 10);
	mu_test(std::abs(aircraft_angle_of_attack(b)) < 2);
}

// One key turns the nozzles all the way to the back. They wait for the wings, and the pilot only has to lift the nose.
TEST_SUITE_TWICE(test_flight_from_hover_to_wings) {
	World world {};
	auto& self = _parked(world);
	self.has.nozzle = true;
	self.engine.nozzle_dirs[1] = {0, -1, 0};
	self.engine.thrust_mili = 1.25f * aircraft_mass_total(self) * GRAVITY;
	self.maneuver.hover_omega = glm::vec3{10 * DEGREE};
	self.translation = {0, -100, 0};
	self.controls.gear = {0, 0};
	self.controls.nozzle = {1, 1};
	self.controls.throttle = self.engine.speed_percent = 1;
	sim_advance(world, 2);
	// it hangs on its nozzles, the pilot feels his weight
	mu_test(std::abs(aircraft_load_factor(self) - 1) < 0.3f);

	self.controls.nozzle.command = 0;
	sim_advance(world, 5);
	mu_test(self.controls.nozzle.actual > 0); // else it would be there after 2 or 3 seconds
	float lowest = -self.translation.y;
	for (int i = 0; i < 60 * 30; i++) {
		self.controls.elevator = clamp(0.1f * (_pitch(self) - 9), -1.0f, 1.0f);
		sim_advance(world, SIM_DT);
		lowest = std::min(lowest, -self.translation.y);
	}
	mu_test(self.controls.nozzle.actual == 0);
	mu_test(lowest > 75 && !self.damage.destroyed);
	mu_test(aircraft_airspeed(self) > aircraft_stall_speed(self, air_density_at(0)));

	// Page Up and full throttle, and nobody touches the stick
	for (const float altitude : {40.0f, 100.0f}) {
		World other {};
		auto& harrier = _parked(other);
		other.camera.aircraft = &harrier;
		harrier.has.nozzle = true;
		harrier.engine.nozzle_dirs[1] = {0, -1, 0};
		harrier.engine.thrust_mili = 1.25f * aircraft_mass_total(harrier) * GRAVITY;
		harrier.maneuver.hover_omega = glm::vec3{10 * DEGREE};
		harrier.translation = {0, -altitude, 0};
		harrier.controls.gear = {0, 0};
		harrier.controls.nozzle = {1, 1};
		harrier.controls.throttle = harrier.engine.speed_percent = 0.8f;
		sim_advance(other, 2);
		other.events.nozzle_to_cruise = true;
		other.events.throttle_increase = true;
		float lowest = altitude;
		for (int i = 0; i < 40; i++) {
			sim_advance(other, 1);
			lowest = std::min(lowest, -harrier.translation.y);
			mu_test(harrier.controls.elevator == 0 && _pitch(harrier) > -5 && _pitch(harrier) < 30);
		}
		mu_test(harrier.controls.nozzle.actual == 0 && !harrier.damage.destroyed);
		mu_test(lowest > altitude - 15 && -harrier.translation.y > altitude);
	}

	// on the ground they turn at once
	auto& parked = _parked(world);
	parked.has.nozzle = true;
	parked.controls.nozzle = {0, 1};
	sim_advance(world, 5);
	mu_test(parked.controls.nozzle.actual == 0);
}

// who has the stick at its end gets as many g as CATEGORY allows, at any speed, and what is trimmed for less stays the same
TEST_SUITE_TWICE(test_flight_g_limit) {
	for (const auto& [elevator, speed] : {std::pair{-1.0f, 100.0f}, {-1, 200}, {-1, 330}, {0, 330}, {1, 200}, {1, 330}}) {
		World world {};
		auto& self = _flying(world, 1000, speed);
		const float allowed = self.crash.load_max / LOAD_BREAKS;
		self.controls.elevator = elevator;
		float highest = 0, lowest = 0;
		for (int i = 0; i < 360; i++) {
			self.velocity = glm::normalize(self.velocity) * speed;
			sim_advance(world, SIM_DT);
			const float load = aircraft_load_factor(self);
			highest = std::max(highest, i > 30 ? load : 0);
			lowest = std::min(lowest, i > 30 ? load : 0);
		}
		mu_test(highest < 1.1f * allowed);
		mu_test(lowest > -0.4f * 1.1f * allowed);
		if (speed >= 200) {
			mu_test(elevator >= 0 || highest > 0.9f * allowed);
			mu_test(elevator <= 0 || lowest < -0.4f * 0.9f * allowed);
		}
	}
}

// the air pushes the side that it blows on
TEST_SUITE_TWICE(test_flight_side_force) {
	for (const float side : {-20.0f, 20.0f}) {
		World world {};
		auto& self = _flying(world, 3000, 150);
		self.velocity.x = side;
		sim_advance(world, SIM_DT);
		mu_test(aircraft_side(self).x * side < 0);
		mu_test(std::abs(self.velocity.x) < std::abs(side));
	}
}

// wheels hold the wings level
TEST_SUITE_TWICE(test_flight_ailerons_on_the_ground) {
	World world {};
	auto& self = _parked(world);
	self.controls.wheel_brake = false;
	self.velocity = {0, 0, 50}; // fast enough for them, but too slow to fly
	self.controls.aileron = 1;
	for (int i = 0; i < 60; i++) {
		sim_advance(world, SIM_DT);
		mu_test(aircraft_on_ground(self));
		mu_test(std::abs((self.orientation * glm::vec3{1, 0, 0}).y) < 0.01f);
	}
}

TEST_SUITE_TWICE(test_flight_fixed_gear) {
	World jet {}, fixed {};
	auto& a = _parked(jet);
	auto& b = _parked(fixed, "tail_wheel.dat");
	for (auto* self : {&a, &b}) {
		self->translation.y -= 1000;
		self->forces.ground = 0;
		self->controls.gear.command = 0;
	}
	sim_advance(jet, 1);
	sim_advance(fixed, 1);
	mu_test(a.controls.gear.actual < 1);
	mu_test(b.controls.gear.actual == 1);
}

// Nobody can fold the gear that the aircraft stands on, parked or fast. It has to be asked again in the air.
TEST_SUITE(test_flight_gear_stays_down_on_the_ground) {
	for (const float speed : {0, 5, 60}) {
		World world {};
		auto& self = _parked(world);
		self.velocity.z = speed;
		self.controls.gear.command = 0;
		sim_advance(world, 5);
		mu_test(aircraft_on_ground(self) && !self.damage.destroyed);
		mu_test(self.controls.gear.command == 1 && self.controls.gear.actual == 1);

		self.translation.y -= 1000;
		sim_advance(world, 1);
		mu_test(self.controls.gear.actual == 1);
		self.controls.gear.command = 0;
		sim_advance(world, 1);
		mu_test(self.controls.gear.command == 0 && self.controls.gear.actual < 1);
	}

	// and it doesn't lift who lies on his belly
	World world {};
	auto& self = _parked(world);
	self.controls.gear = {0, 0};
	sim_advance(world, 5);
	mu_test(aircraft_on_ground(self) && self.controls.gear.command == 0 && self.controls.gear.actual == 0);
}

// a fighter doesn't roll on for half a turn after the key is released
TEST_SUITE_TWICE(test_flight_roll_stops) {
	World world {};
	auto& self = _flying(world, 3000, 150);
	const auto bank = [&] { return std::abs(attitude_from_orientation(self.orientation).bank); };
	world.camera.aircraft = &self;
	world.events.stick_right = true;
	sim_advance(world, 1);
	const float released = bank(), rate = std::abs(self.angular_velocity.z);
	mu_test(released > 20 && rate > 60 * DEGREE);
	world.events.stick_right = false;
	sim_advance(world, 0.7f);
	mu_test(std::abs(self.angular_velocity.z) < 0.1f * rate);
	mu_test(bank() > released && bank() < released + 25);
}

// INITSPED, CTLTHROT and CTLLDGEA of .stp
TEST_SUITE_TWICE(test_flight_start) {
	World world {};
	auto& self = _parked(world);
	aircraft_set_start(self, StartInfo {
		.position = {100, -1000, 200}, .attitude = {90 * DEGREE, 0, 0}, .speed = 150, .throttle = 0.7f, .landing_gear_is_out = false,
	});
	sim_advance(world, SIM_DT);
	mu_test(std::abs(glm::length(self.velocity) - 150) < 0.5f);
	mu_test(glm::dot(normalize_or_zero(self.velocity), aircraft_angles(self).front) > 0.999f);
	mu_test(almost_equal(self.controls.throttle, 0.7f) && almost_equal(self.engine.speed_percent, 0.7f));
	mu_test(self.controls.gear.actual == 0);
	mu_test(std::abs(self.translation.y + 1000) < 1);

	// a field says 1 m above the ground, whatever the size of the aircraft
	aircraft_set_start(self, StartInfo { .position = {0, -1, 0}, .attitude = {90 * DEGREE, 0, 0} });
	sim_advance(world, SIM_DT);
	mu_test(self.velocity == glm::vec3{});
	mu_test(self.controls.throttle == 0 && self.engine.speed_percent == 0);
	mu_test(self.controls.gear.actual == 1);
	mu_test(std::abs(self.translation.y + self.landing_gear.rest_height) < 0.001f);
	mu_test(std::abs(aircraft_angles(self).front.x) > 0.99f);

	// but nobody pulls down who starts in the air, even if it doesn't move
	aircraft_set_start(self, StartInfo { .position = {0, -50, 0} });
	sim_advance(world, SIM_DT);
	mu_test(std::abs(self.translation.y + 50) < 0.1f);
}

// The player doesn't touch the stick for two minutes. Starts of sceneries are as fast as jets, a light aircraft begins at its MAXSPEED.
TEST_SUITE_TWICE(test_flight_start_is_trimmed) {
	for (const float wind : {0.0f, -15.0f, 15.0f}) {
		for (const auto& [dat, speed, speed_shown] : {std::tuple{"jet.dat", 120.0f, 120.0f}, {"jet.dat", 200.0f, 200.0f},
			{"plane.dat", 140.0f, 140.0f}, {"light.dat", 136.0f, 250 / 3.6f}}) {
			World world {};
			auto& self = _parked(world, dat);
			world.camera.aircraft = &self;
			world.wind = {0, 0, wind};
			aircraft_set_start(self, StartInfo { .position = {0, -3000, 0}, .speed = speed, .throttle = 0.6f, .landing_gear_is_out = false });
			sim_advance(world, SIM_DT);
			mu_test(std::abs(aircraft_airspeed(self) - speed_shown) < 1); // whatever the wind is
			mu_test(std::abs(self.velocity.y) < 0.5f);
			for (int i = 0; i < 120; i++) {
				sim_advance(world, 1);
				mu_test(std::abs(self.velocity.y) < 6 && std::abs(self.translation.y + 3000) < 100);
			}

			// the next start is on the ground, without the trim of the last one
			aircraft_set_start(self, StartInfo { .position = {0, -1, 0} });
			mu_test(self.controls.trim == 0);
		}
	}
}

// Who lets go of the stick goes on to where he flies, faster or slower.
TEST_SUITE_TWICE(test_flight_trims_itself) {
	const auto path = [](const Aircraft& self) { return glm::degrees(std::asin(-self.velocity.y / glm::length(self.velocity))); };
	World world {};
	auto& self = _flying(world, 1000, 150);
	world.camera.aircraft = &self;
	self.controls.throttle = self.engine.speed_percent = 1;
	world.events.stick_back = true;
	while (path(self) < 8) {
		sim_advance(world, SIM_DT);
	}
	world.events.stick_back = false;
	sim_advance(world, 5);
	const float climb = path(self);
	mu_test(climb > 7 && climb < 25); // the stick needs some time to go back
	for (int i = 0; i < 20; i++) {
		sim_advance(world, 1);
		mu_test(std::abs(path(self) - climb) < 2);
	}

	// nobody can climb without an engine, it doesn't stall but comes down softly
	world.events.throttle_to_idle = true;
	for (int i = 0; i < 120 && !aircraft_on_ground(self); i++) {
		sim_advance(world, 1);
		mu_test(aircraft_angle_of_attack(self) < self.cl_consts.aoa_crit_pos);
	}

	// the keys of the trim end that, until the next start
	auto& other = _flying(world, 1000, 150);
	world.camera.aircraft = &other;
	other.trims_itself = true;
	world.events.trim_down = true;
	sim_advance(world, SIM_DT);
	world.events.trim_down = false;
	const float trim = other.controls.trim;
	sim_advance(world, 5);
	mu_test(!other.trims_itself && other.controls.trim == trim);
	aircraft_set_start(other, StartInfo { .position = {0, -1000, 0}, .speed = 150 });
	mu_test(other.trims_itself);
	sim_advance(world, SIM_DT);

	// and a computer has its own trim
	pilot_command(other, {.task = PilotTask::HEADING, .altitude = 1000, .speed = 150});
	const float before = other.controls.trim;
	sim_advance(world, 5);
	mu_test(other.controls.trim == before);
}

TEST_SUITE_TWICE(test_flight_propeller) {
	World world {};
	const auto& self = _parked(world, "tail_wheel.dat");
	mu_test(self.engine.propellers.size() == 1);
	const auto& propeller = self.engine.propellers[0];
	const float sea = air_density_at(0);
	const float power = 400 * 745.7f, disk = 3.1416f * 1.15f * 1.15f;

	// the best that a disk of air can do with that power: P = T * (T/(2*density*disk))^0.5
	const float ideal = std::pow(power * std::sqrt(2 * sea * disk), 2 / 3.0f);
	const float standing = propeller_calc_thrust(propeller, 1, 0, sea);
	mu_test(standing > 0.4f * ideal && standing < ideal);

	float previous = standing;
	for (float speed = 5; speed <= 120; speed += 5) {
		const float thrust = propeller_calc_thrust(propeller, 1, speed, sea);
		mu_test(thrust < previous);
		mu_test(thrust * speed < power);
		previous = thrust;
	}
	mu_test(propeller_calc_thrust(propeller, 1, 60, sea) * 60 > 0.6f * power);

	previous = -1e6;
	for (float throttle = 0; throttle <= 1; throttle += 0.1f) {
		const float thrust = propeller_calc_thrust(propeller, throttle, 30, sea);
		mu_test(thrust > previous);
		previous = thrust;
	}
	mu_test(propeller_calc_thrust(propeller, 0, 80, sea) < 0); // the air has to turn it
	mu_test(propeller_calc_thrust(propeller, 1, 30, air_density_at(5000)) < propeller_calc_thrust(propeller, 1, 30, sea));
	mu_test(aircraft_calc_thrust(self, 1, false, 30, sea) == propeller_calc_thrust(propeller, 1, 30, sea));
}

TEST_SUITE_TWICE(test_flight_malformed_gear) {
	World world {};
	auto& self = _parked(world, "broken_gear.dat");
	mu_test(self.landing_gear.rest_height > 0.5f && self.landing_gear.rest_height < 3);
	mu_test(self.friction_coeff > 0);
	sim_advance(world, 5);
	mu_test(self.velocity == glm::vec3{});

	self.controls.wheel_brake = false;
	self.controls.throttle = 1;
	self.controls.elevator = -1;
	for (int i = 0; i < 60; i++) {
		sim_advance(world, 1);
		mu_test(std::isfinite(glm::length(self.translation) + glm::length(self.velocity) + self.orientation.w));
	}
}

// falls back to PROPELLR
TEST_SUITE_TWICE(test_flight_malformed_propeller) {
	World world {};
	const auto dat = _parked(world, "tail_wheel.dat").dat;
	mu_test(propellers_from_dat(dat).size() == 1);

	const auto with = [&](const char* key, const char* value) {
		auto changed = dat;
		changed.map[key] = value;
		return propellers_from_dat(changed).size();
	};
	mu_test(with("NREALPRP", "0") == 0);
	mu_test(with("NREALPRP", "-1") == 0);
	mu_test(with("NREALPRP", "1000000000") == 0);
	mu_test(with("NREALPRP", "many") == 0);
	mu_test(with("REALPROP 0 CL", "0deg 0.2") == 0);
	mu_test(with("REALPROP 0 CL", "5deg 0.2 5deg 1.0") == 0);
	mu_test(with("REALPROP 0 LIFTCENTER", "0m") == 0);
	mu_test(with("REALPROP 0 MAXPOWER", "") == 0);
}
