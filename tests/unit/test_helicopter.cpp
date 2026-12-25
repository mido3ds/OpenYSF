#include "tests/test.h"

#include <filesystem>
#include <fstream>

#include "tests/airfield.h"

static Aircraft& _helicopter(World& world) {
	fixture_world_init(world);
	world.camera.aircraft = nullptr; // keys would move the stick back
	world.aircrafts[0].aircraft_template.dat = fixture_path("modes/helicopter.dat");
	sim_advance(world, SIM_DT);
	world.ground_objs.clear(); // one is in the way
	return world.aircrafts[0];
}

static float _height(const Aircraft& self) { return -self.translation.y - self.landing_gear.rest_height; }
static float _bank(const Aircraft& self) { return attitude_from_orientation(self.orientation).bank; }
static float _pitch(const Aircraft& self) { return attitude_from_orientation(self.orientation).pitch; }
static float _heading(const Aircraft& self) { return attitude_from_orientation(self.orientation).heading; }

static void _climb_to(World& world, Aircraft& self, float height) {
	self.controls.throttle = 1;
	for (int i = 0; i < 60 && _height(self) < height; i++) {
		sim_advance(world, 1);
	}
	self.controls.throttle = self.rotor.hover_throttle;
	sim_advance(world, 5);
}

// the throttle climbs and sinks, and what the pilot leaves alone hovers
TEST_SUITE_TWICE(test_helicopter_hover) {
	World world {};
	auto& self = _helicopter(world);
	mu_test(self.rotor.exists && self.rotor.hover_throttle == 0.8f);

	self.controls.throttle = 0.6f;
	sim_advance(world, 10);
	mu_test(aircraft_on_ground(self) && std::abs(_height(self)) < 0.1f); // too little to take off

	_climb_to(world, self, 40);
	mu_test(!aircraft_on_ground(self));
	const auto start = self.translation;
	const float heading = _heading(self);
	sim_advance(world, 60);
	mu_test(glm::distance(self.translation, start) < 3);
	mu_test(glm::length(self.velocity) < 0.2f);
	mu_test(std::abs(aircraft_load_factor(self) - 1) < 0.01f);
	mu_test(std::abs(_heading(self) - heading) < 1 && std::abs(_bank(self)) < 1);

	// down again without any care
	self.controls.throttle = 0;
	float sink = 0;
	for (int i = 0; i < 60 * 40; i++) {
		sim_advance(world, SIM_DT);
		sink = aircraft_on_ground(self) ? sink : self.velocity.y;
	}
	mu_test(aircraft_on_ground(self) && !self.damage.destroyed && self.damage.taken == 0);
	mu_test(sink < 4);
	mu_test(glm::length(self.velocity) < 0.1f);
}

// A tap of the throttle key is a tenth of its way. Tapped down after a climb it finds the place where it holds its height.
TEST_SUITE_TWICE(test_helicopter_hovers_by_taps) {
	for (float throttle = 1; throttle > 0.9f; throttle -= 0.01f) {
		World world {};
		auto& self = _helicopter(world);
		_climb_to(world, self, 30);
		int hovers = 0;
		for (float tapped = throttle; tapped > 0.4f; tapped -= 0.1f) {
			self.controls.throttle = tapped;
			sim_advance(world, 5);
			hovers += std::abs(self.velocity.y) < 0.1f;
		}
		mu_test(hovers >= 1);
	}
}

// at MAXSPEED with the stick at its end, a turn takes the nose with it, and it stops by itself
TEST_SUITE_TWICE(test_helicopter_flies_forward) {
	World world {};
	auto& self = _helicopter(world);
	_climb_to(world, self, 100);
	const float height = _height(self);

	self.controls.elevator = 1;
	sim_advance(world, 2);
	mu_test(_pitch(self) < -15);
	sim_advance(world, 58);
	mu_test(std::abs(glm::length(self.velocity) / self.rotor.speed_max - 1) < 0.05f);
	mu_test(std::abs(_height(self) - height) < 5);
	mu_test(!self.damage.destroyed);

	const float heading = _heading(self);
	self.controls.elevator = 0.6f;
	self.controls.aileron = 0.5f;
	sim_advance(world, 10);
	mu_test(_bank(self) > 15 && _bank(self) < 25);
	const float turned = std::remainder(_heading(self) - heading, 360.0f);
	mu_test(turned > 20 && turned < 90);
	mu_test(std::abs(angle_between(heading_of(self.velocity), heading_of(aircraft_angles(self).front))) < 0.1f);

	self.controls.elevator = self.controls.aileron = 0;
	sim_advance(world, 90);
	mu_test(glm::length(self.velocity) < 0.5f);
	mu_test(std::abs(_bank(self)) < 1);

	// backward and to the side
	self.controls.elevator = -0.5f;
	sim_advance(world, 5);
	mu_test(glm::dot(self.velocity, aircraft_angles(self).front) < -5);
	self.controls.elevator = 0;
	self.controls.aileron = 0.5f;
	sim_advance(world, 5);
	mu_test(glm::dot(self.velocity, self.orientation * glm::vec3{1, 0, 0}) > 5);
}

TEST_SUITE_TWICE(test_helicopter_pedals) {
	World world {};
	auto& self = _helicopter(world);
	_climb_to(world, self, 50);
	const float heading = _heading(self);
	self.controls.rudder = 1;
	sim_advance(world, 3);
	mu_test(std::abs(std::remainder(_heading(self) - heading, 360.0f) - 85) < 10); // PSTMYAW_ 30deg
	self.controls.rudder = 0;
	sim_advance(world, 2);
	const float stopped = _heading(self);
	sim_advance(world, 5);
	mu_test(std::abs(std::remainder(_heading(self) - stopped, 360.0f)) < 1);
}

// Without fuel it comes down. In the realistic flight the pilot has to land it, see test_helicopter_autorotation_realistic.
TEST_SUITE(test_helicopter_without_fuel) {
	World world {};
	auto& self = _helicopter(world);
	_climb_to(world, self, 100);
	self.mass.fuel = 0;
	sim_advance(world, 60);
	mu_test(aircraft_on_ground(self) && !self.damage.destroyed);
	self.controls.throttle = 1;
	sim_advance(world, 20);
	mu_test(aircraft_on_ground(self));
}

// in the air at its speed, with nothing done yet
static void _begin_at(World& world, Aircraft& self, float height, float speed) {
	aircraft_set_start(self, {.position = {0, -height, 0}, .speed = speed, .throttle = self.rotor.hover_throttle, .landing_gear_is_out = true});
	self.should_be_parked = false;
	self.should_be_trimmed = true;
	sim_advance(world, SIM_DT);
}

static Aircraft& _helicopter_at(World& world, float height, float speed) {
	auto& self = _helicopter(world);
	_begin_at(world, self, height, speed);
	return self;
}

// The rotor stands where a flight begins on the ground with the throttle down, and needs some seconds. In the air it turns.
TEST_SUITE_REALISTIC(test_helicopter_rotor_starts) {
	World world {};
	auto& self = _helicopter(world);
	mu_test(self.rotor.speed == 0 && aircraft_propeller_speed(self) == 0);
	self.controls.throttle = 1;
	sim_advance(world, 1);
	mu_test(aircraft_on_ground(self) && self.rotor.speed > 0.1f && self.rotor.speed < 0.9f);
	sim_advance(world, 6);
	mu_test(!aircraft_on_ground(self) && std::abs(self.rotor.speed - 1) < 0.02f);

	// who lands and pulls the throttle down sees it run out
	self.controls.throttle = 0;
	sim_advance(world, 90);
	mu_test(aircraft_on_ground(self) && self.rotor.speed == 0);

	self.should_be_loaded = true; // that knows nothing of where it is
	_begin_at(world, self, 100, 0);
	mu_test(self.rotor.speed == 1 && self.rotor.ring == 0);
	self.engine.speed_percent = 0;
	self.is_remote = true; // other computers only know the throttle
	mu_test(aircraft_propeller_speed(self) == 1);
	self.is_remote = false;
	self.engine.speed_percent = self.controls.throttle;
	sim_advance(world, 10);
	mu_test(std::abs(_height(self) - 100) < 5);
}

// nobody hangs an AGM-65 of 300 kg on a helicopter
TEST_SUITE_TWICE(test_helicopter_missiles) {
	World world {};
	auto& self = _helicopter(world);
	const float mass = aircraft_mass_total(self);
	self.weapons.hardpoints = {Hardpoint {.kind = WeaponKind::AGM65, .count = 8}};
	aircraft_count_weapons(self);
	mu_test(std::abs(aircraft_mass_total(self) - mass - 8 * (test_is_realistic ? 45.3f : 300.0f)) < 0.1f);
	mu_test(self.weapons.counts[(int) WeaponKind::AGM65] == 8);
}

// what turns the rotor is what momentum theory says
TEST_SUITE_REALISTIC(test_helicopter_power) {
	World world {};
	auto& self = _helicopter(world);
	const auto& rotor = self.rotor;
	self.rotor.speed = 1; // it stands still until somebody wants to fly
	const float sea = air_density_at(0), radius = 0.65f * 8, weight = 5000 * GRAVITY; // the model has no rotor, HTRADIUS 8m
	mu_test(std::abs(rotor.radius - radius) < 0.01f && !rotor.is_tandem && std::abs(rotor.weight - weight) < 1);
	const float hover = weight * std::sqrt(weight / (2 * sea * RADIANS_MAX / 2 * radius * radius)) / 0.8f; // PROPEFCY 0.8
	constexpr float HIGH = 1000;
	const auto needed = [&](float times_weight, float speed, float climb, float height, float air_density) {
		return helicopter_power_needed(self, times_weight * weight, speed, climb, height, air_density) / hover;
	};
	mu_test(std::abs(needed(1, 0, 0, HIGH, sea) - 1) < 0.01f);
	mu_test(std::abs(rotor.power_max - 1491'400) < 1000); // PROPELLR 2000HP
	mu_test(std::abs(needed(2, 0, 0, HIGH, sea) - (0.8f * std::pow(2.0f, 1.5f) + 0.2f)) < 0.01f);
	mu_test(needed(1, 0, 0, HIGH, sea / 2) > 1.2f); // thin air
	mu_test(needed(1, 30, 0, HIGH, sea) < 0.65f && needed(1, 0, 5, HIGH, sea) > 1.1f && needed(1, 0, 5, HIGH, sea) < 1.4f);
	// Cheeseman and Bennett: 1 / (1 - (R / 4z)^2) times the thrust for the same power
	const float cushion = needed(1, 0, 0, radius, sea);
	mu_test(cushion < 0.95f && cushion > 0.85f && std::abs(needed(1 / (1 - 1 / 16.0f), 0, 0, radius, sea) - 1) < 0.01f);
	mu_test(needed(1, 30, 0, radius, sea) > 0.97f * needed(1, 30, 0, HIGH, sea)); // it stays behind who flies

	for (float speed = 0; speed < 400; speed += 1) {
		for (const float climb : {-300, -30, 0, 30, 300}) {
			mu_test(std::isfinite(needed(0, speed, climb, HIGH, sea)));
		}
	}

	// level flight at MAXSPEED takes all of it
	const float drag = 0.5f * sea * rotor.speed_max * rotor.speed_max * rotor.drag_area, thrust = std::hypot(weight, drag);
	const float along = rotor.speed_max * drag / thrust, across = rotor.speed_max * weight / thrust;
	mu_test(std::abs(helicopter_power_needed(self, thrust, across, along, HIGH, sea) / rotor.power_max - 1) < 0.03f);

	// and that is what it flies by
	_climb_to(world, self, 100);
	sim_advance(world, 10);
	mu_test(std::abs(rotor.power / hover - 1) < 0.03f && std::abs(rotor.speed - 1) < 0.01f && rotor.ring == 0);
	const float fuel = self.mass.fuel;
	sim_advance(world, 60);
	mu_test(std::abs((fuel - self.mass.fuel) / 60 - 0.1f * (0.25f + 0.75f * rotor.power / rotor.power_max)) < 0.001f); // FUELMILI 0.1kg
}

// only the power says how fast it climbs, how high it gets, and that thin air at full power leaves the nose where it is
TEST_SUITE_REALISTIC(test_helicopter_uses_all_power) {
	for (const auto& [clean, height, speed] : {std::tuple{2500.0f, 100.0f, 0.0f}, {4000.0f, 5500.0f, 30.0f}, {4000.0f, 2800.0f, 0.0f}}) {
		World world {};
		auto& self = _helicopter_at(world, height, speed);
		self.mass.clean = clean;
		self.mass.fuel = 200;
		self.rotor.density_full = air_density_at(3000);
		self.controls.throttle = 1;
		self.controls.elevator = speed / self.rotor.speed_max;
		const float heading = _heading(self);
		sim_advance(world, 10);
		const float power = self.rotor.power / helicopter_power_max(self, air_density_at(_height(self)));
		fmt::print(stderr, "{:.0f} kg at {:.0f} m: climbs {:.1f} m/s with {:.2f} of the power, {:.1f} degrees around\n", clean, height, -self.velocity.y, power, _heading(self) - heading);
		mu_test(self.velocity.y < -3 && power > 0.97f && std::abs(self.rotor.speed - 1) < 0.02f);
		mu_test(std::abs(std::remainder(_heading(self) - heading, 360.0f)) < 1);
	}
}

// Who can hover can also fly away. The two rotors of a tandem fly one in the air of the other, but not as long as they are slow.
TEST_SUITE_REALISTIC(test_helicopter_flies_away_from_a_hover) {
	World world {};
	auto& self = _helicopter(world);
	self.rotor.speed = 1;
	const auto needed = [&](float times_weight, float speed, bool is_tandem) {
		self.rotor.is_tandem = is_tandem;
		return helicopter_power_needed(self, times_weight * self.rotor.weight, speed, 0, 1000, air_density_at(0));
	};
	for (const bool is_tandem : {false, true}) {
		const float hover = needed(1, 0, is_tandem);
		for (float speed = 1; speed < 30; speed += 1) {
			mu_test(needed(1, speed, is_tandem) < (speed < 10 ? 1.001f : 0.98f) * hover);
		}
	}
	// fast ones push nearly twice as much air down as each of them alone would, which is inflow^2 / speed (Glauert)
	const float inflow = std::sqrt(self.rotor.weight / (2 * air_density_at(0) * RADIANS_MAX * self.rotor.radius * self.rotor.radius)); // m/s, in a hover
	const float fast = (needed(1, 70, true) - needed(0, 70, true)) / (needed(1, 0, true) - needed(0, 0, true)) * 70 / inflow;
	mu_test(fast > 1.7f && fast < 2);
}

// a file without WEIGFUEL has 5 t of fuel, and it takes off with that as it does in the flight of before
TEST_SUITE_TWICE(test_helicopter_without_weight_of_fuel) {
	const auto path = std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-helicopter-{}.dat", SDL_GetPerformanceCounter()).c_str();
	mu_defer(std::filesystem::remove(path));
	{
		std::ifstream in(fixture_path("modes/helicopter.dat").c_str());
		std::ofstream out(path);
		for (std::string line; std::getline(in, line);) {
			if (!line.starts_with("WEIGFUEL")) {
				out << line << "\n";
			}
		}
	}
	World world {};
	auto& self = _helicopter(world);
	self.aircraft_template.dat = path.string().c_str();
	self.should_be_loaded = true;
	sim_load(world);
	mu_test(self.mass.fuel == 5000);
	self.controls.throttle = 1;
	sim_advance(world, 20);
	mu_test(_height(self) > 20);
}

// INITFUEL -500% of an add-on. Who looks out of its cockpit sees the picture shake by `buffet`.
TEST_SUITE_REALISTIC(test_helicopter_weighs_less_than_nothing) {
	World world {};
	auto& self = _helicopter(world);
	self.mass.fuel = -5 * self.mass.clean;
	sim_advance(world, 1);
	mu_test(self.forces.weight < 0);
	mu_test(std::isfinite(self.rotor.ring) && std::isfinite(self.rotor.speed) && std::isfinite(self.rotor.power) && std::isfinite(self.forces.buffet));
}

// Too heavy to hover so high up, and not to fly there. Without the power the rotor gets slower, and the tail rotor with it.
TEST_SUITE_REALISTIC(test_helicopter_too_heavy) {
	for (const bool is_tandem : {false, true}) {
		World world {};
		auto& self = _helicopter_at(world, 3500, 0);
		self.rotor.is_tandem = is_tandem;
		self.mass.load = 1000;
		const float heading = _heading(self), height = _height(self);
		sim_advance(world, 10);
		fmt::print(stderr, "heavy: rotor {:.2f}, sinks {:.1f} m/s, {:.0f} degrees around\n", self.rotor.speed, self.velocity.y, _heading(self) - heading);
		mu_test(self.rotor.speed < 0.95f && self.rotor.speed > 0.8f && self.velocity.y > 0.5f);
		const float turned = std::remainder(_heading(self) - heading, 360.0f);
		mu_test(is_tandem ? std::abs(turned) < 1 : turned > 10);
		self.controls.throttle = 1;
		sim_advance(world, 3);
		mu_test(self.velocity.y > 0.5f && _height(self) < height); // that doesn't help

		self.controls.throttle = self.rotor.hover_throttle;
		self.controls.elevator = 0.5f;
		sim_advance(world, 60);
		fmt::print(stderr, "flies on: rotor {:.2f}, sinks {:.1f} m/s, {:.0f} m lower\n", self.rotor.speed, self.velocity.y, height - _height(self));
		mu_test(self.rotor.speed > 0.95f && std::abs(self.velocity.y) < 1);
	}
}

// who sinks fast and straight down falls through his own air
TEST_SUITE_REALISTIC(test_helicopter_vortex_ring) {
	World world {};
	auto& self = _helicopter_at(world, 600, 0);
	const float inflow = std::sqrt(self.rotor.weight / (2 * air_density_at(600) * RADIANS_MAX / 2 * self.rotor.radius * self.rotor.radius));
	self.controls.throttle = 0;
	sim_advance(world, 10);
	const float before = self.velocity.y;
	self.controls.throttle = 1;
	sim_advance(world, 5);
	fmt::print(stderr, "ring {:.2f}, {:.1f} and {:.1f} m/s, inflow {:.1f}\n", self.rotor.ring, before, self.velocity.y, inflow);
	mu_test(self.rotor.ring > 0.7f && before > inflow && self.velocity.y > 0.95f * before); // more throttle doesn't help
	self.controls.elevator = 1;
	sim_advance(world, 12);
	mu_test(self.rotor.ring < 0.2f && self.velocity.y < 2); // to fly forward does
	mu_test(!self.damage.destroyed);

	// and who sinks with some care never gets there
	World careful {};
	auto& other = _helicopter_at(careful, 200, 0);
	other.controls.throttle = other.rotor.hover_throttle / 2;
	float most = 0, sink = 0;
	for (int i = 0; i < 60 * 80; i++) {
		sim_advance(careful, SIM_DT);
		most = std::max(most, other.rotor.ring);
		sink = aircraft_on_ground(other) ? sink : other.velocity.y;
	}
	mu_test(aircraft_on_ground(other) && other.damage.taken == 0 && most < 0.1f && sink < 3);
}

// m/s, how fast it sinks in the end without an engine, with the throttle down
static float _sink_without_engine(float speed) {
	World world {};
	auto& self = _helicopter_at(world, 1500, speed);
	self.mass.fuel = 0;
	self.controls.throttle = 0;
	for (int i = 0; i < 60 * 30; i++) {
		self.controls.elevator = clamp((speed - self.velocity.z) / 5 + speed / self.rotor.speed_max, 0.0f, 1.0f);
		sim_advance(world, SIM_DT);
	}
	fmt::print(stderr, "without an engine at {:.0f} m/s: sinks {:.1f} m/s, rotor {:.2f}\n", self.velocity.z, self.velocity.y, self.rotor.speed);
	mu_test(std::abs(self.rotor.speed - 1) < 0.06f);
	mu_test(std::abs(self.velocity.z - speed) < 5);
	return self.velocity.y;
}

// the air from below turns the rotor, and what is in it is enough for one landing
TEST_SUITE_REALISTIC(test_helicopter_autorotation) {
	const float straight = _sink_without_engine(0), slow = _sink_without_engine(35), fast = _sink_without_engine(65);
	mu_test(slow > 7 && slow < 13 && straight > 1.5f * slow && fast > 1.3f * slow);

	// Height where the pilot pulls the throttle up, -1: never. All fly 32 m/s. Returns the damage and the speed of the rotor on the ground.
	const auto land = [](float pull_up) {
		World world {};
		auto& self = _helicopter_at(world, 300, 32);
		self.mass.fuel = 0;
		self.controls.throttle = 0;
		for (int i = 0; i < 60 * 90 && !aircraft_on_ground(self) && !self.damage.destroyed; i++) {
			self.controls.elevator = _height(self) > 40 ? 0.42f : _height(self) > 12 ? -0.3f : 0;
			self.controls.throttle = _height(self) < pull_up ? 1 : 0;
			sim_advance(world, SIM_DT);
		}
		fmt::print(stderr, "pulls up at {:3.0f} m: rotor {:.2f}, damage {:.1f}{}\n", pull_up, self.rotor.speed, self.damage.taken, self.damage.destroyed ? ", destroyed" : "");
		const float rotor = self.rotor.speed;
		sim_advance(world, 5);
		return glm::vec2{self.damage.taken, rotor};
	};
	const auto softly = land(10);
	mu_test(softly.x == 0 && softly.y > 0.7f && softly.y < 0.93f); // it has paid for that
	mu_test(land(-1).x > 0);
	mu_test(land(100).x > 0); // too early, there is nothing left near the ground
}

// it hovers over the ship that it took off from, and lands on it again
TEST_SUITE_TWICE(test_helicopter_follows_ship) {
	World world {};
	airfield_world_init(world);
	world.camera.aircraft = nullptr;
	auto& self = world.aircrafts[0];
	self.aircraft_template.dat = fixture_path("modes/helicopter.dat");
	self.should_be_loaded = true;
	sim_load(world);

	int ship = -1;
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		ship = world.ground_objs[i].deck.vertices.empty() ? ship : i;
	}
	mu_test(ship != -1);
	self.translation = world.ground_objs[ship].translation - glm::vec3{0, 21, 0};
	self.should_be_parked = true;
	sim_advance(world, SIM_DT);
	mu_test(self.deck == ship);
	sim_advance(world, 15);
	mu_test(world.ground_objs[ship].speed > 5 && self.deck == ship);

	self.controls.throttle = 1;
	sim_advance(world, 8);
	mu_test(self.deck == -1);
	self.controls.throttle = self.rotor.hover_throttle;
	sim_advance(world, 30);
	mu_test(glm::length(self.velocity - ground_obj_velocity_at(world.ground_objs[ship], self.translation)) < 1);
	self.controls.throttle = 0;
	sim_advance(world, 30);
	mu_test(self.deck == ship && !self.damage.destroyed);
}

// all of the original ones take off, reach MAXSPEED, stop and land
TEST_SUITE_TWICE(test_assets_helicopter) {
	TEST_NEEDS_ASSETS();
	int count = 0;
	for (const auto& [name, aircraft_template] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		if (datmap_get_str(datmap_from_dat_file(aircraft_template.dat), "AIRCLASS") != "HELICOPTER") {
			continue;
		}
		count++;
		World world {};
		fixture_world_init(world);
		world.camera.aircraft = nullptr;
		world.aircrafts[0].aircraft_template = aircraft_template;
		sim_advance(world, SIM_DT);
		world.ground_objs.clear();
		auto& self = world.aircrafts[0];
		_climb_to(world, self, 60);
		self.controls.elevator = 1;
		sim_advance(world, 60);
		const float speed = glm::length(self.velocity);
		self.controls.elevator = 0;
		sim_advance(world, 90);
		const float stopped = glm::length(self.velocity), height = _height(self);
		// who sinks as fast as it can from there falls into the air that the rotor pushes down
		self.controls.throttle = self.is_realistic ? self.rotor.hover_throttle / 2 : 0;
		sim_advance(world, self.is_realistic ? 60 : 40);
		fmt::print(stderr, "helicopter {:20} {:3.0f} km/h of {:3.0f}, stops at {:4.2f} m/s, {:3.0f} m high\n", name, speed * 3.6f,
			self.rotor.speed_max * 3.6f, stopped, height);
		mu_test(std::abs(speed / self.rotor.speed_max - 1) < 0.05f);
		mu_test(stopped < 0.5f && height > 40);
		mu_test(aircraft_on_ground(self) && self.damage.taken == 0);
		memory_reset_tmp();
	}
	mu_test(count >= 5);
}

// The throttle all the way down lands softly from 40 m, and half of what a hover takes does from anywhere, with their own weapons, and
// also in the gusts of a light wind, half of the time with some turbulence. They are others at each start.
TEST_SUITE_REALISTIC(test_assets_helicopter_sinks) {
	TEST_NEEDS_ASSETS();
	auto templates = aircraft_templates_from_dir(assets_path("aircraft"));
	for (const char* name : {"AH-1_COBRA", "AH-64_APACHE", "UH-60_BLACKHAWK", "UH-60J_BLACKHAWK", "V-107"}) {
		for (const auto& [height, part, wind, starts] : {std::tuple{40.0f, 0.0f, 0.0f, 1}, {300.0f, 0.5f, 0.0f, 1}, {300.0f, 0.5f, 5.0f, 12}}) {
			for (int start = 0; start < starts; start++) {
				World world {};
				fixture_world_init(world);
				world.camera.aircraft = nullptr;
				world.aircrafts[0].aircraft_template = templates[mu::Str(name)];
				world.wind = {wind, 0, 0};
				world.environment.turbulence = start % 2;
				sim_load(world);
				world.ground_objs.clear();
				auto& self = world.aircrafts[0];
				_begin_at(world, self, height, 0);
				self.translation.x = 100 * start;
				self.controls.throttle = part * self.rotor.hover_throttle;
				float seconds = 0, sink = 0, ring = 0;
				for (; seconds < 180 && !aircraft_on_ground(self); seconds += SIM_DT) {
					sink = self.velocity.y;
					sim_advance(world, SIM_DT);
					ring = std::max(ring, self.rotor.ring);
				}
				sim_advance(world, 5);
				fmt::print(stderr, "{:20} from {:3.0f} m with {:.1f} of the throttle in {:.0f} m/s, turbulence {}: {:3.0f} s, {:.1f} m/s, ring {:.2f}\n", name, height, part, wind, start % 2,
					seconds, sink, ring);
				mu_test(aircraft_on_ground(self) && self.damage.taken == 0 && sink < 3);
				memory_reset_tmp();
			}
		}
	}
}

// How far the blades reach in the models, some are children of the hub. AH-1 has 6.71 m, AH-64 7.32, UH-60 8.18 and V-107 7.62, the sources are
// at TIP_SPEED in src/helicopter.cpp.
TEST_SUITE_REALISTIC(test_assets_helicopter_rotors) {
	TEST_NEEDS_ASSETS();
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
	for (const auto& [name, radius, is_tandem] : {std::tuple{"AH-1_COBRA", 6.58f, false}, {"AH-64_APACHE", 6.33f, false}, {"UH-60_BLACKHAWK", 8.25f, false},
			{"UH-60J_BLACKHAWK", 8.25f, false}, {"V-107", 7.72f, true}}) {
		world.aircrafts = {aircraft_new(world.aircraft_templates[mu::Str(name)])};
		sim_advance(world, SIM_DT);
		const auto& rotor = world.aircrafts[0].rotor;
		mu_test(std::abs(rotor.radius - radius) < 0.01f && rotor.is_tandem == is_tandem);
		mu_test(rotor.height > 2 && rotor.height < 4);
		memory_reset_tmp();
	}
}
