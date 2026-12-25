// Stalls and spins, and the buffet before them. See "Stall and spin" in docs/realism.md.
#include "tests/fixtures.h"
#include "tests/test.h"

// the jet of the fixtures flies level and slowly, 3 km high with an idle engine. Its stick goes 3 degrees beyond the stall
static Aircraft& _slow(World& world, float altitude = 3000) {
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircrafts[0].aircraft_template.dat = fixture_path("aircraft/jet.dat");
	sim_advance(world, SIM_DT);
	auto& self = world.aircrafts[0];
	self.maneuver.pitch_input_max = self.cl_consts.aoa_crit_pos + 3;
	self.translation = {0, -altitude, 0};
	self.orientation = {1, 0, 0, 0};
	self.velocity = {0, 0, 1.1f * aircraft_stall_speed(self, air_density_at(altitude))};
	self.controls.gear = {0, 0};
	self.forces.ground = 0; // it was parked
	self.controls.throttle = self.engine.speed_percent = 0;
	return self;
}

static float _bank(const Aircraft& self) { // degrees, +ve -> right wing down
	return attitude_from_orientation(self.orientation).bank;
}

// radians/s around where it flies to, +ve -> right wing down
static float _around(const Aircraft& self) {
	return glm::dot(self.orientation * self.angular_velocity, glm::normalize(self.velocity - self.wind));
}

// turns around where it flies to
static float _fly(World& world, float seconds, float elevator, float rudder, float aileron = 0) {
	auto& self = world.aircrafts[0];
	float turns = 0;
	for (float t = 0; t < seconds; t += SIM_DT) {
		self.controls.elevator = elevator;
		self.controls.rudder = rudder;
		self.controls.aileron = aileron;
		sim_advance(world, SIM_DT);
		turns += SIM_DT * _around(self) / RADIANS_MAX;
	}
	return turns;
}

// a spin: turns around where it flies to, turns of the nose seen from above, and the greatest airspeed in parts of that of a stall
struct Spin {
	float turns, heading, speed;
};

static Spin _spin(World& world, float seconds, float rudder) {
	auto& self = world.aircrafts[0];
	Spin spin {};
	for (float t = 0; t < seconds; t += SIM_DT) {
		const float before = heading_of(aircraft_angles(self).front);
		spin.turns += _fly(world, SIM_DT, -1, rudder);
		spin.heading += angle_between(before, heading_of(aircraft_angles(self).front)) / RADIANS_MAX;
		spin.speed = std::max(spin.speed, aircraft_airspeed(self) / aircraft_stall_speed(self, air_density_at(-self.translation.y)));
	}
	return spin;
}

static bool _is_stalled(const Aircraft& self) {
	const float aoa = aircraft_angle_of_attack(self);
	return aoa > self.cl_consts.aoa_crit_pos || aoa < self.cl_consts.aoa_crit_neg;
}

static bool _is_out(const Aircraft& self) {
	return !_is_stalled(self) && std::abs(_around(self)) < 0.3f;
}

// Nobody lets go at once: with the stick and the rudder where they are for so many seconds it mustn't stall again, nor upside down.
static bool _stays_out(World& world, float seconds, float elevator, float rudder) {
	for (float t = 0; t < seconds; t += SIM_DT) {
		_fly(world, SIM_DT, elevator, rudder);
		if (_is_stalled(world.aircrafts[0])) {
			return false;
		}
	}
	return true;
}

TEST_SUITE_REALISTIC(test_spin) {
	for (const float side : {-1.0f, 1.0f}) {
		// by hand, by the stick alone, and by letting go of all, also where the mouse has left the ailerons a little to one side
		for (const auto& [elevator, rudder, aileron, longest] : {std::tuple{1.0f, -1.0f, 0.0f, 2.0f}, {1.0f, 0.0f, 0.0f, 3.0f}, {0.0f, 0.0f, 0.0f, 5.0f},
				{0.0f, 0.0f, 0.05f, 5.0f}, {0.0f, 0.0f, -0.05f, 5.0f}}) {
			World world {};
			auto& self = _slow(world, 6000);
			const auto spin = _spin(world, 20, side);
			mu_test(spin.turns * side > 2 && spin.heading * side > 1);
			mu_test(spin.speed < 1.5f); // it falls, and doesn't dive
			mu_test(aircraft_angle_of_attack(self) > self.cl_consts.aoa_crit_pos);
			mu_test(self.forces.buffet == 1);
			float turns = 0, seconds = 0;
			while (!_is_out(self) && seconds < 20) {
				turns += _fly(world, SIM_DT, elevator, side * rudder, aileron);
				seconds += SIM_DT;
			}
			mu_test(seconds < longest && std::abs(turns) < 2);
			mu_test(_stays_out(world, 5, elevator, side * rudder));
			mu_test(std::abs(_fly(world, 5, 0, 0)) < 0.5f && _is_out(self)); // and stays out of it
		}
	}
}

// Everybody hangs to the left, but one only sees it in a stall. With a limiter there is none.
TEST_SUITE_REALISTIC(test_spin_by_the_stick_alone) {
	World world {};
	auto& self = _slow(world);
	_fly(world, 6, -1, 0);
	mu_test(_bank(self) < -10);

	World other {};
	auto& limited = _slow(other);
	limited.maneuver.pitch_input_max = 18; // CRITAOAP 20
	float highest = 0;
	for (int i = 0; i < 20 * 60; i++) {
		_fly(other, SIM_DT / 2, -1, 0);
		highest = std::max(highest, aircraft_angle_of_attack(limited));
	}
	mu_test(highest > 17 && highest < 20 && std::abs(_bank(limited)) < 0.1f);

	// and nobody at all stalls by the stick forward, not even one half and with a full rudder
	for (const float rudder : {0.0f, 1.0f, -1.0f}) {
		World down {};
		auto& self = _slow(down, 6000);
		float turns = 0;
		for (int i = 0; i < 10 * 60; i++) {
			turns += _fly(down, SIM_DT / 2, 1, rudder);
			mu_assert(!_is_stalled(self));
		}
		mu_test(aircraft_angle_of_attack(self) < 0.5f * self.cl_consts.aoa_crit_neg && std::abs(turns) < 0.5f);
	}
}

// what full right aileron and right rudder do to a flight that is so many degrees beyond the stall, radians/s^2
static glm::vec3 _by_stick(float beyond, float aileron, float rudder) {
	World world {};
	auto& self = _slow(world);
	const float aoa = glm::radians(self.cl_consts.aoa_crit_pos + beyond);
	const auto start = self;
	glm::vec3 omega[2];
	for (int i = 0; i < 2; i++) {
		self.translation = start.translation;
		self.orientation = start.orientation;
		self.angular_velocity = {};
		self.velocity = 1.2f * start.velocity.z * glm::vec3{0, std::sin(aoa), std::cos(aoa)};
		_fly(world, SIM_DT / 2, 0, i * rudder, i * aileron);
		omega[i] = self.angular_velocity / (float) SIM_DT;
	}
	return omega[1] - omega[0];
}

TEST_SUITE_REALISTIC(test_spin_ailerons) {
	const float before = _by_stick(-8, 1, 0).z, at = _by_stick(0.5f, 1, 0).z, deep = _by_stick(4, 1, 0).z;
	mu_test(before > 0 && at < 0.7f * before && deep < 0);
	mu_test(_by_stick(4, 0, 1).y > 0.5f * _by_stick(-8, 0, 1).y);
}

// Between MANESPD1 and MANESPD2 ailerons do only a part of what they can, so they also stall less than that.
TEST_SUITE_REALISTIC(test_spin_ailerons_of_the_slow) {
	World world {};
	auto& self = _slow(world);
	const float speed = self.velocity.z;
	self.maneuver.speed_min = 0.8f * speed;
	self.maneuver.speed_full = 2.5f * speed;
	self.maneuver.roll_input_max = 270; // as that of a fighter
	const float aoa = glm::radians(0.9f * self.cl_consts.aoa_crit_pos);
	self.velocity = speed * glm::vec3{0, std::sin(aoa), std::cos(aoa)};
	for (int i = 0; i < 60; i++) {
		_fly(world, SIM_DT / 2, -0.9f, 0, 1);
		mu_assert(self.angular_velocity.z > 0);
	}
	mu_test(_bank(self) > 10);
}

// In a tail slide the angle of attack is 180 degrees for one half and -180 for the other. That is nearly the same and nobody turns by it.
TEST_SUITE_REALISTIC(test_spin_backwards) {
	World world {};
	auto& self = _slow(world);
	for (const float aoa : {179.9f, -179.9f}) {
		self.orientation = {1, 0, 0, 0};
		self.angular_velocity = {0, 0, 0.1f};
		self.velocity = 60.0f * glm::vec3{0, std::sin(glm::radians(aoa)), std::cos(glm::radians(aoa))};
		sim_advance(world, SIM_DT);
		mu_test(std::abs(self.forces.airlift) < 0.1f * self.forces.dynamic);
		mu_test(std::abs(self.angular_velocity.z) < 0.2f);
	}
}

// Where thrust turns it (PSTM*, as in an F-22) it does so with that rate, whatever the wings do.
TEST_SUITE_REALISTIC(test_spin_on_thrust) {
	World world {};
	auto& self = _slow(world, 6000);
	self.controls.throttle = self.engine.speed_percent = 1;
	self.maneuver.hover_speeds = {200, 300};
	self.maneuver.hover_omega = glm::radians(glm::vec3{90, 90, 90});
	float fastest = 0;
	for (int i = 0; i < 20 * 60; i++) {
		_fly(world, SIM_DT / 2, -1, -1);
		fastest = std::max(fastest, glm::length(self.angular_velocity));
	}
	mu_test(fastest < 4);
}

TEST_SUITE_REALISTIC(test_spin_buffet) {
	World world {};
	auto& self = _slow(world);
	const auto buffet_at = [&](float aoa) { // degrees
		self.orientation = {1, 0, 0, 0};
		self.angular_velocity = {};
		self.velocity = 60.0f * glm::vec3{0, std::sin(glm::radians(aoa)), std::cos(glm::radians(aoa))};
		sim_advance(world, SIM_DT);
		return self.forces.buffet;
	};
	for (const float crit : {self.cl_consts.aoa_crit_pos, self.cl_consts.aoa_crit_neg}) {
		mu_test(buffet_at(0.5f * crit) == 0 && buffet_at(0.78f * crit) == 0);
		mu_test(buffet_at(0.9f * crit) > 0.3f && buffet_at(0.9f * crit) < 0.7f);
		mu_test(buffet_at(1.2f * crit) == 1);
	}
	aircraft_damage(world, 0, 1e9f, DamageCause::GROUND, self.translation); // and a wreck has none
	mu_test(self.damage.destroyed && self.forces.buffet == 0);
}

TEST_SUITE_REALISTIC(test_spin_buffet_on_the_ground) {
	World world {};
	fixture_world_init(world);
	auto& self = world.aircrafts[0];
	sim_advance(world, 1);
	world.wind = {0, -10, -15}; // a gust from below
	sim_advance(world, SIM_DT);
	mu_test(aircraft_angle_of_attack(self) > self.cl_consts.aoa_crit_pos);
	mu_test(aircraft_on_ground(self) && self.forces.buffet == 0);
}

// with the switch off nobody spins, both halves are always the same
TEST_SUITE(test_spin_off) {
	World world {};
	auto& self = _slow(world);
	_fly(world, 6, -1, 0);
	mu_test(aircraft_angle_of_attack(self) > self.cl_consts.aoa_crit_pos);
	mu_test(self.forces.buffet == 0 && std::abs(_bank(self)) < 0.1f);
	const float turns = _fly(world, 20, -1, -1);
	mu_test(std::abs(turns) < 1);
}

// The trim holds no wing in a stall, and never asks for more than one that flies.
TEST_SUITE_REALISTIC(test_spin_trim) {
	World world {};
	auto& self = _slow(world, 6000);
	world.camera.aircraft = &self;
	mu_test(self.trims_itself);
	const float speed = self.velocity.z;
	const auto trimmed = [&](float aoa, float before = 0) { // what one step does to a trim
		self.orientation = {1, 0, 0, 0};
		self.angular_velocity = {};
		self.velocity = speed * glm::vec3{0, std::sin(glm::radians(aoa)), std::cos(glm::radians(aoa))};
		self.controls.trim = before;
		self.controls.elevator = 0;
		self.climb_held = 0;
		sim_advance(world, SIM_DT);
		return self.controls.trim;
	};
	mu_test(trimmed(10) != 0 && self.climb_held);
	mu_test(trimmed(25) == 0 && !self.climb_held);  // CRITAOAP 20
	mu_test(trimmed(-20) == 0 && !self.climb_held); // CRITAOAM -15
	mu_test(trimmed(25, -0.8f) > -0.8f && trimmed(-20, 0.8f) < 0.8f); // back to the middle

	// as in a B747, where 80% of what the stick can ask for is beyond the stall
	self.maneuver.pitch_input_max = 40;
	mu_test(almost_equal(aircraft_stick_aoa(self, -aircraft_trim_for_aoa(self, 90)), 0.8f * 20));
}

// degrees, the most of a computer that wants far more than the wings can do, from one side to the other
static float _highest_of_pilot(float gusts) {
	World world {};
	auto& self = _slow(world, 6000);
	self.velocity *= 1.6f;
	self.controls.throttle = 1;
	world.environment.turbulence = gusts;
	float highest = 0;
	for (int i = 0; i < 30 * 60; i++) {
		const auto state = pilot_flight_state(world, self);
		const auto right = glm::normalize(glm::cross(glm::vec3{0, 1, 0}, state.air_dir));
		pilot_steer(self, state, 5 * GRAVITY * (i / 180 % 2 ? 1.0f : -1.0f) * right);
		sim_advance(world, SIM_DT);
		highest = std::max(highest, aircraft_angle_of_attack(self));
	}
	return highest;
}

TEST_SUITE_REALISTIC(test_spin_of_pilots) {
	World world {};
	auto& self = _slow(world, 6000);
	self.velocity *= 1.6f;
	self.controls.throttle = 1;

	// degrees that it asks for, less while it rolls because the lower half gets more than that
	const auto pulls = [&](float roll) {
		self.angular_velocity = {0, 0, roll};
		pilot_steer(self, pilot_flight_state(world, self), 5 * GRAVITY * glm::vec3{0, -1, 0});
		return aircraft_stick_aoa(self, -(self.controls.elevator + self.controls.trim));
	};
	mu_test(pulls(0) > 16 && pulls(0) < 18); // CRITAOAP 20
	mu_test(pulls(0.5f) < pulls(0) - 0.3f && pulls(20) > 9);

	const float calm = _highest_of_pilot(0);
	mu_test(calm > 12 && calm < 0.86f * self.cl_consts.aoa_crit_pos);
	mu_test(_highest_of_pilot(10) < self.cl_consts.aoa_crit_pos); // as rough as the menu has it, and without the limit of pilots it stalls
}

// Ailerons against the wing that drops would only stall it deeper.
TEST_SUITE_REALISTIC(test_spin_of_pilots_ends) {
	World world {};
	auto& self = _slow(world, 6000);
	mu_test(std::abs(_spin(world, 8, 1).turns) > 0.5f && _is_stalled(self));
	const auto up = 5 * GRAVITY * glm::vec3{0, -1, 0};
	pilot_steer(self, pilot_flight_state(world, self), up);
	mu_test(self.controls.aileron * self.angular_velocity.z > 0);
	for (int i = 0; i < 10 * 60; i++) {
		pilot_steer(self, pilot_flight_state(world, self), up);
		sim_advance(world, SIM_DT);
		mu_assert(i < 2 * 60 || !_is_stalled(self));
	}
	mu_test(std::abs(_bank(self)) < 30 && std::abs(_around(self)) < 0.3f);
}

// The first ten types and some of each kind of the others. B747, C-130 and B-52 are too heavy to turn twice in that time, F-16 and MIG-29 have a limiter.
TEST_SUITE_REALISTIC(test_assets_spin) {
	TEST_NEEDS_ASSETS();
	enum Recovery { BY_HAND, LET_GO, LET_GO_OF_MOUSE };
	for (const auto& [name, turns_least] : {std::pair{"A-10A_THUNDERBOLT2", 2.0f}, {"AV-8B_HARRIER", 2.0f}, {"B747", 0.5f}, {"C-130_HERCULES", 0.5f},
			{"CESSNA_172R", 2.0f}, {"F-15C_EAGLE", 2.0f}, {"F-16C_FIGHTINGFALCON", 0.0f}, {"MIG-21_FISHBED", 2.0f}, {"P-51_MUSTANG", 2.0f}, {"SPITFIRE", 2.0f},
			{"ALPHAJET", 2.0f}, {"B-52_STRATOFORTRESS", 0.5f}, {"F-5_TIGER2", 2.0f}, {"HURRICANE", 2.0f}, {"MIG-29_FULCRUM", 0.0f}, {"T-4_BLUEIMPULSE", 2.0f}}) {
		for (const auto recovery : {BY_HAND, LET_GO, LET_GO_OF_MOUSE}) {
			World world {};
			fixture_world_init(world);
			world.camera.aircraft = nullptr;
			world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
			sim_advance(world, 1);
			world.aircrafts = {aircraft_new(world.aircraft_templates[name])};
			auto& self = world.aircrafts[0];
			aircraft_set_start(self, { .position = {0, -6000, 0}, .speed = 136, .throttle = 0, .landing_gear_is_out = false });
			sim_advance(world, SIM_DT);
			aircraft_unload_weapons(self);
			self.velocity *= 1.1f * aircraft_stall_speed(self, air_density_at(6000)) / glm::length(self.velocity);

			_fly(world, 1, -1, 0);
			const auto spin = _spin(world, 20, -1);
			const float turns = std::abs(spin.turns);
			const float aoa = aircraft_angle_of_attack(self);
			float after = 0, seconds = 0;
			while (!_is_out(self) && seconds < 20) {
				// the mouse leaves the stick where it is, and that is never exactly the middle
				after += _fly(world, SIM_DT, recovery == BY_HAND ? 1 : 0, recovery == BY_HAND ? 1 : 0, recovery == LET_GO_OF_MOUSE ? 0.05f : 0);
				seconds += SIM_DT;
			}
			fmt::print(stderr, "spin {:24} {:4.1f} turns in 20 s, {:4.1f} of the nose, at {:4.2f} of the stall speed and {:4.1f} of {:4.1f} degrees, out after {:3.1f} s and {:4.2f} turns {}\n", name, turns,
				std::abs(spin.heading), spin.speed, aoa,
				self.cl_consts.aoa_crit_pos, seconds, std::abs(after), recovery == BY_HAND ? "by hand" : recovery == LET_GO ? "by letting go" : "by the mouse");
			if (turns_least > 0) {
				mu_test(turns > turns_least && aoa > self.cl_consts.aoa_crit_pos);
			} else {
				mu_test(turns < 0.5f && aoa < self.cl_consts.aoa_crit_pos);
			}
			if (turns_least > 1) {
				mu_test(std::abs(spin.heading) > 1);
			}
			mu_test(spin.speed < 1.7f);
			mu_test(seconds < (recovery == BY_HAND ? 3 : 6) && std::abs(after) < 2);
			mu_test(_stays_out(world, 6, recovery == BY_HAND ? 1 : 0, recovery == BY_HAND ? 1 : 0));
			memory_reset_tmp();
		}
	}
}

// All types that stall by the stick get out when one lets go of it, whatever the engine does.
TEST_SUITE_REALISTIC(test_assets_spin_let_go) {
	TEST_NEEDS_ASSETS();
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
	sim_advance(world, 1);
	int count = 0;
	for (const auto& [name, aircraft_template] : world.aircraft_templates) {
		world.aircrafts = {aircraft_new(aircraft_template)};
		auto& self = world.aircrafts[0];
		aircraft_set_start(self, { .position = {0, -7000, 0}, .speed = 136, .throttle = 1, .landing_gear_is_out = false });
		sim_advance(world, SIM_DT);
		if (self.rotor.exists || self.maneuver.pitch_input_max < self.cl_consts.aoa_crit_pos) {
			continue;
		}
		aircraft_unload_weapons(self);
		self.velocity *= 1.1f * aircraft_stall_speed(self, air_density_at(7000)) / glm::length(self.velocity);
		_fly(world, 1, -1, 0);
		_fly(world, 20, -1, -1);
		float seconds = 0;
		for (; !_is_out(self) && seconds < 20; seconds += SIM_DT) {
			_fly(world, SIM_DT / 2, 0, 0, 0.05f);
		}
		if (seconds > 3) {
			fmt::print(stderr, "let go {:24} flies again after {:4.1f} s\n", name, seconds);
		}
		mu_test(seconds < 6); // a B777 takes 4
		memory_reset_tmp();
		count++;
	}
	mu_test(count > 65); // the others are five helicopters and those with a limiter
}
