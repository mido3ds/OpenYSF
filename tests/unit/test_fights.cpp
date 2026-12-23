#include "tests/airfield.h"
#include "tests/weapons.h"

// What play-testing of all missions and game modes found. Each of these made fights unfair, or flew aircraft into the ground.

// A gunner doesn't hold his gun still: bursts that spread around the target, with pauses.
TEST_SUITE(test_fight_gunner_spreads) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "gunship.dat", {0, -3000, 0}, 0, 200);
	weapons_add(world, "fighter.dat", {0, -3000, -150}, 1, 200); // stays behind it
	world.aircrafts[1].damage.strength = 1e6f;
	world.aircrafts[0].turrets[2].weapon.rounds = 0; // no missiles
	int fired = 0, wide = 0, steps_quiet = 0, longest_pause = 0;
	ObjectId last = 0;
	weapons_run(world, 20, [&] {
		steps_quiet++;
		for (const auto& round : world.projectiles) {
			if (round.id > last) {
				last = round.id;
				longest_pause = fired ? std::max(longest_pause, steps_quiet) : 0;
				steps_quiet = 0;
				fired++;
				const auto dir = glm::normalize(round.velocity - world.aircrafts[0].velocity);
				wide += glm::degrees(std::acos(std::min(glm::dot(dir, glm::normalize(world.aircrafts[1].translation - round.position)), 1.0f))) > 0.5f;
			}
		}
	});
	mu_test(fired > 10 && wide > fired / 4);
	mu_test(world.aircrafts[1].damage.taken > 0);
}

// who flies head-on at something with turrets shoots it down, and doesn't slow down in front of them
TEST_SUITE(test_fight_bomber_head_on) {
	World world {};
	weapons_world_init(world);
	auto& bomber = weapons_add(world, "bomber.dat", {0, -3000, 5000}, 1, 100, 180);
	aircraft_unload_weapons(bomber);
	pilot_command(bomber, {.task = PilotTask::HEADING, .altitude = 3000, .speed = 100, .heading = glm::radians(180.0f)});
	auto& fighter = weapons_add(world, "fighter.dat", {-500, -3000, 0}, 0, 200);
	aircraft_unload_weapons(fighter);
	fighter.weapons.gun_rounds = 1000;
	pilot_command(fighter, {.task = PilotTask::DOGFIGHT});
	const auto& target = world.aircrafts[0];
	const auto& self = world.aircrafts[1];
	while (!target.damage.destroyed && target.translation.z > self.translation.z) {
		sim_advance(world, 0.25);
		mu_test(glm::length(self.velocity) > 180);
	}
	mu_test(target.damage.destroyed && !self.damage.destroyed);
}

// Missiles at a ship from below what its launchers can point at, as many as it takes, and away before its guns reach it.
TEST_SUITE(test_fight_ship) {
	World world {};
	weapons_world_init(world);
	weapons_add_ground(world, "ship.dat", {0, 0, 15000}, 1).can_be_target = true;
	auto& fighter = weapons_add(world, "fighter.dat", {0, -1000, 0}, 0, 200);
	aircraft_unload_weapons(fighter);
	const auto& ship = world.ground_objs[0];
	const float by_one = weapon_spec(WeaponKind::AGM65).damage;
	world.ground_objs[0].damage.strength = 1.5f * by_one;
	mu_test(aircraft_load_weapon(world.aircrafts[0], "AGM65", 2) == 2);
	pilot_command(world.aircrafts[0], {.task = PilotTask::GROUND_ATTACK});
	float nearest = INFINITY, highest = 0;
	int flying = 0;
	for (int i = 0; i < 120 * 4 && !ship.damage.destroyed; i++) {
		sim_advance(world, 0.25);
		const auto way = world.aircrafts[0].translation - ship.translation;
		const float distance = glm::length(way);
		nearest = std::min(nearest, distance);
		highest = distance < 4500 ? std::max(highest, glm::degrees(std::asin(-way.y / distance))) : highest;
		flying = std::max(flying, weapons_projectiles(world, WeaponKind::AGM65));
	}
	mu_test(ship.damage.destroyed && flying == 2);
	mu_test(nearest > 1200);
	mu_test(highest < 6);
}

TEST_SUITE(test_fight_two_targets) {
	World world {};
	weapons_world_init(world);
	weapons_add_ground(world, "ship.dat", {0, 0, 9000}, 1).can_be_target = true;
	weapons_add_ground(world, "ship.dat", {1500, 0, 9000}, 1).can_be_target = true;
	for (const float x : {0, 60}) {
		pilot_command(weapons_add(world, "fighter.dat", {x, -1000, 0}, 0, 200), {.task = PilotTask::GROUND_ATTACK});
	}
	sim_advance(world, 5);
	mu_test(world.aircrafts[0].pilot.enemy != 0 && world.aircrafts[1].pilot.enemy != 0);
	mu_test(world.aircrafts[0].pilot.enemy != world.aircrafts[1].pilot.enemy);
}

// a new order in a dive, as after a fight
TEST_SUITE(test_fight_dive_ends) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int index = airfield_add_plane(world, 0, {-8000, -1200, 0}, 0, 170);
	auto& self = world.aircrafts[index];
	self.orientation = glm::quat_cast(glm::mat3(transformation_matrix({}, {0, glm::radians(-50.0f), 0})));
	self.velocity = 170.0f * aircraft_angles(self).front;
	mu_test(self.velocity.y > 100); // down
	pilot_command(self, {.task = PilotTask::HEADING, .altitude = 1000, .speed = 150, .heading = 0});
	float lowest = INFINITY;
	for (int i = 0; i < 40; i++) {
		sim_advance(world, 0.5);
		lowest = std::min(lowest, -world.aircrafts[index].translation.y);
	}
	mu_test(!world.aircrafts[index].damage.destroyed && lowest > 50);
}

// Faster than its thrust can keep it isn't a reason to go down, only slow is one.
TEST_SUITE(test_fight_fast_and_level) {
	const FlightState fast { .airspeed = 400, .altitude = 100, .ground_speed = 400, .stall_speed = 45, .excess = -0.2f };
	mu_test(pilot_climb_to(fast, 1000, 390) >= 0);
	mu_test(pilot_climb_to(fast, 1000, 250) > 5);
	auto slow = fast;
	slow.airspeed = 50;
	mu_test(pilot_climb_to(slow, 1000, 390) < 0);
}

// The leader is low and goes down slowly. Who covers him looks at the ground before it's too late to climb.
TEST_SUITE(test_fight_wingman_and_ground) {
	World world {};
	airfield_world_init(world);
	world.settings.handle_collision = false; // the leader is a ghost
	airfield_put_in_air(world.aircrafts[0], {-8000, -200, 0}, 0, 150);
	const int wingman = airfield_add_plane(world, 0, {-8050, -210, -50}, 0, 150);
	pilot_command(world.aircrafts[wingman], {.task = PilotTask::FORMATION, .target = world.aircrafts[0].id, .position = pilot_formation_place(0)});
	float lowest = INFINITY;
	for (int i = 0; i < 50 * 60; i++) {
		auto& leader = world.aircrafts[0];
		const float height = 200 - 6 * i * (float) SIM_DT; // into the ground after 33 s
		airfield_put_in_air(leader, {-8000, -std::max(height, 3.0f), 150 * i * (float) SIM_DT}, 0, 150);
		leader.velocity.y = 6;
		leader.acceleration = {};
		leader.damage = Damage { .strength = 1e9f };
		sim_advance(world, SIM_DT);
		lowest = std::min(lowest, -world.aircrafts[wingman].translation.y);
	}
	mu_test(!world.aircrafts[wingman].damage.destroyed && lowest > 10);
}

// The formations of the missions have few metres between the wings. All find their place while the leader circles, and
// nobody touches anybody.
TEST_SUITE(test_fight_formation_in_turn) {
	World world {};
	airfield_world_init(world);
	airfield_put_in_air(world.aircrafts[0], {-8000, -1500, -9000}, 0, 150);
	const glm::vec3 places[] = {{-10, 2, -10}, {10, 2, -10}, {0, 4, -20}};
	const glm::vec3 begins[] = {{-8300, -1400, -9500}, {-7000, -1300, -12000}, {-12000, -1200, -13000}}; // some are far away
	for (int i = 0; i < 3; i++) {
		const int index = airfield_add_plane(world, 0, begins[i], 90, 150);
		pilot_command(world.aircrafts[index], {.task = PilotTask::FORMATION, .target = world.aircrafts[0].id, .position = places[i]});
	}
	pilot_command(world.aircrafts[0], {.task = PilotTask::CIRCLE, .altitude = 1500, .speed = 150});
	sim_advance(world, 240);
	const auto& leader = world.aircrafts[0];
	mu_test(std::abs((leader.orientation * glm::vec3{1, 0, 0}).y) > 0.1f);
	for (int i = 0; i < 3; i++) {
		const auto& self = world.aircrafts[i + 1];
		const auto off = leader.translation + pilot_formation_offset(leader, places[i]) - self.translation;
		mu_test(glm::length(off) < 8);
		mu_test(self.damage.taken == 0);
	}
	// lower on the side of the lower wing
	const auto left = pilot_formation_offset(leader, {-10, 0, 0}), right = pilot_formation_offset(leader, {10, 0, 0});
	const bool turns_right = (leader.orientation * glm::vec3{1, 0, 0}).y > 0;
	mu_test(turns_right ? right.y > 1 && left.y < -1 : left.y > 1 && right.y < -1);
}

// beside each other after a take off, and their ways cross
TEST_SUITE(test_fight_ways_cross) {
	World world {};
	airfield_world_init(world);
	world.aircrafts[0].translation = {0, -1, 100'000};
	const int a = airfield_add_plane(world, 0, {-8000, -300, 0}, 0, 90);
	const int b = airfield_add_plane(world, 0, {-7980, -300, 0}, 0, 90);
	pilot_command(world.aircrafts[a], {.task = PilotTask::GO_TO, .position = {8000, -600, 3000}, .altitude = 600});
	pilot_command(world.aircrafts[b], {.task = PilotTask::GO_TO, .position = {-24000, -600, 3000}, .altitude = 600});
	float nearest = INFINITY;
	for (int i = 0; i < 40 * 4; i++) {
		sim_advance(world, 0.25);
		nearest = std::min(nearest, glm::distance(world.aircrafts[a].translation, world.aircrafts[b].translation));
	}
	mu_test(nearest > 15 && world.aircrafts[a].damage.taken == 0);
}

TEST_SUITE(test_fight_friends_do_not_count) {
	World world {};
	weapons_world_init(world);
	for (int iff = 0; iff < 2; iff++) {
		weapons_add(world, "fighter.dat", {500 * iff, -3000, 1000}, iff);
		weapons_add_ground(world, "aaa.dat", {500 * iff, 0, 1000}, iff);
	}
	weapons_add(world, "fighter.dat", {0, -5000, 0}, 0);
	const auto id = world.aircrafts[2].id;
	const auto& kills = world.aircrafts[2].weapons.kills;
	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, {}, id);
	ground_obj_damage(world, 0, 1000, DamageCause::WEAPON, {}, id);
	mu_test(world.aircrafts[0].damage.destroyed && world.ground_objs[0].damage.destroyed);
	mu_test(kills.aircraft == 0 && kills.ground_objs == 0);
	aircraft_damage(world, 1, 1000, DamageCause::WEAPON, {}, id);
	ground_obj_damage(world, 1, 1000, DamageCause::WEAPON, {}, id);
	mu_test(kills.aircraft == 1 && kills.ground_objs == 1);
}

// "F" is the key of the player, but the autopilot that fights for him has to press it
TEST_SUITE(test_fight_autopilot_dispenses_flares) {
	for (const bool fights : {false, true}) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, "fighter.dat", {0, -3000, 0}, 0);
		weapons_add(world, "fighter.dat", {0, -3000, -2500}, 1);
		world.camera.aircraft = &world.aircrafts[0];
		pilot_command(world.aircrafts[0], {.task = fights ? PilotTask::DOGFIGHT : PilotTask::CIRCLE});
		const int before = weapons_count(world.aircrafts[0], WeaponKind::FLR);
		mu_test(before > 0);
		world.aircrafts[1].weapons.locked_target = world.aircrafts[0].id;
		mu_test(aircraft_fire_weapon(world, 1, WeaponKind::AIM9X));
		sim_advance(world, 3);
		mu_test((weapons_count(world.aircrafts[0], WeaponKind::FLR) < before) == fights);
	}
}
