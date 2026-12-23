#pragma once

#include <mu/utils.h>

struct FlightSetup;
struct World;

// What menus ask of missions, game modes and the network. Each one returns what went wrong, for the user to read, or an empty
// string. Screens only call these, so that everything that a branch has to connect is in shell_hooks.cpp.

// ENDURANCE, INTERCEPT, CLOSE_AIR_SUPPORT and GROUND_TO_AIR
mu::Str hook_mode_begin(World& world, const FlightSetup& setup);

mu::Str hook_flight_open(World& world, mu::StrView yfs_path); // the world is that flight then
mu::Str hook_flight_save(World& world, mu::StrView yfs_path);

mu::Str hook_replay_begin(World& world); // of the flight that has just ended

// What the player can get where he is, some trucks have only fuel.
struct SupplyHook {
	mu::Str why_not; // empty if he gets something
	bool fuel, weapons;
};
SupplyHook hook_supply(const World& world);

struct NetworkForm {
	mu::Str user_name = "Pilot";
	mu::Str host;           // to join
	int port = 7915;        // PORTNUMBER of network.cfg
	bool others_can_join;   // other computers too, else only this one
};
mu::Str hook_network_host(World& world, const NetworkForm& form);
mu::Str hook_network_join(World& world, const NetworkForm& form);
