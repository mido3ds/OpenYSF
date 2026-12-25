#include "tests/test.h"
#include "tests/fixtures.h"

#include "src/flight_setup.h"

static AircraftTemplate _fighter_template() {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	return {
		.short_name = "TEST_FIGHTER",
		.dat = fixture_path("weapons/fighter.dat"),
		.dnm = fixture_path("aircraft/plane.dnm"),
		.collision = fixture_path("aircraft/tetra.srf"),
	};
}

static void _world_init(World& world) {
	fixture_world_init(world);
	world.aircraft_templates["TEST_FIGHTER"] = _fighter_template();
	sim_load(world);
}

static FlightSetup _combat() {
	FlightSetup setup;
	setup.mode = FlightMode::COMBAT;
	setup.scenery = "TEST_FIELD";
	setup.player = {.aircraft = "TEST_PLANE", .start = "HIGH"};
	setup.wingmen[0].aircraft = "TEST_FIGHTER";
	setup.wingmen[3].aircraft = "TEST_PLANE"; // between empty places
	setup.enemies[1].aircraft = "TEST_FIGHTER";
	return setup;
}

TEST_SUITE_TWICE(test_flight_setup_combat) {
	World world {};
	_world_init(world);
	world.scenery_templates["TEST_FIELD"].stp = fixture_path("scenery/air.stp");
	mu_test(flight_setup_begin(world, _combat()).empty());

	mu_test(world.aircrafts.size() == 4);
	const auto& player = world.aircrafts[0];
	mu_test(world.camera.aircraft == &player);
	mu_test(world.camera.mode == CameraMode::Cockpit);
	mu_test(player.start.name == "HIGH");
	mu_test(glm::distance(player.translation, {0, -1000, -500}) < 1);
	mu_test(player.pilot.order.task == PilotTask::NONE); // nobody else flies it

	for (const int wingman : {1, 2}) {
		const auto& self = world.aircrafts[wingman];
		mu_test(self.iff == player.iff);
		mu_test(self.pilot.order.task == PilotTask::DOGFIGHT);
		mu_test(self.pilot.order.target == world.aircrafts[3].id);
		mu_test(glm::distance(self.translation, player.translation) < 200);
		mu_test(glm::distance(self.velocity, player.velocity) < 1);
	}
	const auto& enemy = world.aircrafts[3];
	mu_test(enemy.iff != player.iff);
	mu_test(enemy.pilot.order.target == player.id);
	mu_test(glm::distance(enemy.translation, player.translation) > 5000);
	mu_test(glm::dot(enemy.velocity, player.translation - enemy.translation) > 0); // comes nearer
	mu_test(enemy.weapons.counts[(int) WeaponKind::AIM9] == 2); // what it comes with

	// again: nobody stays from before
	auto setup = _combat();
	setup.missiles = false;
	mu_test(flight_setup_begin(world, setup).empty());
	mu_test(world.aircrafts.size() == 4);
	mu_test(world.aircrafts[3].weapons.counts[(int) WeaponKind::AIM9] == 0);
	mu_test(world.aircrafts[3].weapons.counts[(int) WeaponKind::AIM9X] == 0);
	mu_test(world.aircrafts[3].weapons.counts[(int) WeaponKind::RKT] > 0);
	for (int i = 0; i < 60; i++) {
		sim_advance(world, SIM_DT);
	}
	mu_test(world.aircrafts.size() == 4);
}

TEST_SUITE_TWICE(test_flight_setup_parked) {
	World world {};
	_world_init(world);
	auto setup = _combat();
	setup.mode = FlightMode::FREE; // enemies are left over from the combat screen
	setup.player.start = "PARKED";
	setup.formation = FlightFormation::DELTA;
	mu_test(flight_setup_begin(world, setup).empty());
	mu_test(world.aircrafts.size() == 3);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::FORMATION);
	sim_advance(world, 1);
	for (int i = 0; i < 3; i++) {
		mu_test(!world.aircrafts[i].damage.destroyed);
		for (int j = 0; j < i; j++) {
			mu_test(glm::distance(world.aircrafts[i].translation, world.aircrafts[j].translation) > 20);
		}
	}
}

TEST_SUITE_TWICE(test_flight_setup_wrong_names) {
	World world {};
	_world_init(world);
	auto setup = _combat();
	setup.scenery = "NOWHERE";
	mu_test(!flight_setup_begin(world, setup).empty());
	setup = _combat();
	setup.player.aircraft = "NOTHING";
	mu_test(!flight_setup_begin(world, setup).empty());
	mu_test(world.aircrafts.size() == 1); // the flight before goes on

	// all the rest is optional
	setup = _combat();
	setup.player.start = "NO START";
	setup.wingmen[0].aircraft = "NOTHING";
	setup.enemies[1].start = "NO START";
	mu_test(flight_setup_begin(world, setup).empty());
	mu_test(world.aircrafts.size() == 3);

	// and a scenery without any start
	world.scenery_templates["TEST_FIELD"].stp = "";
	mu_test(flight_setup_begin(world, setup).empty());
	mu_test(world.aircrafts.size() == 3);

	world.settings.default_scenery = "NOWHERE";
	world.settings.default_aircraft = "NOTHING";
	const auto usual = flight_setup_default(world);
	mu_test(usual.scenery == "TEST_FIELD");
	mu_test(world.aircraft_templates.contains(usual.player.aircraft));
}

TEST_SUITE_TWICE(test_flight_loadout) {
	auto self = aircraft_new(_fighter_template());
	aircraft_load(self, test_is_realistic);
	mu_defer(aircraft_unload(self));
	const auto usual = flight_loadout_of(self);
	mu_test(usual.counts[(int) WeaponKind::AIM9X] == 2);
	mu_test(usual.counts[(int) WeaponKind::AIM9] == 2);

	// what it has comes back
	const auto same = flight_loadout_apply(self, usual);
	mu_test(std::equal(std::begin(usual.counts), std::end(usual.counts), std::begin(same.counts)));
	mu_test(same.flares == usual.flares);

	FlightLoadout loadout {.is_custom = true, .fuel = 50};
	mu_test(flight_loadout_max(self, loadout, WeaponKind::AIM9X) == 4);
	loadout.counts[(int) WeaponKind::AIM9] = 2;
	mu_test(flight_loadout_max(self, loadout, WeaponKind::AIM9X) == 2); // the others have only two places
	mu_test(flight_loadout_max(self, loadout, WeaponKind::FUEL) == 1);
	mu_test(self.weapons.counts[(int) WeaponKind::RKT] > 0); // asking changes nothing

	loadout.counts[(int) WeaponKind::AIM9X] = 2;
	loadout.counts[(int) WeaponKind::B500] = 1000; // too many
	loadout.counts[(int) WeaponKind::FUEL] = 1;
	loadout.flares = 7;
	loadout.has_smoke = true;
	self.weapons.gun_rounds = 0;
	const auto loaded = flight_loadout_apply(self, loadout);
	mu_test(loaded.counts[(int) WeaponKind::AIM9X] == 2);
	mu_test(loaded.counts[(int) WeaponKind::AIM9] == 2);
	mu_test(loaded.counts[(int) WeaponKind::FUEL] == 1);
	mu_test(loaded.counts[(int) WeaponKind::B500] == 4); // the tank hangs in the middle
	mu_test(loaded.counts[(int) WeaponKind::AGM65] == 0);
	mu_test(loaded.flares == 7);
	mu_test(self.weapons.smoke_oil > 0);
	mu_test(self.weapons.gun_rounds > 0);
	const float half = self.mass.fuel;
	loadout.fuel = 100;
	flight_loadout_apply(self, loadout);
	mu_test(std::abs(self.mass.fuel - 2 * half) < 1);
}

TEST_SUITE_TWICE(test_flight_loadout_without_places) {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	auto self = aircraft_new({.short_name = "TEST_PLANE", .dat = fixture_path("aircraft/plane.dat"), .dnm = fixture_path("aircraft/plane.dnm")});
	aircraft_load(self, test_is_realistic);
	mu_defer(aircraft_unload(self));
	mu_test(flight_loadout_max(self, {}, WeaponKind::AIM9) == 20); // the file has no limit, a slider needs one
	mu_test(flight_loadout_max(self, {}, WeaponKind::FUEL) == 0);
	FlightLoadout loadout {.is_custom = true, .fuel = 500};
	loadout.counts[(int) WeaponKind::AIM9] = -5;
	const auto loaded = flight_loadout_apply(self, loadout);
	mu_test(loaded.counts[(int) WeaponKind::AIM9] == 0);
	mu_test(self.mass.fuel == 2000);
}

TEST_SUITE_TWICE(test_flight_conditions) {
	World world {};
	flight_conditions_apply(world, {.hour = 21.5f, .wind_from = 270, .wind_speed = 20, .visibility = 3000, .clouds = 2, .turbulence = 4});
	mu_test(world.environment.hour == 21.5f);
	mu_test(world.environment.visibility == 3000);
	mu_test(world.environment.clouds.size() == 1);
	mu_test(world.wind.x > 10 && world.wind.x < 11); // from the west to the east, 20 kt
	mu_test(std::abs(world.wind.z) < 0.01f);
	for (int clouds = 0; clouds < 4; clouds++) {
		flight_conditions_apply(world, {.wind_from = 45, .wind_speed = 12, .visibility = 9000, .clouds = clouds});
		const auto read = flight_conditions_of(world);
		mu_test(read.clouds == clouds);
		mu_test(read.wind_from == 45);
		mu_test(read.wind_speed == 12);
		mu_test(read.hour == 12);
	}
	flight_conditions_apply(world, {});
	mu_test(world.wind == glm::vec3(0));
	mu_test(flight_conditions_of(world).wind_from == 0);
}

TEST_SUITE_TWICE(test_flight_formations) {
	for (const auto formation : {FlightFormation::NONE, FlightFormation::DIAMOND, FlightFormation::DELTA}) {
		for (int i = 0; i < FLIGHT_WINGMEN_MAX; i++) {
			const auto place = flight_formation_place(formation, i);
			mu_test(place.z <= 0); // nobody flies in front of the leader
			mu_test(glm::length(place) > 20);
			for (int j = 0; j < i; j++) {
				mu_test(glm::distance(place, flight_formation_place(formation, j)) > 20);
			}
		}
	}
}

TEST_SUITE_TWICE(test_flight_demo) {
	World world {};
	_world_init(world);
	flight_demo_begin(world, "TEST_FIGHTER", 2);
	mu_test(world.aircrafts.size() == 3);
	for (int i = 0; i < 60 * 30; i++) {
		sim_advance(world, SIM_DT);
	}
	for (const auto& aircraft : world.aircrafts) { // nobody has to look after them
		mu_test(!aircraft.damage.destroyed);
		mu_test(aircraft.translation.y < -200);
	}
}
