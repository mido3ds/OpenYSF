#include "tests/fixtures.h"
#include "tests/test.h"

#include <algorithm>

// The airfield of tests/fixtures/pilots: a runway from z=-1600 to 1600 with an ILS for who comes from the south, a ridge 600 m
// high at x=16000, a road, a ship that sails north, and one aircraft that flies the route TEST_ROUTE.
static void _airfield_init(World& world, bool traffic = false) {
	fixture_world_init(world);
	assets_dir_set(OPENYSF_FIXTURES_DIR); // .dat files name others by their path in there
	const auto add = [&world](const char* name, const char* dat, const char* srf, const char* coll_srf) {
		auto& ground_obj_template = world.ground_obj_templates[name];
		ground_obj_template.short_name = name;
		ground_obj_template.dat = fixture_path(dat);
		ground_obj_template.main = fixture_path(srf);
		ground_obj_template.coll_srf = coll_srf[0] ? fixture_path(coll_srf) : mu::Str();
	};
	add("TEST_ILS", "pilots/ils.dat", "aircraft/tetra.srf", "");
	add("TEST_TRUCK", "pilots/truck.dat", "aircraft/tetra.srf", "");
	add("TEST_SHIP", "pilots/ship.dat", "crash/ship.srf", "crash/ship.srf");

	SceneryTemplate scenery_template;
	scenery_template.name = "TEST_AIRFIELD";
	scenery_template.fld = fixture_path("pilots/airfield.fld");
	scenery_template.stp = fixture_path("scenery/starts.stp");
	world.scenery = scenery_new(scenery_template);
	world.settings.traffic = traffic;
	sim_advance(world, SIM_DT);
}

// it flies there with the speed that its nose points to. heading: degrees, clockwise from north
static void _put_in_air(Aircraft& self, glm::vec3 position, float heading, float speed) {
	self.translation = position;
	self.orientation = glm::quat_cast(glm::mat3(transformation_matrix({}, {glm::radians(-heading), 0, 0})));
	self.velocity = aircraft_angles(self).front * speed;
	self.angular_velocity = {};
	self.step_start = {self.translation, self.velocity, self.orientation};
	self.controls.gear = self.controls.flap = {};
	self.controls.throttle = self.engine.speed_percent = 0.7f;
	self.controls.wheel_brake = false;
	self.forces.ground = {}; // of the step before
}

static int _add_plane(World& world, int iff, glm::vec3 position, float heading, float speed) {
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	const int index = world.aircrafts.size() - 1;
	sim_load(world);
	world.aircrafts[index].iff = iff;
	_put_in_air(world.aircrafts[index], position, heading, speed);
	return index;
}

static int _find_ground_obj(const World& world, mu::StrView name) {
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (world.ground_objs[i].ground_obj_template.short_name == name) {
			return i;
		}
	}
	return -1;
}

static float _level_distance(const glm::vec3& a, const glm::vec3& b) {
	return glm::length(glm::vec2(a.x - b.x, a.z - b.z));
}

///////////////////////////// airports /////////////////////////////

TEST_SUITE(test_pilot_airports) {
	World world {};
	_airfield_init(world);

	Runway runway;
	mu_test(runway_find(world, "TEST_ILS", runway));
	mu_test(runway.has_ils);
	mu_test(almost_equal(runway.dir, {0, 0, 1}));
	mu_test(glm::distance(runway.touchdown, {0, 0, -1250}) < 1); // the box is beside it
	mu_test(std::abs(glm::degrees(runway.glide) - 3) < 0.01f);
	mu_test(std::abs(runway.after - 2850) < 1 && std::abs(runway.before - 350) < 1);
	mu_test(runway.width == 60);

	// the other direction has no ILS
	mu_test(world.airports.runways.size() == 2);
	mu_test(runway_find_nearest(world, {0, -500, 9000}, 0, false, runway));
	mu_test(almost_equal(runway.dir, {0, 0, -1}) && !runway.has_ils);
	mu_test(runway_find_nearest(world, {0, -500, 9000}, 2000, true, runway));
	mu_test(runway.name == "TEST_ILS");
	mu_test(!runway_find_nearest(world, {}, 4000, false, runway));
	mu_test(!runway_find(world, "NOWHERE", runway));

	// the deck of a ship, 300 m long
	mu_test(runway_find(world, "TEST_SHIP", runway));
	mu_test(runway.carrier_id == world.ground_objs[_find_ground_obj(world, "TEST_SHIP")].id);
	mu_test(almost_equal(runway.dir, {0, 0, 1}) && std::abs(runway.touchdown.y + 20) < 0.1f);
	mu_test(std::abs(runway.after - 290) <= 5);

	mu_test(world.airports.to_runway.size() == 1);
	mu_test(world.airports.from_runway.size() == 1);
	glm::vec3 place;
	mu_test(airport_place_find(world, "TEST_AIRPORT", place) && _level_distance(place, {}) < 1);
	mu_test(airport_place_find(world, "TEST_FIX", place) && _level_distance(place, {4000, 0, 9000}) < 1);
}

///////////////////////////// ground objects /////////////////////////////

TEST_SUITE(test_ground_obj_road) {
	World world {};
	_airfield_init(world);
	const int index = _find_ground_obj(world, "TEST_TRUCK");
	mu_assert(index != -1);

	// around the square of 200 m, never far from the road
	bool was_far = false, is_back = false;
	float speed_max = 0, off_max = 0;
	for (int i = 0; i < 100; i++) {
		sim_advance(world, 1);
		const auto& truck = world.ground_objs[index];
		const auto place = truck.translation - glm::vec3{1100, 0, 100};
		off_max = std::max(off_max, std::abs(std::max(std::abs(place.x), std::abs(place.z)) - 100));
		speed_max = std::max(speed_max, truck.speed);
		was_far = was_far || place.z > 90;
		is_back = is_back || (was_far && glm::length(truck.translation - glm::vec3{1000, 0, 0}) < 20);
	}
	mu_test(was_far && is_back);
	mu_test(off_max < 20);
	mu_test(speed_max > 9.9f && speed_max < 10.1f);
}

// an aircraft that stands on a ship goes with it
TEST_SUITE(test_ground_obj_ship_carries_aircraft) {
	World world {};
	_airfield_init(world);
	const int index = _find_ground_obj(world, "TEST_SHIP");
	mu_assert(index != -1);
	auto& plane = world.aircrafts[0];
	const auto& ship = world.ground_objs[index];

	plane.translation = ship.translation + glm::vec3{-15, -20 - plane.landing_gear.rest_height, 20};
	plane.orientation = {1, 0, 0, 0};
	plane.velocity = ship.angles.front * ship.speed;
	plane.should_be_parked = true;
	plane.controls.wheel_brake = true;
	sim_advance(world, 5);
	const auto place = plane.translation - ship.translation;
	const auto start = ship.translation;
	mu_test(aircraft_on_ground(plane));

	sim_advance(world, 60);
	mu_test(ship.translation.z > start.z + 400);
	mu_test(glm::distance(plane.translation - ship.translation, place) < 0.5f);
	mu_test(plane.damage.taken == 0);
}

///////////////////////////// autopilot /////////////////////////////

TEST_SUITE(test_pilot_straight_and_circle) {
	World world {};
	_airfield_init(world);
	auto& plane = world.aircrafts[0];
	_put_in_air(plane, {-8000, -1500, -4000}, 30, 140);
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	sim_advance(world, 60);
	mu_test(std::abs(plane.translation.y + 1500) < 20);
	mu_test(std::abs(heading_turn(heading_of(plane.velocity), glm::radians(30.0f))) < glm::radians(1.0f));
	mu_test(std::abs(aircraft_airspeed(plane) - 140) < 5);

	pilot_command(plane, {.task = PilotTask::HEADING, .altitude = 2000, .speed = 160, .heading = glm::radians(270.0f)});
	sim_advance(world, 120);
	mu_test(std::abs(plane.translation.y + 2000) < 20);
	mu_test(std::abs(heading_turn(heading_of(aircraft_angles(plane).front), glm::radians(270.0f))) < glm::radians(1.0f));
	mu_test(std::abs(aircraft_airspeed(plane) - 160) < 5);

	pilot_command(plane, {.task = PilotTask::CIRCLE});
	const auto start = plane.translation;
	float farthest = 0, turned = 0, altitude_error = 0;
	for (int i = 0; i < 300; i++) {
		const float heading = heading_of(plane.velocity);
		sim_advance(world, 1);
		turned += heading_turn(heading, heading_of(plane.velocity));
		farthest = std::max(farthest, _level_distance(plane.translation, start));
		altitude_error = std::max(altitude_error, std::abs(plane.translation.y - start.y));
	}
	mu_test(std::abs(turned) > RADIANS_MAX);
	mu_test(farthest < 15000);
	mu_test(altitude_error < 60);
	mu_test(!plane.damage.destroyed);
}

// a ridge is in the way that is higher than it flies
TEST_SUITE(test_pilot_avoids_terrain) {
	World world {};
	_airfield_init(world);
	auto& plane = world.aircrafts[0];
	mu_test(scenery_surface_at(world.scenery, 16000, 0).y < -550);
	_put_in_air(plane, {4000, -300, 0}, 90, 150);
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	float lowest = INFINITY;
	for (int i = 0; i < 160; i++) {
		sim_advance(world, 1);
		lowest = std::min(lowest, scenery_surface_at(world.scenery, plane.translation.x, plane.translation.z).y - plane.translation.y);
	}
	mu_test(plane.translation.x > 20000);
	mu_test(lowest > 80);
	mu_test(!plane.damage.destroyed);
}

// "Land at a proximity airport."
TEST_SUITE(test_pilot_lands) {
	World world {};
	_airfield_init(world);
	auto& plane = world.aircrafts[0];
	_put_in_air(plane, {3000, -900, -6000}, 90, 130);
	mu_test(pilot_why_not(world, plane, PilotTask::LAND).empty());
	pilot_command(plane, {.task = PilotTask::LAND});

	bool touched = false;
	glm::vec3 touchdown {};
	int secs = 0;
	for (; secs < 900 && plane.pilot.order.task != PilotTask::NONE; secs++) {
		sim_advance(world, 1);
		if (!touched && aircraft_on_ground(plane)) {
			touched = true;
			touchdown = plane.translation;
		}
	}
	mu_test(touched);
	mu_test(std::abs(touchdown.x) < 10 && touchdown.z > -1500 && touchdown.z < -400);

	// it stops on the runway and gives the stick back
	mu_test(plane.pilot.order.task == PilotTask::NONE);
	mu_test(glm::length(plane.velocity) < 1);
	mu_test(std::abs(plane.translation.x) < 10 && plane.translation.z < 1600);
	mu_test(plane.damage.taken == 0);
}

TEST_SUITE(test_pilot_why_not) {
	World world {};
	_airfield_init(world);
	auto& plane = world.aircrafts[0];
	world.wind = {15, 0, 0};
	mu_test(!pilot_why_not(world, plane, PilotTask::LAND).empty());
	mu_test(pilot_why_not(world, plane, PilotTask::CIRCLE).empty());
	world.wind = {};
	world.airports.runways.clear();
	mu_test(!pilot_why_not(world, plane, PilotTask::LAND).empty());
	plane.maneuver.pitch_input_max = 0;
	mu_test(!pilot_why_not(world, plane, PilotTask::CIRCLE).empty());
}

TEST_SUITE(test_pilot_gives_stick_back) {
	World world {};
	_airfield_init(world);
	auto& plane = world.aircrafts[0];
	_put_in_air(plane, {-8000, -1500, 0}, 0, 140);
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	sim_advance(world, 1);
	mu_test(plane.pilot.order.task == PilotTask::STRAIGHT);
	world.events.stick_left = true;
	sim_advance(world, SIM_DT);
	mu_test(plane.pilot.order.task == PilotTask::NONE);
}

///////////////////////////// other pilots /////////////////////////////

// taxi, take off, fly over the fix, land, taxi back
TEST_SUITE(test_pilot_flies_route) {
	World world {};
	_airfield_init(world, true);
	mu_assert(world.aircrafts.size() == 2);
	world.aircrafts[0].translation = {0, -1, 100'000}; // out of the way
	mu_test(world.aircrafts[1].is_traffic && world.aircrafts[1].tag == "TRAFFIC");

	bool took_off = false, was_at_fix = false, landed = false, parked = false;
	for (int i = 0; i < 1500 && !parked; i++) {
		sim_advance(world, 1);
		const auto& plane = world.aircrafts[1];
		mu_assert(!plane.damage.destroyed);
		took_off = took_off || (!aircraft_on_ground(plane) && std::abs(plane.translation.x) < 60);
		was_at_fix = was_at_fix || (took_off && _level_distance(plane.translation, {4000, 0, 9000}) < 2500);
		landed = landed || (was_at_fix && aircraft_on_ground(plane));
		parked = landed && plane.pilot.phase == PilotPhase::PARKED;
	}
	mu_test(took_off);
	mu_test(was_at_fix);
	mu_test(landed);
	mu_test(parked);
	mu_test(world.aircrafts[1].damage.taken == 0);
	mu_test(std::abs(world.aircrafts[1].translation.x - 200) < 30); // not on the runway

	// it goes with the scenery
	world.settings.traffic = false;
	world.scenery = scenery_new(world.scenery.scenery_template);
	sim_advance(world, 2 * SIM_DT); // marks it in the first step
	mu_test(world.aircrafts.size() == 1);
}

TEST_SUITE(test_pilot_formation) {
	World world {};
	_airfield_init(world);
	_put_in_air(world.aircrafts[0], {-8000, -1500, -9000}, 0, 150);
	const int wingman = _add_plane(world, 0, {-8800, -1200, -10500}, 20, 170);
	pilot_command(world.aircrafts[0], {.task = PilotTask::HEADING, .altitude = 1500, .speed = 150, .heading = 0});
	pilot_command(world.aircrafts[wingman], {.task = PilotTask::FORMATION, .target = world.aircrafts[0].id, .position = pilot_formation_place(0)});

	float nearest = INFINITY;
	for (int i = 0; i < 90; i++) {
		sim_advance(world, 1);
		nearest = std::min(nearest, glm::distance(world.aircrafts[0].translation, world.aircrafts[wingman].translation));
	}
	const auto off = world.aircrafts[wingman].translation - (world.aircrafts[0].translation + pilot_formation_place(0));
	mu_test(glm::length(off) < 15);
	mu_test(nearest > 30);

	// it follows a turn
	pilot_command(world.aircrafts[0], {.task = PilotTask::HEADING, .altitude = 1500, .speed = 150, .heading = glm::radians(90.0f)});
	sim_advance(world, 60);
	const auto place = pilot_formation_place(0); // right, down, front. The leader flies east now
	const glm::vec3 east_place {place.z, place.y, -place.x};
	mu_test(glm::distance(world.aircrafts[wingman].translation, world.aircrafts[0].translation + east_place) < 25);
}

// no fuel, no fight
TEST_SUITE(test_pilot_returns_to_base) {
	World world {};
	_airfield_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int index = _add_plane(world, 0, {-5000, -1000, -5000}, 0, 140);
	auto pilot = pilot_new({.task = PilotTask::CIRCLE});
	pilot.returns_to_base = true;
	world.aircrafts[index].pilot = pilot;
	sim_advance(world, 5);
	mu_test(world.aircrafts[index].pilot.order.task == PilotTask::CIRCLE);
	world.aircrafts[index].mass.fuel = 0.15f * world.aircrafts[index].pilot.fuel_capacity;
	bool landed = false;
	for (int i = 0; i < 700 && !landed; i++) {
		sim_advance(world, 1);
		landed = aircraft_on_ground(world.aircrafts[index]);
	}
	mu_test(world.aircrafts[index].pilot.order.task == PilotTask::LAND);
	mu_test(landed);
	mu_test(std::abs(world.aircrafts[index].translation.x) < 20);
}

///////////////////////////// combat /////////////////////////////

static void _load_gun(Aircraft& self, int rounds) {
	self.weapons.guns = {{0, 0, 3}};
	self.weapons.gun_interval = 0.075f;
	self.weapons.gun_power = 1;
	self.weapons.gun_rounds = rounds;
}

TEST_SUITE(test_pilot_dogfight) {
	World world {};
	_airfield_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int a = _add_plane(world, 1, {-8000, -2000, 0}, 0, 170);
	const int b = _add_plane(world, 2, {-7000, -2000, 7000}, 180, 170);
	_load_gun(world.aircrafts[a], 3000);
	pilot_command(world.aircrafts[a], {.task = PilotTask::DOGFIGHT});
	pilot_command(world.aircrafts[b], {.task = PilotTask::CIRCLE}); // it doesn't defend itself

	int secs = 0;
	for (; secs < 300 && !world.aircrafts[b].damage.destroyed; secs++) {
		sim_advance(world, 1);
		mu_assert(!world.aircrafts[a].damage.destroyed);
	}
	mu_test(world.aircrafts[b].damage.destroyed);
	mu_test(world.aircrafts[a].weapons.gun_rounds < 3000);

	// nobody is left, and it doesn't fly into the ground while it waits
	sim_advance(world, 60);
	mu_test(world.aircrafts[a].pilot.enemy == 0);
	mu_test(!world.aircrafts[a].damage.destroyed);
	mu_test(world.aircrafts[a].translation.y < -300);
}

// both fight, low over the ground, and neither may hit it or the other one
TEST_SUITE(test_pilot_dogfight_low) {
	World world {};
	_airfield_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int a = _add_plane(world, 1, {-8000, -600, 0}, 0, 170);
	const int b = _add_plane(world, 2, {-8000, -600, 5000}, 180, 170);
	for (const int i : {a, b}) {
		_load_gun(world.aircrafts[i], 1'000'000);
		world.aircrafts[i].damage.strength = 1000; // nobody wins, so they fight for long
		pilot_command(world.aircrafts[i], {.task = PilotTask::DOGFIGHT});
	}
	float lowest = INFINITY, nearest = INFINITY;
	for (int i = 0; i < 180 * 4; i++) {
		sim_advance(world, 0.25);
		for (const int k : {a, b}) {
			mu_assert(!world.aircrafts[k].damage.destroyed);
			lowest = std::min(lowest, -world.aircrafts[k].translation.y);
		}
		nearest = std::min(nearest, glm::distance(world.aircrafts[a].translation, world.aircrafts[b].translation));
	}
	mu_test(lowest > 30);
	mu_test(nearest > 5);
	mu_test(world.aircrafts[a].damage.taken + world.aircrafts[b].damage.taken > 0);
}

TEST_SUITE(test_pilot_picks_enemies) {
	World world {};
	_airfield_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int self = _add_plane(world, 1, {-8000, -2000, 0}, 0, 170);
	_add_plane(world, 1, {-8000, -2000, 3000}, 0, 170); // a friend
	const int near = _add_plane(world, 2, {-8000, -2000, 9000}, 0, 170);
	const int far = _add_plane(world, 3, {-8000, -2000, 20000}, 0, 170);
	_load_gun(world.aircrafts[self], 100);
	pilot_command(world.aircrafts[self], {.task = PilotTask::DOGFIGHT});
	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts[self].pilot.enemy == world.aircrafts[near].id);

	// the one of the order goes first
	pilot_command(world.aircrafts[self], {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[far].id});
	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts[self].pilot.enemy == world.aircrafts[far].id);

	// who covers somebody leaves the others alone until they attack
	pilot_command(world.aircrafts[self], {.task = PilotTask::COVER, .target = world.aircrafts[0].id});
	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts[self].pilot.enemy == 0);
	world.aircrafts[near].pilot.enemy = world.aircrafts[self].id;
	_put_in_air(world.aircrafts[near], world.aircrafts[self].translation + glm::vec3{0, 0, 3000}, 180, 170);
	sim_advance(world, 2);
	mu_test(world.aircrafts[self].pilot.enemy == world.aircrafts[near].id);
}

// a tank of another team, by gun and by bombs
static void _attack_tank(World& world, PilotTask task) {
	_airfield_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int self = _add_plane(world, 1, {4000, -1200, 0}, 0, 150);
	const int tank = _find_ground_obj(world, "TEST_TANK");
	mu_assert(tank != -1);
	world.ground_objs[tank].damage.strength = 3;
	_load_gun(world.aircrafts[self], 2000);
	if (task == PilotTask::BOMBING) {
		world.aircrafts[self].weapons.hardpoints = {{.pos = {0, 1, 0}, .kind = WeaponKind::B500, .count = 6}};
		world.aircrafts[self].weapons.counts[(int) WeaponKind::B500] = 6;
	}
	pilot_command(world.aircrafts[self], {.task = task, .target = world.ground_objs[tank].id});
	for (int i = 0; i < 400 && !world.ground_objs[tank].damage.destroyed; i++) {
		sim_advance(world, 1);
		mu_assert(!world.aircrafts[self].damage.destroyed);
	}
	mu_test(world.ground_objs[tank].damage.destroyed);
	sim_advance(world, 20);
	mu_test(!world.aircrafts[self].damage.destroyed);
}

TEST_SUITE(test_pilot_ground_attack) {
	World world {};
	_attack_tank(world, PilotTask::GROUND_ATTACK);
}

TEST_SUITE(test_pilot_bombing) {
	World world {};
	_attack_tank(world, PilotTask::BOMBING);
}

TEST_SUITE(test_gunners_pick_targets) {
	World world {};
	_airfield_init(world);
	world.aircrafts[0].iff = 1;
	_put_in_air(world.aircrafts[0], {4000, -500, 8000}, 0, 100);
	_add_plane(world, 3, {4000, -300, 8800}, 0, 100); // same team as the gun
	const int other = _add_plane(world, 0, {4000, -500, 9500}, 0, 100);
	const int gun = _find_ground_obj(world, "TEST_TANK"); // of team 3
	mu_assert(gun != -1);
	world.ground_objs[gun].turrets = {{.weapon = {.rounds = 100, .range = 2000, .anti_air = true}}};
	const auto look = [&] {
		sim_advance(world, 1.1);
		return world.ground_objs[gun].turrets[0].weapon.target;
	};
	const auto& weapon = world.ground_objs[gun].turrets[0].weapon;
	mu_test(look() == world.aircrafts[other].id); // the nearest one

	world.ground_objs[gun].turrets[0].weapon.range = 100;
	mu_test(look() == 0);

	// a cannon doesn't shoot at aircraft
	world.ground_objs[gun].turrets[0].weapon.range = 30000;
	world.ground_objs[gun].turrets[0].weapon.anti_air = false;
	mu_test(look() == 0);
	world.ground_objs[gun].turrets[0].weapon.anti_ground = true;
	const auto target = look();
	const int index = world_find_ground_obj(world, target);
	mu_test(index != -1 && world.ground_objs[index].spawn.iff != 3);
	mu_test(weapon.target == target);
}

///////////////////////////// menus /////////////////////////////

static void _press(World& world, bool Events::*event) {
	world.events.*event = true;
	sim_advance(world, SIM_DT);
}

static void _press_digit(World& world, int digit) {
	world.events.menu_digit = digit;
	sim_advance(world, SIM_DT);
}

TEST_SUITE(test_pilot_menu_autopilot) {
	World world {};
	_airfield_init(world);
	auto& plane = world.aircrafts[0];
	_put_in_air(plane, {-8000, -1500, 0}, 0, 140);

	mu_test(pilot_menu_text(world).rows.empty());
	_press(world, &Events::autopilot_menu);
	mu_test(pilot_menu_text(world).rows.size() == 5);
	mu_test(pilot_menu_text(world).rows[0] == "1 CIRCLE");
	_press(world, &Events::autopilot_menu);
	mu_test(pilot_menu_text(world).rows.empty());

	const PilotTask tasks[] {PilotTask::CIRCLE, PilotTask::STRAIGHT, PilotTask::LAND, PilotTask::HEADING, PilotTask::NONE};
	for (int i = 0; i < 5; i++) {
		_press(world, &Events::autopilot_menu);
		_press_digit(world, 9); // no such row
		mu_test(!pilot_menu_text(world).rows.empty());
		_press_digit(world, i + 1);
		mu_test(plane.pilot.order.task == tasks[i]);
		mu_test(pilot_menu_text(world).rows.empty());
	}

	world.airports.runways.clear();
	_press(world, &Events::autopilot_menu);
	_press_digit(world, 3);
	mu_test(plane.pilot.order.task == PilotTask::NONE);
	mu_test(world.pilot_menu.message.starts_with("AUTOPILOT: no ILS"));
}

TEST_SUITE(test_pilot_menu_radio) {
	World world {};
	_airfield_init(world);
	_put_in_air(world.aircrafts[0], {-8000, -1500, 0}, 0, 140);
	const int wingman = _add_plane(world, 0, {-8100, -1500, -300}, 0, 140);
	_add_plane(world, 2, {-8100, -1500, 30000}, 0, 140); // an enemy doesn't listen
	const int second = _add_plane(world, 0, {-7900, -1500, -300}, 0, 140);

	_press(world, &Events::radio_menu);
	mu_test(pilot_menu_text(world).rows.size() == 2);
	_press_digit(world, 1);
	mu_test(pilot_menu_text(world).rows.size() == 6);
	_press_digit(world, 4);
	const auto& order = world.aircrafts[wingman].pilot.order;
	mu_test(order.task == PilotTask::FORMATION && order.target == world.aircrafts[0].id);

	// the next one takes another place
	_press(world, &Events::radio_menu);
	_press_digit(world, 2);
	_press_digit(world, 4);
	mu_test(world.aircrafts[second].pilot.order.task == PilotTask::FORMATION);
	mu_test(world.aircrafts[second].pilot.order.position != order.position);

	const PilotTask tasks[] {PilotTask::DOGFIGHT, PilotTask::GROUND_ATTACK, PilotTask::COVER, PilotTask::FORMATION, PilotTask::LAND, PilotTask::CIRCLE};
	for (int i = 0; i < 6; i++) {
		pilot_command(world.aircrafts[wingman], {.task = PilotTask::STRAIGHT});
		world.aircrafts[wingman].weapons.gun_rounds = 1;
		_press(world, &Events::radio_menu);
		_press_digit(world, 1);
		_press_digit(world, i + 1);
		mu_test(order.task == tasks[i]);
	}

	// who doesn't listen isn't there
	world.aircrafts[wingman].pilot.ignores_radio = world.aircrafts[second].pilot.ignores_radio = true;
	_press(world, &Events::radio_menu);
	mu_test(pilot_menu_text(world).rows.size() == 1 && pilot_menu_text(world).rows[0] == "NOBODY");
}
