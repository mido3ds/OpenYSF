// "Realistic flight", see docs/realism.md. test_flight_before.cpp has the flight without it.
#include "tests/airfield.h"
#include "tests/test.h"

#include "src/flight_setup.h"

static bool _all_are(const World& world, bool is_realistic) {
	return world.is_realistic == is_realistic && !world.aircrafts.empty()
		&& std::all_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const Aircraft& self) { return self.is_realistic == is_realistic; });
}

TEST_SUITE(test_realism_switch) {
	World world {};
	fixture_world_init(world);
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]); // the scenery has only one start, so it stays where it is
	sim_load(world);
	mu_test(_all_are(world, false));
	airfield_put_in_air(world.aircrafts[1], {500, -1500, 0}, 0, 150);
	const auto fuel_set = [&](float fuel) {
		for (auto& self : world.aircrafts) {
			self.mass.fuel = fuel;
		}
	};
	const auto was_loaded = [&](float fuel) {
		mu_test(world.aircrafts.size() == 2 && (world.aircrafts[0].mass.fuel == fuel) == (world.aircrafts[1].mass.fuel == fuel));
		return world.aircrafts[0].mass.fuel != fuel;
	};

	// a flight that goes on stays as it is
	world.settings.realistic_flight = true;
	fuel_set(0);
	sim_advance(world, 1);
	mu_test(_all_are(world, false) && !was_loaded(0));

	// the next one doesn't, for all who are there
	for (const bool wanted : {true, false}) {
		world.settings.realistic_flight = wanted;
		fuel_set(0);
		world.scenery.should_be_loaded = true;
		sim_load(world);
		mu_test(_all_are(world, wanted) && was_loaded(0));
		mu_test(aircraft_on_ground(world.aircrafts[0]) && glm::distance(world.aircrafts[1].translation, {500, -1500, 0}) < 200);

		// and another one of the same kind loads nobody again
		fuel_set(0);
		world.scenery.should_be_loaded = true;
		sim_load(world);
		mu_test(_all_are(world, wanted) && !was_loaded(0));
	}
}

TEST_SUITE(test_realism_begins_with_a_flight) {
	World world {};
	fixture_world_init(world);
	sim_load(world);

	Mission mission {.title = "a test", .scenery = "TEST_FIELD"};
	mission.aircrafts.push_back({.name = "TEST_PLANE", .is_player = true});
	world.settings.realistic_flight = true;
	mu_test(mission_start(world, mission));
	sim_load(world);
	mu_test(_all_are(world, true));

	world.settings.realistic_flight = false;
	mu_test(mode_start(world, {.kind = ModeKind::AIR_COMBAT, .scenery = "TEST_FIELD", .aircraft = "TEST_PLANE"}).empty());
	sim_load(world);
	mu_test(_all_are(world, false) && world.aircrafts.size() > 1);

	world.settings.realistic_flight = true;
	FlightSetup setup;
	setup.scenery = "TEST_FIELD";
	setup.player.aircraft = setup.wingmen[0].aircraft = "TEST_PLANE";
	mu_test(flight_setup_begin(world, setup).empty());
	mu_test(_all_are(world, true) && world.aircrafts.size() == 2);

	// these stay in the same scenery, so the flight stays what it is
	world.settings.realistic_flight = false;
	sim_advance(world, 1);
	aircraft_respawn(world, 1);
	mu_test(_all_are(world, true));
	world.aircrafts[1].should_be_removed = true;
	sim_advance(world, 1);
	mu_test(world.aircrafts.size() == 1 && replay_start(world) && world.aircrafts.size() == 2); // it's added for the replay
	mu_test(_all_are(world, true));
	replay_stop(world);
	flight_demo_begin(world, "TEST_PLANE", 2);
	mu_test(_all_are(world, true) && world.aircrafts.size() == 3);
}
