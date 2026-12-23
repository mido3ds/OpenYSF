#include "tests/test.h"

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

// without fuel it comes down
TEST_SUITE_TWICE(test_helicopter_without_fuel) {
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
		self.controls.throttle = 0;
		sim_advance(world, 40);
		fmt::print(stderr, "helicopter {:20} {:3.0f} km/h of {:3.0f}, stops at {:4.2f} m/s, {:3.0f} m high\n", name, speed * 3.6f,
			self.rotor.speed_max * 3.6f, stopped, height);
		mu_test(std::abs(speed / self.rotor.speed_max - 1) < 0.05f);
		mu_test(stopped < 0.5f && height > 40);
		mu_test(aircraft_on_ground(self) && self.damage.taken == 0);
		memory_reset_tmp();
	}
	mu_test(count >= 5);
}
