#pragma once

#include <mu/utils.h>

#include "supply.h"

struct FlightSetup;
struct World;

// What menus ask of missions, game modes and the network. Each one returns what went wrong, for the user to read, or an empty
// string. Everything that a menu begins or ends is in shell_hooks.cpp, screens only draw.

// all but FREE and COMBAT
mu::Str hook_mode_begin(World& world, const FlightSetup& setup);
mu::Str hook_mode_record(const World& world, const FlightSetup& setup); // what the user did best there, empty if nothing yet

mu::Str hook_flight_open(World& world, mu::StrView path); // a .yfs file or a replay, the world is that flight then
mu::Str hook_flight_record(const World& world, mu::StrView path); // same as of a mode, only missions have one

// What a mission is about, to read before it begins.
struct MissionBriefing {
	bool is_there = false; // else there is nothing to read: a replay, no flight at all, or a free flight that the user has saved
	mu::Str why_not = "No mission is open"; // nobody can fly it, empty if one can
	mu::Str title, text;   // text: of the file, with line ends
	mu::Str goals;         // one in each line
	mu::Str aircraft, picture; // picture: .png in base64
	struct Fact { const char* label; mu::Str value; };
	mu::Vec<Fact> facts;
};
MissionBriefing hook_mission_briefing(const World& world, mu::StrView path);

mu::Str hook_flight_why_not_saved(const World& world); // empty if it can be saved
mu::Str hook_flight_save(World& world, mu::StrView yfs_path);

mu::Str hook_replay_begin(World& world); // of the flight that has just ended
mu::Str hook_replay_save(const World& world, mu::StrView path);

// The user leaves to the main menu: nobody has to judge what flies there, and the network game ends.
void hook_flight_end(World& world);

// What the player can get where he is, some trucks have only fuel.
SupplyOffer hook_supply(const World& world);

struct NetworkForm {
	mu::Str user_name;      // empty until hook_network_form()
	mu::Str host;           // to join
	int port = 7915;        // PORTNUMBER of network.cfg
	bool others_can_join;   // other computers too, else only this one
	int team;               // 0 -> of network.cfg, else 1 + Aircraft::iff
	mu::Str start;          // to join, empty -> any where nobody is
};
NetworkForm hook_network_form(); // what config/network.cfg has
mu::Str hook_network_host(World& world, const NetworkForm& form); // others can join the flight that goes on now
mu::Str hook_network_join(World& world, const NetworkForm& form); // begins to ask, hook_network_state() tells what comes of it

struct NetworkState {
	bool joins;    // the server hasn't answered yet
	bool plays;    // nobody can pause then
	mu::Str error; // why it ended
};
NetworkState hook_network_state(const World& world);
