// Pilots in the aircraft and sceneries of the user's own YSFLIGHT files.
#include "tests/airfield.h"
#include "tests/test.h"

static void _init(World& world) {
	const auto dir = assets_path(".");
	airfield_world_init(world); // changes it
	assets_dir_set(dir);
	world.aircrafts[0].translation = {0, -1, 100'000}; // out of the way
	for (const auto& [name, aircraft_template] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		world.aircraft_templates[name] = aircraft_template;
	}
}

// All kinds: small, big, slow roll, weak brakes, and ones that barely get slower on the way down.
TEST_SUITE(test_assets_pilot_lands) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"CESSNA_172R", "B747", "B777", "CONCORDE", "F-15C_EAGLE", "F-1", "KFIR", "G4M_TYPE1BOMBER", "A6M5_ZERO"}) {
		World world {};
		_init(world);
		const int index = airfield_add_plane(world, 0, {200, -500, -10'000}, 0, 90, name);
		const auto& self = world.aircrafts[index];
		pilot_command(world.aircrafts[index], {.task = PilotTask::LAND, .name = "TEST_ILS"});
		float along = 0, across = 0;
		for (int i = 0; i < 1500 && self.pilot.phase != PilotPhase::TAXI_IN; i++) {
			sim_advance(world, 1);
			along = self.translation.z;
			across = self.translation.x;
		}
		mu::log_info("'{}' stops at {} {} damage {}", name, along, across, self.damage.taken);
		mu_test(self.pilot.phase == PilotPhase::TAXI_IN);
		mu_test(along > -1500 && along < 1600);
		mu_test(std::abs(across) < 15);
		mu_test(self.damage.taken == 0);
	}
}

// At its landing speed a P-51 needs almost all of its power. Whoever takes off slower than that flies, but never climbs. The nose
// of the last two points down as long as they stand on their wheels.
TEST_SUITE(test_assets_pilot_climbs_after_take_off) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"P-51_MUSTANG", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "ALPHAJET", "AMX"}) {
		World world {};
		_init(world);
		const int index = airfield_add_plane(world, 0, {0, 0, -1500}, 0, 0, name);
		auto& self = world.aircrafts[index];
		self.controls = {.wheel_brake = true, .gear = {1, 1}};
		self.engine.speed_percent = 0;
		self.should_be_parked = true;
		sim_advance(world, 1);
		pilot_command(self, {.task = PilotTask::HEADING, .altitude = 1000});
		sim_advance(world, 75);
		mu::log_info("'{}' is at {} m", name, -self.translation.y);
		mu_test(-self.translation.y > 150 && !self.damage.destroyed);
	}
}

TEST_SUITE(test_assets_pilot_dogfight) {
	TEST_NEEDS_ASSETS()

	for (const auto& [a, b] : {std::pair{"F-15C_EAGLE", "MIG-23_FLOGGER"}, {"F-86_BLUEIMPULSE", "MIG-15_FAGOT"}, {"B-52_STRATOFORTRESS", "MIG-21_FISHBED"}}) {
		World world {};
		_init(world);
		const int fighters[] {
			airfield_add_plane(world, 1, {-20'000, -3000, 0}, 0, 200, a),
			airfield_add_plane(world, 2, {-19'700, -3000, 8000}, 180, 200, b),
		};
		for (const int i : fighters) {
			airfield_load_gun(world.aircrafts[i], 3000);
			pilot_command(world.aircrafts[i], {.task = PilotTask::DOGFIGHT});
		}
		const auto is_over = [&] { return world.aircrafts[fighters[0]].damage.destroyed || world.aircrafts[fighters[1]].damage.destroyed; };
		for (int i = 0; i < 600 && !is_over(); i++) {
			sim_advance(world, 1);
		}
		mu_test(is_over());
		for (const int i : fighters) { // by a gun, not by the ground
			const auto& damage = world.aircrafts[i].damage;
			mu_test(!damage.destroyed || damage.cause == DamageCause::WEAPON);
		}
	}
}

// weak engines and steep hills
TEST_SUITE(test_assets_pilot_dogfight_in_hills) {
	TEST_NEEDS_ASSETS()

	const auto sceneries = scenery_templates_from_dir(assets_path("scenery"));
	const auto it = sceneries.find("SMALL_MAP");
	if (it == sceneries.end()) {
		TEST_SKIP("no SMALL_MAP")
	}
	int crashed = 0;
	for (const auto& [a, b] : {std::pair{"HURRICANE", "A6M5_ZERO"}, {"P-51_MUSTANG", "FOCKE_WULF_FW190"}}) {
		World world {};
		_init(world);
		world.scenery = scenery_new(it->second);
		sim_advance(world, SIM_DT);
		mu::Vec<int> fighters;
		for (int i = 0; i < 4; i++) {
			const bool first = i < 2;
			fighters.push_back(airfield_add_plane(world, first ? 1 : 2, {400 * (i % 2), -800, first ? 0 : 8000}, first ? 0 : 180, 90, first ? a : b));
		}
		for (const int i : fighters) {
			pilot_command(world.aircrafts[i], {.task = PilotTask::DOGFIGHT});
		}
		sim_advance(world, 200);
		for (const int i : fighters) {
			const auto& damage = world.aircrafts[i].damage;
			crashed += damage.destroyed && damage.cause == DamageCause::GROUND;
		}
	}
	mu_test(crashed <= 1); // a stall in a narrow valley may end there
}

// what the scenery sends to fly around lives, and moves
TEST_SUITE(test_assets_pilot_traffic) {
	TEST_NEEDS_ASSETS()

	World world {};
	_init(world);
	world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
	const auto sceneries = scenery_templates_from_dir(assets_path("scenery"));
	const auto it = sceneries.find("AOMORI");
	if (it == sceneries.end()) {
		TEST_SKIP("no AOMORI")
	}
	world.scenery = scenery_new(it->second);
	world.settings.traffic = true;
	sim_advance(world, 2 * SIM_DT);
	mu_test(world.aircrafts.size() > 2);

	int flew = 0;
	mu::Vec<bool> was_in_air(world.aircrafts.size());
	for (int i = 0; i < 300; i++) {
		sim_advance(world, 1);
		for (int k = 1; k < (int) world.aircrafts.size(); k++) {
			const auto& traffic = world.aircrafts[k];
			mu_assert(!traffic.damage.destroyed);
			if (!was_in_air[k] && !aircraft_on_ground(traffic) && glm::length(traffic.velocity) > 40) {
				was_in_air[k] = true;
				flew++;
			}
		}
	}
	mu_test(flew >= 2);
}

// what flies behind the main menu, over each scenery. The first start of ATOLL is in a hall inside of a mountain
TEST_SUITE(test_assets_pilot_demo) {
	TEST_NEEDS_ASSETS();
	for (const auto& [name, scenery_template] : scenery_templates_from_dir(assets_path("scenery"))) {
		World world {};
		signal_listen(world.signals.scenery_loaded); // aircrafts
		signal_listen(world.signals.scenery_loaded); // ground objects
		world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
		world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
		world.scenery = scenery_new(scenery_template);
		sim_load(world);
		flight_demo_begin(world, "F-18E_SUPERHORNET", 2);
		const float altitude = -world.aircrafts[0].translation.y;
		int wrecks = 0, seconds = 0;
		for (; seconds < 10 && wrecks == 0; seconds++) {
			for (int i = 0; i < 60; i++) {
				sim_advance(world, SIM_DT);
			}
			memory_reset_tmp();
			wrecks = std::count_if(world.aircrafts.begin(), world.aircrafts.end(), [](const auto& aircraft) { return aircraft.damage.destroyed; });
		}
		fmt::print(stderr, "{} from {:.0f} m, {} wrecks after {} s\n", name, altitude, wrecks, seconds);
		mu_test(world.aircrafts.size() >= 3 && wrecks == 0);
	}
}
