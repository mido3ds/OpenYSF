#include "world.h"

#include <filesystem>

#include "shell_hooks.h"

constexpr ModeKind KINDS[] { // in the order of FlightMode
	ModeKind::FREE_FLIGHT, ModeKind::AIR_COMBAT, ModeKind::ENDURANCE, ModeKind::INTERCEPT, ModeKind::CLOSE_AIR_SUPPORT,
	ModeKind::GROUND_TO_AIR, ModeKind::RACE, ModeKind::LESSON, ModeKind::LANDING,
};
static_assert(std::size(KINDS) == (int) FlightMode::COUNT);

mu::Str hook_mode_record(const World& world, const FlightSetup& setup) {
	const auto record = record_of_mode(KINDS[(int) setup.mode], setup.scenery);
	const auto best = record_text(world, record), medal = record_text(world, record_of_medal(record));
	return medal.empty() ? best : mu::str_format("{}, {}", best, medal);
}

mu::Str hook_mode_begin(World& world, const FlightSetup& setup) {
	auto error = mode_start(world, ModeSettings {
		.kind = KINDS[(int) setup.mode],
		.scenery = setup.scenery,
		.aircraft = setup.player.aircraft,
		.vehicle = setup.vehicle,
		.opponents = setup.num_enemies,
		.wingmen = setup.mode == FlightMode::RACE || setup.mode == FlightMode::LESSON || setup.mode == FlightMode::LANDING ? 0 : setup.num_wingmen, // their screens have none
		.wingman_level = setup.wingman_level,
		.opponent_level = setup.enemy_level,
		.missiles = setup.mode != FlightMode::ENDURANCE || setup.missiles, // only there the user has a choice
		.attackers = {.stealth = setup.stealth, .heavy_bombers = setup.heavy_bombers, .bombs = setup.bombs, .escort = setup.escort},
		.laps = setup.laps,
		.runway = setup.runway,
	});
	if (error.empty()) {
		flight_clear(world, setup.scenery);
		flight_conditions_apply(world, setup.conditions);
		flight_view_begin(world);
		if (setup.mode == FlightMode::LESSON) {
			world.camera.mode = CameraMode::Orbit; // a beginner sees how it leans there, and hud_shown() adds the HUD
		}
		error = world.mode.error; // it's known now what the field has
	}
	return error;
}

mu::Str hook_flight_open(World& world, mu::StrView path) {
	if (SDL_strcasecmp(std::filesystem::path(path).extension().string().c_str(), REPLAY_EXTENSION.data()) == 0) {
		const auto error = replay_open(world, path);
		world.camera.mode = CameraMode::Chase; // one sees more of it than from the cockpit
		return error;
	}
	Mission mission;
	if (!mission_from_yfs_file(path, mission) || mission.scenery.empty()) {
		return "This file is no flight";
	}
	if (!mission_start(world, mission)) {
		return mu::str_format("You don't have its field '{}' or its aircraft", mission.scenery);
	}
	flight_clear(world, mission.scenery);
	flight_view_begin(world);
	if (!world.camera.aircraft) {
		mission_end(world);
		return "This flight has no aircraft for you";
	}
	return {};
}

mu::Str hook_flight_why_not_saved(const World& world) {
	return mu::Str(mission_why_not_saved(world));
}

mu::Str hook_flight_save(World& world, mu::StrView yfs_path) {
	return mission_save(mission_from_world(world), yfs_path) ? mu::Str() : mu::str_format("Can't write {}", yfs_path);
}

mu::Str hook_replay_begin(World& world) {
	return replay_start(world) ? "" : world.network.role != NetRole::NONE ? "The others don't wait for a replay" : "There is no recording of this flight";
}

mu::Str hook_replay_save(const World& world, mu::StrView path) {
	return replay_save(world, path);
}

void hook_flight_end(World& world) {
	mission_end(world);
	mode_end(world);
	vehicle_leave(world);
	replay_stop(world);
	net_leave(world);
}

SupplyOffer hook_supply(const World& world) {
	const auto* player = world.camera.aircraft;
	return player ? supply_offer(world, *player) : SupplyOffer { .why_not = "There is no aircraft to refuel" };
}

NetworkForm hook_network_form() {
	const auto options = net_options_from_cfg(assets_path("config/network.cfg"));
#ifdef __EMSCRIPTEN__
	return {.user_name = options.name, .host = "page"}; // whatever it is, a page has only one server
#else
	return {.user_name = options.name, .host = options.host, .port = options.port};
#endif
}

static NetOptions _options(const NetworkForm& form) {
	auto options = net_options_from_cfg(assets_path("config/network.cfg"));
	options.name = form.user_name;
	options.host = form.host;
	options.port = form.port;
	options.bind = form.others_can_join ? "0.0.0.0" : "127.0.0.1";
	options.start = form.start;
	if (form.team > 0) {
		options.iff_host = options.iff_join = form.team - 1;
	}
	return options;
}

mu::Str hook_network_host(World& world, const NetworkForm& form) {
	return net_host(world, _options(form));
}

mu::Str hook_network_join(World& world, const NetworkForm& form) {
	return net_join(world, _options(form));
}

NetworkState hook_network_state(const World& world) {
	const auto& network = world.network;
	return {.joins = network.role == NetRole::JOINING, .plays = net_is_server(network) || net_is_client(network), .error = network.error};
}
