#include "world.h"

constexpr float FEET = 1 / 0.3048f; // in a metre
constexpr float KNOTS = 3600.0f / NAUTICAL_MILE; // in a m/s

///////////////////////////// attitude /////////////////////////////

Attitude attitude_from_orientation(const glm::quat& orientation) {
	const auto angles = local_euler_angles_from_quat(orientation);
	const float heading = std::atan2(angles.front.x, angles.front.z);
	const float pitch = std::asin(glm::clamp(-angles.front.y, -1.0f, 1.0f));
	const glm::vec3 level_right {std::cos(heading), 0, -std::sin(heading)};
	const glm::vec3 level_up = glm::cross(level_right, angles.front);
	const float bank = std::atan2(glm::dot(angles.up, level_right), glm::dot(angles.up, level_up));
	return Attitude {
		.heading = glm::degrees(heading < 0 ? heading + RADIANS_MAX : heading),
		.pitch = glm::degrees(pitch),
		.bank = glm::degrees(bank),
	};
}

glm::quat orientation_from_attitude(const Attitude& self) {
	const float heading = glm::radians(self.heading), pitch = glm::radians(self.pitch), bank = glm::radians(self.bank);
	const glm::vec3 level_front {std::sin(heading), 0, std::cos(heading)};
	const glm::vec3 level_right {std::cos(heading), 0, -std::sin(heading)};
	const glm::vec3 world_up {0, -1, 0};

	const auto front = std::cos(pitch) * level_front + std::sin(pitch) * world_up;
	const auto up = std::cos(bank) * (std::cos(pitch) * world_up - std::sin(pitch) * level_front) + std::sin(bank) * level_right;
	return glm::quat_cast(local_euler_angles_matrix(LocalEulerAngles { .up = up, .front = front }, {}));
}

///////////////////////////// measures /////////////////////////////

constexpr float GAS_CONSTANT = 287.053f; // of air, J/kg/K

// kelvin, https://en.wikipedia.org/wiki/International_Standard_Atmosphere
static float _air_temperature_at(float altitude) {
	return 288.15f - 0.0065f * clamp(altitude, 0.0f, 11000.0f);
}

float speed_of_sound(float altitude) {
	return std::sqrt(1.4f * GAS_CONSTANT * _air_temperature_at(altitude));
}

// The pitot tube measures how much the air is pressed together, and its scale is right at the sea.
// shortcut: no shock wave in front of the tube, it shows up to 4% too much at 1.5 times the speed of sound
float indicated_airspeed(float airspeed, float altitude) {
	const float mach = airspeed / speed_of_sound(altitude);
	const float pressure = air_density_at(altitude) * GAS_CONSTANT * _air_temperature_at(altitude);
	const float pressure_at_sea = air_density_at(0) * GAS_CONSTANT * _air_temperature_at(0);
	const float impact = pressure * (std::pow(1 + 0.2f * mach * mach, 3.5f) - 1);
	return speed_of_sound(0) * std::sqrt(5 * (std::pow(impact / pressure_at_sea + 1, 2 / 7.0f) - 1));
}

FlightData flight_data(const World& world, const Aircraft& self) {
	const auto to_aircraft = glm::inverse(self.orientation);
	const auto attitude = attitude_from_orientation(self.orientation);
	const float altitude = world.scenery.root_fld.base_elevation - self.translation.y;
	const float airspeed = aircraft_airspeed(self);
	const float ground_y = world_surface_at(world, self.translation).y;

	// a ball in a bent tube rolls to where the pilot is pressed to
	constexpr float BALL_ANGLE_MAX = 15;
	const auto felt = to_aircraft * (glm::vec3{0, GRAVITY, 0} - self.acceleration);
	const float ball = glm::degrees(std::atan2(felt.x, std::abs(felt.y)));

	float fuel_max = 0;
	datmap_get_floats(self.dat, "WEIGFUEL", {&fuel_max});

	return FlightData {
		.airspeed = (world.settings.hud.indicated_airspeed ? indicated_airspeed(airspeed, altitude) : airspeed) * KNOTS,
		.mach = airspeed / speed_of_sound(altitude),
		.altitude = altitude * FEET,
		.radio_altitude = std::max(aircraft_altitude(self, ground_y) - self.landing_gear.rest_height, 0.0f) * FEET,
		.vertical_speed = -self.velocity.y * 60 * FEET,
		.load = aircraft_load_factor(self),
		.heading = glm::degrees(angle_wrap(glm::radians(attitude.heading) - world.scenery.root_fld.magnetic_variation)),
		.pitch = attitude.pitch,
		.bank = attitude.bank,
		.turn_rate = glm::degrees(glm::dot(self.angular_velocity, to_aircraft * glm::vec3{0, 1, 0})),
		.slip = clamp(ball / BALL_ANGLE_MAX, -1.0f, 1.0f),
		.throttle = self.controls.throttle,
		.rpm = self.engine.speed_percent,
		.fuel = fuel_max > 0 ? clamp(self.mass.fuel / fuel_max, 0.0f, 1.0f) : 0,
		.direction = glm::length(self.velocity) > 1 ? to_aircraft * glm::normalize(self.velocity) : glm::vec3{0, 0, 1},
	};
}

///////////////////////////// messages /////////////////////////////

void message_show(World& world, mu::StrView text, double seconds) {
	constexpr size_t MESSAGES_MAX = 6;
	auto& messages = world.instruments.messages;
	if (messages.size() >= MESSAGES_MAX) {
		messages.erase(messages.begin());
	}
	messages.push_back(Message { .text = mu::Str(text), .until = world.sim.time + seconds });
}

///////////////////////////// receivers /////////////////////////////

void instruments_ground_obj_removed(Instruments& self, int ground_obj) {
	for (int& station : self.stations) {
		if (station == ground_obj) {
			station = -1;
		} else if (station > ground_obj) {
			station--;
		}
	}
}

std::optional<NavStation> nav_station_tuned(const World& world, NavSource source) {
	return nav_station(world, world.instruments.stations[(int) source], source == NavSource::ADF);
}

NavReading nav_reading_tuned(const World& world, NavSource source) {
	const auto station = nav_station_tuned(world, source);
	const int player = player_index(world);
	if (!station || player == -1) {
		return {};
	}
	// a VOR sends the angles from magnetic north
	const float obs = source == NavSource::ADF ? 0 : glm::radians((float) world.instruments.obs[(int) source]);
	auto reading = nav_reading(*station, world.aircrafts[player].translation, obs + world.scenery.root_fld.magnetic_variation);
	if (source == NavSource::NAV2) {
		reading.glide_slope = {}; // only NAV1 has a receiver for it
	}
	return reading;
}

static mu::Vec<NavStation> _menu_stations(const World& world) {
	const int player = player_index(world);
	const auto& self = world.instruments;
	if (player == -1 || self.current == NavSource::HEADING_BUG) {
		return {};
	}
	return nav_stations(world, world.aircrafts[player].translation, self.current == NavSource::ADF);
}

static int _menu_pages(int stations) {
	return std::max((stations + NAV_MENU_ROWS - 1) / NAV_MENU_ROWS, 1);
}

NavMenu nav_menu(const World& world) {
	constexpr const char* TITLES[] {"NAV1", "NAV2", "ADF"};
	const auto& self = world.instruments;
	if (self.current == NavSource::HEADING_BUG) {
		return NavMenu { .title = mu::str_format("HEADING BUG {:03}", self.heading_bug ? self.heading_bug : 360), .rows = {"7 LEFT", "8 RIGHT"} };
	}

	const auto stations = _menu_stations(world);
	const int pages = _menu_pages(stations.size()), page = std::min(self.menu_page, pages - 1);
	NavMenu menu { .title = TITLES[(int) self.current] };
	if (pages > 1) {
		mu::str_push(menu.title, " {}/{}", page + 1, pages);
	}
	const int player = player_index(world);
	const glm::vec3 pos = player == -1 ? glm::vec3{} : world.aircrafts[player].translation;
	for (int i = 0; i < NAV_MENU_ROWS && page * NAV_MENU_ROWS + i < (int) stations.size(); i++) {
		const auto& station = stations[page * NAV_MENU_ROWS + i];
		menu.rows.push_back(mu::str_format("{} {} {} {:.0f}NM", i + 1, station.name,
			station.kind == NavKind::ILS ? "ILS" : station.kind == NavKind::NDB ? "NDB" : station.has_dme ? "VORDME" : "VOR",
			glm::distance(station.pos, pos) / NAUTICAL_MILE));
	}
	if (pages > 1) {
		menu.rows.push_back("9 MORE");
	}
	menu.rows.push_back(stations.empty() ? "0 NO STATIONS HERE" : "0 NONE");
	return menu;
}

static void _nav_menu_choose(World& world, int digit) {
	auto& self = world.instruments;
	const auto stations = _menu_stations(world);
	const int pages = _menu_pages(stations.size());
	if (self.current == NavSource::HEADING_BUG) {
		return;
	}
	if (digit == 9) {
		self.menu_page = (std::min(self.menu_page, pages - 1) + 1) % pages;
		return;
	}
	const int index = std::min(self.menu_page, pages - 1) * NAV_MENU_ROWS + digit - 1;
	if (digit > NAV_MENU_ROWS || (digit != 0 && index >= (int) stations.size())) {
		return;
	}
	self.stations[(int) self.current] = digit == 0 ? -1 : stations[index].ground_obj;
	self.menu_is_open = false;
}

///////////////////////////// warnings /////////////////////////////

// shortcut: guessed so that 7 g take 12 seconds, 9 g take 6, and -3 g take 4, as healthy pilots tell. YSFLIGHT may differ.
float strain_advance(float strain, float load, float dt) {
	constexpr float LOAD_MAX = 5, LOAD_MIN = -1.5f, RECOVERY = 0.25f;
	if (load > LOAD_MAX) {
		strain += (load - LOAD_MAX) / 24 * dt;
	} else if (load < LOAD_MIN) {
		strain -= (LOAD_MIN - load) / 6 * dt;
	} else {
		strain -= std::copysign(std::min(std::abs(strain), RECOVERY * dt), strain);
	}
	return clamp(strain, -1.0f, 1.0f);
}

bool ground_is_close_ahead(const World& world, const Aircraft& self) {
	constexpr float SECONDS = 5, LANDING_SINK_MAX = 1500 / FEET / 60;
	const bool lands = self.controls.gear.actual > 0.5f && self.velocity.y < LANDING_SINK_MAX;
	if (aircraft_on_ground(self) || lands) {
		return false;
	}
	for (float t = 1; t <= SECONDS; t++) {
		const auto pos = self.translation + self.velocity * t;
		if (world_surface_at(world, pos).y <= pos.y) {
			return true;
		}
	}
	return false;
}

static void _radar_range_update(float& range, const Events& events) {
	constexpr int COUNT = std::size(RADAR_RANGES);
	int index = 0;
	while (index + 1 < COUNT && RADAR_RANGES[index + 1] * NAUTICAL_MILE <= range + 1) {
		index++;
	}
	const int old = index;
	index = events.radar_range_cycle ? (index + 1) % COUNT : clamp(index + events.radar_range_up - events.radar_range_down, 0, COUNT - 1);
	if (index != old) {
		range = RADAR_RANGES[index] * NAUTICAL_MILE;
	}
}

namespace sys {

	void instruments_update(World& world) {
		DEF_SYSTEM

		auto& self = world.instruments;
		const auto& events = world.events;

		// L: NAV1, NAV2, ADF, heading bug, nothing
		if (events.nav_menu) {
			const int next = self.menu_is_open ? (int) self.current + 1 : 0;
			self.menu_is_open = next < (int) NavSource::COUNT;
			self.menu_page = 0;
			if (self.menu_is_open) {
				self.current = (NavSource) next;
			}
		}
		if (events.adf_menu) {
			self.menu_is_open = !(self.menu_is_open && self.current == NavSource::ADF);
			self.menu_page = 0;
			self.current = NavSource::ADF;
		}
		if (events.nav_switch) {
			self.current = self.current == NavSource::NAV1 ? NavSource::NAV2 : NavSource::NAV1;
			self.menu_page = 0;
		}
		if (events.menu_digit && self.menu_is_open) {
			_nav_menu_choose(world, *events.menu_digit);
		}

		// one degree for each press, and if it's held it goes on after a while
		if (events.obs_left != events.obs_right) {
			constexpr int STEPS_BEFORE_REPEAT = 24;
			int* const angle = self.current == NavSource::HEADING_BUG ? &self.heading_bug
				: self.current == NavSource::ADF ? nullptr : &self.obs[(int) self.current];
			if (angle && (self.turn_steps == 0 || self.turn_steps > STEPS_BEFORE_REPEAT)) {
				*angle = mod(*angle + (events.obs_right ? 1 : -1), 360);
			}
			self.turn_steps++;
		} else {
			self.turn_steps = 0;
		}

		self.hud_color = (self.hud_color + events.hud_color_cycle) % (int) std::size(HUD_COLORS);
		self.velocity_vector ^= events.velocity_vector_toggle;

		auto& messages = self.messages;
		messages.erase(std::remove_if(messages.begin(), messages.end(),
			[&](const auto& message) { return message.until <= world.sim.time; }), messages.end());

		self.stall = self.pull_up = false;
		const int player = player_index(world);
		if (player == -1 || world.aircrafts[player].damage.destroyed) {
			self.strain = 0;
			return;
		}
		auto& aircraft = world.aircrafts[player];
		_radar_range_update(aircraft.weapons.radar_range, events);
		self.strain = world.settings.hud.blackout ? strain_advance(self.strain, aircraft_load_factor(aircraft), SIM_DT) : 0;

		// 14 CFR 23.207: early enough to do something against it
		constexpr float STALL_WARNING = 0.9f; // of the critical angle of attack
		const float aoa = aircraft_angle_of_attack(aircraft);
		self.stall = !aircraft_on_ground(aircraft) && aircraft_airspeed(aircraft) > 1 && !aircraft.rotor.exists
			&& (aoa > STALL_WARNING * aircraft.cl_consts.aoa_crit_pos || aoa < STALL_WARNING * aircraft.cl_consts.aoa_crit_neg);
		self.pull_up = ground_is_close_ahead(world, aircraft);
	}

} // namespace sys

///////////////////////////// weapons /////////////////////////////

WeaponsShown weapons_shown(const World& world, const Aircraft& self) {
	const auto& weapons = self.weapons;

	WeaponsShown out {};
	for (int i = 0; i < WEAPON_KINDS; i++) {
		const auto kind = (WeaponKind) i;
		const bool selected = kind == weapons.selected;
		if (kind != WeaponKind::FUEL && (weapons.counts[i] > 0 || selected)) {
			out.items.push_back({.name = weapon_spec(kind).label, .count = weapons.counts[i], .selected = selected});
		}
	}

	if (weapons.selected != WeaponKind::NONE) {
		const auto& spec = weapon_spec(weapons.selected);
		out.radar_mode = weapon_is_bomb(weapons.selected) ? RadarMode::BOMBING
			: spec.seeker == WeaponSeeker::GROUND_OBJECT ? RadarMode::GROUND : RadarMode::AIR;
		out.bullet_speed = weapons.selected == WeaponKind::GUN && weapons.counts[(int) WeaponKind::GUN] > 0 ? spec.speed : 0;
	}

	if (const int i = world_find_aircraft(world, weapons.locked_target); i != -1) {
		const auto& target = world.aircrafts[i];
		out.target = WeaponsShown::Target { .pos = target.translation, .velocity = target.velocity, .name = target.aircraft_template.short_name };
	} else if (const int i = world_find_ground_obj(world, weapons.locked_target); i != -1) {
		const auto& target = world.ground_objs[i];
		out.target = WeaponsShown::Target {
			.pos = target.translation + glm::mat3(local_euler_angles_matrix(target.angles, {})) * target.aim_at,
			.velocity = target.angles.front * target.speed,
			.name = target.ground_obj_template.short_name,
		};
	}
	return out;
}

std::optional<glm::vec3> gun_lead(const glm::vec3& gun_pos, const glm::vec3& gun_velocity, float bullet_speed,
	const glm::vec3& target_pos, const glm::vec3& target_velocity) {
	// as the pilot sees it, the target flies from `from` by `velocity`: |from + velocity * t| = bullet_speed * t
	const auto from = target_pos - gun_pos, velocity = target_velocity - gun_velocity;
	const float a = glm::dot(velocity, velocity) - bullet_speed * bullet_speed;
	const float half_b = glm::dot(from, velocity), c = glm::dot(from, from);
	const float discriminant = half_b * half_b - a * c;
	if (a >= 0 || discriminant < 0) { // it may fly as fast as the bullets
		return {};
	}
	return target_pos + velocity * ((-half_b - std::sqrt(discriminant)) / a);
}
