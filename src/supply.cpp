#include "supply.h"

#include "flight_setup.h"
#include "world.h"

constexpr float SUPPLY_DISTANCE = 30; // m between both spheres, as far as a hose goes. shortcut: guessed

SupplyOffer supply_offer(const World& world, const Aircraft& self) {
	constexpr float STANDS = 0.5f; // m/s
	SupplyOffer best { .why_not = "Stop near a supply truck or on a carrier to get fuel and weapons" };
	if (self.damage.destroyed || !aircraft_on_ground(self) || glm::length(self.velocity - self.deck_velocity) > STANDS) {
		return best;
	}
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		const auto& ground_obj = world.ground_objs[i];
		const auto& has = ground_obj.supplies;
		if (!(has.fuel || has.ammo) || !ground_obj.visible || ground_obj.damage.destroyed || ground_obj.spawn.iff != self.iff) {
			continue;
		}
		const float reach = SUPPLY_DISTANCE + ground_obj.collision_model.radius + self.collision_model.radius;
		const bool is_ship = !ground_obj.deck.vertices.empty();
		if (is_ship ? self.deck != i : glm::distance(ground_obj.translation, self.translation) > reach) {
			continue;
		}
		if (best.ground_obj == -1 || has.fuel + has.ammo > best.fuel + best.ammo) {
			best = { .why_not = {}, .fuel = has.fuel, .ammo = has.ammo, .ground_obj = i };
		}
	}
	return best;
}

FlightLoadout supply_usual(World& world, int index) {
	auto& self = world.aircrafts[index];
	const auto weapons = self.weapons;
	const auto mass = self.mass;
	if (!mission_supply(world, index)) {
		aircraft_load_weapons(self);
		mission_rules_apply(world, self);
	}
	auto loadout = flight_loadout_of(self);
	loadout.fuel = 100;
	self.weapons = weapons;
	self.mass = mass;
	return loadout;
}

void supply_take(World& world, int index, const FlightLoadout& loadout) {
	auto& self = world.aircrafts[index];
	const auto offer = supply_offer(world, self);
	if (offer.ammo) {
		const auto selected = self.weapons.selected;
		const float fuel = self.mass.fuel;
		flight_loadout_apply(self, loadout);
		self.mass.fuel = fuel;
		mission_rules_apply(world, self);
		if (selected != WeaponKind::NONE) {
			aircraft_select_weapon(self, selected);
		}
	}
	if (offer.fuel) {
		flight_fuel_apply(self, loadout.fuel);
	}
}
