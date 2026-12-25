#include "tests/airfield.h"
#include "tests/test.h"

// a ship that sails north with catapult and wires, and a jet at `z` on its deck. Returns the index of the ship.
static int _carrier_world_init(World& world, float z) {
	airfield_world_init(world);
	auto& ground_obj_template = world.ground_obj_templates["TEST_CARRIER"];
	ground_obj_template.short_name = "TEST_CARRIER";
	ground_obj_template.dat = fixture_path("modes/carrier.dat");
	ground_obj_template.main = ground_obj_template.coll_srf = fixture_path("crash/ship.srf");
	world.ground_objs.push_back(ground_obj_new(ground_obj_template, transformation_matrix({-6000, 0, 0}, {})));
	const int ship = world.ground_objs.size() - 1;
	world.ground_objs[ship].speed = 8;

	auto& self = world.aircrafts[0];
	self.aircraft_template.dat = fixture_path("aircraft/jet.dat");
	self.should_be_loaded = true;
	sim_load(world);
	self.hook = {0, 2, -4};
	self.translation = {-6000, -22, z};
	self.orientation = {1, 0, 0, 0};
	self.should_be_parked = true;
	nature_clear(world.scenery.nature, {-6000, 0}, {-6000, 5000}, 100); // the sea has no trees
	sim_advance(world, SIM_DT);
	return ship;
}

static bool _was_told(const World& world, mu::StrView text) {
	for (const auto& message : world.instruments.messages) {
		if (message.text.find(text) != mu::Str::npos) {
			return true;
		}
	}
	return false;
}

TEST_SUITE_TWICE(test_carrier_catapult) {
	World world {};
	const int ship = _carrier_world_init(world, 15);
	auto& self = world.aircrafts[0];
	mu_test(self.deck == ship && carrier_on_catapult(world, self));
	mu_test(!world.ground_objs[ship].carrier.shown.empty());
	mu_test(_was_told(world, "ON THE CATAPULT"));

	// it waits for the pilot, and goes with the ship
	self.controls.throttle = 1;
	sim_advance(world, 8);
	mu_test(self.deck == ship && self.carrier_pull.kind == CarrierPull::Kind::NONE);
	mu_test(glm::length(self.velocity - self.deck_velocity) < 0.1f);

	self.controls.wheel_brake = false;
	sim_advance(world, 0.1f);
	mu_test(self.carrier_pull.kind == CarrierPull::Kind::CATAPULT);
	float seconds = 0;
	for (; seconds < 10 && self.deck == ship; seconds += SIM_DT) {
		sim_advance(world, SIM_DT);
	}
	fmt::print(stderr, "launched in {} s with {} m/s, stalls at {}\n", seconds, aircraft_airspeed(self), aircraft_stall_speed(self, air_density_at(0)));
	mu_test(seconds < 6);
	mu_test(aircraft_airspeed(self) > 1.2f * aircraft_stall_speed(self, air_density_at(0)));

	// fast enough to fly away with some care
	world.camera.aircraft = nullptr; // keys would move the stick back
	float lowest = 100;
	for (int i = 0; i < 60 * 15; i++) {
		self.controls.elevator = clamp(-0.1f * self.velocity.y - 0.2f, -0.6f, 0.0f);
		sim_advance(world, SIM_DT);
		lowest = std::min(lowest, -self.translation.y);
	}
	fmt::print(stderr, "sank to {} m\n", lowest);
	mu_test(lowest > 5);
	mu_test(!self.damage.destroyed && self.carrier_pull.kind == CarrierPull::Kind::NONE);
}

// Real wings carry the least without flaps, and real engines pull harder. Neither may throw it off much faster than it needs.
TEST_SUITE_REALISTIC(test_carrier_catapult_speed) {
	for (const bool flaps : {false, true}) {
		World world {};
		const int ship = _carrier_world_init(world, 15);
		auto& self = world.aircrafts[0];
		mu_test(self.cl_consts.by_flap > 0);
		self.controls.flap = {(float) flaps, (float) flaps};
		self.engine.thrust_mili = 0.7f * GRAVITY * aircraft_mass_total(self);
		self.carrier_pull = {};
		world.instruments.messages.clear();
		self.controls.throttle = 1;
		sim_advance(world, 5);
		mu_test(_was_told(world, "FULL THROTTLE") && _was_told(world, "FLAPS DOWN") == !flaps);

		self.controls.wheel_brake = false;
		float seconds = 0;
		for (; seconds < 10 && self.deck == ship; seconds += SIM_DT) {
			sim_advance(world, SIM_DT);
		}
		const float speed = aircraft_airspeed(self) / aircraft_stall_speed(self, air_density_at(0));
		fmt::print(stderr, "launched in {:.1f} s with {:.2f} times the stall speed\n", seconds, speed);
		mu_test(speed > 1.2f && speed < 1.45f);
	}
}

// with engines that are much stronger than the brakes
TEST_SUITE_TWICE(test_carrier_catapult_holds) {
	World world {};
	const int ship = _carrier_world_init(world, 15);
	auto& self = world.aircrafts[0];
	const auto place = [&] { return self.translation - world.ground_objs[ship].translation; };
	const auto begin = place();
	self.controls.throttle = 1;
	self.engine.thrust_mili = 3 * GRAVITY * aircraft_mass_total(self);
	sim_advance(world, 10);
	mu_test(self.engine.speed_percent > 0.95f && glm::length(aircraft_forces_total(self)) > 2 * GRAVITY * aircraft_mass_total(self));
	mu_test(glm::distance(place(), begin) < 0.3f && self.carrier_pull.kind == CarrierPull::Kind::NONE);
	self.controls.wheel_brake = false;
	sim_advance(world, 0.1);
	mu_test(self.carrier_pull.kind == CarrierPull::Kind::CATAPULT);
}

// a computer takes off from it, and comes back to the wires
TEST_SUITE_TWICE(test_carrier_pilot) {
	World world {};
	const int ship = _carrier_world_init(world, 15);
	world.camera.aircraft = nullptr;
	auto& self = world.aircrafts[0];
	world.ground_objs[ship].spawn.tag = "SHIP";
	pilot_command(self, {.task = PilotTask::CIRCLE});
	bool was_launched = false, was_caught = false;
	for (int i = 0; i < 60 * 90; i++) {
		sim_advance(world, SIM_DT);
		was_launched |= self.carrier_pull.kind == CarrierPull::Kind::CATAPULT;
	}
	mu_test(was_launched && !self.damage.destroyed && !aircraft_on_ground(self));

	pilot_command(self, {.task = PilotTask::LAND, .name = "SHIP"});
	for (int i = 0; i < 60 * 900 && self.pilot.phase != PilotPhase::ARRIVED && !self.damage.destroyed; i++) {
		sim_advance(world, SIM_DT);
		was_caught |= self.carrier_pull.kind == CarrierPull::Kind::WIRE;
	}
	mu_test(was_caught && !self.damage.destroyed);
	mu_test(self.deck == ship && self.pilot.phase == PilotPhase::ARRIVED);
}

// who isn't on it, looks elsewhere or has less throttle rolls by himself
TEST_SUITE_TWICE(test_carrier_catapult_needs) {
	for (const int wrong : {0, 1, 2, 3}) {
		World world {};
		_carrier_world_init(world, wrong == 0 ? -60 : 15);
		auto& self = world.aircrafts[0];
		if (wrong == 1) {
			self.orientation = glm::angleAxis(1.0f, glm::vec3{0, 1, 0});
		}
		self.controls.throttle = self.engine.speed_percent = wrong == 2 ? 0.5f : 1;
		self.controls.wheel_brake = wrong == 3;
		for (int i = 0; i < 60; i++) {
			sim_advance(world, SIM_DT);
			mu_test(self.carrier_pull.kind == CarrierPull::Kind::NONE);
		}
	}
}

TEST_SUITE_TWICE(test_carrier_wire) {
	for (const bool hook : {true, false}) {
		World world {};
		const int ship = _carrier_world_init(world, 15);
		auto& self = world.aircrafts[0];
		const float speed = 70;
		self.translation = world.ground_objs[ship].translation + glm::vec3{0, -23, -155};
		self.velocity = {0, 2.5f, speed};
		self.controls.throttle = self.engine.speed_percent = 0;
		self.controls.wheel_brake = hook;
		self.controls.arrester = {(float) hook, (float) hook};
		self.brake_coeff = 0.3f;
		self.deck = -1;
		sim_advance(world, 1);
		mu_test((self.carrier_pull.kind == CarrierPull::Kind::WIRE) == hook);
		sim_advance(world, 7);
		if (hook) {
			mu_test(!self.damage.destroyed);
			mu_test(self.deck == ship && self.carrier_pull.kind == CarrierPull::Kind::NONE);
			mu_test(glm::length(self.velocity - self.deck_velocity) < 0.1f);
			mu_test(_was_told(world, "CAUGHT THE WIRE"));
			sim_advance(world, 20);
			mu_test(self.deck == ship);
		} else {
			mu_test(self.deck == -1); // over the bow
			mu_test(_was_told(world, "THAT LOWERS THE HOOK"));
		}
	}
}

// a ship without any of it, and a carrier that is gone while it pulls
TEST_SUITE_TWICE(test_carrier_missing) {
	World world {};
	const int ship = _carrier_world_init(world, 15);
	for (const auto& ground_obj : world.ground_objs) {
		mu_test(ground_obj.ground_obj_template.short_name == "TEST_CARRIER" || (ground_obj.carrier.wires.vertices.empty()
			&& ground_obj.carrier.catapult.vertices.empty() && ground_obj.carrier.shown.empty()));
	}
	auto& self = world.aircrafts[0];
	self.controls.throttle = self.engine.speed_percent = 1;
	self.controls.wheel_brake = false;
	sim_advance(world, 0.1f);
	mu_test(self.carrier_pull.kind == CarrierPull::Kind::CATAPULT);
	world.ground_objs[ship].should_be_removed = true;
	sim_advance(world, 1);
	mu_test(self.carrier_pull.kind == CarrierPull::Kind::NONE);
}

// An island has a runway and no catapult: who stands beside it is brought to its end, stays low until he is out of the cave, and
// comes back.
TEST_SUITE_TWICE(test_carrier_island) {
	World world {};
	airfield_world_init(world);
	auto& ground_obj_template = world.ground_obj_templates["TEST_ISLAND"];
	ground_obj_template.short_name = "TEST_ISLAND";
	ground_obj_template.dat = fixture_path("pilots/island.dat");
	ground_obj_template.main = ground_obj_template.coll_srf = fixture_path("pilots/island.srf");
	world.ground_objs.push_back(ground_obj_new(ground_obj_template, transformation_matrix({-6000, 0, 0}, {})));
	const int island = world.ground_objs.size() - 1;
	world.ground_objs[island].spawn.tag = "ISLAND";

	auto& self = world.aircrafts[0];
	world.camera.aircraft = nullptr;
	self.aircraft_template.dat = fixture_path("aircraft/jet.dat");
	self.should_be_loaded = true;
	sim_load(world);
	self.translation = {-6000 + 60, -102, -50};
	self.orientation = glm::quat_cast(glm::mat3(transformation_matrix({}, {-RADIANS_MAX / 4, 0, 0})));
	self.should_be_parked = true;
	sim_advance(world, SIM_DT);
	mu_test(self.deck == island);
	mu_test(world.ground_objs[island].carrier.catapult.vertices.empty());

	pilot_command(self, {.task = PilotTask::CIRCLE});
	sim_advance(world, 1);
	mu_test(self.pilot.phase == PilotPhase::PARKED);
	for (int i = 0; i < 60 * 120 && self.pilot.phase != PilotPhase::FLY && !self.damage.destroyed; i++) {
		sim_advance(world, SIM_DT);
	}
	fmt::print(stderr, "{} at {} {} {}\n", (int) self.pilot.phase, self.translation.x, self.translation.y, self.translation.z);
	mu_test(self.pilot.phase == PilotPhase::FLY && !self.damage.destroyed);

	pilot_command(self, {.task = PilotTask::LAND, .name = "ISLAND"});
	for (int i = 0; i < 60 * 900 && self.pilot.phase != PilotPhase::ARRIVED && !self.damage.destroyed; i++) {
		sim_advance(world, SIM_DT);
	}
	mu_test(self.deck == island && self.pilot.phase == PilotPhase::ARRIVED && !self.damage.destroyed);
}

// Who is parked stays where he is on a ship that sails for a quarter of an hour. Rounding errors of each step made her longer.
TEST_SUITE_TWICE(test_carrier_long_way) {
	World world {};
	const int index = _carrier_world_init(world, 15);
	auto ship = world.ground_objs[index]; // without the rest of the world, it's faster
	ship.angles.front = heading_dir(0.02f);
	ship.motion.path = {ship.translation, ship.translation + glm::vec3{40000, 0, 40000}};
	ship.motion.path_next = 1;
	ship.motion.turn_rate_max = 6e-6f; // so little in each step that only one of the numbers changes
	ship.motion.speed_max = 8;
	ship.motion.accel = 1;
	for (int i = 0; i < 60 * 900; i++) {
		ground_obj_advance(ship, world.scenery);
	}
	mu_test(glm::distance(ship.translation, ship.motion.path[0]) > 5000);
	mu_test(std::abs(glm::length(ship.angles.front) - 1) < 1e-6f && std::abs(glm::length(ship.angles.up) - 1) < 1e-6f);
}

// Who asks the autopilot to take off reads why it doesn't, but only if it never will.
TEST_SUITE_TWICE(test_carrier_autopilot_says_why) {
	constexpr mu::StrView TOO_SHORT = "NO RUNWAY HERE IS LONG ENOUGH";
	World world {};
	const int ship = _carrier_world_init(world, 15);
	world.ground_objs[ship].carrier.catapult = {};
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE});
	const auto seconds_until_told = [&](World& world, int seconds) {
		int i = 0;
		for (; i < seconds && !_was_told(world, TOO_SHORT); i++) {
			sim_advance(world, 1);
		}
		return i;
	};
	const int told = seconds_until_told(world, 30);
	fmt::print(stderr, "told after {} s\n", told);
	mu_test(told > 4 && told < 15); // it's brought to the end of the deck before that
	mu_test(world.aircrafts[0].deck == ship);

	// somebody else stands on the only place of the catapult, whoever wants to it waits
	World busy {};
	const int carrier = _carrier_world_init(busy, 15);
	auto& catapult = busy.ground_objs[carrier].carrier.catapult.vertices;
	catapult.resize(3);
	busy.aircrafts.push_back(aircraft_new(busy.aircrafts[0].aircraft_template));
	busy.camera.aircraft = &busy.aircrafts[1];
	sim_load(busy);
	busy.aircrafts[0].translation = glm::vec3(local_euler_angles_matrix(busy.ground_objs[carrier].angles, busy.ground_objs[carrier].translation)
		* glm::vec4((catapult[0] + catapult[1] + catapult[2]) / 3.0f, 1)) - glm::vec3{0, 1, 0};
	busy.aircrafts[1].translation = busy.ground_objs[carrier].translation + glm::vec3{0, -22, -30};
	busy.aircrafts[0].should_be_parked = busy.aircrafts[1].should_be_parked = true;
	sim_advance(busy, SIM_DT);
	mu_test(busy.aircrafts[0].deck == carrier && busy.aircrafts[1].deck == carrier);
	pilot_command(busy.aircrafts[1], {.task = PilotTask::CIRCLE});
	mu_test(seconds_until_told(busy, 20) == 20 && !carrier_on_catapult(busy, busy.aircrafts[1]));
	busy.aircrafts[0].should_be_removed = true;
	mu_test(seconds_until_told(busy, 40) == 40 && !aircraft_on_ground(busy.aircrafts[0]));
}

// a deck without a catapult is long enough for a Harrier, others wait
TEST_SUITE_TWICE(test_carrier_harrier) {
	for (const bool has_nozzle : {false, true}) {
		World world {};
		const int ship = _carrier_world_init(world, 15);
		world.camera.aircraft = nullptr;
		world.ground_objs[ship].carrier.catapult = {};
		auto& self = world.aircrafts[0];
		self.has.nozzle = has_nozzle;
		self.engine.thrust_mili = self.engine.thrust_abrn = 1.1f * aircraft_mass_total(self) * GRAVITY;
		self.engine.nozzle_dirs[0] = {0, 0, 1};
		self.engine.nozzle_dirs[1] = {0, -1, 0};
		pilot_command(self, {.task = PilotTask::CIRCLE});
		sim_advance(world, 60);
		mu_test(!self.damage.destroyed && (self.deck == ship) == !has_nozzle);
		mu_test(self.pilot.phase == (has_nozzle ? PilotPhase::FLY : PilotPhase::PARKED));
	}
}
