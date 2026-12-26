#include <filesystem>
#include <random>

#include "src/config.h"
#include "tests/airfield.h"
#include "tests/test.h"

// The player flies in circles behind another one and shoots at it.
static void _flight_init(World& world) {
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {0, -1500, 0}, 0, 150);
	airfield_add_plane(world, 1, {200, -1500, 900}, 30, 140);
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE});
	pilot_command(world.aircrafts[1], {.task = PilotTask::HEADING, .heading = 1});
	airfield_load_gun(world.aircrafts[0], 1000);
	replay_clear(world); // begin now
}

struct Moment {
	double time;
	glm::vec3 positions[2], ship;
	glm::quat orientations[2];
	float elevator;
	size_t projectiles;
};

static Moment _moment_of(const World& world) {
	Moment out {.time = world.sim.time, .elevator = world.aircrafts[0].controls.elevator, .projectiles = world.projectiles.size()};
	for (int i = 0; i < 2; i++) {
		out.positions[i] = world.aircrafts[i].translation;
		out.orientations[i] = world.aircrafts[i].orientation;
	}
	for (const auto& ground_obj : world.ground_objs) {
		if (ground_obj.ground_obj_template.short_name == "TEST_SHIP") {
			out.ship = ground_obj.translation;
		}
	}
	return out;
}

static mu::Vec<Moment> _fly(World& world, double seconds) {
	mu::Vec<Moment> moments;
	for (int i = 0; i < std::lround(seconds / SIM_DT); i++) {
		world.aircrafts[0].weapons.trigger_gun = i > 60 && i < 120;
		sim_advance(world, SIM_DT);
		moments.push_back(_moment_of(world));
	}
	return moments;
}

static bool _is_same(const Moment& a, const Moment& b) {
	bool same = std::abs(a.time - b.time) < SIM_DT / 2 && glm::distance(a.ship, b.ship) < 0.05f;
	for (int i = 0; i < 2; i++) {
		same = same && glm::distance(a.positions[i], b.positions[i]) < 0.1f && std::abs(glm::dot(a.orientations[i], b.orientations[i])) > 0.9999f;
	}
	return same;
}

TEST_SUITE(test_replay_shows_the_same_flight) {
	World world {};
	mu_test(!replay_start(world)); // nothing to show yet
	_flight_init(world);
	const auto moments = _fly(world, 10);
	size_t bullets = 0;
	for (const auto& moment : moments) {
		bullets = std::max(bullets, moment.projectiles);
	}
	mu_test(bullets > 5);

	mu_test(replay_start(world));
	mu_test(!replay_start(world));
	mu_test(world.replay.time == world.replay.begin && world.replay.end - world.replay.begin > 9.9);
	mu_test(_is_same(_moment_of(world), moments[0]));
	size_t bullets_again = 0, shown = 0;
	for (const auto& moment : moments) {
		if (moment.time > world.sim.time + SIM_DT / 2) {
			sim_advance(world, SIM_DT);
			shown++;
			mu_test(_is_same(_moment_of(world), moment));
			mu_test(std::abs(world.aircrafts[0].controls.elevator - moment.elevator) < 0.5f);
			bullets_again = std::max(bullets_again, world.projectiles.size());
		}
	}
	mu_test(shown > 590);
	mu_test(bullets_again >= bullets - 5); // one that flies less than 0.05 s may be missing
	sim_advance(world, 1);
	mu_test(world.replay.speed == 0 && _is_same(_moment_of(world), moments.back())); // waits at the end
}

// holes are where they were, and nobody has any before he is hit or after he got a new aircraft
TEST_SUITE_TWICE(test_replay_of_damage) {
	World world {};
	_flight_init(world);
	const auto holes = [&world] {
		size_t count = 0;
		for (const auto& aircraft : world.aircrafts) {
			count += aircraft.visible ? aircraft_paint(world, aircraft).holes_count : 0;
		}
		return count;
	};
	mu::Vec<size_t> flight;
	const auto fly = [&] {
		for (int i = 0; i < 60; i++) {
			sim_advance(world, SIM_DT);
			flight.push_back(holes());
		}
	};
	const auto hit = [&world](float part) { aircraft_damage(world, 1, part * world.aircrafts[1].damage.strength, DamageCause::WEAPON, world.aircrafts[1].translation); };
	fly(); hit(0.3f); fly(); hit(0.3f); fly(); hit(1); fly();
	aircraft_respawn(world, 1);
	fly();
	mu_test(flight[59] == 0 && flight[119] == 2 && flight[179] == 3 && flight[239] == 7 && flight[299] == 0);

	mu_test(replay_start(world));
	mu_test(holes() == 0);
	constexpr int RECORDED = 3; // steps
	for (int i = 1; i + RECORDED < (int) flight.size(); i++) {
		sim_advance(world, SIM_DT);
		const auto now = holes();
		mu_test(std::any_of(flight.begin() + std::max(i - RECORDED, 0), flight.begin() + i + RECORDED + 1, [now](size_t then) { return then == now; }));
	}
	replay_command(world, ReplayCommand::TO_BEGIN);
	sim_advance(world, SIM_DT);
	mu_test(holes() == 0);
	replay_command(world, ReplayCommand::PLAY);
	sim_advance(world, 3.5);
	mu_test(holes() == 7);
	replay_command(world, ReplayCommand::REWIND);
	sim_advance(world, 1);
	mu_test(holes() < 7);
	replay_stop(world);
	mu_test(holes() == 0);
}

// the view shakes in a replay as it did in the flight
TEST_SUITE_REALISTIC(test_replay_of_a_buffet) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].maneuver.pitch_input_max = 1.2f * world.aircrafts[0].cl_consts.aoa_crit_pos;
	airfield_put_in_air(world.aircrafts[0], {0, -3000, 0}, 0, 80);
	replay_clear(world);
	mu::Vec<float> buffets;
	for (int i = 0; i < 6 * 60; i++) {
		world.aircrafts[0].controls.elevator = i > 60 && i < 240 ? -1 : 0;
		sim_advance(world, SIM_DT);
		buffets.push_back(world.aircrafts[0].forces.buffet);
	}
	mu_test(buffets[0] == 0 && *std::max_element(buffets.begin(), buffets.end()) == 1);

	mu_test(replay_start(world));
	constexpr int RECORDED = 3; // steps
	for (int i = 1; i + RECORDED < (int) buffets.size(); i++) {
		sim_advance(world, SIM_DT);
		const auto [least, most] = std::minmax_element(buffets.begin() + std::max(i - RECORDED, 0), buffets.begin() + i + RECORDED + 1);
		mu_test(world.aircrafts[0].forces.buffet > *least - 0.01f && world.aircrafts[0].forces.buffet < *most + 0.01f);
	}
}

// a rotor that runs out does it in the replay too, and goes on from where it was
TEST_SUITE_REALISTIC(test_replay_of_a_rotor) {
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr; // keys would move the throttle back
	auto& self = world.aircrafts[0];
	self.aircraft_template.dat = fixture_path("modes/helicopter.dat");
	sim_load(world);
	self.controls.throttle = 0.6f; // it stays on its wheels
	sim_advance(world, 10);
	mu_test(std::abs(self.rotor.speed - 1) < 0.02f);
	replay_clear(world);
	self.controls.throttle = 0;
	mu::Vec<float> speeds;
	for (int i = 0; i < 30 * 60; i++) {
		sim_advance(world, SIM_DT);
		speeds.push_back(self.rotor.speed);
	}
	const float last = speeds.back();
	mu_test(last < 0.5f);

	mu_test(replay_start(world));
	mu_test(std::abs(self.rotor.speed - 1) < 0.02f);
	for (int i = 1; i < (int) speeds.size(); i++) {
		sim_advance(world, SIM_DT);
		mu_test(std::abs(self.rotor.speed - speeds[i]) < 0.02f);
	}
	sim_advance(world, 1);
	replay_command(world, ReplayCommand::REWIND);
	sim_advance(world, 0.5);
	replay_stop(world);
	mu_test(self.rotor.speed == last);
}

TEST_SUITE(test_replay_goes_on_where_the_flight_was) {
	const auto fly = [](bool replays) {
		World world {};
		_flight_init(world);
		_fly(world, 5);
		if (replays) {
			mu_test(replay_start(world));
			sim_advance(world, 2);
			replay_command(world, ReplayCommand::REWIND);
			sim_advance(world, 0.5);
			replay_stop(world);
			mu_test(!world.replay.is_on);
		}
		_fly(world, 5);
		return _moment_of(world);
	};
	const auto with = fly(true), without = fly(false);
	mu_test(with.time == without.time && with.projectiles == without.projectiles);
	mu_test(with.positions[0] == without.positions[0] && with.positions[1] == without.positions[1]); // exactly
	mu_test(with.orientations[0] == without.orientations[0] && with.elevator == without.elevator && with.ship == without.ship);
}

TEST_SUITE(test_replay_keys) {
	World world {};
	_flight_init(world);
	mu_test(!replay_takes_key(world, SDLK_Z)); // they do something else in a flight
	const auto moments = _fly(world, 20);
	mu_test(replay_start(world));
	auto& replay = world.replay;
	const auto press = [&](SDL_Keycode key, double seconds) {
		const double before = replay.time;
		mu_test(replay_takes_key(world, key));
		sim_advance(world, seconds);
		return replay.time - before;
	};

	mu_test(std::abs(press(SDLK_C, 1) - 1) < 0.02);
	mu_test(press(SDLK_D, 1) == 0);
	const double forward = press(SDLK_V, 1), fast_forward = press(SDLK_B, 0.5);
	mu_test(forward > 1.5 && fast_forward / 0.5 > 1.5 * forward);
	const double back = press(SDLK_X, 0.5), fast_back = press(SDLK_Z, 0.5);
	mu_test(back < -0.4 && fast_back < 1.5 * back);

	press(SDLK_END, 0.5);
	mu_test(replay.time == replay.end && _is_same(_moment_of(world), moments.back()));
	press(SDLK_HOME, 0.5);
	mu_test(replay.time == replay.begin && _is_same(_moment_of(world), moments[0]));
	press(SDLK_X, 0.5); // not before the begin
	mu_test(replay.time == replay.begin);

	mu_test(player_index(world) == 0);
	press(SDLK_F5, 0.1);
	mu_test(player_index(world) == 1);
	press(SDLK_C, 0.1);
	mu_test(player_index(world) == 1);
	press(SDLK_F5, 0.1);
	mu_test(player_index(world) == 0);
	mu_test(!replay_takes_key(world, SDLK_F1)); // views are chosen as always
	mu_test(replay_takes_key(world, SDLK_RETURN));
	press(SDLK_F5, 0.1);
	replay_stop(world);
	mu_test(player_index(world) == 0);
}

TEST_SUITE(test_replay_shows_a_crash_and_the_next_try) {
	World world {};
	_flight_init(world);
	_fly(world, 3);
	const auto first = world.aircrafts[0].id;
	aircraft_damage(world, 0, 1e6f, DamageCause::WEAPON, world.aircrafts[0].translation);
	_fly(world, 3);
	aircraft_respawn(world, 0);
	const auto second = world.aircrafts[0].id;
	_fly(world, 3);
	mu_test(world.aircrafts.size() == 2);

	mu_test(replay_start(world));
	mu_test(world.aircrafts.size() == 3 && world.camera.aircraft->id == first && !world.camera.aircraft->damage.destroyed);
	mu_test(!world.aircrafts[world_find_aircraft(world, second)].visible);
	bool destroyed = false, exploded = false;
	for (int i = 0; i < 5 * 60; i++) {
		sim_advance(world, SIM_DT);
		for (const auto& event : world.damage_events) {
			destroyed = destroyed || (event.kind == DamageEventKind::DESTROYED && event.is_aircraft && world.aircrafts[event.index].id == first);
		}
		exploded = exploded || effects_count_particles(world) > 0;
	}
	mu_test(destroyed && exploded && world.camera.aircraft->id == first && world.camera.aircraft->damage.destroyed);
	replay_command(world, ReplayCommand::REWIND);
	sim_advance(world, 2);
	mu_test(!world.camera.aircraft->damage.destroyed); // whole again
	replay_command(world, ReplayCommand::PLAY);
	sim_advance(world, 7);
	mu_test(world.camera.aircraft->id == second && !world.aircrafts[world_find_aircraft(world, first)].visible);

	replay_stop(world);
	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts.size() == 2 && world.aircrafts[0].id == second && player_index(world) == 0);
	mu_test(effects_count_particles(world) == 0);
}

TEST_SUITE(test_replay_shows_a_wreck_stop) {
	World world {};
	_flight_init(world);
	auto& self = world.aircrafts[0];
	self.translation.y = -30;
	self.velocity = {0, 40, 100};
	_fly(world, 5);
	mu_test(self.damage.destroyed && self.crash.wreck == Wreck::LIES);
	const auto place = self.translation;

	mu_test(replay_start(world));
	mu_test(self.crash.wreck == Wreck::FLIES && !self.damage.destroyed);
	sim_advance(world, 4);
	mu_test(self.crash.wreck == Wreck::LIES && glm::distance(self.translation, place) < 0.1f);
	replay_stop(world);
	mu_test(self.crash.wreck == Wreck::LIES);
}

TEST_SUITE(test_replay_forgets_the_begin) {
	World world {};
	_flight_init(world);
	world.replay.bytes_max = 200'000;
	const auto moments = _fly(world, 60);
	const auto& replay = world.replay;
	mu_test(replay.bytes <= replay.bytes_max);
	mu_test(replay.begin > moments[0].time + 5 && replay.end - replay.begin > 5);
	mu_test(replay_start(world));
	for (const auto& moment : moments) {
		if (moment.time > replay.begin + SIM_DT / 2) {
			sim_advance(world, SIM_DT);
			mu_test(_is_same(_moment_of(world), moment));
		}
	}
}

TEST_SUITE(test_replay_ends_when_another_flight_begins) {
	World world {};
	_flight_init(world);
	_fly(world, 2);
	mu_test(replay_start(world));
	world.scenery.should_be_loaded = true;
	sim_advance(world, 2 * SIM_DT);
	mu_test(!world.replay.is_on && world.replay.end - world.replay.begin < 0.1);
}

TEST_SUITE(test_replay_of_turrets_and_vehicles) {
	World world {};
	_flight_init(world);
	auto& tank = world.ground_objs[0];
	tank.turrets.resize(1);
	auto& turret = world.aircrafts[0].turrets.emplace_back();
	const auto player = world.camera.aircraft->id;
	double time_in_tank = 0;
	for (int i = 0; i < 240; i++) { // both turn, and after 2 s the player gets into the tank
		tank.turrets[0].actual = turret.actual = {i / 240.0f, 0};
		tank.turrets[0].weapon.rounds = 240 - i;
		if (i == 120) {
			world.vehicle = {.id = tank.id, .aim = {1, 0.5f}};
			world.camera.aircraft = nullptr;
			time_in_tank = world.sim.time;
		}
		if (i == 200) {
			world.vehicle.throttle = 0.7f;
			world.vehicle.brake = true;
		}
		sim_advance(world, SIM_DT);
	}
	const float angle = world.aircrafts[0].turrets[0].actual.x, tank_angle = world.ground_objs[0].turrets[0].actual.x;

	mu_test(replay_start(world));
	mu_test(world.vehicle.id == 0 && world.camera.aircraft->id == player);
	mu_test(world.aircrafts[0].turrets[0].actual.x < 0.05f && world.ground_objs[0].turrets[0].actual.x < 0.05f);
	sim_advance(world, time_in_tank - world.sim.time + 1);
	mu_test(world.vehicle.id == world.ground_objs[0].id && world.vehicle.aim.x == 1 && world.camera.aircraft == nullptr);
	mu_test(world.ground_objs[0].turrets[0].actual.x > 0.6f);
	mu_test(world.ground_objs[0].turrets[0].weapon.rounds < 100 && world.ground_objs[0].turrets[0].weapon.rounds > 30);
	mu_test(world.vehicle.throttle == 0 && !world.vehicle.brake); // not yet
	sim_advance(world, 0.6);
	mu_test(world.vehicle.throttle == 0.7f && world.vehicle.brake);

	replay_command(world, ReplayCommand::REWIND);
	sim_advance(world, 3);
	mu_test(world.vehicle.id == 0 && world.camera.aircraft != nullptr);
	replay_stop(world);
	mu_test(world.vehicle.id == world.ground_objs[0].id && world.camera.aircraft == nullptr);
	mu_test(world.aircrafts[0].turrets[0].actual.x == angle && world.ground_objs[0].turrets[0].actual.x == tank_angle);
}

// Of the ground objects it shows those that were there: tanks come later, and the scenery of another wave or `remove-ground`
// takes some away. What the player reads belongs to the end of the flight.
TEST_SUITE(test_replay_of_ground_objects_that_come_and_go) {
	World world {};
	_flight_init(world);
	const size_t count = world.ground_objs.size();
	const auto gone_id = world.ground_objs[0].id;
	const auto gone_at = world.ground_objs[0].translation;
	const auto gone_spawn = world.ground_objs[0].spawn;
	message_show(world, "HELLO");
	const auto ship_of = [&world](int aircraft) { // whose deck it stands on
		const int deck = world.aircrafts[aircraft].deck;
		return deck == -1 ? mu::Str() : world.ground_objs[deck].ground_obj_template.short_name;
	};
	for (const auto& ground_obj : world.ground_objs) {
		if (ground_obj.ground_obj_template.short_name == "TEST_SHIP") {
			auto& parked = world.aircrafts[1];
			pilot_disengage(parked);
			parked.controls = {.wheel_brake = true, .gear = {1, 1}};
			parked.translation = ground_obj.translation + glm::vec3{-15, -20 - parked.landing_gear.rest_height, 20};
			parked.orientation = {1, 0, 0, 0};
			parked.velocity = ground_obj.angles.front * ground_obj.speed;
			parked.should_be_parked = true;
		}
	}
	sim_advance(world, 1);
	mu_test(ship_of(1) == "TEST_SHIP");

	world.ground_objs[0].should_be_removed = true;
	sim_advance(world, 1);
	auto& late = world.ground_objs.emplace_back(ground_obj_new(world.ground_objs[0].ground_obj_template, transformation_matrix({50, 0, 50}, {})));
	const auto late_id = late.id;
	sim_advance(world, 1);
	mu_test(world.ground_objs.size() == count && world_find_ground_obj(world, gone_id) == -1);
	const auto is_shown = [&world](ObjectId id) {
		const int index = world_find_ground_obj(world, id);
		return index != -1 && world.ground_objs[index].visible;
	};

	mu_test(replay_start(world));
	mu_test(world.instruments.messages.empty());
	mu_test(is_shown(gone_id) && !is_shown(late_id));
	const auto& again = world.ground_objs[world_find_ground_obj(world, gone_id)];
	mu_test(ship_of(1) == "TEST_SHIP"); // which has another index now
	mu_test(again.translation == gone_at && again.spawn.tag == gone_spawn.tag && again.spawn.iff == gone_spawn.iff);
	sim_advance(world, 1.5);
	mu_test(!is_shown(gone_id) && !is_shown(late_id));
	sim_advance(world, 1);
	mu_test(!is_shown(gone_id) && is_shown(late_id));
	replay_command(world, ReplayCommand::TO_BEGIN);
	mu_test(is_shown(gone_id) && !is_shown(late_id));

	replay_stop(world);
	mu_test(is_shown(late_id) && !is_shown(gone_id) && world.instruments.messages.size() == 1);
	sim_advance(world, SIM_DT);
	mu_test(world.ground_objs.size() == count && world_find_ground_obj(world, gone_id) == -1);
}

///////////////////////////// files /////////////////////////////

struct ReplayFileTest {
	mu::Str path = mu::Str((std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-{}.replay", test_unique_number()).c_str()).string());
	~ReplayFileTest() { std::filesystem::remove(path.c_str()); }
};

// Another game shows the same flight, with ids of its own
TEST_SUITE_TWICE(test_replay_file) {
	ReplayFileTest file;
	World world {};
	mu_test(!replay_save(world, file.path).empty()); // nothing is recorded
	_flight_init(world);
	world.scenery_templates["TEST"] = world.scenery.scenery_template;
	world.scenery_templates["TEST"].name = world.scenery.scenery_template.name = "TEST";
	const auto moments = _fly(world, 3);
	aircraft_damage(world, 1, 1000, DamageCause::WEAPON, world.aircrafts[1].translation);
	world.aircrafts[0].damage.broken = (uint8_t) AircraftPart::ENGINE | (uint8_t) AircraftPart::GEAR;
	sim_advance(world, 2);
	const size_t events = world.replay.damage_events.size();
	mu_test(events > 0 && replay_save(world, file.path).empty());
	const auto size = std::filesystem::file_size(file.path.c_str());
	mu::log_info("5 s of {} aircraft and {} ground objects are {} kB", world.aircrafts.size(), world.ground_objs.size(), size / 1000);
	mu_test(size < 300'000);

	World other {};
	airfield_world_init(other);
	other.scenery_templates = world.scenery_templates;
	other.is_realistic = other.settings.realistic_flight = !test_is_realistic;
	other.scenery.should_be_loaded = true;
	sim_advance(other, 1);
	const auto id_before = other.aircrafts[0].id;
	const auto error = replay_open(other, file.path);
	mu_test(error.empty());
	mu_test(other.is_realistic == test_is_realistic && other.settings.realistic_flight == !test_is_realistic);
	mu_test(other.replay.is_on && other.aircrafts.size() == world.aircrafts.size() && other.ground_objs.size() == world.ground_objs.size());
	mu_test(other.replay.damage_events.size() == events && player_index(other) == 0);
	for (const auto& aircraft : other.aircrafts) {
		mu_test(aircraft.id > id_before && world_find_aircraft(world, aircraft.id) == -1);
	}
	const auto is_near = [](const Moment& a, const Moment& b) {
		return glm::distance(a.positions[0], b.positions[0]) < 0.1f && glm::distance(a.positions[1], b.positions[1]) < 0.1f && glm::distance(a.ship, b.ship) < 0.1f;
	};
	mu_test(is_near(_moment_of(other), moments[0]));
	size_t bullets = 0;
	for (size_t i = 1; i < moments.size(); i++) {
		sim_advance(other, SIM_DT);
		mu_test(is_near(_moment_of(other), moments[i]));
		bullets = std::max(bullets, other.projectiles.size());
	}
	mu_test(bullets > 5 && !other.aircrafts[1].damage.destroyed);
	sim_advance(other, 3);
	mu_test(other.replay.speed == 0 && other.aircrafts[1].damage.destroyed);
	mu_test(!other.aircrafts[0].damage.destroyed && damage_parts_text(other.aircrafts[0].damage) == "ENGINE  GEAR");

	// there is no flight behind it
	replay_stop(other);
	sim_advance(other, 1);
	mu_test(other.aircrafts.empty() && other.ground_objs.empty() && other.camera.aircraft == nullptr && !other.replay.is_on);
	mu_test(replay_open(other, file.path).empty()); // and it can be seen again
	replay_stop(other);

	// the first version is still read, one that comes after this isn't
	auto content = config_read_file(file.path);
	auto& version = content[4]; // after REPLAY_MAGIC
	mu_test(version == 2);
	version = 1;
	config_write_file(file.path, content);
	mu_test(replay_open(other, file.path).empty());
	replay_stop(other);
	version = 3;
	config_write_file(file.path, content);
	mu_test(!replay_open(other, file.path).empty());
	version = 2;
	config_write_file(file.path, content);

	other.scenery_templates.clear();
	mu_test(replay_open(other, file.path).find("TEST") != mu::Str::npos);
	mu_test(!replay_open(other, "/nowhere.replay").empty());
}

// Who shares one may have changed it: any mistake in it is an error, or shows something else
TEST_SUITE(test_replay_file_with_mistakes) {
	ReplayFileTest file;
	World world {};
	_flight_init(world);
	world.scenery_templates["TEST"] = world.scenery.scenery_template;
	world.scenery_templates["TEST"].name = world.scenery.scenery_template.name = "TEST";
	_fly(world, 3);
	mu_test(replay_save(world, file.path).empty());
	const auto content = config_read_file(file.path);

	std::mt19937 random {(uint32_t) test_fuzz_seed()};
	int opened = 0, refused = 0;
	for (int i = 0; i < 60 * test_fuzz_factor(); i++) {
		auto changed = content;
		if (i % 4 == 0) {
			changed.resize(random() % changed.size());
		} else {
			for (int changes = 1 + random() % 5; changes > 0; changes--) {
				// half of them near the begin, where the counts are
				changed[random() % (random() % 2 ? changed.size() : 2000)] = random();
			}
		}
		config_write_file(file.path, changed);
		if (replay_open(world, file.path).empty()) {
			opened++;
			sim_advance(world, 0.5);
			replay_command(world, ReplayCommand::TO_END);
			sim_advance(world, 0.1);
			replay_command(world, ReplayCommand::REWIND);
			sim_advance(world, 0.1);
			replay_stop(world);
		} else {
			refused++;
			mu_test(!world.replay.is_on);
		}
		memory_reset_tmp();
	}
	mu::log_info("{} opened, {} refused", opened, refused);
	mu_test(opened > 0 && refused > 0);
}
