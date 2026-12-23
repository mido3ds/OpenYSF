#include "src/flight_setup.h"
#include "src/supply.h"
#include "tests/airfield.h"
#include "tests/test.h"

static int _add(World& world, const char* name, const char* dat, const char* srf, glm::vec3 pos) {
	auto& ground_obj_template = world.ground_obj_templates[name];
	ground_obj_template.short_name = name;
	ground_obj_template.dat = fixture_path(dat);
	ground_obj_template.main = ground_obj_template.coll_srf = fixture_path(srf);
	world.ground_objs.push_back(ground_obj_new(ground_obj_template, transformation_matrix(pos, {})));
	sim_load(world);
	return world.ground_objs.size() - 1;
}

static Aircraft& _parked_jet(World& world) {
	airfield_world_init(world);
	auto& self = world.aircrafts[0];
	self.aircraft_template.dat = fixture_path("aircraft/jet.dat");
	self.should_be_loaded = self.should_be_parked = true;
	self.translation = {300, -2, 0};
	sim_advance(world, 1);
	mu_test(aircraft_on_ground(self));
	return self;
}

// as HOME and OK
static void _supply(World& world) {
	supply_take(world, 0, supply_usual(world, 0));
}

TEST_SUITE(test_supply_truck) {
	World world {};
	auto& self = _parked_jet(world);
	self.mass.fuel = 100;
	_supply(world);
	mu_test(self.mass.fuel < 101 && !supply_offer(world, self).why_not.empty());

	const int truck = _add(world, "TEST_FUEL_TRUCK", "modes/fuel_truck.dat", "aircraft/tetra.srf", {320, 0, 0});
	mu_test(supply_offer(world, self).fuel && !supply_offer(world, self).ammo && supply_offer(world, self).why_not.empty());
	world.ground_objs[truck].spawn.iff = 1;
	mu_test(!supply_offer(world, self).fuel); // of an enemy
	world.ground_objs[truck].spawn.iff = 0;

	self.velocity = {0, 0, 3};
	mu_test(!supply_offer(world, self).fuel); // it rolls
	self.velocity = {};
	_supply(world);
	mu_test(self.mass.fuel == 2000); // WEIGFUEL 2t
	supply_take(world, 0, {.fuel = 25});
	mu_test(self.mass.fuel == 500);

	world.ground_objs[truck].translation.x = 420; // too far
	mu_test(!supply_offer(world, self).fuel);
	world.ground_objs[truck].translation.x = 320;
	ground_obj_damage(world, truck, 100, DamageCause::WEAPON, {});
	mu_test(!supply_offer(world, self).fuel);
}

TEST_SUITE(test_supply_carrier) {
	World world {};
	auto& self = _parked_jet(world);
	const int ship = _add(world, "TEST_CARRIER", "modes/carrier.dat", "crash/ship.srf", {-6000, 0, 0});
	world.ground_objs[ship].speed = 8;
	self.translation = {-6000, -22, 40};
	self.should_be_parked = true;
	sim_advance(world, 5);
	mu_test(self.deck == ship && self.velocity.z > 5); // it moves with the ship and stands on it
	self.mass.fuel = 0;
	_supply(world);
	mu_test(self.mass.fuel > 1999 && supply_offer(world, self).ammo);

	// as many weapons as in the beginning, and not twice
	self.aircraft_template.dat = fixture_path("weapons/fighter.dat");
	self.should_be_loaded = self.should_be_parked = true;
	sim_advance(world, 1);
	const auto full = self.weapons;
	mu_test(full.gun_rounds > 0 && full.counts[(int) WeaponKind::AIM9X] > 0 && full.flares > 0);
	const float mass = aircraft_mass_total(self);
	aircraft_select_weapon(self, WeaponKind::AIM9X);
	aircraft_unload_weapons(self);
	self.weapons.gun_rounds = 0;
	mu_test(aircraft_mass_total(self) < mass);
	_supply(world);
	mu_test(self.weapons.gun_rounds == full.gun_rounds && self.weapons.flares == full.flares);
	for (int i = 0; i < WEAPON_KINDS; i++) {
		mu_test(self.weapons.counts[i] == full.counts[i]);
	}
	mu_test(self.weapons.selected == WeaponKind::AIM9X && std::abs(aircraft_mass_total(self) - mass) < 1);

	// what the mission doesn't allow isn't there
	world.mission.is_running = true;
	world.mission.data.allowed.aam = false;
	_supply(world);
	mu_test(self.weapons.counts[(int) WeaponKind::AIM9X] == 0 && self.weapons.gun_rounds == full.gun_rounds);
}
