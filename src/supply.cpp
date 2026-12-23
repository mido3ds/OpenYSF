#include "supply.h"

#include "world.h"

constexpr float SUPPLY_DISTANCE = 30; // m between both spheres, as far as a hose goes. shortcut: guessed

SupplyOffer supply_offer(const World& world, const Aircraft& self) {
	constexpr float STANDS = 0.5f; // m/s
	SupplyOffer best {};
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
			best = { .fuel = has.fuel, .ammo = has.ammo, .ground_obj = i };
		}
	}
	return best;
}

mu::StrView aircraft_supply(World& world, int index) {
	auto& self = world.aircrafts[index];
	const auto offer = supply_offer(world, self);
	if (offer.ground_obj == -1) {
		return "NO SUPPLY: STOP NEAR A SUPPLY TRUCK OR ON A CARRIER";
	}
	if (offer.fuel) {
		// WEIGFUEL  5.0t                #WEIGHT OF FUEL
		datmap_get_floats(self.dat, "WEIGFUEL", {&self.mass.fuel});
	}
	if (offer.ammo) {
		const auto before = self.weapons;
		aircraft_load_weapons(self);
		self.weapons.radar_range = before.radar_range;
		if (before.selected != WeaponKind::NONE) {
			aircraft_select_weapon(self, before.selected);
		}
	}
	return offer.fuel && offer.ammo ? "REFUELED AND RELOADED" : offer.fuel ? "REFUELED" : "RELOADED";
}

namespace sys {

	void supply_update(World& world) {
		DEF_SYSTEM

		if (const int player = player_index(world); world.events.supply && player != -1) {
			message_show(world, aircraft_supply(world, player));
		}
	}

} // namespace sys
