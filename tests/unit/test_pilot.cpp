#include "tests/airfield.h"
#include "tests/test.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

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

TEST_SUITE_TWICE(test_pilot_airports) {
	World world {};
	airfield_world_init(world);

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

// Hills on the way down to a runway without an ILS make it steeper, and nobody hits them.
TEST_SUITE_TWICE(test_pilot_lands_behind_a_hill) {
	World world {};
	airfield_world_init(world);
	auto text = file_read(fixture_path("pilots/airfield.fld"));
	const auto replace = [&text](const char* what, const char* with) {
		for (auto at = text.find(what); at != mu::Str::npos; at = text.find(what)) {
			text.replace(at, strlen(what), with);
		}
	};
	replace("BLO 600.00", "BLO 150.00"); // now 150 m high, from z=4200 on
	replace("POS 12000 0 -6000", "POS -4000 0 4200");
	const auto path = (std::filesystem::temp_directory_path() / fmt::format("openysf_hill_{}.fld", (void*) &world)).string();
	mu_defer(std::filesystem::remove(path));
	std::ofstream(path) << text;
	world.scenery.scenery_template.fld = path.c_str();
	world.scenery.should_be_loaded = true;
	sim_load(world);

	Runway runway;
	mu_test(runway_find(world, "TEST_ILS", runway) && std::abs(glm::degrees(runway.glide) - 3) < 0.01f);
	const auto& runways = world.airports.runways;
	const auto other = std::find_if(runways.begin(), runways.end(), [](const Runway& self) { return !self.has_ils; });
	mu_test(other != runways.end() && other->dir.z < -0.99f);
	mu_test(glm::degrees(other->glide) > 3.5f && glm::degrees(other->glide) < 4.5f);

	// the wind is for the way over the hill
	world.wind = {0, 0, 5};
	const int index = airfield_add_plane(world, 0, {500, -900, 14'000}, 180, 90);
	pilot_command(world.aircrafts[index], {.task = PilotTask::LAND});
	for (int i = 0; i < 900 && world.aircrafts[index].pilot.phase != PilotPhase::TAXI_IN; i++) {
		sim_advance(world, 1);
	}
	const auto& self = world.aircrafts[index];
	mu_test(self.pilot.phase == PilotPhase::TAXI_IN && self.damage.taken == 0);
	mu_test(self.pilot.runway.dir.z < -0.99f && std::abs(self.translation.z) < 1600);
}

///////////////////////////// ground objects /////////////////////////////

TEST_SUITE_TWICE(test_ground_obj_road) {
	World world {};
	airfield_world_init(world);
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
TEST_SUITE_TWICE(test_ground_obj_ship_carries_aircraft) {
	World world {};
	airfield_world_init(world);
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

	// it's still the same ship when others are gone
	mu_assert(index > 0 && plane.deck == index);
	world.ground_objs[0].should_be_removed = true;
	sim_load(world);
	mu_test(plane.deck == index - 1);
	world.ground_objs[plane.deck].should_be_removed = true;
	sim_load(world);
	mu_test(plane.deck == -1);
}

///////////////////////////// autopilot /////////////////////////////

TEST_SUITE_TWICE(test_pilot_straight_and_circle) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	airfield_put_in_air(plane, {-8000, -1500, -4000}, 30, 140);
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	sim_advance(world, 60);
	mu_test(std::abs(plane.translation.y + 1500) < 20);
	mu_test(std::abs(angle_between(heading_of(plane.velocity), glm::radians(30.0f))) < glm::radians(1.0f));
	mu_test(std::abs(aircraft_airspeed(plane) - 140) < 5);

	pilot_command(plane, {.task = PilotTask::HEADING, .altitude = 2000, .speed = 160, .heading = glm::radians(270.0f)});
	sim_advance(world, 120);
	mu_test(std::abs(plane.translation.y + 2000) < 20);
	mu_test(std::abs(angle_between(heading_of(aircraft_angles(plane).front), glm::radians(270.0f))) < glm::radians(1.0f));
	mu_test(std::abs(aircraft_airspeed(plane) - 160) < 5);

	pilot_command(plane, {.task = PilotTask::CIRCLE});
	const auto start = plane.translation;
	float farthest = 0, turned = 0, altitude_error = 0;
	for (int i = 0; i < 300; i++) {
		const float heading = heading_of(plane.velocity);
		sim_advance(world, 1);
		turned += angle_between(heading, heading_of(plane.velocity));
		farthest = std::max(farthest, _level_distance(plane.translation, start));
		altitude_error = std::max(altitude_error, std::abs(plane.translation.y - start.y));
	}
	mu_test(std::abs(turned) > RADIANS_MAX);
	mu_test(farthest < 15000);
	mu_test(altitude_error < 60);
	mu_test(!plane.damage.destroyed);
}

// x: metres, where the hunter begins
static void _fight_near_ridge(float x) {
	World world {};
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {15000, -900, 0}, 0, 60);
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE, .position = {15000, 0, 0}, .altitude = 900, .speed = 60});
	const int hunter = airfield_add_plane(world, 1, {x, -300, 0}, 90, 60);
	world.aircrafts[hunter].engine.thrust_mili *= 0.35f;
	world.aircrafts[hunter].engine.thrust_abrn = world.aircrafts[hunter].engine.thrust_mili;
	airfield_load_gun(world.aircrafts[hunter], 3000);
	pilot_command(world.aircrafts[hunter], {.task = PilotTask::DOGFIGHT});
	float highest = 0;
	for (int i = 0; i < 300; i++) {
		sim_advance(world, 1);
		const auto& pos = world.aircrafts[hunter].translation;
		highest = std::max(highest, -scenery_surface_at(world.scenery, pos.x, pos.z).y);
		mu_assert(!world.aircrafts[hunter].damage.destroyed);
	}
	mu_test(highest > 50); // it was there
}

// who hunts somebody over a ridge that is too steep for him goes around it
TEST_SUITE_TWICE(test_pilot_fights_near_ridge) {
	_fight_near_ridge(11000);
}

// And not by luck. Six of these ten flew into the end of the ridge, because their circles were wider than they thought.
TEST_SUITE_REALISTIC(test_pilot_fights_near_ridge_from_many_places) {
	for (int i = 0; i < 10; i++) {
		_fight_near_ridge(10975 + 5 * i);
	}
}

// Who comes out of a turn fast and right before the slope has to pull harder than on a route.
TEST_SUITE_REALISTIC(test_pilot_fights_in_front_of_ridge) {
	for (const auto& [x, altitude] : {std::pair{13000.0f, 300.0f}, {13500.0f, 300.0f}, {14000.0f, 400.0f}}) {
		World world {};
		airfield_world_init(world);
		airfield_put_in_air(world.aircrafts[0], {22000, -900, 0}, 0, 60);
		pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE, .position = {22000, 0, 0}, .altitude = 900, .speed = 60});
		const int hunter = airfield_add_plane(world, 1, {x, -altitude, 0}, 90, 240);
		airfield_load_gun(world.aircrafts[hunter], 3000);
		pilot_command(world.aircrafts[hunter], {.task = PilotTask::DOGFIGHT});
		sim_advance(world, 30);
		mu_test(!world.aircrafts[hunter].damage.destroyed);
	}
}

// A narrow one fits between what it sees 2, 4 and 7 seconds ahead. It mustn't forget it there.
TEST_SUITE_REALISTIC(test_pilot_fights_over_narrow_ridge) {
	for (const auto& [x, altitude, speed] : {std::tuple{6000.0f, 200.0f, 160.0f}, {7500.0f, 400.0f, 200.0f}, {9000.0f, 300.0f, 200.0f}, {8000.0f, 500.0f, 240.0f}}) {
		World world {};
		airfield_world_init(world);
		SceneryTemplate scenery_template;
		scenery_template.name = "TEST_NARROW_RIDGE";
		scenery_template.fld = fixture_path("pilots/narrow_ridge.fld");
		scenery_template.stp = fixture_path("scenery/starts.stp");
		world.scenery = scenery_new(scenery_template);
		sim_advance(world, SIM_DT);
		airfield_put_in_air(world.aircrafts[0], {15000, -600, 0}, 0, 60);
		pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE, .position = {15000, 0, 0}, .altitude = 600, .speed = 60});
		const int hunter = airfield_add_plane(world, 1, {x, -altitude, 0}, 90, speed);
		airfield_load_gun(world.aircrafts[hunter], 3000);
		pilot_command(world.aircrafts[hunter], {.task = PilotTask::DOGFIGHT});
		bool was_there = false;
		for (int i = 0; i < 60 * 60; i++) {
			sim_advance(world, SIM_DT);
			const auto& pos = world.aircrafts[hunter].translation;
			was_there |= -scenery_surface_at(world.scenery, pos.x, pos.z).y > 100;
			mu_assert(!world.aircrafts[hunter].damage.destroyed);
		}
		mu_test(was_there);
	}
}

// Who looks for an enemy behind him in a steep climb pushes over the top of it, before he is too slow for that.
TEST_SUITE_REALISTIC(test_pilot_fights_over_the_top) {
	World world {};
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {-3000, -5000, -20000}, 0, 100);
	pilot_command(world.aircrafts[0], {.task = PilotTask::STRAIGHT});
	const int hunter = airfield_add_plane(world, 1, {0, -3000, -20000}, 90, 80);
	auto& self = world.aircrafts[hunter];
	airfield_load_gun(self, 3000);
	self.orientation = orientation_from_attitude({.heading = 90, .pitch = 60});
	self.velocity = 80.0f * (self.orientation * glm::vec3{0, 0, 1});
	pilot_command(self, {.task = PilotTask::DOGFIGHT});
	float slowest = INFINITY; // in parts of the stall speed
	for (int i = 0; i < 30 * 60; i++) {
		sim_advance(world, SIM_DT);
		const auto& now = world.aircrafts[hunter];
		const float aoa = aircraft_angle_of_attack(now);
		mu_assert(aoa < now.cl_consts.aoa_crit_pos && aoa > now.cl_consts.aoa_crit_neg);
		slowest = std::min(slowest, aircraft_airspeed(now) / aircraft_stall_speed(now, air_density_at(-now.translation.y)));
	}
	mu_test(slowest > 0.8f);
}

// In air that sinks faster than it can climb it goes down too, and doesn't get slower and slower.
TEST_SUITE_REALISTIC(test_pilot_in_sinking_air) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	airfield_put_in_air(plane, {0, -4000, -20000}, 0, 90);
	plane.engine.thrust_mili *= 0.35f;
	plane.engine.thrust_abrn = plane.engine.thrust_mili;
	pilot_command(plane, {.task = PilotTask::HEADING, .altitude = 4000, .speed = 90});
	world.wind = {0, 25, 0};
	sim_advance(world, 60);
	mu_test(aircraft_airspeed(plane) > 1.15f * aircraft_stall_speed(plane, air_density_at(-plane.translation.y)));
	mu_test(plane.translation.y > -4000 + 300); // it can't stay there
}

// a ridge is in the way that is higher than it flies
TEST_SUITE_TWICE(test_pilot_avoids_terrain) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	mu_test(scenery_surface_at(world.scenery, 16000, 0).y < -550);
	airfield_put_in_air(plane, {4000, -300, 0}, 90, 150);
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
// each part alone, and most of them together
TEST_SUITE_REALISTIC(test_pilot_lands_damaged) {
	const int PARTS[] {1, 2, 4, 8, 16, 32, 1 | 4 | 8, 4 | 16 | 32};
	for (const int broken : PARTS) {
		World world {};
		airfield_world_init(world);
		auto& plane = world.aircrafts[0];
		airfield_put_in_air(plane, {3000, -900, -6000}, 90, 130);
		plane.damage.broken = broken;
		pilot_command(plane, {.task = PilotTask::LAND});
		for (int secs = 0; secs < 900 && plane.pilot.order.task != PilotTask::NONE; secs++) {
			sim_advance(world, 1);
		}
		mu::log_info("with {} damaged it comes to {:.0f} {:.0f}, damage {}", damage_parts_text(plane.damage), plane.translation.x, plane.translation.z, plane.damage.taken);
		mu_test(plane.pilot.order.task == PilotTask::NONE && !plane.damage.destroyed && plane.damage.taken == 0);
		mu_test(std::abs(plane.translation.x) < 10 && plane.translation.z < 1600);
	}
}

TEST_SUITE_TWICE(test_pilot_lands) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	airfield_put_in_air(plane, {3000, -900, -6000}, 90, 130);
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

// CYAWMANE 0 of an add-on: no pedal gives a sideslip that turns it
TEST_SUITE_TWICE(test_pilot_rolls_out_without_fin) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	plane.aircraft_template.dat = fixture_path("aircraft/jet.dat");
	plane.should_be_loaded = true;
	sim_load(world);
	plane.maneuver.yaw_spring = 0;
	airfield_put_in_air(plane, {0, -400, -9000}, 0, 80);
	pilot_command(plane, {.task = PilotTask::LAND});
	int whole_pedal = 0, nose_is_up = 0;
	for (int i = 0; i < 60 * 300 && plane.pilot.order.task != PilotTask::NONE; i++) {
		sim_advance(world, SIM_DT);
		nose_is_up += plane.pilot.phase == PilotPhase::ROLL_OUT && !plane.steers_by_wheel;
		whole_pedal += !(std::abs(plane.controls.rudder) < 1);
	}
	fmt::print(stderr, "without a fin: {} steps with the nose up, {} with the whole pedal\n", nose_is_up, whole_pedal);
	mu_test(nose_is_up > 0 && whole_pedal == 0);
	mu_test(plane.pilot.order.task == PilotTask::NONE && std::abs(plane.translation.x) < 10 && plane.damage.taken == 0);
}

// a ship that sails away, and turns
TEST_SUITE_TWICE(test_pilot_uses_ship) {
	World world {};
	airfield_world_init(world);
	const int index = _find_ground_obj(world, "TEST_SHIP");
	mu_assert(index != -1);
	world.aircrafts[0].translation = {0, -1, 100'000};

	auto& ship = world.ground_objs[index];
	// aircraft land to the left of where the ship goes, as on angled decks, but take off along it
	ship.glide_slope.dir = glm::mat3(transformation_matrix({}, {glm::radians(170.0f), glm::radians(3.0f), 0})) * glm::vec3{0, 0, 1};
	const int plane = airfield_add_plane(world, 0, {}, 0, 0);
	auto& self = world.aircrafts[plane];
	// 300 m are enough for it, without a catapult and wires
	self.wing_area *= 4;
	self.engine.thrust_mili *= 3;
	self.engine.thrust_abrn *= 3;
	self.brake_coeff = 1;
	self.translation = ship.translation + glm::vec3{-5, -20 - self.landing_gear.rest_height, -140};
	self.controls.gear = {1, 1};
	self.should_be_parked = true;
	sim_advance(world, 1);
	mu_assert(self.deck == index);
	pilot_command(self, {.task = PilotTask::CIRCLE, .altitude = 600});
	float across = 0;
	for (int i = 0; i < 60 * 40 && (i < 60 * 10 || self.deck == index); i++) {
		sim_advance(world, SIM_DT);
		if (self.deck == index) {
			const auto place = glm::inverse(local_euler_angles_matrix(ship.angles, ship.translation)) * glm::vec4(self.translation, 1);
			across = std::max(across, std::abs(place.x + 5));
		}
	}
	mu_test(self.deck == -1);
	mu_test(across < 3);
	sim_advance(world, 30);
	mu_test(!self.damage.destroyed && self.pilot.phase == PilotPhase::FLY);

	// and back
	mu_assert(ship.speed > 5);
	const auto back = heading_dir(glm::radians(200.0f));
	const int other = airfield_add_plane(world, 0, ship.translation + 8000.0f * back + glm::vec3{0, -500, 0}, 20, 90);
	auto& lander = world.aircrafts[other];
	lander.brake_coeff = 1;
	pilot_command(lander, {.task = PilotTask::LAND, .name = "TEST_SHIP"});
	int secs = 0;
	for (; secs < 400 && lander.pilot.phase != PilotPhase::ARRIVED && !lander.damage.destroyed; secs++) {
		sim_advance(world, 1);
	}
	mu_test(lander.deck == index && lander.pilot.phase == PilotPhase::ARRIVED);
	mu_test(lander.damage.taken == 0);
}

TEST_SUITE_TWICE(test_pilot_why_not) {
	World world {};
	airfield_world_init(world);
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

TEST_SUITE_TWICE(test_pilot_gives_stick_back) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	airfield_put_in_air(plane, {-8000, -1500, 0}, 0, 140);
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	sim_advance(world, 1);
	mu_test(plane.pilot.order.task == PilotTask::STRAIGHT);
	world.events.stick_left = true;
	sim_advance(world, SIM_DT);
	mu_test(plane.pilot.order.task == PilotTask::NONE);

	// the stick turns the camera of the observer
	world.camera.mode = CameraMode::Observer;
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	sim_advance(world, 1);
	mu_test(plane.pilot.order.task == PilotTask::STRAIGHT);
	world.camera.mode = CameraMode::Chase;
	world.events.stick_left = false;

	// who touches the mouse doesn't want to fly, who moves it does
	const auto move_mouse = [&](int pixels) {
		world.events.mouse_dx = pixels;
		sim_advance(world, SIM_DT);
		world.events.mouse_dx = 0;
	};
	for (int i = 0; i < 5; i++) {
		move_mouse(3);
	}
	sim_advance(world, 1);
	mu_test(plane.pilot.order.task == PilotTask::STRAIGHT);
	for (int i = 0; i < 8; i++) {
		move_mouse(20);
	}
	mu_test(plane.pilot.order.task == PilotTask::NONE);
}

///////////////////////////// other pilots /////////////////////////////

// taxi, take off, fly over the fix, land, taxi back
TEST_SUITE_TWICE(test_pilot_flies_route) {
	World world {};
	airfield_world_init(world, true);
	mu_assert(world.aircrafts.size() == 2);
	world.aircrafts[0].translation = {0, -1, 100'000}; // out of the way
	mu_test(world.aircrafts[1].is_traffic && world.aircrafts[1].tag == "TRAFFIC");
	const auto traffic = world.aircrafts[1].id;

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

	// it's the same one all the time, airports are only made once
	mu_test(!world.airports.should_be_loaded && world.aircrafts[1].id == traffic);

	// it goes with the scenery
	world.settings.traffic = false;
	world.scenery = scenery_new(world.scenery.scenery_template);
	sim_advance(world, 2 * SIM_DT); // marks it in the first step
	mu_test(world.aircrafts.size() == 1);
}

// two that stand side by side, and one behind them, wait for each other and not forever
TEST_SUITE_TWICE(test_pilot_takes_off_abreast) {
	World world {};
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {-8000, -1500, -9000}, 0, 150);
	const glm::vec3 places[] {{-15, -1, -1000}, {15, -1, -1000}, {0, -1, -1100}};
	for (const auto& place : places) {
		const int index = airfield_add_plane(world, 0, place, 0, 0);
		world.aircrafts[index].should_be_parked = true;
		pilot_command(world.aircrafts[index], {.task = PilotTask::CIRCLE, .altitude = 900});
	}
	double took_off[4] {};
	for (int i = 0; i < 200; i++) {
		sim_advance(world, 1);
		for (int k = 1; k < 4; k++) {
			mu_assert(!world.aircrafts[k].damage.destroyed);
			if (took_off[k] == 0 && !aircraft_on_ground(world.aircrafts[k])) {
				took_off[k] = i;
			}
		}
	}
	mu_test(took_off[1] > 0 && took_off[2] > took_off[1] + 3 && took_off[3] > took_off[2] + 3);
}

TEST_SUITE_TWICE(test_pilot_formation) {
	World world {};
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {-8000, -1500, -9000}, 0, 150);
	const int wingman = airfield_add_plane(world, 0, {-8800, -1200, -10500}, 20, 170);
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

	// "If you pull your trigger 1 or 2, other airplanes will draw a smoke with you."
	world.aircrafts[0].weapons.smoke_oil = world.aircrafts[wingman].weapons.smoke_oil = 10;
	sim_advance(world, 1);
	mu_test(!world.aircrafts[wingman].weapons.smoke_on);
	for (int i = 0; i < 3; i++) {
		world.aircrafts[0].weapons.trigger_smoke = true;
		sim_advance(world, SIM_DT);
	}
	mu_test(world.aircrafts[wingman].weapons.smoke_on);
	sim_advance(world, 1);
	mu_test(!world.aircrafts[wingman].weapons.smoke_on);
}

// A leader dives and pulls up as hard as he can. Who follows him some hundred metres away has to look at the ground himself.
TEST_SUITE_REALISTIC(test_pilot_formation_in_a_dive) {
	constexpr float SPEED = 190, RADIUS = SPEED * SPEED / (5 * GRAVITY), BOTTOM = 300;
	for (const float right : {-400.0f, 100.0f, 400.0f}) {
		World world {};
		airfield_world_init(world);
		const glm::vec3 place {-15000, -2500, 0};
		airfield_put_in_air(world.aircrafts[0], place, 0, SPEED);
		const int wingman = airfield_add_plane(world, 0, place + glm::vec3{right, 0, -100}, 0, SPEED);
		pilot_command(world.aircrafts[wingman], {.task = PilotTask::FORMATION, .target = world.aircrafts[0].id, .position = pilot_formation_place(0)});
		float pitch = glm::radians(-60.0f);
		const auto dive = [&](Aircraft& self) {
			self.orientation = orientation_from_attitude({.pitch = glm::degrees(pitch)});
			self.velocity = SPEED * aircraft_angles(self).front;
			self.angular_velocity = {};
		};
		dive(world.aircrafts[wingman]);
		for (int i = 0; i < 30 * 60; i++) {
			if (-world.aircrafts[0].translation.y < BOTTOM + RADIUS * (1 - std::cos(pitch))) {
				pitch = std::min(pitch + SPEED / RADIUS * (float) SIM_DT, 0.0f);
			}
			dive(world.aircrafts[0]);
			sim_advance(world, SIM_DT);
			mu_assert(-world.aircrafts[wingman].translation.y > 50);
		}
		mu_test(!world.aircrafts[wingman].damage.destroyed);
	}
}

// no fuel, no fight
TEST_SUITE_TWICE(test_pilot_returns_to_base) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int index = airfield_add_plane(world, 0, {-5000, -1000, -5000}, 0, 140);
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

TEST_SUITE_TWICE(test_pilot_dogfight) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int a = airfield_add_plane(world, 1, {-8000, -2000, 0}, 0, 170);
	const int b = airfield_add_plane(world, 2, {-7000, -2000, 7000}, 180, 170);
	airfield_load_gun(world.aircrafts[a], 3000);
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

// Two of the same type meet head-on. If both only turned back to the other one they would do so again and again, and nobody would get behind the other.
TEST_SUITE_REALISTIC(test_pilot_dogfight_of_equals) {
	constexpr int FIGHTS = 12; // a single one says little, each ends in another way
	int seconds = 0;
	for (int i = 0; i < FIGHTS; i++) {
		World world {};
		airfield_world_init(world);
		world.aircrafts[0].translation = {0, -1, 100'000};
		const int fighters[] {
			airfield_add_plane(world, 1, {-8000, -2000, 0}, 0, 170),
			airfield_add_plane(world, 2, {-7700 + 48 * i, -2000, 7000}, 180, 170),
		};
		for (const int fighter : fighters) {
			airfield_load_gun(world.aircrafts[fighter], 3000);
			pilot_command(world.aircrafts[fighter], {.task = PilotTask::DOGFIGHT});
		}
		for (int secs = 0; secs < 600 && !world.aircrafts[fighters[0]].damage.destroyed && !world.aircrafts[fighters[1]].damage.destroyed; secs++) {
			sim_advance(world, 1);
			seconds++;
		}
		memory_reset_tmp();
	}
	fmt::print(stderr, "a fight of equals takes {} s\n", seconds / FIGHTS);
	mu_test(seconds / FIGHTS < 350);
}

// Four fighters meet head-on in one place, each has another target than the one on its way.
TEST_SUITE_TWICE(test_pilot_avoids_other_aircraft) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int a = airfield_add_plane(world, 1, {-8000, -2000, 0}, 0, 170);
	const int b = airfield_add_plane(world, 1, {-7990, -2000, -60}, 0, 170);
	const int c = airfield_add_plane(world, 2, {-8000, -2000, 4000}, 180, 170);
	const int d = airfield_add_plane(world, 2, {-7990, -2000, 4060}, 180, 170);
	const auto fight = [&world](int self, int enemy) {
		airfield_load_gun(world.aircrafts[self], 3000);
		world.aircrafts[self].damage.strength = 1e9f; // only a collision takes that much
		pilot_command(world.aircrafts[self], {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[enemy].id});
	};
	fight(a, d);
	fight(b, c);
	fight(c, b);
	fight(d, a);

	for (int secs = 0; secs < 60; secs++) {
		sim_advance(world, 1);
		for (const int i : {a, b, c, d}) {
			mu_assert(!world.aircrafts[i].damage.destroyed);
		}
	}
}

// Two that begin side by side chase the same one, and come nearer and nearer until one of them has to go away.
TEST_SUITE_TWICE(test_pilot_avoids_who_chases_the_same) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int target = airfield_add_plane(world, 1, {-8000, -2000, 4000}, 180, 120);
	pilot_command(world.aircrafts[target], {.task = PilotTask::CIRCLE});
	world.aircrafts[target].damage.strength = 1e9f;
	int chasers[2];
	for (int i = 0; i < 2; i++) {
		chasers[i] = airfield_add_plane(world, 2, {-8000 + 200 * i, -2000, 0}, 0, 170);
		airfield_load_gun(world.aircrafts[chasers[i]], 1'000'000);
		world.aircrafts[chasers[i]].damage.strength = 1e9f; // only a collision takes that much
		pilot_command(world.aircrafts[chasers[i]], {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[target].id});
	}
	float nearest = INFINITY;
	for (int i = 0; i < 120 / SIM_DT; i++) {
		sim_advance(world, SIM_DT);
		mu_assert(!world.aircrafts[chasers[0]].damage.destroyed && !world.aircrafts[chasers[1]].damage.destroyed);
		nearest = std::min(nearest, glm::distance(world.aircrafts[chasers[0]].translation, world.aircrafts[chasers[1]].translation));
	}
	mu_test(nearest > 20); // it was 6 when only what comes fast was avoided
}

// both fight, low over the ground, and neither may hit it or the other one
TEST_SUITE_TWICE(test_pilot_dogfight_low) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int a = airfield_add_plane(world, 1, {-8000, -600, 0}, 0, 170);
	const int b = airfield_add_plane(world, 2, {-8000, -600, 5000}, 180, 170);
	for (const int i : {a, b}) {
		airfield_load_gun(world.aircrafts[i], 1'000'000);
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

TEST_SUITE_TWICE(test_pilot_picks_enemies) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int self = airfield_add_plane(world, 1, {-8000, -2000, 0}, 0, 170);
	airfield_add_plane(world, 1, {-8000, -2000, 3000}, 0, 170); // a friend
	const int near = airfield_add_plane(world, 2, {-8000, -2000, 9000}, 0, 170);
	const int far = airfield_add_plane(world, 3, {-8000, -2000, 20000}, 0, 170);
	airfield_load_gun(world.aircrafts[self], 100);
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
	airfield_put_in_air(world.aircrafts[near], world.aircrafts[self].translation + glm::vec3{0, 0, 3000}, 180, 170);
	sim_advance(world, 2);
	mu_test(world.aircrafts[self].pilot.enemy == world.aircrafts[near].id);
}

// a tank of another team, by gun and by bombs
static void _attack_tank(World& world, PilotTask task) {
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int self = airfield_add_plane(world, 1, {4000, -1200, 0}, 0, 150);
	const int tank = _find_ground_obj(world, "TEST_TANK");
	mu_assert(tank != -1);
	world.ground_objs[tank].damage.strength = 3;
	airfield_load_gun(world.aircrafts[self], 2000);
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

TEST_SUITE_TWICE(test_pilot_ground_attack) {
	World world {};
	_attack_tank(world, PilotTask::GROUND_ATTACK);
}

TEST_SUITE_TWICE(test_pilot_bombing) {
	World world {};
	_attack_tank(world, PilotTask::BOMBING);
}

TEST_SUITE_TWICE(test_gunners_pick_targets) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].iff = 1;
	airfield_put_in_air(world.aircrafts[0], {4000, -500, 8000}, 0, 100);
	airfield_add_plane(world, 3, {4000, -300, 8800}, 0, 100); // same team as the gun
	const int other = airfield_add_plane(world, 0, {4000, -500, 9500}, 0, 100);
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
	mu_test(look() == 0); // a truck and a building, no tank and no warship
	world.ground_objs[gun].spawn.flags = GROUND_OBJ_TARGETS_ANY;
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

// the pilot of an aircraft that waits on the ground, or lands, may find himself in the air by a start
TEST_SUITE_TWICE(test_pilot_begins_again_at_a_start) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	pilot_command(plane, {.task = PilotTask::STRAIGHT});
	plane.pilot.ignores_radio = true;
	plane.pilot.phase = PilotPhase::PARKED;
	aircraft_set_start(plane, {.position = {-8000, -1500, 0}, .speed = 140, .throttle = 0.7f});
	mu_test(plane.pilot.phase == PilotPhase::FLY && plane.pilot.order.task == PilotTask::STRAIGHT && plane.pilot.ignores_radio);
	sim_advance(world, 60);
	mu_test(std::abs(-plane.translation.y - 1500) < 50);
}

TEST_SUITE_TWICE(test_pilot_menu_autopilot) {
	World world {};
	airfield_world_init(world);
	auto& plane = world.aircrafts[0];
	airfield_put_in_air(plane, {-8000, -1500, 0}, 0, 140);

	mu_test(pilot_menu(world).rows.empty());
	_press(world, &Events::autopilot_menu);
	mu_test(pilot_menu(world).rows.size() == 5);
	mu_test(pilot_menu(world).rows[0] == "1 CIRCLE");
	_press(world, &Events::autopilot_menu);
	mu_test(pilot_menu(world).rows.empty());

	const PilotTask tasks[] {PilotTask::CIRCLE, PilotTask::STRAIGHT, PilotTask::LAND, PilotTask::HEADING, PilotTask::NONE};
	for (int i = 0; i < 5; i++) {
		_press(world, &Events::autopilot_menu);
		_press_digit(world, 9); // no such row
		mu_test(!pilot_menu(world).rows.empty());
		_press_digit(world, i + 1);
		mu_test(plane.pilot.order.task == tasks[i]);
		mu_test(pilot_menu(world).rows.empty());
	}

	world.airports.runways.clear();
	_press(world, &Events::autopilot_menu);
	_press_digit(world, 3);
	mu_test(plane.pilot.order.task == PilotTask::NONE);
	mu_test(world.instruments.messages.back().text.starts_with("AUTOPILOT: no ILS"));

	// it goes where the bug is, also when that is turned later
	world.scenery.root_fld.magnetic_variation = glm::radians(10.0f);
	world.instruments.heading_bug = 80;
	_press(world, &Events::autopilot_menu);
	_press_digit(world, 4);
	const auto heads_to = [&](float degrees) {
		sim_advance(world, 60);
		return std::abs(angle_between(heading_of(aircraft_angles(plane).front), glm::radians(degrees))) < glm::radians(1.0f);
	};
	mu_test(heads_to(90));
	world.instruments.heading_bug = 20;
	mu_test(heads_to(30));
}

TEST_SUITE_TWICE(test_pilot_menu_radio) {
	World world {};
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {-8000, -1500, 0}, 0, 140);
	const int wingman = airfield_add_plane(world, 0, {-8100, -1500, -300}, 0, 140);
	airfield_add_plane(world, 2, {-8100, -1500, 30000}, 0, 140); // an enemy doesn't listen
	const int second = airfield_add_plane(world, 0, {-7900, -1500, -300}, 0, 140);

	_press(world, &Events::radio_menu);
	mu_test(pilot_menu(world).rows.size() == 2);
	_press_digit(world, 1);
	mu_test(pilot_menu(world).rows.size() == 6);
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

	// a place is free again when its wingman does something else, and nobody gets one that somebody has
	const auto say = [&](int number, int command) {
		_press(world, &Events::radio_menu);
		_press_digit(world, number);
		_press_digit(world, command);
	};
	const auto place_of = [&world](int index) { return world.aircrafts[index].pilot.order.position; };
	const int third = airfield_add_plane(world, 0, {-7700, -1500, -300}, 0, 140);
	mu_test(pilot_menu(world).rows.empty());
	say(1, 4);
	say(2, 4);
	say(3, 4);
	mu_test(place_of(wingman) == pilot_formation_place(0));
	mu_test(place_of(second) == pilot_formation_place(1));
	mu_test(place_of(third) == pilot_formation_place(2));
	say(1, 6);
	say(3, 4);
	mu_test(place_of(third) == pilot_formation_place(2));
	say(1, 3);
	mu_test(place_of(wingman) == pilot_formation_place(0));

	// where there is no runway and no ship of their team they don't stop what they do
	world.airports.runways.clear();
	Runway base;
	world.aircrafts[wingman].brake_coeff = 1;
	mu_test(pilot_find_base(world, world.aircrafts[wingman], false, base) && base.carrier_id != 0);
	world.aircrafts[wingman].brake_coeff = 0.1f;
	mu_test(!pilot_find_base(world, world.aircrafts[wingman], false, base));
	mu_test(!pilot_find_base(world, world.aircrafts[wingman], true, base));
	world.aircrafts[wingman].brake_coeff = 1;
	world.ground_objs[_find_ground_obj(world, "TEST_SHIP")].spawn.iff = 2;
	say(1, 5);
	mu_test(world.aircrafts[wingman].pilot.order.task == PilotTask::COVER);
	mu_test(world.instruments.messages.back().text.find("NO BASE") != mu::Str::npos);
	world.aircrafts[third].should_be_removed = true;
	sim_load(world);

	// who doesn't listen isn't there
	world.aircrafts[wingman].pilot.ignores_radio = world.aircrafts[second].pilot.ignores_radio = true;
	_press(world, &Events::radio_menu);
	mu_test(pilot_menu(world).rows.size() == 1 && pilot_menu(world).rows[0] == "NOBODY");
}
