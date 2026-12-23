#pragma once

#include <mu/utils.h>

struct Aircraft;
struct FlightLoadout;
struct World;

// "You can re-fuel or re-load ammo by completely stopping your airplane near a supply truck or on an aircraft carrier"
struct SupplyOffer {
	mu::Str why_not;     // what the player reads if there is nothing
	bool fuel, ammo;     // SPLYFUEL and SPLYAMMO of the ground object
	int ground_obj = -1; // index of the one that has it
};

// What it can have where it is now. Nothing as long as it moves, or if the truck belongs to an enemy.
SupplyOffer supply_offer(const World& world, const Aircraft& self);

// What it should have before the user changes it: RELDCMND of the mission, else what it carries by its .dat file. Full of fuel.
FlightLoadout supply_usual(World& world, int index);

// Give it that much, as far as supply_offer() and the rules of the mission allow.
void supply_take(World& world, int index, const FlightLoadout& loadout);
