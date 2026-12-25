#include "tests/weapons.h"

using enum WeaponKind;

static bool _has(const Hardpoint& self, WeaponKind kind, int count) {
	return self.kind == kind && self.count == count;
}

TEST_SUITE(test_loadout_of_hardpoints) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -1000, 0});
	const auto& weapons = self.weapons;
	mu_test(weapons.hardpoints.size() == 7);
	mu_test(weapons.hardpoints[0].pos == glm::vec3(4, 0, 0));
	mu_test(almost_equal(weapons.hardpoints[6].pos, {0, 0.6f, 0})); // files have y up
	mu_test(weapons.limited_by_hardpoints);

	// AIM9X took the first two, and made place for AIM9 that fits nowhere else
	mu_test(_has(weapons.hardpoints[0], AIM9, 1) && _has(weapons.hardpoints[1], AIM9, 1));
	mu_test(_has(weapons.hardpoints[2], AIM9X, 1) && _has(weapons.hardpoints[3], AIM9X, 1));
	// 2 and 36 rockets in two pods
	mu_test(_has(weapons.hardpoints[4], RKT, 19) && _has(weapons.hardpoints[5], RKT, 19));
	// no more than what the tank can hold
	mu_test(_has(weapons.hardpoints[6], FUEL, 1) && weapons.hardpoints[6].fuel == 1000);

	mu_test(weapons_count(self, GUN) == 1001);
	mu_test(weapons_count(self, AIM9) == 2 && weapons_count(self, AIM9X) == 2 && weapons_count(self, AIM120) == 0);
	mu_test(weapons_count(self, RKT) == 38);
	mu_test(weapons_count(self, FLR) == 3);
	mu_test(weapons_count(self, FUEL) == 1000);
	mu_test(weapons_count(self, SMOKE) == 0);
	mu_test(self.mass.load == 100 + 4 * 90 + 38 * 10 + 150 + 1000);
	mu_test(weapons.selected == GUN);

	mu_test(weapons.guns.size() == 2);
	mu_test(weapons.guns[1] == glm::vec3(-0.5f, -0.25f, 4));
	mu_test(weapons.gun_interval == 0.04f && weapons.gun_power == 2);
	mu_test(weapons.flare_dispensers.size() == 2 && weapons.flare_dispensers[1].velocity.x == -5);

	// it's slower with all of that
	mu_test(weapons.drag_area > 0);
	const float loaded = aircraft_calc_drag_coeff(self, 0, 200, air_density_at(0), 1e6f);
	aircraft_unload_weapons(self);
	mu_test(weapons.drag_area == 0 && self.mass.load == 100);
	mu_test(aircraft_calc_drag_coeff(self, 0, 200, air_density_at(0), 1e6f) < loaded);
	mu_test(weapons_count(self, GUN) == 1001); // stays
	mu_test(weapons_count(self, FLR) == 0);
}

TEST_SUITE(test_loadout_by_missions) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "fighter.dat", {0, -1000, 0});

	aircraft_unload_weapons(self);
	mu_test(aircraft_load_weapon(self, "B500", 9) == 5); // two on each side and one in the middle
	mu_test(aircraft_load_weapon(self, "AGM65", 1) == 0); // no place left
	mu_test(aircraft_load_weapon(self, "FUEL", 500) == 0);
	mu_test(aircraft_load_weapon(self, "AIM120", 3) == 2);
	mu_test(aircraft_load_weapon(self, "AIM9X", 3) == 2);
	mu_test(aircraft_load_weapon(self, "IFLR", 20) == 20);
	mu_test(weapons_count(self, B500) == 5 && weapons_count(self, AIM120) == 2 && weapons_count(self, FLR) == 20);
	mu_test(almost_equal(self.mass.load, 100 + 5 * 249.5f + 2 * 150 + 2 * 90));

	// flares that don't fit in pods go into the aircraft
	aircraft_unload_weapons(self);
	mu_test(aircraft_load_weapon(self, "FLR", 100) == 100);
	mu_test(weapons_count(self, FLR) == 100);
	mu_test(self.weapons.flares == 40);

	// MAXNMRKT
	aircraft_unload_weapons(self);
	mu_test(aircraft_load_weapon(self, "RKT", 1000) == 38);

	LogCounter log;
	mu_test(aircraft_load_weapon(self, "LASER", 1) == 0);
	mu_test(aircraft_load_weapon(self, "GUN", 1) == 0);
	mu_test(aircraft_load_weapon(self, "AIM9", -1) == 0);
	mu_test(log.warnings == 2);
}

// older files have less slots than weapons
TEST_SUITE(test_loadout_of_slots) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "bomber.dat", {0, -1000, 0});
	const auto& weapons = self.weapons;
	mu_test(weapons.hardpoints.size() == 5);
	mu_test(weapons_count(self, AIM9) == 2 && weapons_count(self, AGM65) == 6 && weapons_count(self, B500) == 5);
	mu_test(_has(weapons.hardpoints[2], AGM65, 6));
	mu_test(_has(weapons.hardpoints[3], B500, 3) && _has(weapons.hardpoints[4], B500, 2));
	mu_test(weapons_count(self, FLR) == 60); // all that are armed have some
	mu_test(weapons_count(self, SMOKE) == 100);
	mu_test(weapons.selected == B500); // WEAPONCH

	// hidden inside
	mu_test(weapons.drag_area == 0);
	mu_test(self.mass.load == 2 * 90 + 6 * 300 + 5 * 249.5f);
	mu_test(almost_equal(aircraft_radar_cross_section(self), 0.1f));
	self.controls.bomb_bay = {1, 1};
	mu_test(almost_equal(aircraft_radar_cross_section(self), 0.6f));
	self.controls.gear = {1, 1};
	mu_test(almost_equal(aircraft_radar_cross_section(self), 1.1f));

	auto& fighter = weapons_add(world, "fighter.dat", {0, -1000, 0});
	mu_test(aircraft_radar_cross_section(fighter) == 1);
}

TEST_SUITE(test_loadout_of_malformed_files) {
	World world {};
	weapons_world_init(world);
	LogCounter log;
	auto& self = weapons_add(world, "broken.dat", {0, -1000, 0});
	mu_test(log.warnings > 10);
	mu_test(self.weapons.guns.size() == 1);
	mu_test(self.weapons.gun_dir == glm::vec3(0, 0, 1));
	mu_test(self.weapons.gun_interval > 0);
	mu_test(self.weapons.gun_rounds == 1000000);
	mu_test(self.weapons.hardpoints.size() == 1);
	mu_test(self.weapons.hardpoints[0].options.size() == 1);
	mu_test(weapons_count(self, AIM9) == 1);
	mu_test(self.turrets.size() == 1);
	mu_test(self.turrets[0].weapon.rounds == 0);
	mu_test(self.turrets[0].weapon.kind == GUN);

	// and it can fight with that
	weapons_run(world, 1, [&] {
		self.weapons.trigger = true;
		aircraft_turret_aim(world, 0, 0, self.id);
	});
	mu_test(self.weapons.gun_rounds < 1000000);
}

TEST_SUITE(test_loadout_of_turrets) {
	World world {};
	weapons_world_init(world);
	auto& self = weapons_add(world, "gunship.dat", {0, -1000, 0});
	mu_test(self.turrets.size() == 3);
	mu_test(weapons_count(self, GUN) == 300); // of the pilot only
	mu_test(weapons_count(self, FLR) == 60);

	const auto& back = self.turrets[1].weapon;
	mu_test(back.kind == GUN && back.rounds == 5000 && back.power == 3 && back.range == 1500 && back.interval == 0.2f);
	mu_test(back.anti_air && back.anti_ground);
	mu_test(back.pos == glm::vec3(0, -1, -5));
	mu_test(almost_equal(back.angles.x, RADIANS_MAX / 2));

	const auto& launcher = self.turrets[2].weapon;
	mu_test(launcher.kind == AIM120 && launcher.rounds == 2 && launcher.interval == 4);
	mu_test(launcher.anti_air && !launcher.anti_ground);
	mu_test(launcher.speed > 100 && launcher.turn_rate > 0 && launcher.seeker_angle > 0);
}

TEST_SUITE(test_loadout_of_ground_objects) {
	World world {};
	weapons_world_init(world);
	weapons_add_ground(world, "aaa.dat", {0, 0, 0});
	weapons_add_ground(world, "ship.dat", {100, 0, 0});

	const auto& aaa = world.ground_objs[0];
	mu_test(aaa.can_be_target);
	mu_test(aaa.aim_at == glm::vec3(0, -2, 0));
	mu_test(aaa.turrets.size() == 2);
	const auto& gun = aaa.turrets[0];
	mu_test(gun.heading_mesh == "Turret" && gun.pitch_mesh == "Gun");
	mu_test(gun.weapon.kind == GUN && gun.weapon.rounds == 10000 && gun.weapon.range == 3000 && gun.weapon.interval == 0.05f);
	mu_test(gun.weapon.muzzles.size() == 2 && gun.weapon.muzzles[1] == glm::vec3(-1, 0, 3));
	mu_test(gun.weapon.pos == glm::vec3(0, -1, 0)); // of its mesh
	mu_test(almost_equal(gun.speed.x, RADIANS_MAX / 2) && almost_equal(gun.max.y, RADIANS_MAX / 4));
	mu_test(gun.weapon.anti_air && !gun.weapon.anti_ground);
	const auto& sam = aaa.turrets[1];
	mu_test(sam.weapon.kind == AIM120 && sam.weapon.rounds == 2 && sam.weapon.interval == 5 && sam.weapon.interval_max == 15);
	mu_test(sam.weapon.pos == glm::vec3(0, -4, -1));
	mu_test(almost_equal(glm::degrees(sam.min.y), 10.0f) && sam.actual.y == sam.min.y);

	const auto& ship = world.ground_objs[1];
	mu_test(!ship.can_be_target);
	mu_test(ship.aim_at.y < 0); // the middle of its model
	mu_test(ship.turrets.size() == 1); // its gun has no range
	mu_test(ship.turrets[0].weapon.anti_ground && !ship.turrets[0].weapon.anti_air);
	mu_test(almost_equal(glm::degrees(ship.turrets[0].max.y), 20.0f));
}

TEST_SUITE(test_loadout_tanks_are_used_first) {
	World world {};
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -5000, 0});
	auto& self = world.aircrafts[0];
	const float fuel = self.mass.fuel;
	const float mass = aircraft_mass_total(self);
	self.weapons.hardpoints[6].fuel = 1;
	aircraft_count_weapons(self);
	mu_test(almost_equal(aircraft_mass_total(self), mass - 999));

	sim_advance(world, 1);
	mu_test(self.mass.fuel == fuel);
	mu_test(self.weapons.hardpoints[6].fuel < 1);
	sim_advance(world, 10);
	mu_test(self.weapons.hardpoints[6].fuel == 0);
	mu_test(self.mass.fuel < fuel);
	mu_test(weapons_count(self, FUEL) == 0);

	// an empty one is still in the way
	mu_test(aircraft_select_weapon(self, FUEL));
	const float drag = self.weapons.drag_area;
	mu_test(aircraft_fire_weapon(world, 0, FUEL));
	mu_test(self.weapons.drag_area < drag);
	mu_test(weapons_projectiles(world, FUEL) == 1);
	mu_test(!aircraft_select_weapon(self, FUEL));
	mu_test(!aircraft_fire_weapon(world, 0, FUEL));
}
