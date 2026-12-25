// Computers that fly helicopters.
#include "tests/airfield.h"
#include "tests/test.h"

static float _height(const World& world, const Aircraft& self) {
	return world_surface_at(world, self.translation).y - self.translation.y - self.landing_gear.rest_height;
}

static float _level_distance(const Aircraft& self, const glm::vec3& pos) {
	return glm::length(glm::vec2(self.translation.x - pos.x, self.translation.z - pos.z));
}

static void _init(World& world) {
	airfield_world_init(world);
	world.aircraft_templates["TEST_HELICOPTER"] = world.aircraft_templates["TEST_PLANE"];
	world.aircraft_templates["TEST_HELICOPTER"].dat = fixture_path("modes/helicopter.dat");
	world.aircrafts[0].translation = {0, -1, 100'000}; // out of the way
}

static int _park(World& world, const glm::vec3& pos) {
	const int index = airfield_add_plane(world, 1, pos, 0, 0, "TEST_HELICOPTER");
	auto& self = world.aircrafts[index];
	self.controls = {.wheel_brake = true};
	self.engine.speed_percent = 0;
	self.should_be_parked = true;
	sim_advance(world, 1);
	return index;
}

// takes off, flies to a place, stops there, and lands beside the runway
TEST_SUITE_TWICE(test_pilot_helicopter_goes_and_lands) {
	World world {};
	_init(world);
	const int index = _park(world, {60, 0, 0});
	auto& self = world.aircrafts[index];
	mu_test(self.rotor.exists && pilot_why_not(world, self, PilotTask::NONE).empty());

	const glm::vec3 place {3000, 0, 2000};
	pilot_command(self, {.task = PilotTask::GO_TO, .position = place, .altitude = 200});
	float fastest = 0;
	for (int i = 0; i < 150; i++) {
		sim_advance(world, 1);
		fastest = std::max(fastest, glm::length(self.velocity));
	}
	mu_test(fastest > 0.6f * self.rotor.speed_max && fastest < self.rotor.speed_max);
	mu::log_info("{} m from the place, {} m high, {} m/s", _level_distance(self, place), -self.translation.y, glm::length(self.velocity));
	mu_test(_level_distance(self, place) < 5 && glm::length(self.velocity) < 0.5f);
	mu_test(std::abs(-self.translation.y - 200) < 5);

	pilot_command(self, {.task = PilotTask::LAND});
	int seconds = 0;
	for (; seconds < 300 && self.pilot.phase != PilotPhase::ARRIVED; seconds++) {
		sim_advance(world, 1);
	}
	mu::log_info("landed after {} s at {} {}", seconds, self.translation.x, self.translation.z);
	mu_test(self.pilot.phase == PilotPhase::ARRIVED && aircraft_on_ground(self) && self.damage.taken == 0);
	mu_test(std::abs(self.translation.x) > 30 && std::abs(self.translation.x) < 200); // others need the runway

	// it stays there until it gets another order
	sim_advance(world, 10);
	mu_test(aircraft_on_ground(self) && glm::length(self.velocity) < 0.1f);
	pilot_command(self, {.task = PilotTask::HEADING, .heading = RADIANS_MAX / 4});
	sim_advance(world, 60);
	mu_test(self.velocity.x > 30 && std::abs(self.velocity.z) < 2 && _height(world, self) > 50);
	mu_test(self.damage.taken == 0);
}

// the ridge at x=16000 is 600 m high
TEST_SUITE_TWICE(test_pilot_helicopter_over_a_ridge) {
	World world {};
	_init(world);
	const int index = airfield_add_plane(world, 1, {10000, -100, 0}, 90, 40, "TEST_HELICOPTER");
	auto& self = world.aircrafts[index];
	pilot_command(self, {.task = PilotTask::HEADING, .altitude = 100, .speed = 50, .heading = RADIANS_MAX / 4});
	float lowest = INFINITY;
	for (int i = 0; i < 600 && self.translation.x < 19000; i++) {
		sim_advance(world, 1);
		lowest = std::min(lowest, _height(world, self));
	}
	mu::log_info("{} m above the ground at least, x {}", lowest, self.translation.x);
	mu_test(self.translation.x >= 19000 && lowest > 25 && self.damage.taken == 0);
}

TEST_SUITE_TWICE(test_pilot_helicopter_uses_ship) {
	World world {};
	_init(world);
	Runway deck;
	int ship = 0;
	while (ship < (int) world.ground_objs.size() && !runway_on_ground_obj(world, ship, deck)) {
		ship++;
	}
	mu_assert(ship < (int) world.ground_objs.size());
	const auto id = world.ground_objs[ship].id;
	const int index = airfield_add_plane(world, 0, deck.touchdown + glm::vec3{2000, -200, 1000}, 270, 30, "TEST_HELICOPTER");
	auto& self = world.aircrafts[index];
	pilot_command(self, {.task = PilotTask::LAND, .name = deck.name});
	for (int i = 0; i < 400 && self.pilot.phase != PilotPhase::ARRIVED; i++) {
		sim_advance(world, 1);
	}
	mu::log_info("{} {} m/s, damage {}", pilot_phase_name(self.pilot.phase), glm::length(self.velocity), self.damage.taken);
	mu_test(self.pilot.phase == PilotPhase::ARRIVED && self.damage.taken == 0);
	mu_test(self.deck != -1 && world.ground_objs[self.deck].id == id);

	pilot_command(self, {.task = PilotTask::CIRCLE});
	sim_advance(world, 60);
	mu_test(!aircraft_on_ground(self) && self.damage.taken == 0);
}

// beside one who turns, stops and goes on
TEST_SUITE_TWICE(test_pilot_helicopter_formation) {
	World world {};
	_init(world);
	const int leader_index = airfield_add_plane(world, 1, {-5000, -300, 0}, 0, 30, "TEST_HELICOPTER");
	const int index = airfield_add_plane(world, 1, {-5600, -350, -500}, 0, 30, "TEST_HELICOPTER");
	auto &leader = world.aircrafts[leader_index], &self = world.aircrafts[index];
	pilot_command(self, {.task = PilotTask::FORMATION, .target = leader.id, .position = {40, 0, -30}});
	for (const auto& order : {PilotOrder{.task = PilotTask::HEADING, .altitude = 300, .speed = 40, .heading = 0},
			{.task = PilotTask::HEADING, .altitude = 300, .speed = 40, .heading = 1.5f},
			{.task = PilotTask::HEADING, .altitude = 250, .speed = 0.01f, .heading = 1.5f}}) {
		pilot_command(leader, order);
		float nearest = INFINITY;
		for (int i = 0; i < 60; i++) {
			sim_advance(world, 1);
			nearest = std::min(nearest, glm::distance(leader.translation, self.translation));
		}
		mu::log_info("{} m away, {} m at least, {} m/s", glm::distance(leader.translation, self.translation), nearest, glm::length(self.velocity));
		mu_test(glm::distance(leader.translation, self.translation) < 90 && nearest > 20);
	}
	mu_test(self.damage.taken == 0 && leader.damage.taken == 0);
}

TEST_SUITE_TWICE(test_pilot_helicopter_attacks) {
	for (const bool has_missiles : {true, false}) {
		World world {};
		_init(world);
		int target = 0;
		while (target < (int) world.ground_objs.size() && world.ground_objs[target].ground_obj_template.short_name != "TEST_TRUCK") {
			target++;
		}
		mu_assert(target < (int) world.ground_objs.size());
		auto& truck = world.ground_objs[target];
		truck.can_be_target = true;
		const auto id = truck.id;
		const int index = airfield_add_plane(world, 1, truck.translation + glm::vec3{-5000, -200, 1000}, 90, 40, "TEST_HELICOPTER");
		auto& self = world.aircrafts[index];
		truck.spawn.iff = 2;
		if (has_missiles) {
			mu_test(aircraft_load_weapon(self, "AGM65", 2) > 0);
		} else {
			airfield_load_gun(self, 1000);
		}
		pilot_command(self, {.task = PilotTask::GROUND_ATTACK, .target = id});
		int seconds = 0;
		const auto is_over = [&] {
			const int i = world_find_ground_obj(world, id);
			return i == -1 || world.ground_objs[i].damage.destroyed;
		};
		for (; seconds < 400 && !is_over(); seconds++) {
			sim_advance(world, 1);
		}
		mu::log_info("destroyed after {} s", seconds);
		mu_test(is_over() && self.damage.taken == 0);
	}
}
