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

// it stands near the south end of the runway and begins to take off
static Aircraft& _take_off(World& world, const char* name) {
	const int index = airfield_add_plane(world, 0, {0, 0, -1500}, 0, 0, name);
	auto& self = world.aircrafts[index];
	self.controls = {.wheel_brake = true, .gear = {1, 1}};
	self.engine.speed_percent = 0;
	self.should_be_parked = true;
	sim_advance(world, 1);
	pilot_command(self, {.task = PilotTask::HEADING, .altitude = 1000});
	return self;
}

// Landing practice puts everybody where he only has to go on: without a hand on the stick he stays on the way down, and a computer lands from there.
TEST_SUITE_TWICE(test_assets_landing_practice) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"CESSNA_172R", "F-15C_EAGLE", "B747"}) {
		World world {};
		_init(world);
		const auto begin = [&] {
			mu_test(mode_start(world, {.kind = ModeKind::LANDING, .aircraft = name, .runway = 0}).empty());
			sim_advance(world, SIM_DT);
			mu_test(world.mode.is_running && world.mode.error.empty());
		};
		begin();
		const auto runway = world.airports.runways[0];
		const auto height_above_way = [&] {
			const auto& self = *world.camera.aircraft;
			const auto way = self.translation - runway.touchdown;
			return -way.y - self.landing_gear.rest_height + glm::dot(way, runway.dir) * std::tan(runway.glide);
		};
		const float speed = aircraft_airspeed(*world.camera.aircraft);
		sim_advance(world, 10);
		const float off = height_above_way(), across = world.camera.aircraft->translation.x - runway.touchdown.x;
		mu::log_info("'{}' {:.0f} m/s: {:.1f} m above and {:.1f} m beside the way after 10 s, at {:.0f} m/s", name, speed, off, across, aircraft_airspeed(*world.camera.aircraft));
		mu_test(std::abs(off) < 15 && std::abs(across) < 30);

		begin();
		auto& self = *world.camera.aircraft;
		world.airports.runways[0].name = "THIS_ONE";
		pilot_command(self, {.task = PilotTask::LAND, .name = "THIS_ONE"});
		int seconds = 0;
		for (; seconds < 400 && world.mode.is_running; seconds++) {
			sim_advance(world, 1);
		}
		mu::log_info("'{}' stops after {} s at {:.0f} {:.0f}, damage {}: {}", name, seconds, self.translation.x, self.translation.z, self.damage.taken, world.flight_result.reason);
		mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && self.damage.taken == 0);
		mu_test(std::abs(self.translation.z) < 1600 && std::abs(self.translation.x) < 15);
		memory_reset_tmp();
	}
}

// All kinds: small, big, slow roll, weak brakes, and ones that barely get slower on the way down.
TEST_SUITE_TWICE(test_assets_pilot_lands) {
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

// Whoever survives a fight comes home, with weak engines, elevator and ailerons too.
TEST_SUITE_REALISTIC(test_assets_pilot_lands_damaged) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"CESSNA_172R", "B747", "F-15C_EAGLE", "F-104_STARFIGHTER", "G4M_TYPE1BOMBER", "P-51_MUSTANG"}) {
		World world {};
		_init(world);
		auto& self = world.aircrafts[airfield_add_plane(world, 0, {200, -700, -16'000}, 0, 150, name)];
		self.damage.broken = (uint8_t) AircraftPart::ENGINE | (uint8_t) AircraftPart::ELEVATOR | (uint8_t) AircraftPart::AILERONS;
		pilot_command(self, {.task = PilotTask::LAND, .name = "TEST_ILS"});
		for (int i = 0; i < 1500 && self.pilot.phase != PilotPhase::TAXI_IN; i++) {
			sim_advance(world, 1);
		}
		mu::log_info("'{}' stops at {} {} damage {}", name, self.translation.z, self.translation.x, self.damage.taken);
		mu_test(self.pilot.phase == PilotPhase::TAXI_IN && self.damage.taken == 0 && std::abs(self.translation.x) < 15);
	}
}

// At its landing speed a P-51 needs almost all of its power. Whoever takes off slower than that flies, but never climbs. The nose
// of the last two points down as long as they stand on their wheels.
TEST_SUITE_TWICE(test_assets_pilot_climbs_after_take_off) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"P-51_MUSTANG", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "ALPHAJET", "AMX"}) {
		World world {};
		_init(world);
		auto& self = _take_off(world, name);
		sim_advance(world, 75);
		mu::log_info("'{}' is at {} m", name, -self.translation.y);
		mu_test(-self.translation.y > 150 && !self.damage.destroyed);
	}
}

// Missions and game modes begin on runways like this one of 3 km. Who needs a longer one with the fuel that it begins with stays parked.
TEST_SUITE_TWICE(test_assets_pilot_all_take_off) {
	TEST_NEEDS_ASSETS()

	int parked = 0, count = 0;
	for (const auto& [name, _] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		World world {};
		_init(world);
		auto& self = _take_off(world, name.c_str());
		if (self.rotor.exists || self.cl_consts.slope == 0) {
			continue; // no computer flies a helicopter
		}
		int seconds = 0;
		for (; seconds < 240 && -self.translation.y < 100; seconds++) {
			sim_advance(world, 1);
		}
		if (-self.translation.y < 100 || self.damage.destroyed) {
			fmt::print(stderr, "'{}' is at {:.0f} m after {} s, damage {}\n", name, -self.translation.y, seconds, self.damage.taken);
			parked++;
		}
		count++;
	}
	mu_test(parked == 0);
	mu_test(count == 83);
}

// A long one that comes on the runway in another direction lines up on the next few hundred metres of it.
TEST_SUITE_REALISTIC(test_assets_pilot_lines_up) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"AIRBUS320", "B737", "B747", "CONCORDE"}) {
		for (const float heading : {180.0f, -90.0f}) {
			World world {};
			_init(world);
			const int index = airfield_add_plane(world, 0, {10, 0, -1480}, heading, 0, name);
			auto& self = world.aircrafts[index];
			self.controls = {.wheel_brake = true, .gear = {1, 1}};
			self.mass.fuel *= 0.3f;
			self.should_be_parked = true;
			sim_advance(world, 1);
			pilot_command(self, {.task = PilotTask::HEADING, .altitude = 1000});
			int seconds = 0;
			for (; seconds < 300 && self.pilot.phase != PilotPhase::TAKE_OFF; seconds++) {
				sim_advance(world, 1);
			}
			mu::log_info("'{}' from {} degrees begins to take off after {} s at {:.0f} {:.0f}", name, heading, seconds, self.translation.x, self.translation.z);
			mu_test(self.pilot.phase == PilotPhase::TAKE_OFF && self.translation.z < -600);
			memory_reset_tmp();
		}
	}
}

static void _take_off_in(const glm::vec3& wind, std::initializer_list<const char*> names) {
	for (const auto* name : names) {
		World world {};
		_init(world);
		world.wind = wind;
		auto& self = _take_off(world, name);
		float aside = 0;
		for (int i = 0; i < 90 * 60; i++) {
			sim_advance(world, SIM_DT);
			aside = aircraft_on_ground(self) ? std::max(aside, std::abs(self.translation.x)) : aside;
		}
		mu::log_info("'{}' takes off in wind {} {} at most {:.1f} m beside, and is at {:.0f} m", name, wind.x, wind.z, aside, -self.translation.y);
		mu_test(aside < 18 && -self.translation.y > 50 && !self.damage.destroyed);
		memory_reset_tmp();
	}
}

static void _land_in(const glm::vec3& wind, float turbulence, float aside_max, std::initializer_list<const char*> names) {
	for (const auto* name : names) {
		World world {};
		_init(world);
		world.wind = wind;
		world.environment.turbulence = turbulence;
		const int index = airfield_add_plane(world, 0, {200, -500, -10'000}, 0, 90, name);
		const auto& self = world.aircrafts[index];
		pilot_command(world.aircrafts[index], {.task = PilotTask::LAND, .name = "TEST_ILS"});
		float aside = 0;
		for (int i = 0; i < 1500 * 60 && self.pilot.phase != PilotPhase::TAXI_IN; i++) {
			sim_advance(world, SIM_DT);
			aside = aircraft_on_ground(self) ? std::max(aside, std::abs(self.translation.x)) : aside;
		}
		mu::log_info("'{}' lands in wind {} {} at most {:.1f} m beside, damage {}", name, wind.x, wind.z, aside, self.damage.taken);
		mu_test(self.pilot.phase == PilotPhase::TAXI_IN && aside < aside_max && self.damage.taken == 0);
		memory_reset_tmp();
	}
}

// With a tail wheel the wind turns the nose, and in a take-off the propeller too, most of all when the tail is up. All stay on the runway, which is 45 m wide.
TEST_SUITE_REALISTIC(test_assets_pilot_takes_off_in_wind) {
	TEST_NEEDS_ASSETS()

	for (const glm::vec3 wind : {glm::vec3{0, 0, -10}, {5, 0, 0}, {-5, 0, 0}}) {
		_take_off_in(wind, {"CESSNA_172R", "P-51_MUSTANG", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "A6M5_ZERO", "LANCASTER", "C-130_HERCULES"});
	}
}

constexpr auto LANDING_IN_WIND = {"CESSNA_172R", "P-51_MUSTANG", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "A6M5_ZERO", "G4M_TYPE1BOMBER", "B747", "F-15C_EAGLE", "KFIR"};

TEST_SUITE_REALISTIC(test_assets_pilot_lands_in_wind) {
	TEST_NEEDS_ASSETS()

	_land_in({0, 0, -10}, 0, 15, LANDING_IN_WIND);
}

TEST_SUITE_REALISTIC(test_assets_pilot_lands_in_wind_from_left) {
	TEST_NEEDS_ASSETS()

	_land_in({5, 0, 0}, 0, 15, LANDING_IN_WIND);
}

TEST_SUITE_REALISTIC(test_assets_pilot_lands_in_wind_from_right) {
	TEST_NEEDS_ASSETS()

	_land_in({-5, 0, 0}, 0, 15, LANDING_IN_WIND);
}

// Their rudder is too weak for that, only the tail wheel holds them.
TEST_SUITE_REALISTIC(test_assets_pilot_on_tail_wheel_in_side_wind) {
	TEST_NEEDS_ASSETS()

	_land_in({10, 0, 0}, 0, 22, {"P-51_MUSTANG", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "A6M5_ZERO", "LANCASTER"});
	_take_off_in({10, 0, 0}, {"P-51_MUSTANG", "SPITFIRE", "HURRICANE", "FOCKE_WULF_FW190", "A6M5_ZERO", "LANCASTER"});
}

// Air that sinks throws them on the runway if they don't brake early enough.
TEST_SUITE_REALISTIC(test_assets_pilot_lands_in_rough_air) {
	TEST_NEEDS_ASSETS()

	_land_in({0, 0, -10}, 2, 22, {"CESSNA_172R", "P-51_MUSTANG", "SPITFIRE", "G4M_TYPE1BOMBER", "B747"});
}

// The way down to a ship is steep and ends without a flare. Those that are made for it touch as fast as the real ones, and all of their wheels survive it.
TEST_SUITE_REALISTIC(test_assets_pilot_lands_on_ship) {
	TEST_NEEDS_ASSETS()

	World world {};
	_init(world);
	world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
	const auto sceneries = scenery_templates_from_dir(assets_path("scenery"));
	const auto it = sceneries.find("AOMORI");
	if (it == sceneries.end()) {
		TEST_SKIP("the scenery is missing")
	}
	world.scenery = scenery_new(it->second);
	sim_advance(world, 2 * SIM_DT);
	for (const auto* name : {"A-4_SKYHAWK", "A-6_INTRUDER", "EA-6B_PROWLER", "F-14_TOMCAT", "F-18C_HORNET", "F-18E_SUPERHORNET", "F-4E_PHANTOM", "S-3_VIKING",
			"E-2C_HAWKEYE", "T-2_BLUEIMPULSE", "RAFALE"}) {
		Runway deck;
		mu_assert(runway_find(world, "CARRIER_01", deck));
		const int index = airfield_add_plane(world, 0, deck.touchdown - 6000.0f * deck.dir - glm::vec3{0, 300, 0}, glm::degrees(heading_of(deck.dir)), 90, name);
		pilot_command(world.aircrafts[index], {.task = PilotTask::LAND, .name = "CARRIER_01"});
		int seconds = 0;
		for (; seconds < 400 && world.aircrafts[index].pilot.phase != PilotPhase::ARRIVED; seconds++) {
			sim_advance(world, 1);
		}
		const auto& self = world.aircrafts[index];
		mu::log_info("'{}' has landed on the ship after {} s, damage {}", name, seconds, self.damage.taken);
		mu_test(self.pilot.phase == PilotPhase::ARRIVED && self.damage.taken == 0);
		world.aircrafts[index].should_be_removed = true;
		sim_advance(world, SIM_DT);
		memory_reset_tmp();
	}
}

// every helicopter flies over the ridge and back, stops where it should and lands, and those with weapons use them
TEST_SUITE_TWICE(test_assets_pilot_helicopters) {
	TEST_NEEDS_ASSETS()

	World world {};
	_init(world);
	int flown = 0;
	for (const auto* name : {"AH-1_COBRA", "AH-64_APACHE", "UH-60_BLACKHAWK", "V-107"}) {
		if (world.aircraft_templates.count(name) == 0) {
			continue;
		}
		flown++;
		const int index = airfield_add_plane(world, 1, {60, 0, 0}, 0, 0, name);
		{
			auto& self = world.aircrafts[index];
			self.engine.speed_percent = 0;
			self.should_be_parked = true;
		}
		sim_advance(world, 1);
		const auto fly_until = [&](int seconds, const auto& is_there) {
			for (int i = 0; i < seconds && !is_there(world.aircrafts[index]); i++) {
				sim_advance(world, 1);
				memory_reset_tmp();
			}
			return is_there(world.aircrafts[index]);
		};
		const auto hovers_at = [](float x) {
			return [x](const Aircraft& self) { return std::abs(self.translation.x - x) < 10 && glm::length(self.velocity) < 1; };
		};
		for (const float x : {17'000, 3000}) {
			pilot_command(world.aircrafts[index], {.task = PilotTask::GO_TO, .position = {x, 0, 0}, .altitude = 200});
			const bool is_there = fly_until(900, hovers_at(x));
			const auto& self = world.aircrafts[index];
			mu::log_info("{} at {}, {} m high, {} m/s, damage {}", name, self.translation.x, -self.translation.y, glm::length(self.velocity), self.damage.taken);
			mu_test(is_there && self.damage.taken == 0);
		}
		if (const auto& weapons = world.aircrafts[index].weapons; weapons.gun_rounds > 0 || weapons.counts[(int) WeaponKind::RKT] > 0) {
			auto& truck = *std::find_if(world.ground_objs.begin(), world.ground_objs.end(), [](const auto& it) { return it.ground_obj_template.short_name == "TEST_TRUCK"; });
			truck.spawn.iff = 2;
			truck.can_be_target = true;
			truck.damage = {.strength = truck.damage.strength};
			pilot_command(world.aircrafts[index], {.task = PilotTask::GROUND_ATTACK, .target = truck.id});
			mu_test(fly_until(400, [&](const Aircraft&) { return truck.damage.destroyed; }));
		}
		pilot_command(world.aircrafts[index], {.task = PilotTask::LAND});
		mu_test(fly_until(400, [](const Aircraft& self) { return self.pilot.phase == PilotPhase::ARRIVED; }));
		mu_test(world.aircrafts[index].damage.taken == 0);
		world.aircrafts[index].should_be_removed = true;
		sim_advance(world, SIM_DT);
	}
	mu_test(flown > 0);
}

TEST_SUITE_TWICE(test_assets_pilot_dogfight) {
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

// Two of the same speed, who both turn badly and have only guns. They used to fly behind each other until the fuel was gone.
TEST_SUITE_REALISTIC(test_assets_pilot_dogfight_of_equals) {
	TEST_NEEDS_ASSETS()

	int won = 0;
	constexpr int TRIES = 4;
	for (int i = 0; i < TRIES; i++) {
		World world {};
		_init(world);
		const int fighters[] {
			airfield_add_plane(world, 1, {-20'000, -3000, 0}, 0, 200, "F-104_STARFIGHTER"),
			airfield_add_plane(world, 2, {-19'700.0f + 400 * i, -3000 - 200 * i, 8000}, 180, 200, "MIG-21_FISHBED"),
		};
		for (const int fighter : fighters) {
			aircraft_unload_weapons(world.aircrafts[fighter]);
			airfield_load_gun(world.aircrafts[fighter], 3000);
			pilot_command(world.aircrafts[fighter], {.task = PilotTask::DOGFIGHT});
		}
		const auto is_lost = [&](int fighter) {
			const auto& damage = world.aircrafts[fighter].damage;
			return damage.destroyed && damage.cause == DamageCause::WEAPON;
		};
		for (int second = 0; second < 600 && !is_lost(fighters[0]) && !is_lost(fighters[1]); second++) {
			sim_advance(world, 1);
			memory_reset_tmp();
		}
		won += is_lost(fighters[0]) || is_lost(fighters[1]);
	}
	mu::log_info("{} of {} have a winner", won, TRIES);
	mu_test(won >= TRIES / 2);
}

// Level 1 against level 5, both in the same aircraft. Which of them wins one fight depends on the last bit, so there are many.
TEST_SUITE_TWICE(test_assets_pilot_level_wins) {
	TEST_NEEDS_ASSETS()

	int won = 0, lost = 0;
	for (int i = 0; i < 12; i++) {
		World world {};
		_init(world);
		const auto* name = i % 4 < 2 ? "F-16C_FIGHTINGFALCON" : "P-51_MUSTANG";
		const int fighters[] {
			airfield_add_plane(world, 1, {-20'000, -3000, 0}, 0, 200, name),
			airfield_add_plane(world, 2, {-19'700.0f + 300 * i, -3000 - 100 * i, 8000}, 180, 200, name),
		};
		const int best = fighters[i % 2], worst = fighters[1 - i % 2];
		for (const int fighter : fighters) {
			auto& self = world.aircrafts[fighter];
			aircraft_unload_weapons(self);
			airfield_load_gun(self, 3000);
			pilot_command(self, {.task = PilotTask::DOGFIGHT});
			self.pilot.skill = fighter == best ? 1 : PILOT_SKILL_MIN;
		}
		for (int second = 0; second < 300 && !world.aircrafts[best].damage.destroyed && !world.aircrafts[worst].damage.destroyed; second++) {
			sim_advance(world, 1);
			memory_reset_tmp();
		}
		won += world.aircrafts[worst].damage.destroyed;
		lost += world.aircrafts[best].damage.destroyed;
	}
	mu::log_info("level 5 wins {} and loses {}", won, lost);
	mu_test(won >= 8 && lost <= 4);
}

// weak engines and steep hills
TEST_SUITE_TWICE(test_assets_pilot_dogfight_in_hills) {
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

// what the scenery sends to fly around lives, and moves. In the second one a YS-11 has two runways to take off from, and trees around the way to the other one
TEST_SUITE_TWICE(test_assets_pilot_traffic) {
	TEST_NEEDS_ASSETS()

	for (const auto* name : {"AOMORI", "NORTH_KYUSYU"}) {
		World world {};
		_init(world);
		world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
		const auto sceneries = scenery_templates_from_dir(assets_path("scenery"));
		const auto it = sceneries.find(name);
		if (it == sceneries.end()) {
			TEST_SKIP("a scenery is missing")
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
		memory_reset_tmp();
	}
}

// Gusts of 5 m/s stall nobody who turns around and around.
TEST_SUITE_REALISTIC(test_assets_pilot_in_gusts) {
	TEST_NEEDS_ASSETS()

	for (const auto& [name, speed] : {std::pair{"A-10A_THUNDERBOLT2", 120.0f}, {"AV-8B_HARRIER", 150.0f}, {"B747", 180.0f}, {"C-130_HERCULES", 120.0f},
			{"CESSNA_172R", 55.0f}, {"F-15C_EAGLE", 150.0f}, {"F-16C_FIGHTINGFALCON", 150.0f}, {"MIG-21_FISHBED", 180.0f}, {"P-51_MUSTANG", 120.0f},
			{"SPITFIRE", 120.0f}}) {
		World world {};
		_init(world);
		const int index = airfield_add_plane(world, 0, {0, -2000, 0}, 0, speed, name);
		const auto& self = world.aircrafts[index];
		world.environment.turbulence = 5;
		float most = 0;
		for (int i = 0; i < 180 * 60; i++) {
			if (i % 1800 == 0) {
				pilot_command(world.aircrafts[index], {.task = PilotTask::HEADING, .altitude = 2000, .heading = glm::radians(175.0f * (i / 1800))});
			}
			sim_advance(world, SIM_DT);
			most = std::max(most, aircraft_angle_of_attack(self) / self.cl_consts.aoa_crit_pos);
		}
		mu::log_info("'{}' has at most {:.2f} of the critical angle, at {} m", name, most, -self.translation.y);
		mu_test(most < 1);
		mu_test(std::abs(-self.translation.y - 2000) < 100);
	}
}

// In those of a thunderstorm the light ones do stall. Then they fly again at once, ailerons against the wing that drops would make a spin of it.
TEST_SUITE_REALISTIC(test_assets_pilot_in_a_thunderstorm) {
	TEST_NEEDS_ASSETS()

	struct Storm {
		const char* name;
		float gusts, altitude;
		int first_place, places; // the gusts are others everywhere
	};
	for (const auto& [name, gusts, altitude, first_place, places] : {Storm{"PIPER_ARCHER(WASHIN-AIR_MARKING)", 10, 800, 0, 6},
			{"PIPER_ARCHER(WASHIN-AIR_MARKING)", 7, 600, 0, 5}, {"PIPER_ARCHER(WASHIN-AIR_MARKING)", 7, 800, 22, 1}, {"CESSNA_172R", 10, 800, 0, 3}}) {
		float lowest = INFINITY;
		for (int i = first_place; i < first_place + places; i++) {
			World world {};
			_init(world);
			const int index = airfield_add_plane(world, 0, {10000.0f * i, -altitude, -100'000}, 0, 55, name);
			world.environment.turbulence = gusts;
			pilot_command(world.aircrafts[index], {.task = PilotTask::CIRCLE, .position = {10000.0f * i, 0, -100'000}, .altitude = altitude});
			for (int k = 0; k < 180 * 60; k++) {
				sim_advance(world, SIM_DT);
				lowest = std::min(lowest, -world.aircrafts[index].translation.y);
			}
			mu_test(!world.aircrafts[index].damage.destroyed);
			memory_reset_tmp();
		}
		mu::log_info("'{}' in gusts of {} m/s is at least {} m high", name, gusts, lowest);
	}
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
