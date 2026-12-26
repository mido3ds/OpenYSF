// The control protocol of `open-ysf --control`, for tests, scripts and tools/mcp.
//
// One command per line on stdin: a name and arguments separated by spaces, "in quotes" if they have spaces.
// Exactly one line of JSON on stdout for each: {"ok":true,...} or {"ok":false,"error":"..."}. Logs go to stderr.
//
// Time only advances by `step`, and keys and mouse act when it runs. So the same commands always give the same result.
// To add a command add an entry to COMMANDS, and to make something settable add one to PROPERTIES.

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

#include "world.h"
#include "hud.h"
#include "radar.h"

using Args = mu::Vec<mu::Str>;

struct Command {
	const char* name;
	const char* args; // for help
	int min_args, max_args;
	const char* help;

	// writes the fields of the reply by _put(), returns what went wrong or an empty string
	mu::Str (*run)(World& world, const Args& args, mu::Str& out);
};

// what `set` can change, to put the world in the state that a test needs
struct Property {
	const char* path; // aircraft.* belongs to one aircraft, its index comes after "aircraft."
	int num_values;
	double min, max;  // of each value
	void (*set)(World& world, Aircraft* aircraft, const float* values);
};

///////////////////////////// JSON /////////////////////////////

static void _put_escaped(mu::Str& out, mu::StrView str) {
	out += '"';
	for (const unsigned char c : str) {
		if (c == '"' || c == '\\') {
			out += '\\';
			out += c;
		} else if (c < 0x20 || c >= 0x7F) {
			mu::str_push(out, "\\u{:04x}", c); // names in files may not be UTF-8, but the reply must be
		} else {
			out += c;
		}
	}
	out += '"';
}

// key is empty inside arrays
static void _put_key(mu::Str& out, mu::StrView key) {
	if (out.back() != '{' && out.back() != '[') {
		out += ',';
	}
	if (!key.empty()) {
		_put_escaped(out, key);
		out += ':';
	}
}

static void _open(mu::Str& out, mu::StrView key, char bracket) {
	_put_key(out, key);
	out += bracket;
}

template<typename T>
static void _put(mu::Str& out, mu::StrView key, const T& value) {
	_put_key(out, key);
	if constexpr (std::is_same_v<T, bool>) {
		out += value ? "true" : "false";
	} else if constexpr (std::is_same_v<T, std::nullptr_t>) {
		out += "null";
	} else if constexpr (std::is_arithmetic_v<T>) {
		if (std::isfinite((double) value)) {
			mu::str_push(out, "{}", value);
		} else {
			out += "null"; // JSON has no NaN
		}
	} else if constexpr (std::is_same_v<T, glm::vec3>) {
		out += '[';
		_put(out, "", value.x);
		_put(out, "", value.y);
		_put(out, "", value.z);
		out += ']';
	} else {
		_put_escaped(out, value);
	}
}

static void _put(mu::Str& out, mu::StrView key, const ControlDevice& device) {
	_open(out, key, '{');
	_put(out, "command", device.command);
	_put(out, "actual", device.actual);
	out += '}';
}

///////////////////////////// arguments /////////////////////////////

// empty string if the line is fine
static mu::Str _split_line(mu::StrView line, Args& args) {
	for (size_t i = 0; i < line.size();) {
		if (isspace((unsigned char) line[i])) {
			i++;
		} else if (line[i] == '"') {
			auto& arg = args.emplace_back();
			for (i++; i < line.size() && line[i] != '"'; i++) {
				if (line[i] == '\\' && i+1 < line.size()) {
					i++; // \" and backslash itself
				}
				arg += line[i];
			}
			if (i == line.size()) {
				return "missing closing quote";
			}
			i++;
		} else {
			auto& arg = args.emplace_back();
			for (; i < line.size() && !isspace((unsigned char) line[i]); i++) {
				arg += line[i];
			}
		}
	}
	return {};
}

static mu::Str _parse_num(const mu::Str& str, double min, double max, double& out) {
	char* end;
	out = strtod(str.c_str(), &end);
	if (str.empty() || *end != '\0' || !(out >= min && out <= max)) { // false for NaN too
		return mu::str_format("'{}' isn't a number from {} to {}", str, min, max);
	}
	return {};
}

static mu::Str _parse_index(const mu::Str& str, size_t size, int& out) {
	double num;
	if (!_parse_num(str, 0, (double) size - 1, num).empty() || num != std::floor(num)) {
		return mu::str_format("no index '{}', there are {}", str, size);
	}
	out = num;
	return {};
}

template<typename T>
static mu::Vec<mu::Str> _sorted_names(const mu::Map<mu::Str, T>& map) {
	mu::Vec<mu::Str> names;
	for (const auto& [name, _] : map) {
		names.push_back(name);
	}
	std::sort(names.begin(), names.end());
	return names;
}

static const StartInfo* _find_start(const World& world, mu::StrView name) {
	for (const auto& start : world.scenery.start_infos) {
		if (start.name == name) {
			return &start;
		}
	}
	return nullptr;
}

///////////////////////////// set /////////////////////////////

#define AIRCRAFT_SETTER(statement) [](World&, Aircraft* aircraft, const float* v) { auto& self = *aircraft; statement; }
#define WORLD_SETTER(statement)    [](World& world, Aircraft*, const float* v) { statement; }

static const Property PROPERTIES[] = {
	{"aircraft.position",         3, -1e6, 1e6, AIRCRAFT_SETTER((self.translation = {v[0], v[1], v[2]}))}, // m, +y is down
	{"aircraft.velocity",         3, -1e4, 1e4, AIRCRAFT_SETTER((self.velocity = {v[0], v[1], v[2]}))},    // m/s
	{"aircraft.attitude",         3, -360, 360, AIRCRAFT_SETTER((self.orientation = orientation_from_attitude({v[0], v[1], v[2]})))},
	{"aircraft.angular_velocity", 3, -100, 100, AIRCRAFT_SETTER((self.angular_velocity = {v[0], v[1], v[2]}))}, // rad/s around right, down, front
	{"aircraft.throttle",         1,  0, 1, AIRCRAFT_SETTER(self.controls.throttle = v[0])},
	{"aircraft.engine_speed",     1,  0, 1, AIRCRAFT_SETTER(self.engine.speed_percent = v[0])},
	{"aircraft.afterburner",      1,  0, 1, AIRCRAFT_SETTER(self.controls.afterburner = v[0] != 0)},
	{"aircraft.elevator",         1, -1, 1, AIRCRAFT_SETTER(self.controls.elevator = v[0])},
	{"aircraft.aileron",          1, -1, 1, AIRCRAFT_SETTER(self.controls.aileron = v[0])},
	{"aircraft.rudder",           1, -1, 1, AIRCRAFT_SETTER(self.controls.rudder = v[0])},
	{"aircraft.trim",             1, -1, 1, AIRCRAFT_SETTER((self.controls.trim = v[0], self.trims_itself = false))},
	{"aircraft.wheel_brake",      1,  0, 1, AIRCRAFT_SETTER(self.controls.wheel_brake = v[0] != 0)},
	// at once, without the time that they take to travel
	{"aircraft.gear",             1,  0, 1, AIRCRAFT_SETTER((self.controls.gear = {v[0], v[0]}))},
	{"aircraft.flap",             1,  0, 1, AIRCRAFT_SETTER((self.controls.flap = {v[0], v[0]}))},
	{"aircraft.spoiler",          1,  0, 1, AIRCRAFT_SETTER((self.controls.spoiler = {v[0], v[0]}))},
	{"aircraft.variable_wing",    1,  0, 1, AIRCRAFT_SETTER((self.controls.variable_wing = {v[0], v[0]}))},
	{"aircraft.nozzle",           1,  0, 1, AIRCRAFT_SETTER((self.controls.nozzle = {v[0], v[0]}))},
	{"aircraft.reverser",         1,  0, 1, AIRCRAFT_SETTER((self.controls.reverser = {v[0], v[0]}))},
	{"aircraft.bomb_bay",         1,  0, 1, AIRCRAFT_SETTER((self.controls.bomb_bay = {v[0], v[0]}))},
	{"aircraft.left_door",        1,  0, 1, AIRCRAFT_SETTER((self.controls.left_door = {v[0], v[0]}))},
	{"aircraft.right_door",       1,  0, 1, AIRCRAFT_SETTER((self.controls.right_door = {v[0], v[0]}))},
	{"aircraft.rear_door",        1,  0, 1, AIRCRAFT_SETTER((self.controls.rear_door = {v[0], v[0]}))},
	{"aircraft.nav_lights",       1,  0, 1, AIRCRAFT_SETTER(self.controls.lights.nav = v[0] != 0)},
	{"aircraft.beacon",           1,  0, 1, AIRCRAFT_SETTER(self.controls.lights.beacon = v[0] != 0)},
	{"aircraft.strobe",           1,  0, 1, AIRCRAFT_SETTER(self.controls.lights.strobe = v[0] != 0)},
	{"aircraft.landing_lights",   1,  0, 1, AIRCRAFT_SETTER(self.controls.lights.landing = v[0] != 0)},
	{"aircraft.fuel",             1,  0, 1e6, AIRCRAFT_SETTER(self.mass.fuel = v[0])}, // kg
	{"aircraft.radar_range",      1,  0, 1e6, AIRCRAFT_SETTER(self.weapons.radar_range = v[0])}, // m
	{"aircraft.visible",          1,  0, 1, AIRCRAFT_SETTER(self.visible = v[0] != 0)},
	{"aircraft.iff",              1,  0, 3, AIRCRAFT_SETTER(self.iff = v[0])}, // team

	{"wind",                      3, -100, 100,  WORLD_SETTER((world.wind = {v[0], v[1], v[2]}))}, // m/s, where the free air goes to

	{"camera.zoom",               1,  0.1, 1000, WORLD_SETTER(world.camera.zoom_multiplier = v[0])},
	{"camera.yaw",                1, -89, 89,    WORLD_SETTER(world.camera.yaw = glm::radians(v[0]))},   // up and down
	{"camera.pitch",              1, -360, 360,  WORLD_SETTER(world.camera.pitch = glm::radians(v[0]))}, // around
	{"camera.view_target",        1, -1, 1e4,    WORLD_SETTER(world.camera.view_target = v[0])}, // index of an aircraft, -1 is the player

	{"instruments.obs1",          1,  0, 359, WORLD_SETTER(world.instruments.obs[0] = v[0])}, // degrees from magnetic north
	{"instruments.obs2",          1,  0, 359, WORLD_SETTER(world.instruments.obs[1] = v[0])},
	{"instruments.heading_bug",   1,  0, 359, WORLD_SETTER(world.instruments.heading_bug = v[0])},
	{"instruments.strain",        1, -1, 1, WORLD_SETTER(world.instruments.strain = v[0])}, // 1 is a black-out

	{"input.stick_sensitivity",   1,  STICK_SENSITIVITY_STEP, 1, WORLD_SETTER(world.input.stick_sensitivity = v[0])},
	{"sim.paused",                1,  0, 1, WORLD_SETTER(world.sim.paused = v[0] != 0)},
	{"replay.megabytes",          1,  0.1, 1e5, WORLD_SETTER(world.replay.bytes_max = v[0] * 1e6)}, // then it forgets the older half

	{"environment.hour",          1,  0, 24, WORLD_SETTER(world.environment.hour = v[0])},
	{"environment.night",         1,  0, 1, WORLD_SETTER(world.environment.hour = v[0] != 0 ? 0 : 12)}, // midnight or noon
	{"environment.visibility",    1,  1, 1e6, WORLD_SETTER(world.environment.visibility = v[0])}, // metres
	{"environment.turbulence",    1,  0, 30, WORLD_SETTER(world.environment.turbulence = v[0])}, // m/s
	{"environment.clouds",        3,  0, 1e5, WORLD_SETTER((world.environment.clouds = {CloudLayer { v[0], v[1], v[2] }}))}, // coverage 0..1, bottom and top in metres

	{"settings.debug_ui",         1,  0, 1, WORLD_SETTER(world.settings.debug_ui = v[0] != 0)},
	{"settings.hud",              1,  0, 1, WORLD_SETTER(world.settings.hud.enabled = v[0] != 0)},
	{"settings.hud_always",       1,  0, 1, WORLD_SETTER(world.settings.hud.always = v[0] != 0)},
	{"settings.hud_simple",       1,  0, 1, WORLD_SETTER(world.settings.hud.simple = v[0] != 0)},
	{"settings.instrument_panel", 1,  0, 1, WORLD_SETTER(world.settings.hud.panel = v[0] != 0)},
	{"settings.indicated_airspeed", 1, 0, 1, WORLD_SETTER(world.settings.hud.indicated_airspeed = v[0] != 0)},
	{"settings.blackout",         1,  0, 1, WORLD_SETTER(world.settings.hud.blackout = v[0] != 0)},
	{"settings.buffet_shake",     1,  0, 1, WORLD_SETTER(world.settings.buffet_shake = v[0] != 0)},
	{"settings.vibration",        1,  0, 1, WORLD_SETTER(world.settings.vibration = v[0] != 0)},
	{"settings.gunsight",         1,  0, 1, WORLD_SETTER(world.settings.hud.gunsight = v[0] != 0)},
	{"settings.radar_altitude_min", 1, 0, 1e5, WORLD_SETTER(world.settings.hud.radar_altitude_min = v[0])}, // metres
	{"settings.fog",              1,  0, 1, WORLD_SETTER(world.settings.rendering.fog_enabled = v[0] != 0)},
	{"settings.antialiasing",     1,  0, 16, WORLD_SETTER(world.settings.rendering.samples = v[0])}, // samples of each pixel
	{"settings.resolution",       1,  0.5, 1, WORLD_SETTER(world.settings.rendering.resolution = v[0])}, // of the page, only in a browser
	{"settings.detail",           1,  0, 2, WORLD_SETTER(world.settings.rendering.detail = v[0])}, // low, medium, high
	{"settings.shadows",          1,  0, 1, WORLD_SETTER(world.settings.rendering.shadows = v[0] != 0)},
	{"settings.light_dir",        3, -1, 1, WORLD_SETTER((world.settings.rendering.light_dir = {v[0], v[1], v[2]}))}, // to the sun at noon, +y is down
	{"settings.hud_line_width",   1,  0.5, 100, WORLD_SETTER(world.settings.rendering.hud_line_width = v[0])}, // pixels
	{"settings.realistic_flight", 1,  0, 1, WORLD_SETTER(world.settings.realistic_flight = v[0] != 0)}, // from the next load-scenery on
	{"settings.collision",        1,  0, 1, WORLD_SETTER(world.settings.handle_collision = v[0] != 0)},
	{"settings.mid_air_collision", 1, 0, 1, WORLD_SETTER(world.settings.mid_air_collision = v[0] != 0)},
	{"settings.no_tail_strike",   1,  0, 1, WORLD_SETTER(world.settings.no_tail_strike = v[0] != 0)},
	{"settings.can_land_anywhere", 1, 0, 1, WORLD_SETTER(world.settings.can_land_anywhere = v[0] != 0)},
	{"settings.traffic",          1,  0, 1, WORLD_SETTER(world.settings.traffic = v[0] != 0)}, // from the next load-scenery on
	{"network.loss",              1,  0, 1, WORLD_SETTER(world.network.link.loss = v[0])},   // part of the packets that this side sends
	{"network.latency",           1,  0, 10, WORLD_SETTER(world.network.link.latency = v[0])}, // seconds, same
	{"network.jitter",            1,  0, 10, WORLD_SETTER(world.network.link.jitter = v[0])},  // seconds, same
	{"settings.overstress",       1,  0, 1, WORLD_SETTER(world.settings.overstress = v[0] != 0)},
};

static mu::Str _cmd_set(World& world, const Args& args, mu::Str&) {
	mu::Str path = args[0];
	Aircraft* aircraft = nullptr;

	// aircraft.3.fuel -> aircraft.fuel and aircraft 3
	constexpr mu::StrView PREFIX = "aircraft.";
	if (path.starts_with(PREFIX)) {
		const auto dot = path.find('.', PREFIX.size());
		if (dot == mu::Str::npos) {
			return "expected aircraft.<index>.<property>";
		}
		int index;
		if (auto err = _parse_index(path.substr(PREFIX.size(), dot - PREFIX.size()), world.aircrafts.size(), index); !err.empty()) {
			return err;
		}
		aircraft = &world.aircrafts[index];
		path.erase(PREFIX.size(), dot+1 - PREFIX.size());
	}

	for (const auto& property : PROPERTIES) {
		if (path != property.path) {
			continue;
		}
		if ((int) args.size()-1 != property.num_values) {
			return mu::str_format("'{}' takes {} value(s)", args[0], property.num_values);
		}
		float values[3];
		for (int i = 0; i < property.num_values; i++) {
			double num;
			if (auto err = _parse_num(args[i+1], property.min, property.max, num); !err.empty()) {
				return err;
			}
			values[i] = num;
		}
		property.set(world, aircraft, values);
		return {};
	}
	return mu::str_format("can't set '{}', see `help`", args[0]);
}

///////////////////////////// commands /////////////////////////////

// what the player reads on the HUD and the panel
static void _put_instruments(World& world, mu::Str& out) {
	const auto& self = world.instruments;
	const auto put_optional = [&out](mu::StrView key, const std::optional<float>& value) {
		value ? _put(out, key, *value) : _put(out, key, nullptr);
	};

	_open(out, "instruments", '{');
		constexpr const char* SOURCES[] {"nav1", "nav2", "adf", "heading_bug"};
		_put(out, "current", SOURCES[(int) self.current]);
		for (const auto source : {NavSource::NAV1, NavSource::NAV2, NavSource::ADF}) {
			const auto station = nav_station_tuned(world, source);
			const auto reading = nav_reading_tuned(world, source);
			_open(out, SOURCES[(int) source], '{');
				station ? _put(out, "station", station->name) : _put(out, "station", nullptr);
				if (source != NavSource::ADF) {
					_put(out, "obs", self.obs[(int) source]);
				}
				_put(out, "received", reading.received);
				if (reading.received) {
					_put(out, "bearing", glm::degrees(reading.bearing)); // from true north
					_put(out, "to", reading.to);
					_put(out, "deviation", reading.deviation);
					put_optional("glide_slope", reading.glide_slope);
					put_optional("distance", reading.distance); // nautical miles
				}
			out += '}';
		}
		_put(out, "heading_bug", self.heading_bug);
		_put(out, "hud_color", self.hud_color);
		_put(out, "velocity_vector", self.velocity_vector);
		_put(out, "strain", self.strain);
		_put(out, "stall", self.stall);
		_put(out, "pull_up", self.pull_up);
		_open(out, "messages", '[');
		for (const auto& message : self.messages) {
			_put(out, "", message.text);
		}
		out += ']';

		const auto shown = hud_shown(world);
		_put(out, "hud_is_shown", shown.hud);
		_put(out, "panel_is_shown", shown.panel);
		if (const int player = player_index(world); player != -1) { // in the units of aviation, unlike the rest of `state`
			const auto data = flight_data(world, world.aircrafts[player]);
			_put(out, "airspeed_kt", data.airspeed);
			_put(out, "mach", data.mach);
			_put(out, "altitude_ft", data.altitude);
			_put(out, "radio_altitude_ft", data.radio_altitude);
			_put(out, "vertical_speed_fpm", data.vertical_speed);
			_put(out, "heading", data.heading); // from magnetic north
			_put(out, "turn_rate", data.turn_rate);
			_put(out, "fuel", data.fuel);
			_put(out, "radar_range", std::round(world.aircrafts[player].weapons.radar_range / NAUTICAL_MILE)); // nautical miles
			_open(out, "radar", '[');
			for (const auto& contact : radar_contacts(world, world.aircrafts[player], world.aircrafts[player].weapons.radar_range / NAUTICAL_MILE)) {
				_open(out, "", '{');
				_put(out, "right", contact.pos.x);
				_put(out, "front", contact.pos.y);
				_put(out, "is_aircraft", contact.is_aircraft);
				_put(out, "is_friend", contact.is_friend);
				out += '}';
			}
			out += ']';
		}
	out += '}';
}

constexpr const char* CAMERA_MODES[] = { // same order as CameraMode
	"orbit", "chase", "tower", "external", "cockpit", "fixed-angle", "fixed-point", "variable-point", "computer", "weapon", "ils",
	"bombing", "observer",
};
static_assert(std::size(CAMERA_MODES) == (size_t) CameraMode::COUNT);

static void _put_mission(const World& world, mu::Str& out) {
	const auto& mission = world.mission;
	if (!mission.is_running) {
		_put(out, "mission", nullptr);
		return;
	}
	_open(out, "mission", '{');
		_put(out, "title", mission.data.title);
		_put(out, "file", mission.data.file_path);
		_put(out, "time", world.sim.time - mission.start_time);
		_open(out, "goals", '[');
		for (size_t i = 0; i < mission.goals.size(); i++) {
			_open(out, "", '{');
				_put(out, "text", mission_goal_text(mission.data.goals[i]));
				_put(out, "state", mission.goals[i] == MissionGoalState::DONE ? "done" : mission.goals[i] == MissionGoalState::FAILED ? "failed" : "pending");
			out += '}';
		}
		out += ']';
	out += '}';
}

static void _put_network(mu::Str& out, const Network& network) {
	constexpr const char* ROLES[] {"none", "server", "joining", "client"};
	_open(out, "network", '{');
	_put(out, "role", ROLES[(int) network.role]);
	_put(out, "error", network.error);
	_put(out, "port", net_is_server(network) ? network.options.port : network.client.address.port);
	_put(out, "player", network.player);
	_open(out, "players", '[');
	for (const auto& player : network.players) {
		_open(out, "", '{');
		_put(out, "id", player.id);
		_put(out, "name", player.name);
		_put(out, "iff", player.iff);
		_put(out, "flies", player.aircraft != 0);
		_put(out, "ping", player.ping);
		_put(out, "kills", player.kills);
		_put(out, "deaths", player.deaths);
		out += '}';
	}
	out += ']';
	_open(out, "chat", '[');
	for (const auto& line : network.chat.log) {
		_put(out, "", line);
	}
	out += ']';
	_put(out, "chat_line", network.chat.is_open ? mu::StrView(network.chat.line) : mu::StrView());
	out += '}';
}

static void _put_weapon(mu::Str& out, mu::StrView key, WeaponKind kind) {
	if (kind == WeaponKind::NONE) {
		_put(out, key, nullptr);
	} else {
		_put(out, key, weapon_spec(kind).name);
	}
}

// {"aircraft":1}, {"ground":4}, {"projectile":0} or null, by index
static void _put_target(const World& world, mu::Str& out, mu::StrView key, ObjectId id) {
	const int aircraft = world_find_aircraft(world, id), ground_obj = world_find_ground_obj(world, id);
	const int projectile = world_find_projectile(world, id);
	if (aircraft == -1 && ground_obj == -1 && projectile == -1) {
		_put(out, key, nullptr);
		return;
	}
	_open(out, key, '{');
	if (aircraft != -1) {
		_put(out, "aircraft", aircraft);
	} else if (ground_obj != -1) {
		_put(out, "ground", ground_obj);
	} else {
		_put(out, "projectile", projectile);
	}
	out += '}';
}

static mu::Str _cmd_state(World& world, const Args&, mu::Str& out) {
	_put(out, "time", world.sim.time);
	_put(out, "wind", world.wind);
	_put(out, "paused", world.sim.paused);
	_put(out, "realistic", world.is_realistic);
	_put(out, "stick_sensitivity", world.input.stick_sensitivity);
	_put(out, "vibration", world.vibration.strength);

	const int player = player_index(world);
	if (player == -1) {
		_put(out, "player", nullptr);
	} else {
		_put(out, "player", player);
	}

	_open(out, "result", '{');
		_put(out, "outcome", flight_outcome_name(world.flight_result.outcome));
		_put(out, "reason", world.flight_result.reason);
		_put(out, "score", world.flight_result.score);
		_put(out, "aircraft_kills", world.flight_result.kills.aircraft);
		_put(out, "ground_kills", world.flight_result.kills.ground_objs);
		_put(out, "time", world.flight_result.time);
		_put(out, "medal", medal_name(world.flight_result.medal));
		_put(out, "points", flight_points_text(world.flight_result));
	out += '}';

	_put_mission(world, out);

	const auto& replay = world.replay;
	_open(out, "replay", '{');
		_put(out, "is_on", replay.is_on);
		_put(out, "time", replay.is_on ? replay.time - replay.begin : 0);
		_put(out, "duration", std::max(replay.end - replay.begin, 0.0));
		_put(out, "speed", replay.is_on ? replay.speed : 0);
	out += '}';
	if (const auto& mode = world.mode; mode.is_running) {
		_open(out, "mode", '{');
			_put(out, "name", mode_name(mode.settings.kind));
			_put(out, "status", mode_status_text(world));
			_put(out, "seconds_left", mode_seconds_left(world));
			_put(out, "wave", mode.wave);
			_put(out, "opponents_left", mode_opponents_left(world));
			_put(out, "base", mode.base);
			_put(out, "facilities", (int) mode.facilities.size());
			_put(out, "facilities_lost", mode.facilities_lost);
			_open(out, "opponents", '['); // indices, of tanks in "ground-objects"
			for (const auto& opponent : mode.opponents) {
				_put(out, "", std::max(world_find_aircraft(world, opponent.id), world_find_ground_obj(world, opponent.id)));
			}
			out += ']';
			if (mode.settings.kind == ModeKind::LESSON) {
				_put(out, "lesson", lesson_name(mode.lesson.kind));
				_put(out, "step", lesson_step_number(mode.lesson));
				if (mode.lesson.kind <= LessonKind::LANDING) {
					_put(out, "target", lesson_target(mode.lesson));
				}
			}
			if (!mode.race.racers.empty()) {
				_open(out, "race", '{');
					_put(out, "gates", (int) mode.race.gates.size());
					_open(out, "racers", '['); // the player is the first one
					for (const auto& racer : mode.race.racers) {
						_open(out, "", '{');
							_put(out, "aircraft", world_find_aircraft(world, racer.id));
							_put(out, "passed", racer.passed);
							_put(out, "next_gate", race_next_gate(mode.race, racer).pos);
							_put(out, "time", racer.time);
							_put(out, "last_lap", racer.last_lap);
							_put(out, "finished", racer.finished);
						out += '}';
					}
					out += ']';
				out += '}';
			}
		out += '}';
	}

	if (const int index = vehicle_index(world); index != -1) {
		const auto& vehicle = world.vehicle;
		_open(out, "vehicle", '{');
			_put(out, "ground_obj", index);
			_put(out, "position", world.ground_objs[index].translation);
			_put(out, "speed", world.ground_objs[index].speed);
			_put(out, "throttle", vehicle.throttle);
			_put(out, "brake", vehicle.brake);
			_put(out, "reverse", vehicle.reverse);
			_put(out, "weapon", vehicle.selected == WeaponKind::NONE ? "none" : weapon_spec(vehicle.selected).name);
			_put(out, "aim", vehicle_aim(world));
		out += '}';
	}

	const auto menu = menu_shown(world);
	_open(out, "menu", '{');
		_put(out, "title", menu.title);
		_open(out, "rows", '[');
		for (const auto& row : menu.rows) {
			_put(out, "", row);
		}
		out += ']';
	out += '}';

	_put_network(out, world.network);

	_open(out, "aircraft", '[');
	for (const auto& aircraft : world.aircrafts) {
		const auto& controls = aircraft.controls;
		const auto attitude = attitude_from_orientation(aircraft.orientation);
		const float ground_y = world_surface_at(world, aircraft.translation).y;

		_open(out, "", '{');
		_put(out, "name", aircraft.aircraft_template.short_name);
		_put(out, "iff", aircraft.iff);
		_put(out, "is_traffic", aircraft.is_traffic);
		_put(out, "is_remote", aircraft.is_remote);
		_open(out, "pilot", '{');
			_put(out, "task", pilot_task_name(aircraft.pilot.order.task)); // none if it's a human
			_put(out, "phase", pilot_phase_name(aircraft.pilot.phase));
			_put(out, "runway", aircraft.pilot.runway.name);
		out += '}';
		_put(out, "position", aircraft.translation);
		_put(out, "velocity", aircraft.velocity);
		_open(out, "attitude", '{');
			_put(out, "heading", attitude.heading);
			_put(out, "pitch", attitude.pitch);
			_put(out, "bank", attitude.bank);
		out += '}';
		_put(out, "angular_velocity", aircraft.angular_velocity);
		_put(out, "buffet", aircraft.forces.buffet);
		_open(out, "controls", '{');
			_put(out, "throttle", controls.throttle);
			_put(out, "afterburner", controls.afterburner);
			_put(out, "elevator", controls.elevator);
			_put(out, "aileron", controls.aileron);
			_put(out, "rudder", controls.rudder);
			_put(out, "trim", controls.trim);
			_put(out, "wheel_brake", controls.wheel_brake);
			_put(out, "gear", controls.gear);
			_put(out, "flap", controls.flap);
			_put(out, "spoiler", controls.spoiler);
			_put(out, "variable_wing", controls.variable_wing);
			_put(out, "nozzle", controls.nozzle);
			_put(out, "reverser", controls.reverser);
			_put(out, "bomb_bay", controls.bomb_bay);
			_put(out, "left_door", controls.left_door);
			_put(out, "right_door", controls.right_door);
			_put(out, "rear_door", controls.rear_door);
			_put(out, "arrester", controls.arrester);
			_put(out, "smoke_selector", controls.smoke_selector); // -1 is all of them
			_open(out, "lights", '{');
				_put(out, "nav", controls.lights.nav);
				_put(out, "beacon", controls.lights.beacon);
				_put(out, "strobe", controls.lights.strobe);
				_put(out, "landing", controls.lights.landing);
			out += '}';
		out += '}';
		_open(out, "turrets", '['); // degrees, heading is +ve to the left as in the files
		for (const auto& turret : aircraft.turrets) {
			_open(out, "", '{');
			_put(out, "by_pilot", turret.by_pilot);
			_put(out, "heading", glm::degrees(turret.actual.x));
			_put(out, "pitch", glm::degrees(turret.actual.y));
			out += '}';
		}
		out += ']';
		_put(out, "engine_speed", aircraft.engine.speed_percent);
		_put(out, "propeller_speed", aircraft_propeller_speed(aircraft));
		_put(out, "fuel", aircraft.mass.fuel); // kg
		_put(out, "airspeed", aircraft_airspeed(aircraft));
		_put(out, "altitude", aircraft_altitude(aircraft, ground_y));
		_put(out, "aoa", aircraft_angle_of_attack(aircraft));
		_put(out, "g", aircraft_load_factor(aircraft));
		_put(out, "on_ground", aircraft_on_ground(aircraft));
		_open(out, "damage", '{');
			_put(out, "taken", aircraft.damage.taken);
			_put(out, "strength", aircraft.damage.strength);
			_put(out, "destroyed", aircraft.damage.destroyed);
			_put(out, "broken", damage_parts_text(aircraft.damage));
			_put(out, "cause", damage_cause_name(aircraft.damage.cause)); // of the last damage
		out += '}';
		_put(out, "visible", aircraft.visible);
		_open(out, "weapons", '{');
			const auto& weapons = aircraft.weapons;
			_put_weapon(out, "selected", weapons.selected);
			_open(out, "counts", '{'); // only what it has, kg for FUEL and SMOKE
			for (int i = 0; i < WEAPON_KINDS; i++) {
				if (weapons.counts[i] > 0) {
					_put(out, weapon_spec((WeaponKind) i).name, weapons.counts[i]);
				}
			}
			out += '}';
			_put_target(world, out, "locked", weapons.locked_target);
			_put(out, "radar_range", weapons.radar_range);
			_put(out, "smoke_on", weapons.smoke_on);
			_put(out, "locked_on", aircraft_is_locked_on(world, aircraft)); // by somebody else
			_put(out, "missile_incoming", aircraft_missile_incoming(world, aircraft) != -1);
			_open(out, "kills", '{');
				_put(out, "aircraft", weapons.kills.aircraft);
				_put(out, "ground_objects", weapons.kills.ground_objs);
			out += '}';
		out += '}';
		out += '}';
	}
	out += ']';

	_open(out, "projectiles", '[');
	for (const auto& projectile : world.projectiles) {
		_open(out, "", '{');
		_put_weapon(out, "weapon", projectile.kind);
		_put(out, "position", projectile.position);
		_put(out, "velocity", projectile.velocity);
		_put_target(world, out, "shooter", projectile.shooter);
		_put_target(world, out, "target", projectile.target);
		out += '}';
	}
	out += ']';

	_put_instruments(world, out);

	_open(out, "camera", '{');
		_put(out, "mode", CAMERA_MODES[(int) world.camera.mode]);
		_put(out, "index", world.camera.camera_index);
		_put(out, "position", world.camera.position);
		_put(out, "target", world.camera.target_pos);
		_put(out, "zoom", world.camera.zoom_multiplier);
		_put(out, "magnification", camera_magnification(world.camera));
		_put(out, "view_target", world.camera.view_target); // index of the aircraft that F9 chose, -1 is the player
		_put(out, "sub_window", world.sub_window.is_open ? CAMERA_MODES[(int) world.sub_window.camera.mode] : "closed");
		_put(out, "yaw", glm::degrees(world.camera.yaw));
		_put(out, "pitch", glm::degrees(world.camera.pitch));
	out += '}';

	_open(out, "scenery", '{');
		_put(out, "name", world.scenery.scenery_template.name);
		_put(out, "starts", world.scenery.start_infos.size());
		_put(out, "viewpoints", world.camera.tower_viewpoints.size());
	out += '}';

	_open(out, "counts", '{');
		_put(out, "aircraft", world.aircrafts.size());
		_put(out, "ground_objects", world.ground_objs.size());
		_put(out, "collisions", world.collisions.size());
	out += '}';

	_open(out, "effects", '{'); // that are visible now
		_put(out, "particles", effects_count_particles(world));
		_put(out, "trail_points", effects_count_trail_points(world));
	out += '}';
	return {};
}

static mu::Str _cmd_step(World& world, const Args& args, mu::Str& out) {
	double count = 1, dt = SIM_DT;
	if (auto err = _parse_num(args[0], 1, 1e6, count); !err.empty()) {
		return err;
	}
	if (args.size() > 1) {
		if (auto err = _parse_num(args[1], 0.0001, 1, dt); !err.empty()) {
			return err;
		}
	}

	// same as the main loop, but with the given time instead of the real one
	world.loop_timer.delta_time = dt;
	for (int i = 0; i < (int) count; i++) {
		sys::events_collect(world);
		shell_update(world);
		sim_advance(world, dt);
		sys::network_update(world);
		if (world.headless) {
			sys::camera_update(world);
			if (shell_is_open(world.shell)) {
				shell_frame_without_picture(world);
			}
			memory_reset_tmp();
		} else {
			render_frame(world);
		}
		sys::sounds_update(world);
		sys::vibration_update(world);
	}

	_put(out, "time", world.sim.time);
	return {};
}

// Whatever a menu shows after the command. Each one takes a frame of the menus, but no simulated time.
static mu::Str _cmd_menu(World& world, const Args& args, mu::Str& out) {
	auto& self = world.shell;
	const mu::StrView what = args.empty() ? mu::StrView("show") : mu::StrView(args[0]);
	const size_t expected = what == "show" ? 1 : what == "set" ? 3 : 2;
	if ((what != "show" && what != "open" && what != "press" && what != "set") || std::max<size_t>(args.size(), 1) != expected) {
		return "expected menu [show | open <screen> | press <label> | set <label> <value>]";
	}
	if (what == "open") {
		const auto screen = shell_screen_find(args[1]);
		if (screen == ShellScreen::COUNT || screen == ShellScreen::NONE) {
			mu::Str names;
			for (int i = 1; i < (int) ShellScreen::COUNT; i++) {
				mu::str_push(names, " {}", shell_screen_name((ShellScreen) i));
			}
			return mu::str_format("no screen '{}', there are{}", args[1], names);
		}
		const bool is_about_flight = screen == ShellScreen::SAVE || screen >= ShellScreen::PAUSE;
		if (is_about_flight && !(self.enabled ? self.in_flight : world.camera.aircraft != nullptr || world.vehicle.id != 0)) {
			return "there is no flight";
		}
		shell_open(world, screen);
	} else if (what != "show") {
		if (!shell_is_open(self)) {
			return "no menu is open";
		}
		self.ui.action = {.is_waiting = true, .label = args[1], .value = args.size() > 2 ? args[2] : mu::Str(), .has_value = args.size() > 2};
	}
	world.loop_timer.delta_time = 0;
	if (shell_is_open(self)) {
		shell_frame_without_picture(world);
		if (what != "open" && what != "show" && !self.ui.action.error.empty()) {
			return self.ui.action.error;
		}
	}
	shell_update(world);
	if (shell_is_open(self)) {
		shell_frame_without_picture(world); // what it looks like now
	}

	_put(out, "screen", shell_screen_name(self.screen));
	_put(out, "in_flight", self.in_flight);
	_put(out, "error", self.error);
	_open(out, "widgets", '[');
	for (const auto& widget : shell_is_open(self) ? self.ui.widgets : mu::Vec<ShellWidget>()) {
		_open(out, "", '{');
		_put(out, "kind", SHELL_WIDGET_KINDS[(int) widget.kind]);
		_put(out, "label", widget.label);
		_put(out, "value", widget.value);
		_put(out, "enabled", widget.enabled);
		_put(out, "focused", widget.focused);
		out += '}';
	}
	out += ']';
	return {};
}

enum class Press { DOWN, UP, BOTH };

static mu::Str _parse_press(mu::StrView str, Press& out) {
	if      (str == "down")  { out = Press::DOWN; }
	else if (str == "up")    { out = Press::UP; }
	else if (str == "press") { out = Press::BOTH; }
	else { return mu::str_format("expected down, up or press, not '{}'", str); }
	return {};
}

static mu::Str _event_push(SDL_Event& event) {
	if (!SDL_PushEvent(&event)) {
		return mu::str_format("the event was lost: {}", SDL_GetError());
	}
	return {};
}

// shortcut: modifiers (shift, ctrl) are keys like others, SDL_GetModState() doesn't see them. Call SDL_SetModState()
// here when the game has key combinations.
static mu::Str _cmd_key(World& world, const Args& args, mu::Str&) {
	Press press;
	if (auto err = _parse_press(args[0], press); !err.empty()) {
		return err;
	}

	mu::Str name = args[1];
	for (int i = 2; i < (int) args.size(); i++) { // Left Shift
		mu::str_push(name, " {}", args[i]);
	}

	SDL_Event event;
	SDL_zero(event); // {} is only for the first member of a union
	event.key.windowID = SDL_GetWindowID(world.sdl_window);
	// by name and not from each other, that would depend on the keyboard layout of the user
	event.key.scancode = SDL_GetScancodeFromName(name.c_str());
	event.key.key = SDL_GetKeyFromName(name.c_str());
	if (event.key.scancode == SDL_SCANCODE_UNKNOWN || event.key.key == SDLK_UNKNOWN) {
		return mu::str_format("no key '{}', the names are the ones of SDL: A, F10, Tab, Left, Space", name);
	}

	if (press != Press::UP) {
		event.type = SDL_EVENT_KEY_DOWN;
		event.key.down = true;
		if (auto err = _event_push(event); !err.empty()) {
			return err;
		}
	}
	if (press != Press::DOWN) {
		event.type = SDL_EVENT_KEY_UP;
		event.key.down = false;
		return _event_push(event);
	}
	return {};
}

static mu::Str _cmd_mouse(World& world, const Args& args, mu::Str&) {
	SDL_Event event;
	SDL_zero(event);

	if (args[0] == "move") {
		double dx, dy;
		if (args.size() != 3) {
			return "expected mouse move <dx> <dy>";
		}
		for (const auto& [str, out] : {std::pair{&args[1], &dx}, std::pair{&args[2], &dy}}) {
			if (auto err = _parse_num(*str, -10000, 10000, *out); !err.empty()) {
				return err;
			}
		}

		static glm::ivec2 pos; // commands are the only thing that moves the mouse
		pos += glm::ivec2(dx, dy);

		event.type = SDL_EVENT_MOUSE_MOTION;
		event.motion.windowID = SDL_GetWindowID(world.sdl_window);
		event.motion.xrel = dx;
		event.motion.yrel = dy;
		event.motion.x = pos.x;
		event.motion.y = pos.y;
		return _event_push(event);
	}

	if (args[0] == "wheel") {
		if (args.size() != 2 || (args[1] != "up" && args[1] != "down")) {
			return "expected mouse wheel up|down";
		}
		event.type = SDL_EVENT_MOUSE_WHEEL;
		event.wheel.windowID = SDL_GetWindowID(world.sdl_window);
		event.wheel.y = args[1] == "up" ? 1 : -1;
		return _event_push(event);
	}

	Press press;
	if (auto err = _parse_press(args[0], press); !err.empty()) {
		return err;
	}
	event.button.windowID = SDL_GetWindowID(world.sdl_window);
	if      (args[1] == "left")   { event.button.button = SDL_BUTTON_LEFT; }
	else if (args[1] == "middle") { event.button.button = SDL_BUTTON_MIDDLE; }
	else if (args[1] == "right")  { event.button.button = SDL_BUTTON_RIGHT; }
	else { return mu::str_format("no mouse button '{}'", args[1]); }

	if (press != Press::UP) {
		event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
		event.button.down = true;
		if (auto err = _event_push(event); !err.empty()) {
			return err;
		}
	}
	if (press != Press::DOWN) {
		event.type = SDL_EVENT_MOUSE_BUTTON_UP;
		event.button.down = false;
		return _event_push(event);
	}
	return {};
}

// A joystick that SDL can't tell from a real one. Only one, and it's the only one that the game sees when it's controlled.
// Everything arrives with the next step, like keys do.
static mu::Str _cmd_joystick(World&, const Args& args, mu::Str&) {
	constexpr int AXES = 6, BUTTONS = 16;
	static SDL_JoystickID id;
	static SDL_Joystick* joystick;

	if (args[0] == "connect") {
		const bool is_controller = args.size() == 2 && args[1] == "controller";
		if (joystick) {
			return "it's already connected";
		}
		if (args.size() > 2 || (args.size() == 2 && !is_controller)) {
			return "expected joystick connect [controller]";
		}
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); // a hidden window never has the focus
		if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
			return mu::str_format("no joysticks: {}", SDL_GetError());
		}
		SDL_VirtualJoystickDesc desc;
		SDL_INIT_INTERFACE(&desc);
		desc.type = is_controller ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_FLIGHT_STICK;
		desc.naxes = is_controller ? SDL_GAMEPAD_AXIS_COUNT : AXES;
		desc.nbuttons = is_controller ? SDL_GAMEPAD_BUTTON_COUNT : BUTTONS;
		desc.nhats = is_controller ? 0 : 1;
		id = SDL_AttachVirtualJoystick(&desc);
		joystick = id == 0 ? nullptr : SDL_OpenJoystick(id);
		return joystick ? "" : mu::str_format("can't connect: {}", SDL_GetError());
	}

	if (joystick == nullptr) {
		return "it isn't connected";
	}
	if (args[0] == "disconnect" && args.size() == 1) {
		SDL_CloseJoystick(joystick);
		joystick = nullptr;
		SDL_DetachVirtualJoystick(id); // the game still has it open until it sees that
		return {};
	}

	if (args.size() != 3) {
		return "expected joystick axis <n> <value>, or joystick hat <x> <y>, or joystick button <n> down|up|press";
	}
	int index;
	if (args[0] == "axis") {
		double value;
		if (auto err = _parse_index(args[1], SDL_GetNumJoystickAxes(joystick), index); !err.empty()) {
			return err;
		}
		if (auto err = _parse_num(args[2], -1, 1, value); !err.empty()) {
			return err;
		}
		SDL_SetJoystickVirtualAxis(joystick, index, std::round(value * 32767));
	} else if (args[0] == "hat") {
		double x, y;
		for (const auto& [str, out] : {std::pair{&args[1], &x}, std::pair{&args[2], &y}}) {
			if (auto err = _parse_num(*str, -1, 1, *out); !err.empty()) {
				return err;
			}
		}
		if (SDL_GetNumJoystickHats(joystick) == 0) {
			return "it has no hat";
		}
		SDL_SetJoystickVirtualHat(joystick, 0, (x > 0 ? SDL_HAT_RIGHT : x < 0 ? SDL_HAT_LEFT : 0) | (y > 0 ? SDL_HAT_UP : y < 0 ? SDL_HAT_DOWN : 0));
	} else if (args[0] == "button") {
		Press press;
		if (auto err = _parse_index(args[1], SDL_GetNumJoystickButtons(joystick), index); !err.empty()) {
			return err;
		}
		if (auto err = _parse_press(args[2], press); !err.empty()) {
			return err;
		}
		if (press != Press::UP) {
			SDL_SetJoystickVirtualButton(joystick, index, true);
			SDL_UpdateJoysticks(); // queue it, otherwise a press is over before SDL looks
		}
		if (press != Press::DOWN) {
			SDL_SetJoystickVirtualButton(joystick, index, false);
		}
	} else {
		return mu::str_format("the joystick can't '{}'", args[0]);
	}
	SDL_UpdateJoysticks();
	return {};
}

// the third argument, if there is one
static mu::Str _parse_attacker(const World& world, const Args& args, ObjectId& attacker) {
	if (args.size() < 3) {
		return {};
	}
	if (args[2] == "vehicle") {
		attacker = world.vehicle.id;
		return {};
	}
	int index;
	if (auto err = _parse_index(args[2], world.aircrafts.size(), index); !err.empty()) {
		return err;
	}
	attacker = world.aircrafts[index].id;
	return {};
}

static mu::Str _cmd_mode(World& world, const Args& args, mu::Str&) {
	if (args[0] == "none") {
		mode_end(world);
		return {};
	}
	ModeSettings settings {};
	if (!mode_from_name(args[0], settings.kind)) {
		return mu::str_format("no mode '{}'", args[0]);
	}
	for (int i = 1; i < (int) args.size(); i++) {
		const auto equals = args[i].find('=');
		const auto key = args[i].substr(0, equals), value = equals == mu::Str::npos ? "" : args[i].substr(equals + 1);
		const struct { mu::StrView key; mu::Str* str; int* integer; bool* flag; float* number; } KEYS[] = {
			{.key = "scenery", .str = &settings.scenery}, {.key = "aircraft", .str = &settings.aircraft},
			{.key = "start", .str = &settings.start}, {.key = "vehicle", .str = &settings.vehicle},
			{.key = "opponent", .str = &settings.opponent}, {.key = "opponents", .integer = &settings.opponents},
			{.key = "wingmen", .integer = &settings.wingmen}, {.key = "wingman-level", .integer = &settings.wingman_level},
			{.key = "opponent-level", .integer = &settings.opponent_level}, {.key = "waves", .integer = &settings.waves},
			{.key = "laps", .integer = &settings.laps}, {.key = "seed", .integer = &settings.seed}, {.key = "runway", .integer = &settings.runway},
			{.key = "missiles", .flag = &settings.missiles}, {.key = "stealth", .flag = &settings.attackers.stealth},
			{.key = "heavy", .flag = &settings.attackers.heavy_bombers}, {.key = "bombs", .flag = &settings.attackers.bombs},
			{.key = "escort", .flag = &settings.attackers.escort}, {.key = "minutes", .number = &settings.minutes},
		};
		const auto it = std::find_if(std::begin(KEYS), std::end(KEYS), [&key](const auto& pair) { return pair.key == key; });
		if (key == "lesson") {
			int lesson = 0;
			while (lesson < (int) LessonKind::COUNT && value != lesson_name((LessonKind) lesson)) {
				lesson++;
			}
			if (lesson == (int) LessonKind::COUNT) {
				return mu::str_format("no lesson '{}'", value);
			}
			settings.lesson = (LessonKind) lesson;
			continue;
		}
		if (it == std::end(KEYS)) {
			return mu::str_format("no key '{}'", key);
		}
		if (it->str) {
			*it->str = value;
			continue;
		}
		double num;
		if (auto err = _parse_num(value, 0, 1000, num); !err.empty()) {
			return err;
		}
		if (it->integer) { *it->integer = num; }
		if (it->flag)    { *it->flag = num != 0; }
		if (it->number)  { *it->number = num; }
	}
	return mode_start(world, settings);
}

static mu::Str _cmd_net(World& world, const Args& args, mu::Str& out) {
	const auto& what = args[0];
	auto& network = world.network;
	const bool plays = net_is_server(network) || net_is_client(network);
	mu::Str error;
	if (what == "host" || what == "join") {
		NetOptions options;
		for (int i = 1; i < (int) args.size(); i++) {
			const auto equals = args[i].find('=');
			const auto key = args[i].substr(0, equals), value = equals == mu::Str::npos ? "" : args[i].substr(equals + 1);
			double port;
			if (equals == mu::Str::npos && what == "join" && i == 1) {
				options.host = args[i];
			} else if (key == "name") {
				options.name = value;
			} else if (key == "bind") {
				options.bind = value;
			} else if (key == "port" && _parse_num(value, 0, 65535, port).empty()) {
				options.port = port;
			} else {
				return mu::str_format("'{}' isn't name=<name>, bind=<ip> or port=<0..65535>", args[i]);
			}
		}
		error = what == "host" ? net_host(world, options) : net_join(world, options);
	} else if (what == "leave") {
		net_leave(world);
	} else if (what == "chat" && args.size() == 2) {
		if (!plays) {
			return "nobody is there";
		}
		net_chat_send(world, args[1]);
	} else if ((what == "kick" || what == "lock") && args.size() >= 2) {
		double number;
		if (error = _parse_num(args[1], 0, 255, number); !error.empty()) {
			return error;
		}
		if (!net_is_server(network)) {
			return "only the server can do that";
		}
		if (what == "lock") {
			net_lock(world, number != 0);
		} else if (!net_kick(world, number)) {
			return mu::str_format("no player {} that could go", number);
		}
	} else if (what != "status") {
		return "expected host, join <host>, leave, chat <text>, kick <player>, lock 0|1 or status";
	}
	_put_network(out, network);
	return error;
}

static mu::Str _cmd_text(World&, const Args& args, mu::Str&) {
	const auto is_rest = [](char c) { return (c & 0xC0) == 0x80; }; // of a letter in UTF-8
	static mu::Vec<mu::Str> letters; // events only point to them
	letters.clear();
	letters.reserve(args[0].size());
	for (size_t i = 0; i < args[0].size();) {
		auto& letter = letters.emplace_back();
		do {
			letter += args[0][i++];
		} while (i < args[0].size() && is_rest(args[0][i]) && letter.size() < 4);
		SDL_Event event {};
		event.type = SDL_EVENT_TEXT_INPUT;
		event.text.text = letter.c_str();
		if (auto err = _event_push(event); !err.empty()) {
			return err;
		}
	}
	return {};
}

static mu::Str _cmd_pilot(World& world, const Args& args, mu::Str&) {
	int index;
	if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
		return err;
	}
	auto& aircraft = world.aircrafts[index];
	PilotOrder order { .task = pilot_task_from_name(args[1]) };
	if (order.task == PilotTask::NONE && args[1] != "none") {
		return mu::str_format("no task '{}'", args[1]);
	}

	for (int i = 2; i < (int) args.size(); i++) {
		const auto equals = args[i].find('=');
		const auto key = args[i].substr(0, equals), value = equals == mu::Str::npos ? "" : args[i].substr(equals + 1);
		const struct { mu::StrView key; float* out; } NUMBERS[] = {
			{"altitude", &order.altitude}, {"speed", &order.speed}, {"heading", &order.heading},
			{"x", &order.position.x}, {"y", &order.position.y}, {"z", &order.position.z},
		};
		bool found = false;
		for (const auto& number : NUMBERS) {
			if (key == number.key) {
				double num;
				if (auto err = _parse_num(value, -1e6, 1e6, num); !err.empty()) {
					return err;
				}
				*number.out = num;
				found = true;
			}
		}
		if (key == "name") {
			order.name = value;
		} else if (key == "aircraft") {
			int target;
			if (auto err = _parse_index(value, world.aircrafts.size(), target); !err.empty()) {
				return err;
			}
			order.target = world.aircrafts[target].id;
		} else if (key == "ground") {
			int target;
			if (auto err = _parse_index(value, world.ground_objs.size(), target); !err.empty()) {
				return err;
			}
			order.target = world.ground_objs[target].id;
		} else if (!found) {
			return mu::str_format("a pilot doesn't know '{}'", args[i]);
		}
	}
	order.heading = glm::radians(order.heading);
	if ((order.task == PilotTask::FORMATION || order.task == PilotTask::COVER) && order.position == glm::vec3{}) {
		order.position = pilot_formation_place_free(world, aircraft.id, order.target);
	}

	if (order.task == PilotTask::NONE) {
		pilot_disengage(aircraft);
	} else {
		if (const auto why = pilot_why_not(world, aircraft, PilotTask::NONE); !why.empty()) {
			return mu::Str(why);
		}
		pilot_command(aircraft, order);
	}
	return {};
}

static mu::Str _cmd_ground(World& world, const Args&, mu::Str& out) {
	_open(out, "ground_objects", '[');
	for (const auto& ground_obj : world.ground_objs) {
		_open(out, "", '{');
		_put(out, "name", ground_obj.ground_obj_template.short_name);
		_put(out, "tag", ground_obj.spawn.tag);
		_put(out, "iff", ground_obj.spawn.iff);
		_put(out, "position", ground_obj.translation);
		_put(out, "heading", glm::degrees(heading_of(ground_obj.angles.front)));
		_put(out, "speed", ground_obj.speed);
		_put(out, "path_points", ground_obj.motion.path.size());
		_put(out, "path_next", ground_obj.motion.path_next);
		_put(out, "destroyed", ground_obj.damage.destroyed);
		out += '}';
	}
	out += ']';
	return {};
}

static mu::Str _cmd_runways(World& world, const Args&, mu::Str& out) {
	auto runways = world.airports.runways;
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (Runway runway; runway_on_ground_obj(world, i, runway)) {
			runways.push_back(runway);
		}
	}
	_open(out, "runways", '[');
	for (const auto& runway : runways) {
		_open(out, "", '{');
		_put(out, "name", runway.name);
		_put(out, "touchdown", runway.touchdown);
		_put(out, "heading", glm::degrees(heading_of(runway.dir)));
		_put(out, "glide", glm::degrees(runway.glide));
		_put(out, "before", runway.before); // metres of it on both sides of the touchdown
		_put(out, "after", runway.after);
		_put(out, "width", runway.width);
		_put(out, "has_ils", runway.has_ils);
		_put(out, "on_ship", runway.carrier_id != 0);
		out += '}';
	}
	out += ']';
	_put(out, "ways_to_runways", world.airports.to_runway.size());
	_put(out, "ways_from_runways", world.airports.from_runway.size());
	return {};
}

static mu::Str _cmd_help(World& world, const Args& args, mu::Str& out);

static const Command COMMANDS[] = {
	{"help", "", 0, 0, "list the commands and what `set` can change", _cmd_help},
	{"state", "", 0, 0, "everything about the world now. SI units, degrees, +y is down", _cmd_state},
	{"step", "<n> [dt]", 1, 2, "run n frames of dt seconds each, 1/60 if not given", _cmd_step},
	{"key", "down|up|press <name>", 2, 5, "keyboard, seen by the next step. press is down and up in one frame", _cmd_key},
	{"text", "<text>", 1, 1, "what somebody types, seen by the next step. For the chat, which opens by its key (F12)", _cmd_text},
	{"mouse", "move <dx> <dy> | down|up|press left|middle|right | wheel up|down", 2, 3, "mouse, seen by the next step", _cmd_mouse},
	{"joystick", "connect [controller] | disconnect | axis <n> <value> | button <n> down|up|press | hat <x> <y>", 1, 3,
		"a virtual joystick or game controller, seen by the next step", _cmd_joystick},
	{"menu", "[show | open <screen> | press <label> | set <label> <value>]", 0, 3,
		"use the menus as a player does, returns the screen and its widgets. The first one gives the Escape key to them", _cmd_menu},
	{"set", "<path> <value>...", 2, 4, "change something at once", _cmd_set},

	{"pilot", "<index> none|circle|straight|heading|go-to|fly-over|route|land|formation|dogfight|cover|ground-attack|bombing [<key>=<value>...]", 2, 12,
		"let the computer fly an aircraft. Keys: altitude, speed, heading, x, y, z, name, aircraft and ground (index of the target). "
		"Without x, y and z a formation has a free place next to its leader", _cmd_pilot},
	{"mode", "none|free-flight|air-combat|endurance|intercept|close-air-support|ground-to-air|race|lesson|landing-practice [<key>=<value>...]", 1, 12,
		"begin a game mode, with the next step. Keys: scenery, aircraft, start, vehicle, opponent (names), opponents, wingmen, "
		"wingman-level, opponent-level, waves, laps, minutes, seed, runway (index in `runways`), lesson (first-flight, landing, stall or dogfight), "
		"and 0 or 1 for missiles, stealth, heavy, bombs, escort", _cmd_mode},
	{"vehicle", "<index>|none", 1, 1, "drive a ground object with the keys in place of an aircraft",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			if (args[0] == "none") {
				vehicle_leave(world);
				return {};
			}
			int index;
			if (auto err = _parse_index(args[0], world.ground_objs.size(), index); !err.empty()) {
				return err;
			}
			return vehicle_enter(world, index) ? "" : "nobody can drive this";
		}},
	{"net", "host [port=<n>] [bind=<ip>] [name=<name>] | join <host[:port]> [name=<name>] | leave | chat <text> | kick <player> | lock 0|1 | status", 1, 4,
		"multiplayer, returns the same as `network` of `state`. Port 0 is any free one, the address is 127.0.0.1 if not given", _cmd_net},
	{"ground-objects", "", 0, 0, "all ground objects of the world, in the order of their indices", _cmd_ground},
	{"runways", "", 0, 0, "all runways, both directions of each, and decks where they are now", _cmd_runways},

	{"list", "aircraft|scenery|starts|ground|missions", 1, 1, "names that spawn, load-scenery, start, spawn-ground and load-mission take",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			mu::Vec<mu::Str> names;
			if      (args[0] == "aircraft") { names = _sorted_names(world.aircraft_templates); }
			else if (args[0] == "scenery")  { names = _sorted_names(world.scenery_templates); }
			else if (args[0] == "ground")   { names = _sorted_names(world.ground_obj_templates); }
			else if (args[0] == "starts") {
				for (const auto& start : world.scenery.start_infos) {
					names.push_back(start.name);
				}
			} else if (args[0] == "missions") {
				for (const auto& path : mission_paths()) {
					names.push_back(mu::Str(mu::file_get_base_name(path)));
				}
			} else {
				return mu::str_format("no list '{}'", args[0]);
			}

			_open(out, "names", '[');
			for (const auto& name : names) {
				_put(out, "", name);
			}
			out += ']';
			return {};
		}},

	{"load-scenery", "<name>", 1, 1, "replace the scenery, aircraft move to its starts",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			const auto it = world.scenery_templates.find(args[0]);
			if (it == world.scenery_templates.end()) {
				return mu::str_format("no scenery '{}'", args[0]);
			}
			world.scenery.scenery_template = it->second;
			world.scenery.should_be_loaded = true;
			sim_load(world);
			return {};
		}},

	{"load-mission", "<path.yfs>", 1, 1, "fly a mission from the beginning, one of assets/mission by its file name too",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			Mission mission;
			if (!mission_from_yfs_file(mission_path_find(args[0]), mission)) {
				return mu::str_format("can't read '{}'", args[0]);
			}
			if (!mission_start(world, mission)) {
				return mu::str_format("'{}' needs a scenery or an aircraft that isn't there", args[0]);
			}
			sim_load(world);
			return {};
		}},

	{"restart-mission", "", 0, 0, "fly the last mission again",
		[](World& world, const Args&, mu::Str&) -> mu::Str {
			if (world.mission.data.scenery.empty() || !mission_start(world, world.mission.data)) {
				return "there was no mission";
			}
			sim_load(world);
			return {};
		}},

	{"save-mission", "<path.yfs>", 1, 1, "save the flight as it is now, load-mission goes on with it",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			if (const auto why_not = mission_why_not_saved(world); !why_not.empty()) {
				return mu::Str(why_not);
			}
			return mission_save(mission_from_world(world), args[0]) ? mu::Str() : mu::str_format("can't write '{}'", args[0]);
		}},

	{"save-replay", "<path.replay>", 1, 1, "write the recording of this flight",
		[](World& world, const Args& args, mu::Str&) -> mu::Str { return replay_save(world, args[0]); }},

	{"load-replay", "<path.replay>", 1, 1, "end the flight and show the one of a file, as `replay start` does",
		[](World& world, const Args& args, mu::Str&) -> mu::Str { return replay_open(world, args[0]); }},

	{"replay", "<command>", 1, 1, "start, stop, play, pause, rewind, fast-rewind, fast-forward, very-fast-forward, begin, end, next-aircraft",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			constexpr std::pair<const char*, ReplayCommand> REPLAY_COMMANDS[] = {
				{"play", ReplayCommand::PLAY}, {"pause", ReplayCommand::PAUSE}, {"rewind", ReplayCommand::REWIND},
				{"fast-rewind", ReplayCommand::FAST_REWIND}, {"fast-forward", ReplayCommand::FAST_FORWARD},
				{"very-fast-forward", ReplayCommand::VERY_FAST_FORWARD}, {"begin", ReplayCommand::TO_BEGIN},
				{"end", ReplayCommand::TO_END}, {"next-aircraft", ReplayCommand::NEXT_AIRCRAFT},
			};
			if (args[0] == "start") {
				return replay_start(world) ? "" : "there is nothing to replay, or it's shown already";
			}
			if (!world.replay.is_on) {
				return "no replay is shown";
			}
			if (args[0] == "stop") {
				replay_stop(world);
				return {};
			}
			for (const auto& [name, command] : REPLAY_COMMANDS) {
				if (args[0] == name) {
					replay_command(world, command);
					return {};
				}
			}
			return mu::str_format("no command '{}'", args[0]);
		}},

	{"start", "<name>", 1, 1, "move the aircraft of the player to a start of the scenery",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			const auto* start = _find_start(world, args[0]);
			if (start == nullptr) {
				return mu::str_format("no start '{}'", args[0]);
			}
			if (world.camera.aircraft == nullptr) {
				return "there is no player";
			}
			aircraft_set_start(*world.camera.aircraft, *start);
			return {};
		}},

	{"spawn", "<aircraft> [start]", 1, 2, "add an aircraft, returns its index. Without a start it takes the one with its index, if any",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			const auto it = world.aircraft_templates.find(args[0]);
			if (it == world.aircraft_templates.end()) {
				return mu::str_format("no aircraft '{}'", args[0]);
			}

			const auto& starts = world.scenery.start_infos;
			const size_t index = world.aircrafts.size();
			const auto* start = args.size() > 1 ? _find_start(world, args[1]) : index < starts.size() ? &starts[index] : nullptr;
			if (args.size() > 1 && start == nullptr) {
				return mu::str_format("no start '{}'", args[1]);
			}

			auto& aircraft = aircraft_add(world, it->second);
			if (start) {
				aircraft_set_start(aircraft, *start);
			}
			sim_load(world);
			_put(out, "index", index);
			return {};
		}},

	{"surface", "<x> <z>", 2, 2, "height, normal and kind of the ground at a place of the world",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			double pos[2];
			for (int i = 0; i < 2; i++) {
				if (auto err = _parse_num(args[i], -1e6, 1e6, pos[i]); !err.empty()) {
					return err;
				}
			}
			const auto ground = scenery_surface_at(world.scenery, pos[0], pos[1]);
			const auto region = ground.region;
			_put(out, "y", ground.y);
			_put(out, "normal", ground.normal);
			_put(out, "area", ground.area == AreaKind::LAND ? "land" : ground.area == AreaKind::WATER ? "water" : "none");
			_put(out, "region", region == FieldID::RUNWAY ? "runway" : region == FieldID::TAXIWAY ? "taxiway"
				: region == FieldID::AIRPORT_AREA ? "airport" : "none");
			return {};
		}},

	{"spawn-ground", "<name> <x> <y> <z>", 4, 4, "add a ground object, returns its index",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			const auto it = world.ground_obj_templates.find(args[0]);
			if (it == world.ground_obj_templates.end()) {
				return mu::str_format("no ground object '{}'", args[0]);
			}
			glm::vec3 pos;
			for (int i = 0; i < 3; i++) {
				double num;
				if (auto err = _parse_num(args[i+1], -1e6, 1e6, num); !err.empty()) {
					return err;
				}
				pos[i] = num;
			}
			world.ground_objs.push_back(ground_obj_new(it->second, transformation_matrix(pos, {})));
			sim_load(world);
			_put(out, "index", world.ground_objs.size()-1);
			return {};
		}},

	{"remove-ground", "<index>", 1, 1, "remove a ground object, the ones after it move down by one",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.ground_objs.size(), index); !err.empty()) {
				return err;
			}
			world.ground_objs[index].should_be_removed = true;
			sim_load(world);
			return {};
		}},

	{"remove", "<index>", 1, 1, "remove an aircraft, the ones after it move down by one",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			world.aircrafts[index].should_be_removed = true;
			sim_load(world);
			return {};
		}},

	{"message", "<text>", 1, 1, "show a line of text to the player for some seconds",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			message_show(world, args[0]);
			return {};
		}},

	{"damage", "<index> <points> [<attacker>]", 2, 3, "damage an aircraft, `state` tells how much it can take. attacker: see damage-ground",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			double points;
			if (auto err = _parse_num(args[1], 0, 1e6, points); !err.empty()) {
				return err;
			}
			ObjectId attacker = 0;
			if (auto err = _parse_attacker(world, args, attacker); !err.empty()) {
				return err;
			}
			aircraft_damage(world, index, points, DamageCause::WEAPON, world.aircrafts[index].translation, attacker);
			return {};
		}},

	{"select-weapon", "<index> <name>", 2, 2, "select a weapon of an aircraft: GUN, AIM9, AIM9X, AIM120, AGM65, RKT, B500, B250, B500HD, FLR, SMOKE, FUEL",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			if (!aircraft_select_weapon(world.aircrafts[index], weapon_kind_find(args[1]))) {
				return mu::str_format("it has no '{}'", args[1]);
			}
			return {};
		}},

	{"load-weapon", "<index> <name> <count> | <index> none", 2, 3, "add weapons as LOADWEPN does, or take off all but the gun. Returns how many had place",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			if (args[1] == "none" && args.size() == 2) {
				aircraft_unload_weapons(world.aircrafts[index]);
				return {};
			}
			double count;
			if (args.size() != 3) {
				return "expected a count";
			}
			if (auto err = _parse_num(args[2], 0, 1e6, count); !err.empty()) {
				return err;
			}
			_put(out, "loaded", aircraft_load_weapon(world.aircrafts[index], args[1], count));
			return {};
		}},

	{"fire", "<index> [name]", 1, 2, "fire or drop one of the selected weapon, or of another one, `fired` is false if it can't now",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			const auto kind = args.size() > 1 ? weapon_kind_find(args[1]) : world.aircrafts[index].weapons.selected;
			if (kind == WeaponKind::NONE) {
				return args.size() > 1 ? mu::str_format("no weapon '{}'", args[1]) : "nothing is selected";
			}
			_put(out, "fired", aircraft_fire_weapon(world, index, kind));
			return {};
		}},

	{"damage-ground", "<index> <points> [<attacker>]", 2, 3, "damage a ground object. attacker: index of an aircraft, or `vehicle`: who gets the kill",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.ground_objs.size(), index); !err.empty()) {
				return err;
			}
			double points;
			if (auto err = _parse_num(args[1], 0, 1e6, points); !err.empty()) {
				return err;
			}
			ObjectId attacker = 0;
			if (auto err = _parse_attacker(world, args, attacker); !err.empty()) {
				return err;
			}
			ground_obj_damage(world, index, points, DamageCause::WEAPON, world.ground_objs[index].translation, attacker);
			return {};
		}},

	{"respawn", "<index>", 1, 1, "begin again with a new aircraft of the same kind, at the last start of this one",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			aircraft_respawn(world, index);
			sim_load(world);
			return {};
		}},

	{"player", "<index>|none", 1, 1, "choose the aircraft that keys control and the camera follows",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			if (args[0] == "none") {
				world.camera.aircraft = nullptr;
				return {};
			}
			int index;
			if (auto err = _parse_index(args[0], world.aircrafts.size(), index); !err.empty()) {
				return err;
			}
			world.camera.aircraft = &world.aircrafts[index];
			return {};
		}},

	{"camera", "orbit|chase|cockpit|tower [i]|external [i]|ils [i]|fixed-angle|fixed-point|variable-point|computer|weapon|bombing|observer",
		1, 2, "look at the aircraft of the player from somewhere else, see CameraMode",
		[](World& world, const Args& args, mu::Str&) -> mu::Str {
			auto& camera = world.camera;
			const auto name = std::find(std::begin(CAMERA_MODES), std::end(CAMERA_MODES), args[0]);
			if (name == std::end(CAMERA_MODES)) {
				return mu::str_format("no camera '{}'", args[0]);
			}
			if (camera.aircraft == nullptr) {
				return "there is no player";
			}

			const auto mode = (CameraMode) (name - std::begin(CAMERA_MODES));
			int index = -1;
			if (mode == CameraMode::Tower || mode == CameraMode::EXCAMERA || mode == CameraMode::ILS) {
				const size_t count = mode == CameraMode::Tower ? camera.tower_viewpoints.size()
					: mode == CameraMode::ILS ? camera_ils_count(world) : camera.aircraft->excameras.size();
				if (auto err = _parse_index(args.size() > 1 ? args[1] : "0", count, index); !err.empty()) {
					return err;
				}
			} else if (args.size() > 1) {
				return mu::str_format("camera {} has no index", args[0]);
			}

			camera.mode = mode;
			camera.camera_index = index;
			return {};
		}},

	{"screenshot", "<path.png>", 1, 1, "draw the world as the last step left it, and save the picture",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			if (args[0].empty()) {
				return "empty path";
			}
			world.loop_timer.delta_time = 0; // the camera must not move
			render_frame(world); // ImGui hides new windows in their first frame
			world.screenshot_path = args[0];
			render_frame(world);
			if (!world.screenshot_path.empty()) {
				world.screenshot_path.clear();
				return mu::str_format("failed to write '{}'", args[0]);
			}
			const auto size = window_drawable_size(world);
			_put(out, "path", args[0]);
			_put(out, "width", size.x);
			_put(out, "height", size.y);
			return {};
		}},

	{"frame-time", "<n>", 1, 1, "draw n frames as fast as possible, returns the milliseconds that one takes",
		[](World& world, const Args& args, mu::Str& out) -> mu::Str {
			double count;
			if (auto err = _parse_num(args[0], 1, 1e4, count); !err.empty()) {
				return err;
			}
			world.loop_timer.delta_time = 0;
			render_frame(world); // drivers upload buffers when they are drawn first
			gpu_wait();
			const auto start = SDL_GetPerformanceCounter();
			for (int i = 0; i < (int) count; i++) {
				render_frame(world);
				gpu_wait();
			}
			_put(out, "ms", 1000.0 * (SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency() / (int) count);
			return {};
		}},

	{"quit", "", 0, 0, "leave the game, same as the end of stdin",
		[](World& world, const Args&, mu::Str&) -> mu::Str {
			signal_fire(world.signals.quit);
			return {};
		}},
};

static mu::Str _cmd_help(World&, const Args&, mu::Str& out) {
	_open(out, "commands", '[');
	for (const auto& command : COMMANDS) {
		_open(out, "", '{');
		_put(out, "name", command.name);
		_put(out, "args", command.args);
		_put(out, "help", command.help);
		out += '}';
	}
	out += ']';

	_open(out, "set", '[');
	for (const auto& property : PROPERTIES) {
		_open(out, "", '{');
		_put(out, "path", property.path);
		_put(out, "values", property.num_values);
		_put(out, "min", property.min);
		_put(out, "max", property.max);
		out += '}';
	}
	out += ']';
	return {};
}

///////////////////////////// loop /////////////////////////////

static mu::Str _run_command(World& world, mu::StrView line, mu::Str& out) {
	Args args;
	if (auto err = _split_line(line, args); !err.empty()) {
		return err;
	}
	if (args.empty()) {
		return "empty command";
	}

	const mu::Str name = args[0];
	args.erase(args.begin());

	for (const auto& command : COMMANDS) {
		if (name != command.name) {
			continue;
		}
		if ((int) args.size() < command.min_args || (int) args.size() > command.max_args) {
			return mu::str_format("usage: {} {}", command.name, command.args);
		}
		return command.run(world, args, out);
	}
	return mu::str_format("unknown command '{}', see `help`", name);
}

void control_begin(World& world) {
	// Only commands change the world, not what the user does to the window.
	// SDL_PushEvent() still works for ignored events.
	for (const auto type : {SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP, SDL_EVENT_TEXT_INPUT, SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP, SDL_EVENT_MOUSE_WHEEL}) {
		SDL_SetEventEnabled(type, false);
	}

	// pictures of the game and not of its debugger, `set settings.debug_ui 1` brings it back
	world.settings.debug_ui = false;
}

mu::Str control_run(World& world, mu::StrView line) {
	mu::Str reply = "{\"ok\":true";
	mu::Str error;
	try {
		error = _run_command(world, line, reply);
	} catch (const std::exception& e) {
		error = e.what();
	}

	if (!error.empty()) {
		reply = "{\"ok\":false";
		_put(reply, "error", error);
	}
	reply += '}';
	return reply;
}

void control_loop(World& world) {
	control_begin(world);

	// shortcut: a visible window freezes while it waits for a command, read stdin in a thread if somebody has to
	// watch it for long
	std::string line;
	while (!signal_handle(world.signals.quit) && std::getline(std::cin, line)) {
		fmt::print("{}\n", control_run(world, line));
		fflush(stdout);
	}
}
