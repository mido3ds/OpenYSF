#include "src/modes.h"
#include "tests/airfield.h"
#include "tests/test.h"

// The base of tests/fixtures/modes: a runway from z=-1600 to 1600 with an ILS, 3 houses, a region where tanks come from, and 5 gates.
static void _init(World& world) {
	fixture_world_init(world);
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	_aircraft_templates_from_lst_file(fixture_path("modes/air_modes.lst"), world.aircraft_templates);
	_ground_obj_templates_from_lst_file(fixture_path("modes/ground_modes.lst"), world.ground_obj_templates);
	_scenery_templates_from_lst_file(fixture_path("modes/scenery_modes.lst"), world.scenery_templates);
}

static void _start(World& world, ModeSettings settings) {
	_init(world);
	settings.scenery = "TEST_BASE";
	settings.aircraft = "TEST_JET";
	const auto err = mode_start(world, settings);
	if (!err.empty()) {
		mu::log_error("{}", err);
	}
	mu_test(err.empty());
	sim_advance(world, SIM_DT);
	mu_test(world.mode.is_running && !world.mode.should_be_placed);
	mu_test(world.flight_result.outcome == FlightOutcome::NONE);
}

static Aircraft& _player(World& world) { return *world.camera.aircraft; }

static void _shoot_down(World& world, ObjectId id) {
	const auto attacker = world.mode.player;
	if (const int i = world_find_aircraft(world, id); i != -1) {
		aircraft_damage(world, i, 1000, DamageCause::WEAPON, {}, attacker);
	} else {
		ground_obj_damage(world, world_find_ground_obj(world, id), 1000, DamageCause::WEAPON, {}, attacker);
	}
}

static void _shoot_down_all(World& world) {
	for (const auto opponent : mu::Vec<ModeRun::Opponent>(world.mode.opponents)) {
		if (opponent.gone_time == 0) {
			_shoot_down(world, opponent.id);
		}
	}
	sim_advance(world, SIM_DT);
}

// somewhere safe, whatever happens around it
static void _hold(World& world) {
	pilot_command(_player(world), {.task = PilotTask::CIRCLE, .altitude = 1500, .speed = 150});
}

// down to the runway, or beside it, until it's judged
static void _land_by_hand(World& world, float x) {
	auto& self = _player(world);
	airfield_put_in_air(self, {x, -12 - self.landing_gear.rest_height, -1000}, 0, 60);
	self.controls.gear = {1, 1};
	self.controls.throttle = self.engine.speed_percent = 0;
	world.landing.text.clear();
	for (int i = 0; i < 60 * 60 && (world.landing.text.empty() || world.mode.is_running); i++) {
		self.orientation = {1, 0, 0, 0};
		self.angular_velocity = {};
		const float height = -self.translation.y - self.landing_gear.rest_height;
		self.velocity = {0, height > 0.1f ? 1 : std::max(self.velocity.y, 0.0f), aircraft_on_ground(self) ? std::max(self.velocity.z - 0.1f, 0.0f) : 60};
		sim_advance(world, SIM_DT);
	}
	mu_test(world.landing.text.starts_with("smooth"));
}

TEST_SUITE_TWICE(test_mode_free_flight) {
	World world {};
	_start(world, {.kind = ModeKind::FREE_FLIGHT});
	auto& self = _player(world);
	mu_test(aircraft_on_ground(self) && self.translation.z < -1400); // the first start
	sim_advance(world, 3);
	mu_test(world.mode.is_running); // it stands, but never flew
	airfield_put_in_air(self, {0, -300, -6000}, 0, 90);
	sim_advance(world, 1);
	pilot_command(self, {.task = PilotTask::LAND});
	for (int i = 0; i < 400 && world.mode.is_running; i++) {
		sim_advance(world, 1);
	}
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.reason == "LANDED SAFELY");
	mu_test(world.flight_result.score > 0 && world.flight_result.time > 20);
}

TEST_SUITE_TWICE(test_mode_crash) {
	World world {};
	_start(world, {.kind = ModeKind::FREE_FLIGHT, .start = "AIR"});
	mu_test(!aircraft_on_ground(_player(world)));
	pilot_disengage(_player(world));
	airfield_put_in_air(_player(world), {0, -50, 0}, 0, 100);
	_player(world).velocity = {0, 90, 50};
	sim_advance(world, 3);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason == "YOU CRASHED");
	mu_test(!world.mode.is_running);

	// another try
	mu_test(mode_start(world, ModeSettings(world.mode.settings)).empty());
	sim_advance(world, 1);
	mu_test(world.mode.is_running && world.flight_result.outcome == FlightOutcome::NONE && !_player(world).damage.destroyed);
	mu_test(world.aircrafts.size() == 1);

	// something else loads a scenery
	world.scenery.should_be_loaded = true;
	sim_advance(world, SIM_DT);
	mu_test(!world.mode.is_running);
}

// how far it is above and beside the way down to a runway from z=-1600 to 1600
static glm::vec2 _off_the_way(const World& world) {
	const auto& runway = world.airports.runways[0];
	const auto& player = *world.camera.aircraft;
	const auto way = player.translation - runway.touchdown;
	const float height = -way.y - player.landing_gear.rest_height, ahead = -glm::dot(way, runway.dir);
	return {height - ahead * std::tan(runway.glide), glm::dot(way, glm::vec3{runway.dir.z, 0, -runway.dir.x})};
}

TEST_SUITE_TWICE(test_mode_landing_practice) {
	for (const glm::vec3 wind : {glm::vec3{}, {8, 0, 0}, {0, 0, -8}}) {
		World world {};
		world.wind = wind;
		_start(world, {.kind = ModeKind::LANDING, .runway = 0});
		const auto& self = _player(world);
		const auto& runway = world.airports.runways[0];
		mu_test(std::abs(glm::dot(runway.touchdown - self.translation, runway.dir) - 5000) < 10);
		mu_test(glm::length(_off_the_way(world)) < 1);
		mu_test(self.controls.gear.actual == 1 && self.controls.flap.actual == 1 && !self.controls.wheel_brake && self.trims_itself);
		const float stall = aircraft_stall_speed(self, air_density_at(300)), speed = aircraft_airspeed(self);
		mu_test(speed > 1.25f * stall && speed < 2 * stall);

		sim_advance(world, 10); // nobody touches the stick
		const auto off = _off_the_way(world);
		mu::log_info("wind {} {}: {:.1f} m above and {:.1f} m beside the way, {:.1f} m/s after {:.1f}", wind.x, wind.z, off.x, off.y, aircraft_airspeed(self), speed);
		mu_test(std::abs(off.x) < 15 && std::abs(off.y) < 15 && std::abs(aircraft_airspeed(self) - speed) < 4);

		pilot_command(_player(world), {.task = PilotTask::LAND});
		for (int i = 0; i < 300 && world.mode.is_running; i++) {
			sim_advance(world, 1);
			mu_test(self.pilot.phase != PilotPhase::APPROACH && self.pilot.phase != PilotPhase::CLIMB_OUT); // it never flies around
		}
		mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.reason == "LANDED SAFELY");
		mu_test(aircraft_on_ground(self) && self.damage.taken == 0);
	}
}

// by hand: the outcome waits for the rating, and not until it stands still
TEST_SUITE_TWICE(test_mode_landing_practice_ends) {
	for (const float x : {0, 400}) {
		World world {};
		_start(world, {.kind = ModeKind::LANDING});
		_land_by_hand(world, x);
		mu_test(_player(world).velocity.z > 5);
		mu_test(world.flight_result.outcome == (x == 0 ? FlightOutcome::SUCCESS : FlightOutcome::FAILURE));
		mu_test(world.flight_result.score == (x == 0 ? 500 + 150 + 100 : 0) && world.flight_result.medal == (x == 0 ? Medal::GOLD : Medal::NONE));
		mu_test(world.flight_result.reason == (x == 0 ? "LANDED SAFELY" : "YOU MISSED THE RUNWAY"));

		// another try begins at the same place
		mu_test(mode_start(world, ModeSettings(world.mode.settings)).empty());
		sim_advance(world, SIM_DT);
		mu_test(world.mode.is_running && world.flight_result.outcome == FlightOutcome::NONE && glm::length(_off_the_way(world)) < 1);
		_player(world).translation.x += 16000;
		sim_advance(world, SIM_DT);
		mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason == "YOU FLEW AWAY");
	}

	World world {};
	_init(world);
	mu_test(mode_start(world, {.kind = ModeKind::LANDING, .scenery = "TEST_BASE", .runway = 50}).empty());
	sim_advance(world, SIM_DT);
	mu_test(!world.mode.is_running && !world.mode.error.empty() && world.flight_result.outcome == FlightOutcome::NONE);
}

TEST_SUITE_TWICE(test_mode_air_combat) {
	World world {};
	_start(world, {.kind = ModeKind::AIR_COMBAT, .opponents = 3, .wingmen = 2, .wingman_level = 5, .opponent_level = 1});
	mu_test(world.aircrafts.size() == 6 && mode_opponents_left(world) == 3);
	mu_test(!aircraft_on_ground(_player(world)) && glm::length(_player(world).velocity) > 100);
	int wingmen = 0;
	for (const auto& other : world.aircrafts) {
		const float distance = glm::distance(other.translation, _player(world).translation);
		if (other.iff == _player(world).iff && other.id != world.mode.player) {
			wingmen++;
			mu_test(distance < 200 && other.pilot.order.task == PilotTask::COVER && other.pilot.skill == 1);
		} else if (other.iff != _player(world).iff) {
			mu_test(distance > 5000 && other.pilot.order.task == PilotTask::DOGFIGHT && other.pilot.skill == PILOT_SKILL_MIN);
			mu_test(glm::dot(other.velocity, _player(world).translation - other.translation) > 0); // they come
		}
	}
	mu_test(wingmen == 2);

	_hold(world);
	_shoot_down(world, world.mode.opponents[0].id);
	sim_advance(world, SIM_DT);
	mu_test(mode_opponents_left(world) == 2 && world.flight_result.kills.aircraft == 1 && world.flight_result.score == 100);
	_shoot_down_all(world);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.kills.aircraft == 3);
	const auto& result = world.flight_result;
	mu_test(result.points.success == 500 && result.points.time > 190 && result.points.time <= 200 && result.score == 800 + result.points.time);
}

// who has won keeps that, and gets more when he comes home
TEST_SUITE_TWICE(test_mode_medals) {
	const auto win = [](World& world) {
		_start(world, {.kind = ModeKind::AIR_COMBAT, .opponents = 3});
		_hold(world);
		_shoot_down_all(world);
		pilot_disengage(_player(world));
		const auto& result = world.flight_result;
		mu_test(result.outcome == FlightOutcome::SUCCESS && result.points.landing == 0 && result.points.undamaged == 0);
		mu_test(result.medal == Medal::SILVER && result.comes_home == _player(world).id);
		mu_test(record_text(world, "medal air-combat TEST_BASE") == "silver medal");
	};
	{
		World world {};
		win(world);
		const auto& result = world.flight_result;
		const int before = result.score;
		_land_by_hand(world, 400); // that isn't home
		mu_test(result.score == before && result.comes_home != 0);
		_land_by_hand(world, 0);
		mu_test(result.points.landing == 150 && result.points.undamaged == 100 && result.score == before + 250 && result.medal == Medal::GOLD);
		mu_test(record_text(world, result.record) == mu::str_tmpf("{}", result.score) && record_text(world, record_of_medal(result.record)) == "gold medal");
		mu_test(world.instruments.messages.back().text.find(mu::str_tmpf("SCORE {}, GOLD MEDAL", result.score)) != mu::Str::npos);
		_land_by_hand(world, 0); // once is enough
		mu_test(result.score == before + 250 && result.outcome == FlightOutcome::SUCCESS);
	}
	{
		World world {};
		win(world);
		aircraft_damage(world, player_index(world), 0.1f, DamageCause::WEAPON, {});
		_land_by_hand(world, 0);
		mu_test(world.flight_result.points.landing == 150 && world.flight_result.points.undamaged == 0);
	}
	{
		// the computer lands for him, then he crashes, and comes home in another one
		World world {};
		win(world);
		const int before = world.flight_result.score;
		airfield_put_in_air(_player(world), {0, -260, -6000}, 0, 70);
		pilot_command(_player(world), {.task = PilotTask::LAND});
		for (int i = 0; i < 300 && !(aircraft_on_ground(_player(world)) && glm::length(_player(world).velocity) < 1); i++) {
			sim_advance(world, 1);
		}
		mu_test(aircraft_on_ground(_player(world)) && world.flight_result.score == before);
		pilot_disengage(_player(world));
		aircraft_damage(world, player_index(world), 1000, DamageCause::GROUND, {});
		world.events.respawn = true;
		sim_advance(world, 1);
		mu_test(!_player(world).damage.destroyed);
		_land_by_hand(world, 0);
		mu_test(world.flight_result.score == before && world.flight_result.medal == Medal::SILVER && world.flight_result.outcome == FlightOutcome::SUCCESS);
	}
	{
		World world {};
		_start(world, {.kind = ModeKind::AIR_COMBAT, .opponents = 3});
		_hold(world);
		_shoot_down(world, world.mode.opponents[0].id);
		sim_advance(world, SIM_DT);
		aircraft_damage(world, player_index(world), 1000, DamageCause::GROUND, {});
		sim_advance(world, SIM_DT);
		const auto& result = world.flight_result;
		mu_test(result.outcome == FlightOutcome::FAILURE && result.score == 100 && result.medal == Medal::NONE && result.comes_home == 0);
		mu_test(flight_points_text(result) == "100 kills");
		mu_test(record_text(world, record_of_medal(result.record)).empty());
	}
}

// all by computers, against one that shoots back and one that only circles
TEST_SUITE_TWICE(test_mode_air_combat_fight) {
	for (const int rounds : {5000, 0}) {
		World world {};
		_start(world, {.kind = ModeKind::AIR_COMBAT, .opponent_level = 1});
		airfield_load_gun(_player(world), 5000);
		airfield_load_gun(world.aircrafts.back(), rounds);
		_player(world).pilot = pilot_new({.task = PilotTask::DOGFIGHT, .target = world.mode.opponents[0].id});
		for (int i = 0; i < 600 && world.mode.is_running; i++) {
			sim_advance(world, 1);
		}
		mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.kills.aircraft == 1);
	}
}

TEST_SUITE_TWICE(test_mode_endurance) {
	World world {};
	_start(world, {.kind = ModeKind::ENDURANCE, .opponents = 2, .minutes = 1});
	_hold(world);
	const auto first = world.mode.opponents[0].id;
	_shoot_down(world, first);
	sim_advance(world, 2);
	mu_test(mode_opponents_left(world) == 1);
	sim_advance(world, 6);
	mu_test(mode_opponents_left(world) == 2 && world.mode.opponents[0].id != first); // another one
	mu_test(world.aircrafts.size() == 3);
	const auto& fresh = world.aircrafts[world_find_aircraft(world, world.mode.opponents[0].id)];
	mu_test(glm::distance(fresh.translation, _player(world).translation) > 5000 && fresh.iff != _player(world).iff);

	sim_advance(world, 52);
	mu_test(mode_seconds_left(world) == 0 && world.mode.is_running);
	_shoot_down_all(world);
	sim_advance(world, 10);
	mu_test(mode_opponents_left(world) == 0 && world.mode.is_running); // nobody comes anymore, but it has to land
	mu_test(mode_status_text(world) == "NOW LAND");
	pilot_command(_player(world), {.task = PilotTask::LAND});
	for (int i = 0; i < 900 && world.mode.is_running; i++) {
		sim_advance(world, 1);
	}
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.kills.aircraft == 3);
}

TEST_SUITE_TWICE(test_mode_intercept) {
	World world {};
	_start(world, {.kind = ModeKind::INTERCEPT, .opponents = 2, .attackers = {.bombs = true, .escort = true}, .waves = 2});
	mu_test(aircraft_on_ground(_player(world)));
	mu_test(world.mode.facilities.size() == 4); // the houses and the ILS, no gates
	sim_advance(world, 10);
	mu_test(world.mode.wave == 1 && mode_opponents_left(world) == 4);
	int bombers = 0;
	for (const auto& other : world.aircrafts) {
		if (other.iff != _player(world).iff) {
			mu_test(glm::distance(other.translation, world.mode.base) > 20000);
			bombers += other.pilot.order.task == PilotTask::BOMBING;
		}
	}
	mu_test(bombers == 2);

	_shoot_down_all(world);
	mu_test(world.mode.is_running);
	sim_advance(world, 10);
	mu_test(world.mode.wave == 2 && mode_opponents_left(world) == 4 && world.aircrafts.size() == 5); // without the wrecks
	_shoot_down_all(world);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.kills.aircraft == 8);
}

TEST_SUITE_TWICE(test_mode_intercept_ends) {
	World world {};
	_start(world, {.kind = ModeKind::INTERCEPT});
	const auto facilities = world.mode.facilities;
	_shoot_down(world, facilities[0]);
	_shoot_down(world, facilities[1]);
	sim_advance(world, SIM_DT);
	mu_test(world.mode.is_running && world.mode.facilities_lost == 2);
	_shoot_down(world, facilities[2]);
	sim_advance(world, SIM_DT);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE);
	mu_test(world.flight_result.reason == "TOO MUCH OF THE BASE IS DESTROYED");

	World quiet {};
	_start(quiet, {.kind = ModeKind::INTERCEPT, .minutes = 0.2f});
	sim_advance(quiet, 13);
	mu_test(quiet.flight_result.outcome == FlightOutcome::FAILURE && quiet.flight_result.reason == "THE BASE STANDS, BUT YOU STOPPED NOBODY");

	World defended {};
	_start(defended, {.kind = ModeKind::INTERCEPT, .opponents = 2, .minutes = 0.2f});
	sim_advance(defended, 11); // the first wave has come
	_shoot_down(defended, defended.mode.opponents.at(0).id);
	sim_advance(defended, 2);
	mu_test(defended.flight_result.outcome == FlightOutcome::SUCCESS && defended.flight_result.reason == "THE BASE IS SAFE");

	// guns of the base are silent, the player has to do it
	for (const auto kind : {ModeKind::INTERCEPT, ModeKind::AIR_COMBAT, ModeKind::FREE_FLIGHT}) {
		World guarded {};
		_init(guarded);
		guarded.ground_obj_templates["TEST_HOUSE"].dat = fixture_path("modes/flak.dat");
		mu_test(mode_start(guarded, {.kind = kind, .scenery = "TEST_BASE", .aircraft = "TEST_JET"}).empty());
		sim_advance(guarded, SIM_DT);
		int guns = 0;
		for (const auto& ground_obj : guarded.ground_objs) {
			for (const auto& turret : ground_obj.turrets) {
				guns++;
				mu_test((turret.weapon.rounds == 0) == (kind != ModeKind::FREE_FLIGHT));
			}
		}
		mu_test(guns == 3);
	}
}

TEST_SUITE_TWICE(test_mode_close_air_support) {
	World world {};
	_start(world, {.kind = ModeKind::CLOSE_AIR_SUPPORT, .opponents = 2, .waves = 1});
	_hold(world);
	sim_advance(world, 30);
	mu_test(mode_opponents_left(world) == 2);
	const int tank = world_find_ground_obj(world, world.mode.opponents[0].id);
	const float distance = glm::distance(world.ground_objs[tank].translation, world.mode.base);
	mu_test(world.ground_objs[tank].translation.x > 1500 && distance < 2300); // from the region, 20 m/s
	_shoot_down_all(world);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.kills.ground_objs == 2);

	World lost {};
	_start(lost, {.kind = ModeKind::CLOSE_AIR_SUPPORT});
	_hold(lost);
	sim_advance(lost, 135);
	mu_test(lost.flight_result.outcome == FlightOutcome::FAILURE && lost.flight_result.reason == "TANKS ARE IN THE BASE");
}

// sceneries of islands and of nothing but water
TEST_SUITE_TWICE(test_modes_need_land) {
	const auto start = [](World& world, ModeKind kind, const char* scenery) {
		_init(world);
		world.scenery_templates["TEST_SEA"] = {.name = "TEST_SEA", .fld = fixture_path("scenery/hills.fld"), .stp = fixture_path("modes/base.stp")};
		mu_test(mode_start(world, {.kind = kind, .scenery = scenery, .aircraft = "TEST_JET"}).empty());
		sim_advance(world, SIM_DT);
	};
	World island {};
	start(island, ModeKind::GROUND_TO_AIR, "TEST_ISLAND");
	const int vehicle = vehicle_index(island);
	mu_test(island.mode.is_running && vehicle != -1 && island.mode.facilities.size() == 1);
	const auto pos = island.ground_objs[vehicle].translation;
	mu_test(scenery_surface_at(island.scenery, pos.x, pos.z).area == AreaKind::LAND);

	for (const auto& [kind, scenery] : {std::pair{ModeKind::CLOSE_AIR_SUPPORT, "TEST_ISLAND"}, {ModeKind::CLOSE_AIR_SUPPORT, "TEST_SEA"},
		{ModeKind::GROUND_TO_AIR, "TEST_SEA"}, {ModeKind::INTERCEPT, "TEST_SEA"}, {ModeKind::RACE, "TEST_SEA"}}) {
		World world {};
		start(world, kind, scenery);
		mu_test(!world.mode.is_running && !world.mode.error.empty() && world.flight_result.outcome == FlightOutcome::NONE);
		sim_advance(world, 1);
	}
}

// some islands are ground objects with a deck, and what stands there isn't inside of the hill
TEST_SUITE_TWICE(test_vehicle_is_placed_on_top) {
	World world {};
	_start(world, {.kind = ModeKind::FREE_FLIGHT});
	const auto near = glm::vec3{-9000 - 120, 0, 0}; // the first place that it tries is the carrier
	mu_test(vehicle_place(world, "TEST_FLAK", near));
	const auto& vehicle = world.ground_objs[vehicle_index(world)];
	const auto deck = world_surface_at(world, {-9000, -1000, 0});
	mu_test(deck.deck != -1 && deck.y < -5);
	mu_test(glm::distance(vehicle.translation, glm::vec3{-9000, deck.y, 0}) < 0.5f && world.camera.aircraft == nullptr);
	const auto count = world.ground_objs.size();
	mu_test(!vehicle_place(world, "TEST_HOUSE", near) && !vehicle_place(world, "NOTHING", near)); // nobody can drive these
	mu_test(world.ground_objs.size() == count);
}

TEST_SUITE_TWICE(test_mode_ground_to_air) {
	World world {};
	_start(world, {.kind = ModeKind::GROUND_TO_AIR, .opponents = 2, .waves = 1});
	mu_test(world.camera.aircraft == nullptr && world.aircrafts.empty());
	const int vehicle = vehicle_index(world);
	mu_test(vehicle != -1 && world.ground_objs[vehicle].ground_obj_template.short_name == "TEST_FLAK");
	sim_advance(world, 10);
	mu_test(mode_opponents_left(world) == 2);
	mu_test(world.aircrafts[0].pilot.order.target == world.vehicle.id); // the first one comes for the player
	_shoot_down_all(world);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.kills.aircraft == 2);

	// who only escorts the bombers doesn't have to be stopped, stays with them and goes away after them
	World escorted {};
	_start(escorted, {.kind = ModeKind::GROUND_TO_AIR, .opponents = 1, .attackers = {.escort = true}, .waves = 2});
	sim_advance(escorted, 20);
	const auto& opponents = escorted.mode.opponents;
	mu_test(escorted.mode.wave == 1 && opponents.size() == 3 && mode_opponents_left(escorted) == 1);
	for (int i = 1; i < 3; i++) {
		mu_test(opponents[i].only_escorts && glm::distance(escorted.aircrafts[i].translation, escorted.aircrafts[0].translation) < 1000);
	}
	_shoot_down(escorted, opponents[0].id);
	sim_advance(escorted, 3);
	mu_test(mode_opponents_left(escorted) == 0 && escorted.aircrafts[1].pilot.order.task == PilotTask::GO_TO);
	sim_advance(escorted, 30);
	mu_test(escorted.mode.wave == 2 && mode_opponents_left(escorted) == 1); // long before the time of the first wave is over
	mu_test(escorted.aircrafts[1].pilot.order.task == PilotTask::GO_TO || escorted.aircrafts[0].pilot.order.task == PilotTask::GO_TO);
	const int last = std::find_if(opponents.begin(), opponents.end(), [](const auto& other) { return !other.only_escorts; }) - opponents.begin();
	_shoot_down(escorted, opponents[last].id);
	sim_advance(escorted, 1);
	mu_test(escorted.flight_result.outcome == FlightOutcome::SUCCESS);

	World lost {};
	_start(lost, {.kind = ModeKind::GROUND_TO_AIR});
	ground_obj_damage(lost, vehicle_index(lost), weapon_spec(WeaponKind::AGM65).damage, DamageCause::WEAPON, {});
	sim_advance(lost, SIM_DT);
	mu_test(lost.flight_result.outcome == FlightOutcome::NONE); // one missile isn't the end
	ground_obj_damage(lost, vehicle_index(lost), 100, DamageCause::WEAPON, {});
	sim_advance(lost, SIM_DT);
	mu_test(lost.flight_result.outcome == FlightOutcome::FAILURE && lost.flight_result.reason == "YOUR VEHICLE IS DESTROYED");
}

// the computer flies for the player, straight to the next gate
TEST_SUITE_TWICE(test_mode_race) {
	World world {};
	_start(world, {.kind = ModeKind::RACE, .start = "AIR", .opponents = 1, .laps = 2});
	const auto& race = world.mode.race;
	mu_test(race.gates.size() == 5 && race.racers.size() == 2);
	const glm::vec2 COURSE[] {{0, 4500}, {3500, 8000}, {8000, 8000}, {11000, 4000}, {7000, 500}};
	for (int i = 0; i < 5; i++) {
		mu_test(glm::distance(glm::vec2(race.gates[i].pos.x, race.gates[i].pos.z), COURSE[i]) < 1);
	}

	int passed = -1;
	for (int i = 0; i < 60 * 60 * 15 && world.mode.is_running; i++) {
		if (race.racers[0].passed != passed) {
			passed = race.racers[0].passed;
			pilot_command(_player(world), {.task = PilotTask::FLY_OVER, .position = race_next_gate(race, race.racers[0]).pos, .altitude = 200, .speed = 130});
		}
		sim_advance(world, SIM_DT);
	}
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && race.racers[0].finished && race.racers[0].passed == 11);
	const float lap = race.racers[0].best_lap;
	mu_test(lap > 24000 / 200 && lap < 24000 / 60 && std::abs(race.racers[0].time - lap - race.racers[0].last_lap) < 0.5f * lap);
	mu_test(world.flight_result.reason.starts_with("2 LAPS IN "));
	mu_test(race.racers[1].passed > 5); // the computer knows the way too
	mu_test(record_text(world, world.flight_result.record) == race_time_text(lap)); // and is no competition for that
	const int place = world.flight_result.points.place;
	mu_test((place == 0 || place == 100) && world.flight_result.score == 500 + place && world.flight_result.points.time == 0);
	mu_test((record_text(world, "medal race TEST_BASE") == "bronze medal") == (place == 100));
}

TEST_SUITE_TWICE(test_race_gate) {
	World world {};
	_start(world, {.kind = ModeKind::RACE, .start = "AIR", .opponents = 0});
	auto& race = world.mode.race;
	auto& self = _player(world);
	const auto fly = [&](glm::vec3 from, glm::vec3 to) {
		self.step_start.translation = from;
		self.translation = to;
		race_update(world, race);
		return race.racers[0].passed;
	};
	mu_test(fly({600, -100, 4000}, {600, -100, 5000}) == 0); // too far beside it
	mu_test(fly({3500, -100, 7000}, {3500, -100, 9000}) == 0); // not its turn
	mu_test(fly({400, -700, 4000}, {400, -700, 5000}) == 1); // in one step, and as easy as for the computers
	mu_test(race_time_text(83.44f) == "1:23.4" && race_time_text(59.96f) == "1:00.0");

	// it's only air
	SegmentHit hit;
	mu_test(!world_segment_hit(world, {0, -1, 4400}, {0, -1, 4600}, -1, hit));
}

TEST_SUITE_TWICE(test_mode_refused) {
	World world {};
	_init(world);
	sim_advance(world, SIM_DT);
	mu_test(!mode_start(world, {.kind = ModeKind::FREE_FLIGHT, .scenery = "NOWHERE"}).empty());
	mu_test(!mode_start(world, {.kind = ModeKind::FREE_FLIGHT, .aircraft = "UFO"}).empty());
	mu_test(!mode_start(world, {.kind = ModeKind::AIR_COMBAT, .opponent = "UFO"}).empty());
	mu_test(!mode_start(world, {.kind = ModeKind::GROUND_TO_AIR, .vehicle = "TEST_HOUSE"}).empty());
	mu_test(!mode_start(world, {.kind = ModeKind::GROUND_TO_AIR, .vehicle = "UFO"}).empty());
	mu_test(!world.mode.is_running && !world.mode.should_be_placed && world.aircrafts.size() == 1);

	mu_test(mode_start(world, {.kind = ModeKind::RACE}).empty()); // the scenery of the fixtures has no gates
	sim_advance(world, SIM_DT);
	mu_test(!world.mode.is_running && !world.aircrafts.empty());

	world.ground_obj_templates.erase("TEST_FAST_TANK");
	mu_test(!mode_start(world, {.kind = ModeKind::CLOSE_AIR_SUPPORT}).empty());
}
