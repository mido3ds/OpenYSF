#pragma once

#include <mu/utils.h>

struct Aircraft;
struct World;

// "You can re-fuel or re-load ammo by completely stopping your airplane near a supply truck or on an aircraft carrier"
struct SupplyOffer {
	bool fuel, ammo;    // SPLYFUEL and SPLYAMMO of the ground object
	int ground_obj = -1; // index of the one that has it
};

// What it can have where it is now. Nothing as long as it moves, or if the truck belongs to an enemy.
SupplyOffer supply_offer(const World& world, const Aircraft& self);

// Fill the tanks, and load again what the aircraft carries by its .dat file. Returns what the player should read.
// shortcut: always all of it. Give it the numbers of the dialog when there is one.
mu::StrView aircraft_supply(World& world, int index);
