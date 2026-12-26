#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#include "tests/airfield.h"
#include "tests/log_counter.h"
#include "tests/test.h"

// tests/fixtures/missions/all_tokens.yfs has every keyword that missions of YSFLIGHT have

static bool _near(float a, float b, float error = 0.01f) {
	return std::abs(a - b) <= error;
}

static bool _near(const glm::vec3& a, const glm::vec3& b, float error = 0.01f) {
	return glm::distance(a, b) <= error;
}

static std::string _text_of(const std::string& path) {
	std::ifstream file(path);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

// a file that is gone when the test ends
struct TmpFile {
	std::string path;
	explicit TmpFile(const char* name) : path((std::filesystem::temp_directory_path()
		/ (std::string("openysf_") + std::to_string(std::random_device{}()) + "_" + name)).string()) {}
	~TmpFile() { std::remove(path.c_str()); }
};

///////////////////////////// files /////////////////////////////

TEST_SUITE_TWICE(test_mission_reads_every_token) {
	LogCounter logs;
	Mission mission;
	mu_test(mission_from_yfs_file(fixture_path("missions/all_tokens.yfs"), mission));
	mu_test(logs.warnings == 0 && logs.errors == 0);

	mu_test(mission.version == 20200101);
	mu_test(mission.title == "All Tokens");
	mu_test(!mission.can_continue);
	mu_test(mission.scenery == "TEST_AIRFIELD");
	mu_test(!mission.has_scenery_ground_objs && mission.has_scenery_traffic && !mission.ground_fire);
	mu_test(mission.scenery_iff == 2);
	mu_test(mission.allowed.gun && !mission.allowed.aam && mission.allowed.agm && !mission.allowed.bomb && mission.allowed.rocket);
	mu_test(!mission.night);
	mu_test(_near(*mission.wind, {3, 0, -4}));
	mu_test(_near(*mission.visibility, 12000));
	mu_test(mission.clouds.size() == 1);
	mu_test(mission.clouds[0].bottom == 200 && mission.clouds[0].top == 300 && mission.clouds[0].coverage == 1);

	mu_test(mission.texts.size() == 3);
	const auto briefing = mission_briefing(mission);
	mu_test(briefing.size() == 2 && briefing[0] == "for all" && briefing[1] == "in English");
	mu_test(mission.pictures.size() == 2 && mission.pictures[0] == "AAAABBBB" && mission.pictures[1] == "CCCC");

	mu_test(mission.goals.size() == 10);
	for (int i = 0; i < 10; i++) {
		mu_test(mission.goals[i].kind == (MissionGoalKind) i); // the file has them in the order of the enum
	}
	mu_test(mission.goals[0].tag == "TANK_1" && mission.goals[1].count == 3 && mission.goals[4].count == 2);
	mu_test(mission.goals[8].tag == "TEST_AIRPORT" && mission.goals[9].tag == "SHIP_1");

	mu_test(mission.events.size() == 2); // sorted by time
	mu_test(_near(mission.events[0].time, 30.5f) && *mission.events[0].visibility == 5000 && !mission.events[0].clouds);
	mu_test(mission.events[1].time == 60 && !mission.events[1].visibility && _near((*mission.events[1].clouds)[0].bottom, 304.8f));
	mu_test(mission.approaches.size() == 1);
	mu_test(mission.approaches[0].type == "ILS" && mission.approaches[0].destination == "TEST_AIRPORT" && mission.approaches[0].ils == "TEST_ILS");

	mu_test(mission.aircrafts.size() == 3);
	const auto& player = mission.aircrafts[0];
	mu_test(player.name == "TEST_PLANE" && player.is_player && player.start == "PARKED" && player.start_iff == 0);
	mu_test(player.tag == "PLAYER" && player.tag_id == 7 && player.landed == -1 && player.home == "SHIP_1");
	mu_test(*player.loadout.fuel == 0.5f && *player.loadout.smoke_oil == 25 && player.loadout.unloads);
	mu_test(player.loadout.items.size() == 1 && player.loadout.items[0].name == "AIM9" && player.loadout.items[0].count == 2);
	mu_test(player.supply.items.size() == 1 && player.supply.items[0].name == "AGM65" && *player.supply.fuel == 1);

	const auto& enemy = mission.aircrafts[1];
	mu_test(!enemy.is_player && enemy.start_iff == -1 && enemy.iff == 1 && enemy.ignores_radio);
	mu_test(_near(*enemy.position, {100, -500, -200})); // files have +y up
	mu_test(_near(glm::degrees(*enemy.attitude), {90, 5, -10}));
	mu_test(_near(*enemy.speed, 100) && !*enemy.landing_gear_is_out);
	mu_test(enemy.loadout.items.size() == 4 && enemy.loadout.items[3].name == "B500" && enemy.loadout.items[3].replaces);
	mu_test(enemy.intentions.size() == 2);
	const auto& go_to = enemy.intentions[0];
	mu_test(go_to.kind == MissionIntentionKind::GO_TO && go_to.altitude_min == 300 && go_to.speed == 150);
	mu_test(go_to.points.size() == 2 && _near(go_to.points[1], {1000, -600, 5000}));
	const auto& dogfight = enemy.intentions[1];
	mu_test(dogfight.kind == MissionIntentionKind::DOGFIGHT && dogfight.target == "PLAYER");
	mu_test(dogfight.dogfight.load_max == 5 && dogfight.dogfight.tail_radar == 20 && dogfight.dogfight.wait_secs == 180);
	mu_test(dogfight.dogfight.hold_until == 5000 && dogfight.dogfight.wait_until == 4000);
	mu_test(dogfight.dogfight.partner == 2 && dogfight.dogfight.give_up_distance == 9000);

	const auto& intentions = mission.aircrafts[2].intentions;
	mu_test(intentions.size() == 4);
	const auto& formation = intentions[0].formation;
	mu_test(intentions[0].kind == MissionIntentionKind::FORMATION && formation.leader == 0 && _near(formation.place, {-20.5f, 2, -8}));
	mu_test(formation.transitions.size() == 2 && _near(formation.transitions[1], {-10, 2, -8}) && formation.smoke_with_leader);
	mu_test(formation.followers.size() == 1 && formation.followers[0].aircraft == 1 && _near(formation.followers[0].place, {10, 2, -8}));
	mu_test(intentions[1].kind == MissionIntentionKind::GROUND_ATTACK && intentions[1].target == "TANK_1");
	mu_test(intentions[1].never_evades && intentions[1].bomb_altitude == 1500);
	mu_test(intentions[2].kind == MissionIntentionKind::LAND && intentions[2].target == "TEST_AIRPORT");
	const auto& defender = intentions[3].defender;
	mu_test(intentions[3].kind == MissionIntentionKind::DEFEND && defender.team.size() == 2 && defender.team[1] == "OTHER");
	mu_test(defender.in_the_air == 2 && defender.engage == 3 && _near(defender.fuel_min, 0.2f) && defender.fight_secs == 60);
	mu_test(!defender.returns_without_sam && defender.returns_without_aam && !defender.returns_without_agm && defender.returns_without_gun);
	mu_test(defender.defends_base && defender.altitude == 1200 && defender.engage_radius == 20000 && defender.alarm_radius == 30000);

	mu_test(mission.ground_objs.size() == 3);
	const auto& tank = mission.ground_objs[0];
	mu_test(tank.name == "TEST_TANK" && tank.iff == 1 && tank.tag == "TANK_1" && tank.tag_id == 3 && tank.is_primary_target);
	mu_test(tank.flags == GROUND_OBJ_TARGETS_ANY && tank.path_tag == "TEST_ROAD" && _near(tank.rotation.x, glm::radians(90.0f)));
	const auto& truck = mission.ground_objs[1];
	mu_test(truck.path_points.size() == 2 && _near(truck.path_points[1], {-500, 0, 900}) && truck.path_is_loop);
	mu_test(_near(*truck.speed_max, 5) && _near(*truck.turn_rate_max, glm::radians(30.0f)));
}

TEST_SUITE_TWICE(test_mission_written_and_read_again_is_the_same) {
	const TmpFile first("first.yfs"), second("second.yfs");
	LogCounter logs;
	Mission mission, again;
	mu_test(mission_from_yfs_file(fixture_path("missions/all_tokens.yfs"), mission));
	mu_test(mission_save(mission, first.path.c_str()));
	mu_test(mission_from_yfs_file(first.path.c_str(), again));
	mu_test(mission_save(again, second.path.c_str()));
	mu_test(logs.warnings == 0 && logs.errors == 0);
	mu_test(_text_of(first.path) == _text_of(second.path));

	// nothing got lost on the way
	mu_test(again.aircrafts.size() == 3 && again.ground_objs.size() == 3 && again.goals.size() == 10 && again.events.size() == 2);
	mu_test(_near(*again.aircrafts[1].position, *mission.aircrafts[1].position) && _near(*again.aircrafts[1].attitude, *mission.aircrafts[1].attitude));
	mu_test(again.aircrafts[2].intentions[3].defender.alarm_radius == 30000 && again.pictures == mission.pictures);
	mu_test(again.scenery_iff == 2 && !again.ground_fire && again.has_scenery_traffic && !again.can_continue && !again.allowed.bomb);

	mu_test(!mission_save(mission, "/this/directory/is/not/there.yfs"));
	mu_test(logs.errors == 1);
}

TEST_SUITE_TWICE(test_mission_file_with_nonsense) {
	const TmpFile file("nonsense.yfs");
	const auto read = [&file](const std::string& text, Mission& out) {
		std::ofstream(file.path) << text;
		return mission_from_yfs_file(file.path.c_str(), out);
	};
	LogCounter logs;
	Mission mission;
	mu_test(!mission_from_yfs_file("/not/there.yfs", mission));

	logs.warnings = logs.errors = 0;
	mu_test(read(
		"SIMTITLE \"never closed\n"
		"FIELDNAM TEST_AIRFIELD 0 0 0\n"
		"AIRPLANE\n"
		"AIRPLANE TEST_PLANE TRUE\n"
		"WHATSTHIS 1 2 3\n"
		"AIRPCMND INITFUEL much\n"
		"AIRPCMND LOADWEPN AIM9 -5\n"
		"AIRPCMND INITFUEL 900%\n"
		"INTENTIO\n"
		"ENDINTEN\n"
		"INTENTIO\n"
		"DOGFIGHT Q5\n"
		"GROUNDOB TEST_TANK\n"
		"IDENTIFY 99999\n"
		"GNDPOSIT 1m 2m 3m\n"
		"GROUNDOB TEST_TRUCK\n"
		"CLDLYR OVC\n"
		"MSSNGOAL LAND SOMEWHERE \"X\"\n"
		"MSSNGOAL DESTROYGND\n"
		"MSSNGOAL LAND", mission));
	mu_test(logs.warnings >= 9 && logs.errors == 0);
	mu_test(mission.title == "never closed" && mission.scenery == "TEST_AIRFIELD");
	mu_test(mission.aircrafts.size() == 1 && *mission.aircrafts[0].loadout.fuel == 1 && mission.aircrafts[0].loadout.items.empty());
	mu_test(mission.ground_objs.size() == 1 && mission.ground_objs[0].name == "TEST_TRUCK"); // whose the tank is isn't known
	mu_test(mission.goals.size() == 1 && mission.goals[0].kind == MissionGoalKind::LAND);

	// cut off and changed anywhere, it never crashes
	const auto text = _text_of(std::string(fixture_path("missions/all_tokens.yfs").c_str()));
	mu::log_global_logger = nullptr; // LogCounter prints
	struct Silent : mu::ILogger {
		void log_debug(mu::StrView) override {}
		void log_info(mu::StrView) override {}
		void log_warning(mu::StrView) override {}
		void log_error(mu::StrView) override {}
	} silent;
	mu::log_global_logger = &silent;
	uint32_t random = 1;
	for (size_t i = 0; i < text.size(); i += 13) {
		read(text.substr(0, i), mission);
		auto changed = text;
		for (int j = 0; j < 5; j++) {
			random = random * 1664525 + 1013904223;
			changed[(random >> 8) % changed.size()] = (char) (random >> 24);
		}
		read(changed, mission);
	}
	mu::log_global_logger = &logs;
}

///////////////////////////// flights /////////////////////////////

// a mission over the airfield with the player in the air, who flies in circles
static Mission _mission_new() {
	Mission mission { .title = "a test", .scenery = "TEST_AIRFIELD", .has_scenery_traffic = false };
	mission.aircrafts.push_back({
		.name = "TEST_PLANE", .is_player = true, .tag = "PLAYER", .position = glm::vec3{0, -1500, 0}, .attitude = glm::vec3{}, .speed = 150.0f,
		.landing_gear_is_out = false,
	});
	return mission;
}

static MissionAircraft _aircraft_new(const char* tag, int iff, glm::vec3 position) {
	return {.name = "TEST_PLANE", .iff = iff, .tag = tag, .position = position, .attitude = glm::vec3{}, .speed = 150.0f, .landing_gear_is_out = false};
}

static void _world_init(World& world) {
	airfield_world_init(world);
	SceneryTemplate& scenery = world.scenery_templates["TEST_AIRFIELD"];
	scenery = world.scenery.scenery_template;
}

static void _start(World& world, const Mission& mission) {
	mu_test(mission_start(world, mission));
	sim_load(world);
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE});
}

static int _find_ground(const World& world, const char* tag) {
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (world.ground_objs[i].spawn.tag == tag) {
			return i;
		}
	}
	return -1;
}

static void _destroy_ground(World& world, const char* tag) {
	ground_obj_damage(world, _find_ground(world, tag), 1e6f, DamageCause::WEAPON, {});
}

static void _destroy_aircraft(World& world, int index) {
	aircraft_damage(world, index, 1e6f, DamageCause::WEAPON, {});
}

TEST_SUITE_TWICE(test_mission_start_brings_everything) {
	World world {};
	_world_init(world);
	Mission mission;
	mu_test(mission_from_yfs_file(fixture_path("missions/all_tokens.yfs"), mission));
	world.aircraft_templates["TEST_PLANE"].dat = fixture_path("weapons/fighter.dat");
	world.settings.traffic = false;

	mu_test(mission_start(world, mission));
	sim_load(world);
	mu_test(world.mission.is_running && world.aircrafts.size() == 3);
	mu_test(world.ground_objs.size() == 3); // none of the scenery
	mu_test(player_index(world) == 0);
	mu_test(_near(world.environment.visibility, 12000) && world.environment.clouds.size() == 1);
	mu_test(_near(world.wind, {3, 0, -4}));

	// AIM9 aren't allowed, AGM65 are
	const auto& player = world.aircrafts[0];
	mu_test(player.weapons.counts[(int) WeaponKind::AIM9] == 0 && player.weapons.counts[(int) WeaponKind::AIM9X] == 0);
	mu_test(player.weapons.counts[(int) WeaponKind::GUN] > 0);
	mu_test(_near(player.mass.fuel, 1000) && player.weapons.smoke_oil == 25);
	mu_test(player.tag == "PLAYER" && player.iff == 0 && aircraft_on_ground(player) && player.start.name == "PARKED");

	const auto& enemy = world.aircrafts[1];
	mu_test(enemy.iff == 1 && _near(enemy.translation, {100, -500, -200}) && _near(aircraft_airspeed(enemy), 100));
	mu_test(enemy.weapons.counts[(int) WeaponKind::AGM65] > 0 && enemy.weapons.counts[(int) WeaponKind::B500] == 0);
	mu_test(aircraft_angles(enemy).front.x < -0.9f); // 90deg is to the left, counterclockwise

	// RELDCMND
	mu_test(mission_supply(world, 0));
	mu_test(player.weapons.counts[(int) WeaponKind::AGM65] == 2 && _near(player.mass.fuel, 2000)); // it has place for two
	mu_test(!mission_supply(world, 1));

	const auto& truck = world.ground_objs[_find_ground(world, "TRUCK_1")];
	sim_advance(world, 20);
	mu_test(_near(truck.speed, 5, 0.5f) && truck.translation.z > 150); // along MPATHPNT, as fast as GRNDCMND says

	// a mission for something that isn't there changes nothing
	mission.scenery = "NOWHERE";
	mu_test(!mission_start(world, mission));
	mission.scenery = "TEST_AIRFIELD";
	mission.aircrafts[0].name = "NOTHING";
	mu_test(!mission_start(world, mission));
	mu_test(world.mission.is_running && world.aircrafts.size() == 3);
}

TEST_SUITE_TWICE(test_mission_goal_to_destroy_and_land) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.ground_objs = {
		{.name = "TEST_TANK", .pos = {5000, 0, 5000}, .tag = "TANK_1", .iff = 1},
		{.name = "TEST_TANK", .pos = {5000, 0, 5100}, .tag = "TANK_1", .iff = 1},
	};
	mission.goals = {{.kind = MissionGoalKind::DESTROY_GROUND, .tag = "TANK_1"}, {.kind = MissionGoalKind::LAND_REGION, .tag = "TEST_AIRPORT"}};
	mission.file_path = "made_up.yfs"; // one without a file has no records and no medals
	_start(world, mission);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);

	_destroy_ground(world, "TANK_1");
	sim_advance(world, 1);
	mu_test(world.mission.goals[0] == MissionGoalState::PENDING); // one is left
	for (auto& ground_obj : world.ground_objs) {
		if (ground_obj.spawn.tag == "TANK_1" && !ground_obj.damage.destroyed) {
			ground_obj_damage(world, &ground_obj - world.ground_objs.data(), 1e6f, DamageCause::WEAPON, {}, world.aircrafts[0].id);
		}
	}
	sim_advance(world, 1);
	mu_test(world.mission.goals[0] == MissionGoalState::DONE);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);

	pilot_command(world.aircrafts[0], {.task = PilotTask::LAND, .name = "TEST_AIRPORT"});
	for (int i = 0; i < 600 && world.flight_result.outcome == FlightOutcome::NONE; i++) {
		sim_advance(world, 1);
	}
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);
	mu_test(world.flight_result.time > 30 && world.flight_result.kills.ground_objs == 1);
	const auto& points = world.flight_result.points;
	mu_test(points.time > 0 && points.time < 200 && world.flight_result.score == 500 + 50 + points.time);
	mu_test(points.landing == 0 && points.undamaged == 0); // the computer has landed
	mu_test(record_text(world, "medal mission made_up") == (world.flight_result.medal == Medal::BRONZE ? "bronze medal" : ""));

	// it's over, nothing changes that anymore
	const double time = world.flight_result.time;
	_destroy_aircraft(world, 0);
	sim_advance(world, 2);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.time == time);
}

TEST_SUITE_TWICE(test_mission_goal_primary_targets) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	for (int i = 0; i < 3; i++) {
		mission.ground_objs.push_back({.name = "TEST_TANK", .pos = {5000, 0, 100 * i}, .tag = mu::str_format("ENEMY_{}", i), .iff = 1, .is_primary_target = true});
		mission.ground_objs.push_back({.name = "TEST_TANK", .pos = {-5000, 0, 100 * i}, .tag = mu::str_format("OURS_{}", i), .iff = 0, .is_primary_target = true});
	}
	mission.goals = {{.kind = MissionGoalKind::DESTROY_PRIMARY, .count = 2}, {.kind = MissionGoalKind::DEFEND_PRIMARY, .count = 2}};
	_start(world, mission);
	_destroy_ground(world, "ENEMY_0");
	_destroy_ground(world, "OURS_0"); // two are left, that's enough
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
	_destroy_ground(world, "ENEMY_1");
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);

	mu_test(mission_start(world, world.mission.data)); // once more
	sim_load(world);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE && !world.ground_objs[_find_ground(world, "OURS_0")].damage.destroyed);
	_destroy_ground(world, "OURS_0");
	_destroy_ground(world, "OURS_1");
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE);
	mu_test(world.flight_result.reason == "DEFEND 2 PRIMARY TARGETS");
}

TEST_SUITE_TWICE(test_mission_goal_aircraft) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.aircrafts.push_back(_aircraft_new("FRIEND", 0, {3000, -2000, 0}));
	mission.aircrafts.push_back(_aircraft_new("ENEMY", 1, {9000, -3000, 9000}));
	mission.aircrafts[1].intentions = {{.kind = MissionIntentionKind::LAND, .target = "TEST_AIRPORT"}};
	mission.goals = {{.kind = MissionGoalKind::DEFEND_AIR, .tag = "FRIEND"}, {.kind = MissionGoalKind::OTHER_LANDS, .tag = "FRIEND"}};

	_start(world, mission);
	for (int i = 0; i < 600 && world.flight_result.outcome == FlightOutcome::NONE; i++) {
		sim_advance(world, 1);
	}
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);
	mu_test(aircraft_on_ground(world.aircrafts[1]) && world.flight_result.time > 30);

	_start(world, mission);
	sim_advance(world, 1);
	_destroy_aircraft(world, 1);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason == "ESCORT FRIEND");

	// only to defend something ends with the last enemy
	mission.goals = {{.kind = MissionGoalKind::DEFEND_AIR, .tag = "FRIEND"}};
	_start(world, mission);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
	_destroy_aircraft(world, 2);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);

	// a dogfight without any goal is won when they are gone
	mission.goals.clear();
	_start(world, mission);
	sim_advance(world, 1);
	mu_test(world.mission.data.goals.size() == 1 && world.flight_result.outcome == FlightOutcome::NONE);
	_destroy_aircraft(world, 2);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);

	// but a free flight goes on after it was saved
	_start(world, mission);
	mission_end(world);
	const auto saved = mission_from_world(world);
	mu_test(saved.goals.empty() && saved.aircrafts.size() == 3);
	_start(world, saved);
	_destroy_aircraft(world, 2);
	sim_advance(world, 1);
	mu_test(world.mission.data.goals.empty() && world.flight_result.outcome == FlightOutcome::NONE);
}

// CANCONTI: who may go on hasn't lost yet
TEST_SUITE_TWICE(test_mission_player_is_lost) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.aircrafts.push_back(_aircraft_new("ENEMY", 1, {9000, -3000, 9000}));
	mission.goals = {{.kind = MissionGoalKind::DESTROY_ALL_AIR}};

	_start(world, mission);
	sim_advance(world, 1);
	_destroy_aircraft(world, 0);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
	const auto is_offered_another = [&world] {
		sys::canvas_lists_clear(world);
		sys::input_prepare_render(world);
		const auto& texts = world.canvas.hud_geoms.list_texts;
		return std::any_of(texts.begin(), texts.end(), [](const auto& text) { return text.text == "Press Enter for another aircraft"; });
	};
	mu_test(is_offered_another());
	world.events.respawn = true;
	sim_advance(world, 1);
	mu_test(!is_offered_another());
	_destroy_aircraft(world, 1);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);

	mission.can_continue = false;
	_start(world, mission);
	sim_advance(world, 1);
	_destroy_aircraft(world, 0);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason == "YOU WERE SHOT DOWN");
	mu_test(!is_offered_another() && !mission_may_respawn(world));

	// formation flights have no goals and no enemies, but they can be lost too
	mission.aircrafts.pop_back();
	mission.goals.clear();
	_start(world, mission);
	sim_advance(world, 2);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
	aircraft_damage(world, 0, 1e6f, DamageCause::GROUND, {});
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason == "YOU CRASHED");
	mu_test(!mission_may_respawn(world));

	// who flies on after it's over isn't left with a wreck
	_start(world, mission);
	flight_finish(world, FlightOutcome::SUCCESS, {});
	_destroy_aircraft(world, 0);
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && mission_may_respawn(world));
	world.events.respawn = true;
	sim_advance(world, 1);
	mu_test(!world.aircrafts[0].damage.destroyed);
}

// UNLOADWP takes the weapons, but only files that know IFLR say anything about flares
TEST_SUITE_TWICE(test_mission_flares) {
	World world {};
	_world_init(world);
	world.aircraft_templates["TEST_PLANE"].dat = fixture_path("weapons/fighter.dat");
	auto mission = _mission_new();
	mission.aircrafts[0].loadout.unloads = true;
	const auto flares = [&] {
		_start(world, mission);
		return world.aircrafts[0].weapons.counts[(int) WeaponKind::FLR];
	};
	const int own = flares();
	mu_test(own > 0);
	mu_test(world.aircrafts[0].weapons.counts[(int) WeaponKind::AIM9] == 0);
	mission.aircrafts[0].loadout.items = {{.name = "IFLR", .count = 3}};
	mu_test(flares() == 3);
	mission.aircrafts[0].loadout.items = {{.name = "IFLR", .count = 0}};
	mu_test(flares() == 0);

	// a saved flight has as many as were left
	for (const int left : {5, 0}) {
		mission.aircrafts[0].loadout.items = {{.name = "IFLR", .count = left}};
		mu_test(flares() == left);
		mission = mission_from_world(world);
		mu_test(flares() == left);
	}
}

TEST_SUITE_TWICE(test_mission_respawn) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.aircrafts[0].loadout.fuel = 0.25f;
	_start(world, mission);
	const auto id = world.aircrafts[0].id;
	_destroy_aircraft(world, 0);
	sim_advance(world, 1);
	world.events.respawn = true;
	sim_advance(world, 2 * SIM_DT);
	mu_test(!world.aircrafts[0].damage.destroyed && world.aircrafts[0].id != id);
	mu_test(world.mission.crews[0].id == world.aircrafts[0].id);
	mu_test(_near(world.aircrafts[0].mass.fuel, 500, 1)); // of 2 t, as the mission says

	mission.can_continue = false;
	_start(world, mission);
	_destroy_aircraft(world, 0);
	sim_advance(world, 1);
	world.events.respawn = true;
	sim_advance(world, 2 * SIM_DT);
	mu_test(world.aircrafts[0].damage.destroyed);
}

TEST_SUITE_TWICE(test_mission_events_change_the_weather) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.visibility = 10000;
	mission.events = {
		{.time = 2, .visibility = 3000.0f},
		{.time = 4, .clouds = mu::Vec<CloudLayer> {{.coverage = 1, .bottom = 500, .top = 700}}},
	};
	sim_advance(world, 5); // times are those of the mission
	_start(world, mission);
	sim_advance(world, 1);
	mu_test(world.environment.visibility == 10000 && world.environment.clouds.empty());
	sim_advance(world, 2);
	mu_test(world.environment.visibility == 3000 && world.environment.clouds.empty());
	sim_advance(world, 2);
	mu_test(world.environment.visibility == 3000 && world.environment.clouds.size() == 1);
}

TEST_SUITE_TWICE(test_mission_intentions_one_after_the_other) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	auto pilot = _aircraft_new("PILOT", 0, {3000, -2000, 0});
	pilot.intentions = {
		{.kind = MissionIntentionKind::GO_TO, .points = {{3000, -1500, 8000}, {-6000, -1500, 8000}}, .speed = 160},
		{.kind = MissionIntentionKind::LAND, .target = "TEST_AIRPORT"},
	};
	mission.aircrafts.push_back(pilot);
	_start(world, mission);

	mu::Vec<PilotTask> tasks;
	mu::Vec<glm::vec3> points;
	const auto& order = world.aircrafts[1].pilot.order;
	for (int i = 0; i < 400; i++) {
		sim_advance(world, 1);
		if (tasks.empty() || tasks.back() != order.task || points.back() != order.position) {
			tasks.push_back(order.task);
			points.push_back(order.position);
		}
	}
	mu_test(tasks.size() == 3);
	mu_test(tasks[0] == PilotTask::GO_TO && tasks[1] == PilotTask::GO_TO && tasks[2] == PilotTask::LAND);
	mu_test(points[0].x == 3000 && points[1].x == -6000);
	mu_test(aircraft_on_ground(world.aircrafts[1]));
}

TEST_SUITE_TWICE(test_mission_pilot_with_another_order) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	auto pilot = _aircraft_new("PILOT", 0, {3000, -2000, 0});
	pilot.intentions = {{.kind = MissionIntentionKind::GO_TO, .points = {{3000, -1500, 8000}}}};
	mission.aircrafts.push_back(pilot);
	_start(world, mission);
	sim_advance(world, 1);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::GO_TO);
	pilot_command(world.aircrafts[1], {.task = PilotTask::CIRCLE}); // by radio
	sim_advance(world, 5);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::CIRCLE);
}

TEST_SUITE_TWICE(test_mission_dogfight_waits) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	auto waits = _aircraft_new("WAITS", 1, {6000, -2000, 0});
	waits.intentions = {{.kind = MissionIntentionKind::DOGFIGHT, .dogfight = {.load_max = 4, .hold_until = 5000}}};
	auto parked = _aircraft_new("PARKED", 1, {0, 0, -1400});
	parked.speed = 0.0f;
	parked.landing_gear_is_out = true;
	parked.intentions = {{.kind = MissionIntentionKind::DOGFIGHT, .dogfight = {.wait_secs = 5}}};
	mission.aircrafts.push_back(waits);
	mission.aircrafts.push_back(parked);
	_start(world, mission);

	sim_advance(world, 2);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::CIRCLE);
	mu_test(world.aircrafts[1].pilot.load_max == 4);
	mu_test(world.aircrafts[2].pilot.order.task == PilotTask::NONE && aircraft_on_ground(world.aircrafts[2]));
	sim_advance(world, 4);
	mu_test(world.aircrafts[2].pilot.order.task == PilotTask::DOGFIGHT);
	airfield_put_in_air(world.aircrafts[0], {5000, -2000, 2000}, 0, 150);
	sim_advance(world, 1);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::DOGFIGHT);
}

// somebody else shot down the one that it waits for
TEST_SUITE_TWICE(test_mission_dogfight_with_a_target_that_is_gone) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.aircrafts.push_back(_aircraft_new("TARGET", 0, {4000, -1500, 0}));
	mission.aircrafts.push_back(_aircraft_new("HUNTER", 1, {0, -1500, 30000}));
	mission.aircrafts[2].intentions = {
		{.kind = MissionIntentionKind::GO_TO, .points = {{0, -1500, 40000}}},
		{.kind = MissionIntentionKind::DOGFIGHT, .target = "TARGET", .dogfight = {.give_up_distance = 9000}},
		{.kind = MissionIntentionKind::GO_TO, .points = {{0, -2000, 90000}}},
	};
	_start(world, mission);
	sim_advance(world, 0.5);
	mu_test(world.mission.crews[2].intention == 0);
	_destroy_aircraft(world, 1);
	const auto& hunter = world.aircrafts[2].pilot;
	bool fought = false;
	for (int i = 0; i < 90 * 60 && world.mission.crews[2].intention < 2; i++) {
		sim_advance(world, SIM_DT);
		if (hunter.order.task == PilotTask::DOGFIGHT) {
			fought = true;
			mu_test(hunter.order.target == 0); // whoever is near
		}
	}
	sim_advance(world, 0.1);
	mu_test(fought);
	mu_test(world.mission.crews[2].intention == 2 && hunter.order.task == PilotTask::GO_TO && hunter.order.position.z == 90000);
}

TEST_SUITE_TWICE(test_mission_ground_attack_takes_the_next_target) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.ground_objs = {
		{.name = "TEST_TANK", .pos = {5000, 0, 5000}, .tag = "TANKS", .iff = 1},
		{.name = "TEST_TANK", .pos = {5000, 0, 5100}, .tag = "TANKS", .iff = 1},
	};
	auto pilot = _aircraft_new("PILOT", 0, {3000, -2000, 0});
	pilot.intentions = {{.kind = MissionIntentionKind::GROUND_ATTACK, .target = "TANKS", .never_evades = true}, {.kind = MissionIntentionKind::GO_TO, .points = {{0, -1000, 0}}}};
	mission.aircrafts.push_back(pilot);
	_start(world, mission);
	sim_advance(world, 1);
	const auto& order = world.aircrafts[1].pilot.order;
	const auto first = order.target;
	mu_test(order.task == PilotTask::GROUND_ATTACK && world_find_ground_obj(world, first) == _find_ground(world, "TANKS"));
	mu_test(world.aircrafts[1].pilot.never_evades);
	ground_obj_damage(world, world_find_ground_obj(world, first), 1e6f, DamageCause::WEAPON, {});
	sim_advance(world, 2);
	mu_test(order.task == PilotTask::GROUND_ATTACK && order.target != first && order.target != 0);
	ground_obj_damage(world, world_find_ground_obj(world, order.target), 1e6f, DamageCause::WEAPON, {});
	sim_advance(world, 2);
	mu_test(order.task == PilotTask::GO_TO);
}

TEST_SUITE_TWICE(test_mission_formation_moves_on) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	for (int i = 0; i < 2; i++) {
		auto wingman = _aircraft_new(i == 0 ? "FIRST" : "SECOND", 0, {i == 0 ? 30 : -30, -1500, -30});
		wingman.intentions = {{.kind = MissionIntentionKind::FORMATION, .formation = {.leader = 0, .place = {i == 0 ? 30 : -30, 0, -30}, .smoke_with_leader = true}}};
		mission.aircrafts.push_back(wingman);
	}
	auto& formation = mission.aircrafts[1].intentions[0].formation;
	formation.transitions = {{40, 0, -40}};
	formation.followers = {{.aircraft = 2, .place = {-60, 0, -60}}};
	_start(world, mission);
	pilot_command(world.aircrafts[0], {.task = PilotTask::STRAIGHT});

	sim_advance(world, 1);
	mu_test(world.aircrafts[1].pilot.order.position.x == 30);
	for (int i = 0; i < 60; i++) {
		sim_advance(world, 1);
	}
	const auto place = [&](int index) { return world.aircrafts[index].translation - world.aircrafts[0].translation; };
	mu_test(_near(place(1), {40, 0, -40}, 10));
	mu_test(_near(place(2), {-60, 0, -60}, 10));

	world.aircrafts[0].weapons.smoke_oil = world.aircrafts[1].weapons.smoke_oil = 100;
	world.aircrafts[0].weapons.trigger_smoke = true;
	for (int i = 0; i < 5; i++) {
		world.aircrafts[0].weapons.trigger_smoke = true;
		sim_advance(world, SIM_DT);
	}
	mu_test(world.aircrafts[1].weapons.smoke_on); // FOM_SYNC

	_destroy_aircraft(world, 0);
	sim_advance(world, 1);
	mu_test(!world.aircrafts[1].weapons.smoke_on);
}

TEST_SUITE_TWICE(test_mission_formation_takes_off) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	const auto park = [](MissionAircraft& aircraft, glm::vec3 place) {
		aircraft.position = place;
		aircraft.speed = 0.0f;
		aircraft.landing_gear_is_out = true;
	};
	park(mission.aircrafts[0], {0, 0, -1500});
	for (int i = 0; i < 2; i++) {
		mission.aircrafts.push_back(_aircraft_new(i == 0 ? "RIGHT" : "LEFT", 0, {}));
		park(mission.aircrafts.back(), {i == 0 ? 15 : -15, 0, -1520});
		mission.aircrafts.back().intentions = {{.kind = MissionIntentionKind::FORMATION, .formation = {.leader = 0, .place = {i == 0 ? 30 : -30, 0, -30}}}};
	}
	mu_test(mission_start(world, mission));
	sim_advance(world, 5);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::NONE); // the leader doesn't move
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE, .altitude = 1200});
	for (int i = 0; i < 240; i++) {
		sim_advance(world, 1);
	}
	for (int i = 0; i < 3; i++) {
		mu_test(!world.aircrafts[i].damage.destroyed && !aircraft_on_ground(world.aircrafts[i]));
	}
	mu_test(glm::distance(world.aircrafts[1].translation, world.aircrafts[0].translation) < 80);
	mu_test(glm::distance(world.aircrafts[2].translation, world.aircrafts[0].translation) < 80);
}

TEST_SUITE_TWICE(test_mission_defenders_take_off) {
	World world {};
	_world_init(world);
	world.aircraft_templates["TEST_PLANE"].dat = fixture_path("weapons/fighter.dat"); // without weapons it goes home at once
	auto mission = _mission_new();
	mission.aircrafts.push_back(_aircraft_new("DEFENDER", 1, {0, 0, -1500}));
	auto& defender = mission.aircrafts.back();
	defender.speed = 0.0f;
	defender.landing_gear_is_out = true;
	defender.intentions = {{.kind = MissionIntentionKind::DEFEND, .defender = {
		.team = {"DEFENDER"}, .in_the_air = 0, .engage = 1, .altitude = 1000, .engage_radius = 20000, .alarm_radius = 30000,
	}}};
	mission.aircrafts[0].position = glm::vec3{0, -2000, 60000};
	_start(world, mission);
	sim_advance(world, 5);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::NONE);
	airfield_put_in_air(world.aircrafts[0], {0, -2000, 25000}, 0, 150);
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE});
	sim_advance(world, 3);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::GO_TO);
	airfield_put_in_air(world.aircrafts[0], {0, -2000, 6000}, 0, 150);
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE});
	bool fights = false;
	for (int i = 0; i < 90 && !fights; i++) {
		sim_advance(world, 1);
		fights = world.aircrafts[1].pilot.order.task == PilotTask::DOGFIGHT;
	}
	mu_test(fights);
}

// they stand anywhere on the deck of a ship, and only one place has a catapult
TEST_SUITE_TWICE(test_mission_defenders_leave_the_ship) {
	World world {};
	_world_init(world);
	world.aircraft_templates["TEST_PLANE"].dat = fixture_path("aircraft/jet.dat");
	auto& ship = world.ground_obj_templates["TEST_CARRIER"];
	ship.short_name = "TEST_CARRIER";
	ship.dat = fixture_path("modes/carrier.dat");
	ship.main = ship.coll_srf = fixture_path("crash/ship.srf");
	auto mission = _mission_new();
	mission.ground_objs.push_back({.name = "TEST_CARRIER", .pos = {-6000, 0, 0}, .tag = "SHIP", .iff = 1});
	const mu::Vec<mu::Str> team {"D1", "D2", "D3"};
	for (int i = 0; i < 3; i++) {
		mission.aircrafts.push_back(_aircraft_new(team[i].c_str(), 1, {-6015, -21, 25 * i - 70}));
		auto& defender = mission.aircrafts.back();
		defender.attitude = glm::vec3{i, 0, 0};
		defender.speed = 0.0f;
		defender.landing_gear_is_out = true;
		defender.intentions = {{.kind = MissionIntentionKind::DEFEND, .defender = {.team = team, .in_the_air = 3, .altitude = 1000}}};
	}
	_start(world, mission);
	sim_advance(world, 1);
	for (int i = 1; i < 4; i++) {
		mu_test(world.aircrafts[i].deck != -1);
	}
	int flying = 0;
	for (int i = 0; i < 180 && flying < 3; i++) {
		sim_advance(world, 1);
		flying = std::count_if(world.aircrafts.begin() + 1, world.aircrafts.end(), [](const Aircraft& self) { return self.translation.y < -100; });
	}
	mu_test(flying == 3);
	for (const auto& aircraft : world.aircrafts) {
		mu_test(aircraft.damage.taken == 0);
	}
}

TEST_SUITE_TWICE(test_mission_controller_guides) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.approaches = {{.type = "ILS", .destination = "TEST_AIRPORT", .ils = "TEST_ILS"}};
	mission.aircrafts[0].position = glm::vec3{-9000, -1500, -40000};
	_start(world, mission);
	const auto said = [&](mu::StrView text) {
		const auto& messages = world.instruments.messages;
		return std::any_of(messages.begin(), messages.end(), [&](const auto& message) { return message.text.find(text) != mu::Str::npos; });
	};
	sim_advance(world, 6);
	mu_test(said("FLY HEADING") && said("FEET"));
	// on the final to the north
	airfield_put_in_air(world.aircrafts[0], {0, -600, -12000}, 0, 120);
	sim_advance(world, 6);
	mu_test(said("CLEARED FOR ILS APPROACH TEST_ILS"));
}

TEST_SUITE_TWICE(test_mission_ends_with_another_scenery) {
	World world {};
	_world_init(world);
	_start(world, _mission_new());
	sim_advance(world, 1);
	mu_test(world.mission.is_running);
	world.scenery.should_be_loaded = true;
	sim_advance(world, 1);
	mu_test(!world.mission.is_running && world.mission.data.title == "a test"); // for another try
}

///////////////////////////// save /////////////////////////////

TEST_SUITE_TWICE(test_mission_from_world) {
	const TmpFile file("saved.yfs");
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.aircrafts.push_back(_aircraft_new("GONE", 1, {5000, -1000, 0}));
	mission.aircrafts.push_back(_aircraft_new("WINGMAN", 0, {2000, -1600, 0}));
	mission.aircrafts[2].intentions = {
		{.kind = MissionIntentionKind::FORMATION, .formation = {.leader = 0, .place = {30, 0, -30}}},
	};
	mission.aircrafts.push_back(_aircraft_new("LOST", 0, {-2000, -1600, 0}));
	mission.aircrafts[3].intentions = {{.kind = MissionIntentionKind::FORMATION, .formation = {.leader = 1, .place = {30, 0, -30}}}};
	mission.goals = {{.kind = MissionGoalKind::DESTROY_ALL_AIR}};
	_start(world, mission);
	world.wind = {5, 0, 2};
	_destroy_aircraft(world, 1);
	auto& player = world.aircrafts[0];
	player.orientation = glm::quat_cast(glm::mat3(transformation_matrix({}, glm::radians(glm::vec3{40, 10, -25}))));
	player.wind = world.wind;
	player.velocity = world.wind + 150.0f * aircraft_angles(player).front;
	// as it flies with nobody at the stick, the file has where it goes to
	player.orientation *= glm::angleAxis(glm::radians(aircraft_level_aoa(player, air_density_at(-player.translation.y))), glm::vec3{1, 0, 0});
	player.mass.fuel = 800;

	const auto saved = mission_from_world(world);
	mu_test(mission_save(saved, file.path.c_str()));
	Mission again;
	mu_test(mission_from_yfs_file(file.path.c_str(), again));
	mu_test(again.aircrafts.size() == 3 && again.goals.size() == 1 && again.title == "a test");
	mu_test(again.aircrafts[1].intentions.size() == 1 && again.aircrafts[1].intentions[0].formation.leader == 0);
	mu_test(again.aircrafts[2].intentions.size() == 1 && again.aircrafts[2].intentions[0].kind == MissionIntentionKind::GO_TO); // its leader is gone, it stays there

	const auto position = player.translation;
	const auto orientation = player.orientation;
	const float speed = glm::length(player.velocity);
	mu_test(mission_start(world, again));
	sim_load(world);
	const auto& loaded = world.aircrafts[player_index(world)];
	mu_test(_near(loaded.translation, position, 0.02f));
	mu_test(std::abs(glm::dot(loaded.orientation, orientation)) > 0.99999f); // the bank to the same side too
	mu_test(_near(glm::length(loaded.velocity), speed, 0.02f) && _near(loaded.mass.fuel, 800, 1));
	mu_test(_near(world.wind, {5, 0, 2}));
}

// The nose is above the path of flight. That has to be the same after each time, and what hovers has to go on with it.
TEST_SUITE_TWICE(test_mission_saved_in_the_air) {
	const TmpFile file("in_the_air.yfs");
	const auto save_and_load = [&file](World& world) {
		mu_test(mission_save(mission_from_world(world), file.path.c_str()));
		Mission again;
		mu_test(mission_from_yfs_file(file.path.c_str(), again) && mission_start(world, again));
		sim_load(world);
		sim_advance(world, 2 * SIM_DT);
	};
	const auto pitch_of = [](const World& world) { return attitude_from_orientation(world.camera.aircraft->orientation).pitch; };

	World slow {};
	_world_init(slow);
	slow.aircraft_templates["TEST_PLANE"].dat = fixture_path("aircraft/jet.dat");
	_start(slow, _mission_new());
	slow.wind = {5, 0, 2};
	aircraft_set_start(*slow.camera.aircraft, {.position = {0, -1000, 0}, .attitude = {1, 0, 0}, .speed = 85, .throttle = 0.7f, .landing_gear_is_out = false});
	sim_load(slow);
	sim_advance(slow, 2 * SIM_DT);
	const float pitch = pitch_of(slow);
	mu_test(pitch > 4);
	for (int i = 0; i < 3; i++) {
		save_and_load(slow);
		const auto& self = *slow.camera.aircraft;
		mu_test(_near(pitch_of(slow), pitch, 0.3f) && std::abs(self.velocity.y) < 0.5f && _near(aircraft_airspeed(self), 85, 1));
	}

	World helicopter {};
	_world_init(helicopter);
	helicopter.aircraft_templates["TEST_PLANE"].dat = fixture_path("modes/helicopter.dat");
	_start(helicopter, _mission_new());
	pilot_disengage(*helicopter.camera.aircraft); // the user hovers
	helicopter.camera.aircraft->translation = {0, -200, 0};
	helicopter.camera.aircraft->velocity = {};
	for (const bool flies : {false, true}) {
		helicopter.events.stick_front = flies; // its nose is far down then
		sim_advance(helicopter, 15);
		helicopter.events.stick_front = false;
		const float y = helicopter.camera.aircraft->translation.y, speed = glm::length(helicopter.camera.aircraft->velocity);
		mu_test(!flies || (speed > 20 && pitch_of(helicopter) < -10));
		save_and_load(helicopter);
		mu_test(_near(glm::length(helicopter.camera.aircraft->velocity), speed, 1.5f));
		sim_advance(helicopter, 10);
		mu_test(_near(helicopter.camera.aircraft->translation.y, y, 3));
	}
}

// what a file says about the flight, after it's written and read
static Mission _saved_and_read(const World& world, const char* name) {
	const TmpFile file(name);
	mu_test(mission_why_not_saved(world).empty());
	mu_test(mission_save(mission_from_world(world), file.path.c_str()));
	LogCounter logs;
	Mission out;
	mu_test(mission_from_yfs_file(file.path.c_str(), out) && logs.warnings == 0);
	return out;
}

TEST_SUITE_TWICE(test_mission_saved_in_the_middle) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	mission.has_scenery_ground_objs = false;
	for (const char* tag : {"DEAD", "ALIVE", "OTHER"}) {
		mission.ground_objs.push_back({.name = "TEST_TANK", .pos = {(float) mission.ground_objs.size() * 500, 0, 3000}, .tag = tag, .iff = 1, .is_primary_target = true});
	}
	auto& driver = mission.ground_objs[2];
	driver.path_points = {{1000, 0, 3000}, {1000, 0, 3100}, {1000, 0, 9000}};
	driver.path_is_loop = false;
	driver.speed_max = 15;
	mission.goals = {
		{.kind = MissionGoalKind::DESTROY_GROUND, .tag = "DEAD"}, {.kind = MissionGoalKind::DESTROY_GROUND, .tag = "ALIVE"},
		{.kind = MissionGoalKind::DESTROY_PRIMARY, .count = 2},
	};
	mission.events = {{.time = 1, .visibility = 4000.0f}, {.time = 100, .visibility = 9000.0f}};
	_start(world, mission);
	sim_advance(world, 1);
	_destroy_ground(world, "DEAD");
	sim_advance(world, 20);
	const auto driver_position = world.ground_objs[_find_ground(world, "OTHER")].translation;
	mu_test(world.mission.goals[0] == MissionGoalState::DONE && driver_position.z > 3150);

	const auto again = _saved_and_read(world, "middle.yfs");
	mu_test(again.ground_objs.size() == 2 && again.goals.size() == 2); // what is destroyed doesn't come back
	mu_test(again.goals[0].tag == "ALIVE" && again.goals[1].kind == MissionGoalKind::DESTROY_PRIMARY && again.goals[1].count == 1);
	mu_test(again.events.size() == 1 && _near(again.events[0].time, 79, 0.1f) && *again.visibility == 4000);
	_start(world, again);
	sim_advance(world, 1);
	const auto& later = world.ground_objs[_find_ground(world, "OTHER")];
	mu_test(world.ground_objs.size() == 2 && _near(later.translation, driver_position, 20) && later.translation.z > driver_position.z);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
	_destroy_ground(world, "ALIVE");
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);
}

// who has an order of the player, or none of the mission, does the same when the flight is opened again
TEST_SUITE_TWICE(test_mission_saved_with_orders) {
	World world {};
	_world_init(world);
	auto mission = _mission_new();
	for (int i = 0; i < 4; i++) {
		mission.aircrafts.push_back(_aircraft_new("", 0, {500.0f * (i + 1), -1500, 0}));
	}
	mission.aircrafts.push_back(_aircraft_new("ENEMY", 1, {0, -3000, 60000}));
	mission.aircrafts[1].intentions = {{.kind = MissionIntentionKind::GO_TO, .points = {{-90000, -1000, 0}}}};
	_start(world, mission);
	sim_advance(world, 0.5);
	const auto player = world.aircrafts[0].id;
	pilot_command(world.aircrafts[1], {.task = PilotTask::FORMATION, .target = player, .position = {40, 0, -40}});
	pilot_command(world.aircrafts[2], {.task = PilotTask::COVER, .target = player});
	pilot_command(world.aircrafts[3], {.task = PilotTask::LAND, .name = "36"});
	pilot_command(world.aircrafts[4], {.task = PilotTask::HEADING, .heading = 1});
	airfield_load_gun(world.aircrafts[2], 500); // who has nothing to fire goes home
	airfield_load_gun(world.aircrafts[5], 500);
	pilot_command(world.aircrafts[5], {.task = PilotTask::DOGFIGHT});
	world.aircrafts[5].pilot.skill = 0.5f;
	sim_advance(world, 0.5);

	const auto again = _saved_and_read(world, "orders.yfs");
	const auto kind = [&](int i) { return again.aircrafts[i].intentions.at(0).kind; };
	mu_test(again.aircrafts.size() == 6 && again.aircrafts[0].intentions.empty());
	const auto& formation = again.aircrafts[1].intentions[0].formation;
	mu_test(kind(1) == MissionIntentionKind::FORMATION && formation.leader == 0 && _near(formation.place, {40, 0, -40}));
	mu_test(kind(2) == MissionIntentionKind::DOGFIGHT && kind(3) == MissionIntentionKind::LAND && kind(4) == MissionIntentionKind::GO_TO);
	mu_test(kind(5) == MissionIntentionKind::DOGFIGHT);
	const float load_max = again.aircrafts[5].intentions[0].dogfight.load_max;
	mu_test(load_max > 1 && _near(load_max, 0.5f * world.aircrafts[5].crash.load_max / LOAD_BREAKS));

	_start(world, again);
	sim_advance(world, 1);
	mu_test(world.aircrafts[1].pilot.order.task == PilotTask::FORMATION && world.aircrafts[1].pilot.order.target == world.aircrafts[0].id);
	mu_test(world.aircrafts[5].pilot.order.task == PilotTask::DOGFIGHT && world.aircrafts[5].iff == 1);
}

TEST_SUITE_TWICE(test_mission_of_an_air_combat) {
	World world {};
	_world_init(world);
	mu_test(mode_start(world, {.kind = ModeKind::AIR_COMBAT, .aircraft = "TEST_PLANE", .opponent = "TEST_PLANE", .opponents = 2, .wingmen = 1, .opponent_level = 2}).empty());
	sim_load(world);
	sim_advance(world, 2);
	const int count = world.aircrafts.size();
	const auto again = _saved_and_read(world, "combat.yfs");
	mu_test((int) again.aircrafts.size() == count && again.goals.size() == 1 && !again.ground_fire && !mission_briefing(again).empty());
	_start(world, again);
	sim_advance(world, 2);
	mu_test(!world.mode.is_running && world.mission.is_running && world.flight_result.outcome == FlightOutcome::NONE);
	const int iff = world.aircrafts[0].iff;
	for (int i = 0; i < count; i++) {
		if (i != 0) {
			mu_test(world.aircrafts[i].pilot.order.task == PilotTask::DOGFIGHT); // the wingman too, there are enemies
		}
		if (world.aircrafts[i].iff != iff) {
			_destroy_aircraft(world, i);
		}
	}
	sim_advance(world, 1);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS);
}

TEST_SUITE_TWICE(test_mission_what_cannot_be_saved) {
	World world {};
	_world_init(world);
	mu_test(mission_why_not_saved(world).empty());
	world.mode = {.settings = {.kind = ModeKind::ENDURANCE}, .is_running = true};
	mu_test(!mission_why_not_saved(world).empty());
	world.mode.is_running = false; // it's over, what is left is a free flight
	mu_test(mission_why_not_saved(world).empty());
	_destroy_aircraft(world, 0);
	mu_test(!mission_why_not_saved(world).empty());
}

// Nothing in a saved file may come from memory that nobody has written.
TEST_SUITE_TWICE(test_mission_begins_empty) {
	const auto over_garbage = []<typename T>(T*, auto is_empty) {
		alignas(T) unsigned char memory[sizeof(T)];
		std::memset(memory, 0x5A, sizeof(memory));
		auto* self = new (memory) T;
		mu_test(is_empty(*self));
		self->~T();
	};
	over_garbage((Mission*) nullptr, [](const Mission& self) {
		return !self.night && self.scenery_position == glm::vec3{} && self.scenery_attitude == glm::vec3{};
	});
	over_garbage((MissionAircraft*) nullptr, [](const MissionAircraft& self) {
		return !self.is_player && self.iff == 0 && self.tag_id == 0 && !self.ignores_radio && self.landed == 0
			&& !self.loadout.unloads && !self.supply.unloads;
	});
}

TEST_SUITE_TWICE(test_mission_from_a_flight_without_one) {
	World world {};
	_world_init(world);
	sim_advance(world, 1);
	const int ground_objs = world.ground_objs.size();
	const auto saved = mission_from_world(world);
	mu_test(saved.scenery == "TEST_AIRFIELD" && saved.aircrafts.size() == 1 && saved.aircrafts[0].is_player);
	mu_test((int) saved.ground_objs.size() == ground_objs && !saved.has_scenery_ground_objs); // as they are now, not as the scenery has them
	mu_test(mission_start(world, saved));
	sim_advance(world, 1);
	mu_test((int) world.ground_objs.size() == ground_objs && aircraft_on_ground(world.aircrafts[0]));
}
