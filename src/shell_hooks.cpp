#include "world.h"

#include "shell_hooks.h"

// shortcut: missions, game modes and the network aren't in this branch. Call them here when they are merged, each comment says what.

mu::Str hook_mode_begin(World&, const FlightSetup&) {
	return "This kind of flight isn't in the game yet"; // the function of the game modes
}

mu::Str hook_flight_open(World&, mu::StrView) {
	return "Flights can't be opened yet"; // mission_from_yfs_file() and mission_start()
}

mu::Str hook_flight_save(World&, mu::StrView) {
	return "Flights can't be saved yet"; // mission_save() of mission_from_world()
}

mu::Str hook_replay_begin(World&) {
	return "There is no recording of this flight"; // the recorder of the missions
}

void hook_flight_end(World&) {} // mission_end(), mode_end() and net_leave()

SupplyHook hook_supply(const World& world) {
	// shortcut: anywhere on the ground, the game modes know about supply trucks and carriers
	constexpr float STANDS_STILL = 1; // m/s
	const auto* player = world.camera.aircraft;
	if (player == nullptr || player->damage.destroyed) {
		return {"There is no aircraft to refuel"};
	}
	if (!aircraft_on_ground(*player) || glm::distance(player->velocity, player->deck_velocity) > STANDS_STILL) {
		return {"Land and stop to get fuel and weapons"};
	}
	return {.fuel = true, .weapons = true};
}

mu::Str hook_network_host(World&, const NetworkForm&) {
	return "Network play isn't in the game yet"; // net_host()
}

mu::Str hook_network_join(World&, const NetworkForm&) {
	return "Network play isn't in the game yet"; // net_join()
}

NetworkState hook_network_state(const World&) {
	return {}; // Network::role and Network::error
}
