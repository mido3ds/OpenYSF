#include "tests/weapons.h"

#include <utility>

using enum WeaponKind;

static bool _fired(const World& world, WeaponEventKind kind, WeaponKind weapon) {
	for (const auto& event : world.weapon_events) {
		if (event.kind == kind && event.weapon == weapon) {
			return true;
		}
	}
	return false;
}

///////////////////////////// select and lock on /////////////////////////////

TEST_SUITE(test_weapons_select) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -1000, 0});
	const WeaponKind order[] = {AIM9, AIM9X, RKT, FLR, FUEL, GUN, AIM9};
	for (const auto kind : order) {
		aircraft_select_next_weapon(self);
		mu_test(self.weapons.selected == kind);
	}
	mu_test(!aircraft_select_weapon(self, AGM65) && self.weapons.selected == AIM9);
	mu_test(!aircraft_select_weapon(self, NONE));
	mu_test(aircraft_select_weapon(self, FLR));
	mu_test(weapon_kind_find("AIM9X") == AIM9X && weapon_kind_find("aim9") == NONE && weapon_kind_find("") == NONE);
}

TEST_SUITE(test_weapons_lock_on) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0}, 0, 0);
	weapons_add(world, "fighter.dat", {0, -3000, 3000}, 0, 0);   // a friend
	weapons_add(world, "fighter.dat", {300, -3000, 3000}, 1, 0);
	weapons_add(world, "fighter.dat", {-900, -3000, 2000}, 1, 0);
	weapons_add(world, "fighter.dat", {0, -3000, -1000}, 1, 0);  // behind
	auto& self = world.aircrafts[0];
	const auto locked = [&] {
		sys::weapons_update(world);
		return world_find_aircraft(world, self.weapons.locked_target);
	};

	aircraft_select_weapon(self, AIM9);
	mu_test(locked() == 2); // the nearest to the nose
	mu_test(aircraft_is_locked_on(world, world.aircrafts[2]));
	mu_test(!aircraft_is_locked_on(world, world.aircrafts[3]));
	self.weapons.wanted_target = world.aircrafts[3].id;
	mu_test(locked() == 3);
	self.weapons.wanted_target = world.aircrafts[4].id;
	mu_test(locked() == -1);
	self.weapons.wanted_target = world.aircrafts[1].id;
	mu_test(locked() == -1);
	self.weapons.wanted_target = 0;
	aircraft_damage(world, 2, 100, DamageCause::WEAPON, {});
	mu_test(locked() == 3);

	// out of range, and what is hard to see has to be nearer
	auto& target = world.aircrafts[3];
	target.translation = {0, -3000, 5100};
	mu_test(locked() == -1);
	target.translation.z = 4900;
	mu_test(locked() == 3);
	aircraft_unload_weapons(target);
	target.weapons.radar_cross_section = 0.5f;
	mu_test(locked() == -1);
	target.translation.z = 2400;
	mu_test(locked() == 3);
	target.weapons.radar_cross_section = 0;
	mu_test(locked() == -1);

	// AGM only see ground objects that are targets
	auto& bomber = weapons_add(world, "bomber.dat", {0, -1000, 0}, 0, 0);
	aircraft_select_weapon(bomber, AGM65);
	weapons_add_ground(world, "aaa.dat", {0, -1000, 9000}, 0);
	weapons_add_ground(world, "ship.dat", {0, -1000, 9000}, 1);
	sys::weapons_update(world);
	mu_test(bomber.weapons.locked_target == 0);
	weapons_add_ground(world, "aaa.dat", {500, -1000, 9000}, 1);
	sys::weapons_update(world);
	mu_test(bomber.weapons.locked_target == world.ground_objs[2].id);
	aircraft_select_weapon(bomber, AIM9);
	mu_test(bomber.weapons.locked_target == 0);
}

TEST_SUITE(test_weapons_radar) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "bomber.dat", {0, -400, 20000});
	const glm::vec3 near {0, 0, 15000}, far {0, 0, 0};
	mu_test(aircraft_on_radar(world, near, self));
	mu_test(!aircraft_on_radar(world, far, self)); // it's one of these that is hard to see
	self.weapons.radar_cross_section = 1;
	mu_test(aircraft_on_radar(world, far, self));
	self.translation.y = -200;
	mu_test(aircraft_on_radar(world, near, self));
	mu_test(!aircraft_on_radar(world, far, self));
}

///////////////////////////// guns /////////////////////////////

TEST_SUITE(test_weapons_gun_rate) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -3000, 0});
	int events = 0;
	weapons_run(world, 2, [&] {
		self.weapons.trigger = true;
		events += world.weapon_events.size();
	});
	// one shot each 0.04 s, of two guns
	mu_test(std::abs(1001 - self.weapons.gun_rounds - 100) <= 2);
	mu_test(std::abs(events - 100) <= 4);
	mu_test(weapons_count(self, GUN) == self.weapons.gun_rounds);

	// the trigger isn't held anymore, and rounds are gone after 3 km
	const int rounds = self.weapons.gun_rounds;
	weapons_run(world, 1);
	mu_test(!world.projectiles.empty());
	weapons_run(world, 1);
	mu_test(self.weapons.gun_rounds == rounds);
	mu_test(world.projectiles.empty());

	// the last one
	self.weapons.gun_rounds = 1;
	weapons_run(world, 1, [&] { self.weapons.trigger_gun = true; });
	mu_test(self.weapons.gun_rounds == 0);
	mu_test(!aircraft_fire_weapon(world, 0, GUN));
	mu_test(!aircraft_select_weapon(self, GUN));
}

TEST_SUITE(test_weapons_gun_kills) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0});
	weapons_add(world, "fighter.dat", {0.5f, -3000, 500}, 1);
	const auto& target = world.aircrafts[1];
	// 2 points for each round, of 10
	int hits = 0;
	weapons_run(world, 1, [&] {
		if (!target.damage.destroyed) {
			aircraft_fire_weapon(world, 0, GUN);
		}
		for (const auto& event : world.weapon_events) {
			hits += event.kind == WeaponEventKind::EXPLODED && event.hit == WeaponHit::AIRCRAFT;
		}
		for (const auto& event : world.damage_events) {
			mu_test(event.attacker == world.aircrafts[0].id);
			mu_test(event.is_aircraft && event.index == 1 && event.cause == DamageCause::WEAPON && event.damage == 2);
		}
	});
	mu_test(target.damage.destroyed);
	mu_test(target.damage.cause == DamageCause::WEAPON);
	mu_test(hits == 5);
	mu_test(world.aircrafts[0].weapons.kills.aircraft == 1 && world.aircrafts[0].weapons.kills.ground_objs == 0);
	mu_test(world.aircrafts[0].damage.taken == 0);
	mu_test(!aircraft_fire_weapon(world, 1, GUN)); // the dead don't shoot

	// whoever begins again keeps the kills, but is another one
	const auto id = world.aircrafts[0].id;
	aircraft_respawn(world, 0);
	mu_test(world.aircrafts[0].weapons.kills.aircraft == 1);
	mu_test(world.aircrafts[0].id != id && world_find_aircraft(world, id) == -1);
}

// "GUN has no effect against a huge target", MINIDAMG
TEST_SUITE(test_weapons_gun_on_ground_objects) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -1, 0}, 0, 0);
	auto& ship = weapons_add_ground(world, "ship.dat", {0.5f, 0, 100}, 1);
	self.weapons.gun_power = 1;
	weapons_run(world, 0.5f, [&] { self.weapons.trigger = true; });
	mu_test(ship.damage.taken == 0);
	self.weapons.gun_power = 5; // as A-10A
	weapons_run(world, 0.5f, [&] { self.weapons.trigger = true; });
	mu_test(ship.damage.destroyed);
	mu_test(self.weapons.kills.ground_objs == 1);
}

TEST_SUITE(test_weapons_gun_hits_ground) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	sim_advance(world, SIM_DT);
	world.aircrafts.clear();
	world.ground_objs.clear();
	world.camera.aircraft = nullptr;

	// from above on the plateau, that is 80 m high
	auto& self = weapons_add(world, "fighter.dat", {1500, -500, 0}, 0, 0);
	const auto plateau = scenery_surface_at(world.scenery, 1500, 500);
	mu_test(world.scenery.ground.top <= plateau.y);
	mu_test(plateau.y == -80);
	self.orientation = glm::quat_cast(transformation_matrix({}, {0, -std::atan2(420.0f, 500.0f), 0}));
	aircraft_fire_weapon(world, 0, GUN);
	WeaponEvent last {};
	weapons_run(world, 1, [&] {
		for (const auto& event : world.weapon_events) {
			last = event;
		}
	});
	mu_test(last.kind == WeaponEventKind::EXPLODED && last.hit == WeaponHit::GROUND);
	mu_test(std::abs(last.position.y - -80) < 1);
	mu_test(std::abs(last.position.z - 500) < 5);
	mu_test(world.projectiles.empty());
}

TEST_SUITE(test_weapons_gun_lead) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0}, 0, 150);
	weapons_add(world, "fighter.dat", {-300, -3100, 800}, 1, 250, 90); // crosses to the right
	auto& self = world.aircrafts[0];
	auto& target = world.aircrafts[1];
	self.weapons.guns = {{0, 0, 0}};
	weapons_run(world, 1, [&] {
		if (target.damage.destroyed) {
			return;
		}
		glm::vec3 point;
		mu_test(aircraft_gun_lead(world, self, target.id, point));
		const auto way = point - self.translation;
		self.orientation = glm::quat_cast(transformation_matrix({}, {std::atan2(-way.x, way.z), std::asin(-way.y / glm::length(way)), 0}));
		self.velocity = glm::normalize(way) * 150.0f;
		aircraft_fire_weapon(world, 0, GUN);
	});
	mu_test(target.damage.destroyed);

	glm::vec3 point;
	mu_test(!aircraft_gun_lead(world, self, target.id, point)); // gone
	mu_test(!aircraft_gun_lead(world, self, 0, point));

	// what flies away as fast as the round
	mu_test(!intercept_point({0, 0, 0}, 100, {0, 0, 10}, {0, 0, 100}, point));
	mu_test(!intercept_point({0, 0, 0}, 100, {0, 0, 10}, {0, 0, 120}, point));
	mu_test(intercept_point({0, 0, 0}, 100, {0, 0, 10}, {0, 0, -100}, point) && almost_equal(point, {0, 0, 5}));
	mu_test(intercept_point({0, 0, 0}, 100, {30, 0, 0}, {0, 0, 0}, point) && almost_equal(point, {30, 0, 0}));
}

///////////////////////////// missiles /////////////////////////////

// fires at once and flies on for some seconds, true if it's a kill
static bool _duel(World& world, WeaponKind kind, float seconds, std::function<void()> every_step = [] {}) {
	auto& self = world.aircrafts[0];
	const auto& target = world.aircrafts[1];
	mu_test(aircraft_select_weapon(self, kind));
	sys::weapons_update(world);
	mu_test(self.weapons.locked_target == target.id);
	mu_test(aircraft_fire_weapon(world, 0, kind));
	mu_test(world.projectiles.back().target == target.id);
	mu_test(aircraft_missile_incoming(world, target) == (int) world.projectiles.size() - 1);
	weapons_run(world, seconds, every_step);
	return target.damage.destroyed;
}

TEST_SUITE(test_weapons_missiles_hit) {
	for (const auto kind : {AIM9, AIM9X, AIM120}) {
		for (const float heading : {0, 90, 180, 200}) {
			World world {};
			weapons_world_init(world);
			weapons_add(world, "fighter.dat", {0, -3000, 0}, 0);
			weapons_add(world, "fighter.dat", {100, -3300, 2500}, 1, 250, heading);
			aircraft_unload_weapons(world.aircrafts[0]);
			aircraft_load_weapon(world.aircrafts[0], weapon_spec(kind).name, 1);
			const float mass = aircraft_mass_total(world.aircrafts[0]);
			mu_test(_duel(world, kind, 6));
			mu_test(aircraft_mass_total(world.aircrafts[0]) <= mass - weapon_spec(kind).mass);
			mu_test(world.aircrafts[0].weapons.kills.aircraft == 1);
			mu_test(world.aircrafts[0].damage.taken == 0);
			mu_test(world.projectiles.empty());
		}
	}
}

TEST_SUITE(test_weapons_missile_without_lock) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0}, 0);
	weapons_add(world, "fighter.dat", {200, -3000, 1500}, 0, 200); // a friend
	auto& self = world.aircrafts[0];
	aircraft_select_weapon(self, AIM9);
	weapons_run(world, 0.1f, [&] { self.weapons.trigger = true; });
	mu_test(weapons_projectiles(world, AIM9) == 1); // holding the trigger only fires one
	mu_test(weapons_count(self, AIM9) == 1);
	mu_test(world.projectiles[0].target == 0);
	weapons_run(world, 2);
	mu_test(std::abs(world.projectiles[0].position.x) < 5); // straight on
	mu_test(glm::length(world.projectiles[0].velocity) > 700);
	weapons_run(world, 5);
	mu_test(world.projectiles.empty()); // out of range
	mu_test(world.aircrafts[1].damage.taken == 0);
}

// "Once the missile loses its target, it will never re-acquire it. A-AAM does as long as the aircraft keeps the lock."
TEST_SUITE(test_weapons_missile_loses_target) {
	for (const auto kind : {AIM9, AIM9X}) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, "fighter.dat", {0, -3000, 0}, 0, 100);
		weapons_add(world, "fighter.dat", {0, -3000, 3000}, 1, 100);
		auto& target = world.aircrafts[1];
		int step = 0;
		bool lost = false;
		const bool killed = _duel(world, kind, 8, [&] {
			step++;
			if (step == 150) { // out of its sight for a moment, but not out of the sight of the fighter
				target.translation.x += 1300;
			} else if (step == 180) {
				target.translation.x -= 1200; // not back in the way of one that flies straight on
			}
			lost = lost || (step > 150 && !world.projectiles.empty() && world.projectiles[0].target == 0);
		});
		mu_test(lost == (kind == AIM9));
		mu_test(killed == (kind == AIM9X));
	}
}

// The ridge of the airfield is 600 m high at x=16000.
TEST_SUITE(test_weapons_see_no_target_behind_a_hill) {
	World world {};
	weapons_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("pilots/airfield.fld");
	world.scenery.should_be_loaded = true;
	sim_load(world);
	world.aircrafts.clear();
	world.ground_objs.clear();
	const auto above = [&world](float x, float height) { return glm::vec3{x, scenery_surface_at(world.scenery, x, 0).y - height, 0}; };
	mu_test(above(16000, 0).y < -590);

	mu_test(scenery_hides(world.scenery, above(14500, 50), above(17500, 50)) && scenery_hides(world.scenery, above(17500, 50), above(14500, 50)));
	mu_test(!scenery_hides(world.scenery, above(14500, 50), above(17500, 600)));
	mu_test(!scenery_hides(world.scenery, above(14500, 0), above(15800, 100))); // up the slope
	mu_test(!scenery_hides(world.scenery, {0, 0, 0}, {11000, 0, 0}));         // on flat land
	mu_test(!scenery_hides(world.scenery, {0, -10, 0}, {0, -10, 0}));
	mu_test(!scenery_hides(world.scenery, {0, 0, 0}, {1e12f, 0, NAN}) && !scenery_hides(world.scenery, {0, 0, 0}, {1e12f, 0, 0})); // and ends

	weapons_add(world, "fighter.dat", above(14500, 50), 0, 100, 90);
	weapons_add(world, "fighter.dat", above(17500, 50), 1, 100, 90);
	weapons_add(world, "fighter.dat", above(17500, 600), 2, 100, 90);
	aircraft_select_weapon(world.aircrafts[0], AIM9);
	const auto locked = [&] {
		sys::weapons_update(world);
		return world_find_aircraft(world, world.aircrafts[0].weapons.locked_target);
	};
	mu_test(locked() == 2); // although the other one is nearer to the nose
	const auto above_ridge = world.aircrafts[2].translation;
	world.aircrafts[2].translation = above(17500, 80);
	mu_test(locked() == -1);

	// it's lost when the target dives behind the ridge
	world.aircrafts[2].translation = above_ridge;
	mu_test(locked() == 2 && aircraft_fire_weapon(world, 0, AIM9));
	weapons_run(world, 0.5f);
	mu_test(world.projectiles[0].target == world.aircrafts[2].id);
	world.aircrafts[2].translation.y = above(17500, 80).y;
	weapons_run(world, 0.1f);
	mu_test(world.projectiles[0].target == 0);

	// and gunners don't shoot at the mountain
	world.aircrafts.pop_back();
	world.aircrafts.pop_back();
	weapons_add(world, "fighter.dat", above(16700, 60), 1, 0);
	auto& aaa = weapons_add_ground(world, "aaa.dat", above(15000, 0));
	const float range = aaa.turrets[0].weapon.range;
	mu_test(glm::distance(aaa.translation, world.aircrafts[1].translation) < range);
	const auto is_aiming = [&] {
		weapons_run(world, 1.1f); // they look once a second
		return aaa.turrets[0].weapon.target == world.aircrafts[1].id;
	};
	aaa.spawn.iff = 0;
	mu_test(!is_aiming());
	world.aircrafts[1].translation = above(16700, 600);
	mu_test(is_aiming());
}

// 90 degrees each second at 1000 m/s is a circle of 650 m
TEST_SUITE(test_weapons_missile_turn_limit) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0}, 0, 100);
	weapons_add(world, "fighter.dat", {0, -3000, 4000}, 1, 100);
	auto& target = world.aircrafts[1];
	glm::vec3 before {0, 0, 1};
	float turned_most = 0;
	_duel(world, AIM9, 7, [&] {
		target.translation.x += 5; // much faster than it can follow at the end
		if (!world.projectiles.empty()) {
			const auto dir = glm::normalize(world.projectiles[0].velocity);
			turned_most = std::max(turned_most, std::acos(std::min(glm::dot(dir, before), 1.0f)));
			before = dir;
		}
	});
	mu_test(turned_most > 0.005f);
	mu_test(glm::degrees(turned_most) < 90 * SIM_DT + 0.05f);
}

TEST_SUITE(test_weapons_flares) {
	// `flares_after`: seconds from the launch
	const auto survives = [](float flares_after, bool turns_away, float* killed_after = nullptr) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, "fighter.dat", {0, -3000, 0}, 0, 200);
		weapons_add(world, "fighter.dat", {0, -3000, 2500}, 1, 200, turns_away ? 60 : 0);
		int step = 0;
		const bool killed = _duel(world, AIM9, 8, [&] {
			step++;
			if (std::abs(step * SIM_DT - flares_after) < SIM_DT / 2) {
				mu_test(aircraft_fire_weapon(world, 1, FLR));
				mu_test(weapons_count(world.aircrafts[1], FLR) == 2);
			}
			if (killed_after && *killed_after == 0 && world.aircrafts[1].damage.destroyed) {
				*killed_after = step * SIM_DT;
			}
		});
		mu_test(world.projectiles.empty());
		return !killed;
	};
	float killed_after = 0;
	mu_test(!survives(100, true, &killed_after));
	mu_test(killed_after > 2 && killed_after < 5);
	mu_test(survives(killed_after - 1.2f, true)); // "1 to 1.5 seconds before it hits"
	mu_test(!survives(killed_after - 0.05f, true)); // too late
}

TEST_SUITE(test_weapons_target_goes_away) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0}, 0);
	weapons_add(world, "fighter.dat", {500, -3000, 0}, 0);
	weapons_add(world, "fighter.dat", {0, -3000, 3000}, 1);
	auto& self = world.aircrafts[0];
	aircraft_select_weapon(self, AIM9X);
	sys::weapons_update(world);
	aircraft_fire_weapon(world, 0, AIM9X);
	weapons_run(world, 0.5f);
	mu_test(world.projectiles[0].target == world.aircrafts[2].id);

	// others move down in the list, the missile must not take one of them for its target
	world.aircrafts[1].should_be_removed = true;
	weapons_run(world, 0.1f);
	mu_test(world.projectiles[0].target == world.aircrafts[1].id);
	world.aircrafts[1].should_be_removed = true;
	weapons_run(world, 0.1f);
	mu_test(world.aircrafts.size() == 1);
	mu_test(world.projectiles[0].target == 0);

	// and who fired it
	weapons_add(world, "fighter.dat", {0, -3000, 5000}, 1);
	world.aircrafts[0].should_be_removed = true;
	weapons_run(world, 7);
	mu_test(world.projectiles.empty());

	aircraft_fire_weapon(world, 0, AIM9);
	mu_test(!world.projectiles.empty());
	world.scenery.should_be_loaded = true;
	sim_load(world);
	mu_test(world.projectiles.empty());
}

///////////////////////////// ground attack /////////////////////////////

TEST_SUITE(test_weapons_agm) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "bomber.dat", {0, -800, 0});
	weapons_add_ground(world, "aaa.dat", {200, 0, 3500}, 1);
	weapons_add_ground(world, "aaa.dat", {230, 0, 3500}, 1);
	aircraft_select_weapon(self, AGM65);
	weapons_run(world, 0.1f, [&] { self.weapons.trigger = true; });
	mu_test(world.projectiles.size() == 1 && world.projectiles[0].target == world.ground_objs[0].id);
	weapons_run(world, 14);
	mu_test(world.projectiles.empty());
	mu_test(world.ground_objs[0].damage.destroyed);
	mu_test(world.ground_objs[1].damage.taken == 0); // only what it hits
	mu_test(self.weapons.kills.ground_objs == 1);
}

TEST_SUITE(test_weapons_rockets) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -1.2f, 0}, 0, 0);
	aircraft_unload_weapons(self);
	aircraft_load_weapon(self, "RKT", 19);
	self.weapons.hardpoints[4].pos = {0, 0, 0};
	auto& target = weapons_add_ground(world, "ship.dat", {0.3f, 0, 1500}, 1);
	aircraft_select_weapon(self, RKT);
	weapons_run(world, 0.5f, [&] { self.weapons.trigger = true; });
	mu_test(weapons_projectiles(world, RKT) == 3); // one each 0.2 s
	mu_test(weapons_count(self, RKT) == 16);
	mu_test(self.weapons.hardpoints[4].kind == RKT); // the pod stays
	weapons_run(world, 4);
	mu_test(target.damage.destroyed); // 10 points each, of 20
	mu_test(glm::length(world.projectiles.empty() ? glm::vec3{} : world.projectiles[0].velocity) <= 801);
}

// where the bomb lands, seen from where the aircraft is then
static float _drop(WeaponKind kind, float altitude, float& error, float& own_damage) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -altitude, 0}, 0, 200);
	aircraft_unload_weapons(self);
	mu_test(aircraft_load_weapon(self, weapon_spec(kind).name, 1) == 1);
	aircraft_select_weapon(self, kind);
	self.weapons.hardpoints[4].pos = self.weapons.hardpoints[5].pos = {0, 0, 0};
	glm::vec3 predicted;
	mu_test(aircraft_bomb_impact(world, self, kind, predicted));
	mu_test(aircraft_fire_weapon(world, 0, kind));
	glm::vec3 hit {};
	float ahead = 0;
	weapons_run(world, 40, [&] {
		for (const auto& event : world.weapon_events) {
			if (event.kind == WeaponEventKind::EXPLODED && hit == glm::vec3{}) {
				hit = event.position;
				ahead = hit.z - self.translation.z;
			}
		}
	});
	mu_test(hit.z > 100);
	error = glm::distance(hit, predicted);
	own_damage = self.damage.taken;
	return ahead;
}

TEST_SUITE(test_weapons_bombs_fall) {
	float error, own_damage;
	const float free_fall = _drop(B500, 1500, error, own_damage);
	mu_test(error < 3);
	mu_test(own_damage == 0);
	mu_test(free_fall < 0 && free_fall > -400); // drag, a bit
	mu_test(_drop(B500HD, 1500, error, own_damage) < -1500); // "will land behind the airplane"
	mu_test(error < 3);

	// "if you drop it from low altitude, your airplane may be blown away by the explosion"
	_drop(B500, 40, error, own_damage);
	mu_test(own_damage > 10);
	_drop(B500HD, 40, error, own_damage);
	mu_test(own_damage == 0);
}

// the bomb sight knows that the wind gets weaker on the way down
TEST_SUITE_REALISTIC(test_weapons_bomb_sight_in_wind) {
	const auto drop = [](float altitude, float time) {
		World world {};
		weapons_world_init(world);
		world.sim.time = time;
		auto& self = weapons_add(world, "fighter.dat", {0, -altitude, 0}, 0, 200);
		aircraft_unload_weapons(self);
		mu_test(aircraft_load_weapon(self, weapon_spec(B500HD).name, 1) == 1);
		aircraft_select_weapon(self, B500HD);
		self.weapons.hardpoints[4].pos = self.weapons.hardpoints[5].pos = {0, 0, 0};
		glm::vec3 calm, predicted, hit {};
		mu_test(aircraft_bomb_impact(world, self, B500HD, calm));
		mu_test(std::abs(calm.x) < 0.1f);
		world.wind = {10, 0, 0};
		mu_test(aircraft_bomb_impact(world, self, B500HD, predicted));
		mu_test(aircraft_fire_weapon(world, 0, B500HD));
		weapons_run(world, 60, [&] {
			for (const auto& event : world.weapon_events) {
				hit = event.kind == WeaponEventKind::EXPLODED ? event.position : hit;
			}
		});
		return std::pair {hit, predicted};
	};
	for (const float altitude : {300, 3000}) {
		constexpr int COUNT = 20;
		glm::vec3 error {}; // nobody can predict gusts, but there is one in each direction
		float aside = 0;
		for (int i = 0; i < COUNT; i++) {
			const auto [hit, predicted] = drop(altitude, 1000.7f * i);
			error += (hit - predicted) / (float) COUNT;
			aside = predicted.x;
		}
		fmt::print(stderr, "from {} m the wind blows it {:.1f} m aside, the sight is {:.2f} {:.2f} m off\n", altitude, aside, error.x, error.z);
		mu_test(glm::length(error) < 0.5f);
		mu_test(altitude > 300 || (aside > 40 && aside < 49)); // 51 with the same wind everywhere
	}
}

TEST_SUITE(test_weapons_bomb_blast) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "bomber.dat", {0, -600, 0}, 0, 0);
	mu_test(self.weapons.selected == B500);
	for (const float x : {0, 60, 100, 200}) {
		weapons_add_ground(world, "ship.dat", {x, 0, 0}, 1);
	}
	mu_test(!aircraft_fire_weapon(world, 0, B500)); // the bay is closed
	self.controls.bomb_bay = {1, 1};
	mu_test(aircraft_fire_weapon(world, 0, B500));
	mu_test(!aircraft_fire_weapon(world, 0, B500)); // one after the other
	sim_advance(world, 15);
	const auto taken = [&](int i) { return world.ground_objs[i].damage.taken; };
	mu_test(taken(0) == 50); // it hits this one
	mu_test(taken(1) > 20 && taken(1) < 32); // 50 - 0.41 for each metre
	mu_test(taken(2) > 5 && taken(2) < 15);
	mu_test(taken(3) == 0);
	mu_test(self.weapons.kills.ground_objs == 2);
}

TEST_SUITE(test_weapons_dropped_tank) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -500, 0}, 0, 0);
	auto& target = weapons_add_ground(world, "ship.dat", {0, 0, 0}, 1);
	const float mass = aircraft_mass_total(self);
	mu_test(aircraft_fire_weapon(world, 0, FUEL));
	mu_test(almost_equal(aircraft_mass_total(self), mass - 1150));
	sim_advance(world, 15);
	mu_test(world.projectiles.empty());
	mu_test(almost_equal(target.damage.taken, 1000 / 80.0f)); // burning fuel
}

///////////////////////////// turrets /////////////////////////////

TEST_SUITE(test_weapons_turret_turns_the_short_way) {
	Turret self {.min = {-RADIANS_MAX / 2, 0}, .max = {RADIANS_MAX / 2, 1}, .command = {3, 0}, .actual = {-3, 0}};
	turret_advance(self, 0.1f);
	mu_test(self.actual.x < -3 || self.actual.x > 3);
	turret_advance(self, 0.1f);
	mu_test(almost_equal(self.actual.x, 3.0f));

	Turret limited {.min = {-3.1f, 0}, .max = {3.1f, 1}, .command = {3, 0}, .actual = {-3, 0}};
	turret_advance(limited, 0.1f);
	mu_test(limited.actual.x > -3); // something is in the way behind it
}

TEST_SUITE(test_weapons_turret_of_pilot) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "gunship.dat", {0, -500, 0}, 0, 0);
	auto& target = weapons_add_ground(world, "aaa.dat", {-200, 0, 700}, 1);
	self.turrets[0].weapon.spread = 0;
	glm::vec2 turned {};
	weapons_run(world, 2, [&] {
		turned = {std::max(turned.x, self.turrets[0].actual.x), std::min(turned.y, self.turrets[0].actual.y)};
		aircraft_turret_aim(world, 0, 0, target.id);
		self.turrets[0].weapon.trigger = false; // the gun of the aircraft is this turret
		self.weapons.trigger = true;
	});
	mu_test(self.weapons.selected == GUN);
	mu_test(weapons_count(self, GUN) < 270);
	mu_test(turned.x > 0.2f && turned.y < -0.5f); // left and down
	mu_test(target.damage.destroyed);
	mu_test(self.weapons.kills.ground_objs == 1);
}

TEST_SUITE(test_weapons_turret_of_gunner) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "gunship.dat", {0, -3000, 0}, 0, 200);
	weapons_add(world, "fighter.dat", {150, -3100, -700}, 1, 230); // from behind
	auto& self = world.aircrafts[0];
	auto& target = world.aircrafts[1];
	bool fired_early = false;
	auto& missiles = self.turrets[2].weapon.rounds;
	const int missiles_loaded = std::exchange(missiles, 0);
	weapons_run(world, 20, [&] { // bursts that spread need some time
		fired_early = fired_early || (world.sim.time < 0.1 && !world.projectiles.empty());
	});
	mu_test(!fired_early); // it has to turn first
	mu_test(target.damage.destroyed);
	mu_test(self.weapons.kills.aircraft == 1);
	mu_test(self.damage.taken == 0);

	// not to the front
	weapons_add(world, "fighter.dat", self.translation + glm::vec3{0, 0, 500}, 1, 200);
	const int rounds = world.aircrafts[0].turrets[1].weapon.rounds;
	weapons_run(world, 3);
	mu_test(world.aircrafts[0].turrets[1].weapon.rounds == rounds);

	// but the launcher on top does
	world.aircrafts[0].turrets[2].weapon.rounds = missiles_loaded;
	int fired = 0;
	weapons_run(world, 4, [&] {
		fired = std::max(fired, weapons_projectiles(world, AIM120));
	});
	mu_test(fired == 1);
	mu_test(world.aircrafts[2].damage.destroyed);
}

TEST_SUITE(test_weapons_aaa) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {-1200, -600, 1000}, 1, 200, 90);
	const auto& target = world.aircrafts[0];
	auto& aaa = weapons_add_ground(world, "aaa.dat", {0, 0, 0});
	aaa.turrets[1].weapon.rounds = 0; // only the gun
	bool turned = false;
	weapons_run(world, 7, [&] {
		meshes_foreach(aaa.model.meshes, [&](const Mesh& mesh) {
			turned = turned || (mesh.name == "Gun" && glm::vec3(mesh.transformation[2]).y < -0.3f && glm::vec3(mesh.transformation[2]).x < -0.3f);
			return true;
		});
	});
	mu_test(turned); // to the left and up
	mu_test(target.damage.destroyed);
	mu_test(aaa.damage.taken == 0); // rounds start in its model
	mu_test(aaa.turrets[0].weapon.rounds < 10000);
	for (const auto& projectile : world.projectiles) {
		mu_test(projectile.shooter == aaa.id);
	}

	// a destroyed one is quiet
	ground_obj_damage(world, 0, 100, DamageCause::WEAPON, {});
	weapons_run(world, 2);
	weapons_add(world, "fighter.dat", {0, -600, 1000}, 1, 0);
	weapons_run(world, 2);
	mu_test(world.projectiles.empty());
}

// Tanks fight each other all the time, and their rounds fly on for kilometres.
TEST_SUITE(test_weapons_gunners_spare_their_team) {
	for (const int iff : {0, 1}) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, "fighter.dat", {0, -600, 1000}, iff, 0);
		const auto id = weapons_add_ground(world, "aaa.dat", {0, 0, -9000}).id;
		world.projectiles.push_back(Projectile {
			.id = object_id_next(), .kind = GUN, .position = {0, -600, 900}, .velocity = {0, 0, 1000}, .shooter = id, .damage = 1, .range_left = 500,
		});
		weapons_run(world, 0.2f);
		mu_test(world.projectiles.empty()); // it hits
		mu_test(world.aircrafts[0].damage.taken == iff);
	}
}

TEST_SUITE(test_weapons_sam) {
	const auto shots = [](mu::StrView file, glm::vec3 position, bool* destroyed = nullptr) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, file, position, 1, 150, 90);
		weapons_add_ground(world, "aaa.dat", {0, 0, 0});
		int fired = 0;
		weapons_run(world, 14, [&] {
			for (const auto& event : world.weapon_events) {
				fired += event.kind == WeaponEventKind::FIRED && event.weapon == AIM120;
			}
		});
		if (destroyed) {
			*destroyed = world.aircrafts[0].damage.destroyed;
		}
		return fired;
	};
	bool destroyed;
	const int fired = shots("fighter.dat", {-1000, -3000, 5000}, &destroyed);
	mu_test(destroyed && fired >= 1 && fired <= 2); // the second goes when it's loaded, the first may still fly then
	mu_test(shots("fighter.dat", {-1000, -3000, 9000}) == 0); // out of range
	mu_test(shots("bomber.dat", {-1000, -3000, 5000}) == 0);  // it's hard to see
	mu_test(shots("fighter.dat", {-1000, -100, 7000}) == 0);  // too low for the launcher
}

///////////////////////////// all of it /////////////////////////////

TEST_SUITE(test_weapons_events_are_seen_once) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0});
	aircraft_fire_weapon(world, 0, AIM9);
	mu_test(_fired(world, WeaponEventKind::FIRED, AIM9));
	sim_advance(world, SIM_DT);
	mu_test(_fired(world, WeaponEventKind::FIRED, AIM9));
	sim_advance(world, SIM_DT);
	mu_test(world.weapon_events.empty());

	// a pause doesn't move them
	const auto position = world.projectiles[0].position;
	world.sim.paused = true;
	sim_advance(world, 1);
	mu_test(world.projectiles[0].position == position);
}

TEST_SUITE(test_weapons_keys) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0});
	weapons_add(world, "bomber.dat", {900, -3000, 0});
	auto& self = world.aircrafts[0];
	auto& events = world.events;
	world.camera.aircraft = &self;

	events.fire_weapon = true;
	sim_advance(world, SIM_DT);
	events.fire_weapon = false;
	sim_advance(world, SIM_DT);
	mu_test(weapons_count(self, GUN) == 999);

	events.select_weapon = true;
	sim_advance(world, 2 * SIM_DT); // once
	mu_test(self.weapons.selected == AIM9);

	events.dispense_flare = true;
	sim_advance(world, SIM_DT);
	mu_test(weapons_count(self, FLR) == 2);

	events.fire_rocket = true;
	sim_advance(world, SIM_DT);
	mu_test(weapons_count(self, RKT) == 37);
	mu_test(self.weapons.selected == AIM9);
	events.fire_aam = true;
	sim_advance(world, SIM_DT);
	mu_test(weapons_count(self, AIM9) == 1);

	events.radar_range_cycle = true;
	sim_advance(world, SIM_DT);
	mu_test(self.weapons.radar_range == 5 * 1852);
	events.radar_range_down = true;
	sim_advance(world, SIM_DT);
	mu_test(self.weapons.radar_range == 0);
	events.radar_range_up = true;
	sim_advance(world, SIM_DT);
	mu_test(self.weapons.radar_range == 5 * 1852);

	// a missile is selected first, to give it time to look
	world.camera.aircraft = &world.aircrafts[1];
	auto& bomber = world.aircrafts[1];
	events.fire_agm = true;
	sim_advance(world, SIM_DT);
	mu_test(bomber.weapons.selected == AGM65 && weapons_count(bomber, AGM65) == 6);
	events.fire_agm = true;
	sim_advance(world, SIM_DT);
	mu_test(weapons_count(bomber, AGM65) == 5);
	bomber.controls.bomb_bay = {1, 1};
	events.drop_bomb = true;
	sim_advance(world, SIM_DT);
	mu_test(weapons_count(bomber, B500) == 4);

	aircraft_select_weapon(bomber, SMOKE);
	events.fire_weapon = true;
	sim_advance(world, SIM_DT);
	mu_test(bomber.weapons.smoke_on);
	events.fire_weapon = false;
	sim_advance(world, SIM_DT);
	mu_test(!bomber.weapons.smoke_on);
	events.smoke = true;
	sim_advance(world, SIM_DT);
	mu_test(bomber.weapons.smoke_on);
}

// else both fire at the first sight of each other, and nobody survives
TEST_SUITE(test_weapons_pilots_do_not_launch_head_on) {
	for (const bool head_on : {true, false}) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, "fighter.dat", {0, -3000, 0});
		weapons_add(world, "fighter.dat", {0, -3000, 3500}, 1, 200, head_on ? 180 : 0);
		pilot_command(world.aircrafts[0], {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[1].id});
		const auto missiles = [&] { return weapons_count(world.aircrafts[0], AIM9) + weapons_count(world.aircrafts[0], AIM9X); };
		const int before = missiles();
		mu_assert(before > 0);
		weapons_run(world, 4);
		mu_test((missiles() < before) == !head_on);
	}
}

// who takes the stick back may lock on whom he wants
TEST_SUITE(test_weapons_pilot_forgets_its_enemy) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0});
	weapons_add(world, "fighter.dat", {0, -3000, -4000}, 1);
	weapons_add(world, "fighter.dat", {0, -3000, 2000}, 1);
	aircraft_select_weapon(world.aircrafts[0], AIM9);
	pilot_command(world.aircrafts[0], {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[1].id});
	weapons_run(world, 0.5f);
	mu_test(world.aircrafts[0].weapons.locked_target == 0); // that one is behind it
	pilot_disengage(world.aircrafts[0]);
	weapons_run(world, 0.1f);
	mu_test(world.aircrafts[0].weapons.locked_target == world.aircrafts[2].id);
}

// the same fight ends in the same way, whatever happened in this process before
TEST_SUITE(test_weapons_deterministic) {
	mu::Vec<glm::vec3> results[2];
	for (auto& result : results) {
		World world {};
		weapons_world_init(world);
		weapons_add(world, "gunship.dat", {0, -3000, 0}, 0);
		weapons_add(world, "fighter.dat", {100, -3000, -900}, 1, 230);
		weapons_add(world, "fighter.dat", {-300, -3000, 2500}, 1, 230);
		weapons_add_ground(world, "aaa.dat", {0, -2000, 500}, 0);
		for (int i = 0; i < 600; i++) {
			world.aircrafts[1].weapons.trigger = true; // gunners do the rest
			sim_advance(world, SIM_DT);
			for (const auto& projectile : world.projectiles) {
				result.push_back(projectile.position);
			}
		}
		for (const auto& aircraft : world.aircrafts) {
			result.push_back(aircraft.translation);
			result.push_back(glm::vec3{aircraft.damage.taken});
		}
	}
	mu_test(results[0].size() > 1000);
	mu_test(results[0] == results[1]);
}

TEST_SUITE(test_weapons_absurd_smoke_oil) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -1000, 0});
	for (const auto& [oil, count] : {std::pair {"1e30kg", 1000000}, {"-1e30kg", 0}, {"2.5kg", 3}}) {
		self.dat.map["SMOKEOIL"] = oil;
		aircraft_load_weapons(self);
		mu_test(self.weapons.counts[(int) WeaponKind::SMOKE] == count); // what doesn't fit in an int is undefined
	}
}
