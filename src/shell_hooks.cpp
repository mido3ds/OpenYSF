#include "world.h"

#include <algorithm>
#include <filesystem>

#include "shell_hooks.h"

constexpr ModeKind KINDS[] { // in the order of FlightMode
	ModeKind::FREE_FLIGHT, ModeKind::AIR_COMBAT, ModeKind::ENDURANCE, ModeKind::INTERCEPT, ModeKind::CLOSE_AIR_SUPPORT,
	ModeKind::GROUND_TO_AIR, ModeKind::RACE, ModeKind::LESSON, ModeKind::LANDING,
};
static_assert(std::size(KINDS) == (int) FlightMode::COUNT);

constexpr const char* NO_PLAYER = "This flight has no aircraft for you";

static mu::Str _record_with_medal(const World& world, const mu::Str& record) {
	const auto best = record_text(world, record), medal = record_text(world, record_of_medal(record));
	return medal.empty() ? best : mu::str_format("{}, {}", best, medal);
}

mu::Str hook_mode_record(const World& world, const FlightSetup& setup) {
	return _record_with_medal(world, record_of_mode(KINDS[(int) setup.mode], setup.scenery));
}

static bool _has_extension(mu::StrView path, mu::StrView extension) {
	return SDL_strcasecmp(std::filesystem::path(path).extension().string().c_str(), extension.data()) == 0;
}

mu::Str hook_flight_record(const World& world, mu::StrView path) {
	return _has_extension(path, ".yfs") ? _record_with_medal(world, record_of_mission(path)) : mu::Str();
}

mu::Str hook_mode_begin(World& world, const FlightSetup& setup) {
	auto error = mode_start(world, ModeSettings {
		.kind = KINDS[(int) setup.mode],
		.lesson = setup.lesson,
		.scenery = setup.scenery,
		.aircraft = setup.player.aircraft,
		.vehicle = setup.vehicle,
		.opponent = setup.mode == FlightMode::LESSON ? setup.enemies[0].aircraft : mu::Str(),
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
		if (setup.mode == FlightMode::LESSON && setup.lesson != LessonKind::DOGFIGHT) { // the cross and the circle are on the HUD of the cockpit
			world.camera.mode = CameraMode::Orbit; // a beginner sees how it leans there, and hud_shown() adds the HUD
		}
		error = world.mode.error; // it's known now what the field has
	}
	return error;
}

mu::Str hook_flight_open(World& world, mu::StrView path) {
	if (_has_extension(path, REPLAY_EXTENSION)) {
		const auto error = replay_open(world, path);
		world.camera.mode = CameraMode::Chase; // one sees more of it than from the cockpit
		return error;
	}
	Mission mission;
	if (!mission_from_yfs_file(path, mission) || mission.scenery.empty()) {
		return "This file is no flight";
	}
	if (const auto why_not = mission_why_not_flown(world, mission); !why_not.empty()) {
		return why_not;
	}
	mission_start(world, mission);
	flight_clear(world, mission.scenery);
	flight_view_begin(world);
	if (!world.camera.aircraft) {
		mission_end(world);
		return NO_PLAYER;
	}
	return {};
}

///////////////////////////// before a mission /////////////////////////////

constexpr float FEET = 0.3048f, KNOT = NAUTICAL_MILE / 3600; // metres, m/s

static mu::Str _start_text(const Mission& mission, const StartInfo& start) {
	auto out = mission.scenery;
	if (!start.name.empty()) {
		mu::str_push(out, ", {}", start.name);
	}
	if (start.speed == 0 && start.landing_gear_is_out) {
		return out + ", before take-off";
	}
	// shortcut: above the level of the field, BASEELV is only known when that is loaded
	mu::str_push(out, ", in the air at {:.0f} ft and {:.0f} kt", -start.position.y / FEET, start.speed / KNOT);
	return out;
}

static mu::Str _wind_text(const glm::vec3& wind) {
	const float speed = std::round(glm::length(wind) / KNOT);
	const int from = ((int) std::round(glm::degrees(heading_of(-wind))) + 360) % 360;
	return speed > 0 ? mu::str_format("{:.0f} kt from {:03}", speed, from) : "None";
}

static mu::Str _clouds_text(const mu::Vec<CloudLayer>& clouds) {
	mu::Str out;
	for (const auto& layer : clouds) { // files have only overcast ones
		mu::str_push(out, "{} {:.0f} to {:.0f} ft", out.empty() ? "Overcast," : ",", layer.bottom / FEET, layer.top / FEET);
	}
	return out.empty() ? "None" : out;
}

MissionBriefing hook_mission_briefing(const World& world, mu::StrView path) {
	MissionBriefing out;
	Mission mission;
	if (_has_extension(path, REPLAY_EXTENSION) || !mission_from_yfs_file(path, mission) || mission.scenery.empty()) {
		return out;
	}
	for (const auto& line : mission_briefing(mission)) {
		// shortcut: the font of the menus has no Japanese (U+3000 and above), until it does such lines are left out. One original file calls some English
		if (std::any_of(line.begin(), line.end(), [](char c) { return (uint8_t) c >= 0xE3; })) {
			continue;
		}
		mu::str_push(out.text, "{}{}", out.text.empty() ? "" : "\n", line);
	}
	out.is_there = !mission.title.empty() || !mission.goals.empty() || !out.text.empty();
	out.title = mission.title;
	out.picture = mission.pictures.empty() ? mu::Str() : mission.pictures[0]; // no original one has more

	auto goals = mission_goals(world, mission);
	std::stable_partition(goals.begin(), goals.end(), [](const auto& goal) { return goal.kind < MissionGoalKind::LAND; }); // that counts last
	for (const auto& goal : goals) {
		mu::str_push(out.goals, "{}{}", out.goals.empty() ? "" : "\n", mission_goal_text(goal));
	}
	if (goals.empty()) {
		out.goals = "Fly as long as you like, there is nothing to win";
	}
	if (!mission.can_continue) {
		out.goals += "\nYou have only one aircraft, without it the mission is lost";
	}

	out.why_not = mission_why_not_flown(world, mission);
	if (Aircraft aircraft {}; mission_player_load(world, mission, aircraft)) {
		out.aircraft = aircraft.aircraft_template.short_name;
		out.facts.push_back({"Aircraft", out.aircraft});
		mu::Str weapons;
		for (const auto& item : weapons_shown(world, aircraft).items) {
			if (item.count > 0) {
				mu::str_push(weapons, "{}{} {}", weapons.empty() ? "" : ", ", item.name, item.count);
			}
		}
		out.facts.push_back({"Weapons", weapons.empty() ? "None" : weapons});
		out.facts.push_back({"Fuel", mu::str_format("{}%, {:.0f} kg", flight_loadout_of(aircraft).fuel, aircraft.mass.fuel)});
		out.facts.push_back({"You begin at", _start_text(mission, aircraft.start)});
		aircraft_unload(aircraft);
	} else if (out.why_not.empty()) {
		out.why_not = NO_PLAYER;
	}
	const auto environment = mission_environment(mission);
	out.facts.push_back({"Time", environment_is_night(environment) ? "Night" : "Day"});
	out.facts.push_back({"Wind", _wind_text(mission.wind.value_or(glm::vec3{}))});
	out.facts.push_back({"Clouds", _clouds_text(environment.clouds)});
	out.facts.push_back({"Visibility", mu::str_format("{:.1f} miles", environment.visibility / NAUTICAL_MILE)});
	if (const auto best = hook_flight_record(world, path); !best.empty()) {
		out.facts.push_back({"Your best score", best});
	}
	return out;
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
