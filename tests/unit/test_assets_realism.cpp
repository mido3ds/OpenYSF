// The files of realism/aircraft, which correct the original ones. See docs/realism.md.
#include <algorithm>
#include <map>
#include <set>
#include <sstream>

#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

#include "src/realism.h"

// "REALPROP 0 CD" -> "REALPROP CD"
static mu::Str _without_engine(const mu::Str& key) {
	return key.starts_with("REALPROP ") ? "REALPROP" + key.substr(key.rfind(' ')) : key;
}

TEST_SUITE(test_assets_realism_files) {
	TEST_NEEDS_ASSETS();
	const auto templates = aircraft_templates_from_dir(assets_path("aircraft"));
	LogCounter logs;
	std::set<mu::Str> original_keys;
	for (const auto& [name, aircraft_template] : templates) {
		for (const auto& line : datmap_from_dat_file(aircraft_template.dat).lines) {
			original_keys.insert(_without_engine(line.key));
		}
		aircraft_dat(aircraft_template, true);
	}
	mu_test(logs.warnings == 0 && logs.errors == 0); // whatever is wrong with one of our files

	std::map<mu::Str, int> files_of;
	for (const auto& path : dir_files(realism_dir() + "/aircraft", "", ".dat")) {
		for (auto [key, value] : datmap_from_dat_file(path).lines) {
			_str_unquote(value);
			files_of[value] += key == "IDENTIFY";
			if (!key.starts_with('#') && (!original_keys.contains(_without_engine(key)) || (key == "IDENTIFY" && !templates.contains(value)))) {
				fmt::print(stderr, "{}: no original file has '{} {}'\n", path, key, key == "IDENTIFY" ? value : "");
				mu_test(false);
			}
		}
	}

	// Nobody has published enough about these, so they fly by their original numbers. tests/realism/airliners_and_heavies.txt says what is missing.
	const std::set<mu::Str> WITHOUT {"TU-160_BLACKJACK"};
	int wrong = 0;
	for (const auto& [name, _] : templates) {
		if (files_of[name] != (WITHOUT.contains(name) ? 0 : 1)) {
			fmt::print(stderr, "{} is in {} files of realism/aircraft\n", name, files_of[name]);
			wrong++;
		}
	}
	mu_test(wrong == 0);
}

///////////////////////////// what each type can do /////////////////////////////

// A line of tests/realism/*.txt, see its README.md. In m, m/s, kg and radians, but the angle of attack in degrees.
struct Performance {
	mu::Str file, line; // for people
	mu::Str what;
	bool is_info;       // printed and not tested
	float weight, altitude;
	float speed = -1;   // -1 -> the best one
	float flap = 0, gear = 0, power = 1;
	bool afterburner = false;
	float nose = 15;    // degrees of angle of attack, higher than that nobody takes off, because the tail would touch the ground
	float wheels = 1e6; // above the ground, for a hover
	float value;
	mu::Str unit;
};

struct TestedType {
	mu::Str file, short_name, name;
	mu::Vec<Performance> performances;
};

[[noreturn]] static void _wrong_line(mu::StrView file, mu::StrView line, mu::StrView why) {
	mu::panic("{}: {} in '{}'", file, why, line);
}

// 26000lb. unit: gets what stands behind the number
static bool _number(const mu::Str& word, float& number, mu::Str& unit) {
	char* end = nullptr;
	number = std::strtof(word.c_str(), &end);
	unit = end;
	return end != word.c_str() && std::isfinite(number);
}

// one of these, or 0. A Mach number depends on where it flies.
static float _unit_scale(mu::StrView unit, float altitude) {
	const std::pair<mu::StrView, float> UNITS[] {
		{"lb", 0.45359237f}, {"kg", 1}, {"t", 1000}, {"ft", 0.3048f}, {"m", 1},
		{"kt", 0.514444f}, {"mph", 0.44704f}, {"km/h", 1 / 3.6f}, {"m/s", 1}, {"M", speed_of_sound_in(air_density_at(altitude))}, {"fpm", 0.00508f},
		{"dps", RADIANS_MAX / 360}, {"deg", 1}, {"g", 1}, {"lb/h", 0.45359237f / 3600}, {"kg/h", 1 / 3600.0f}, {"kg/s", 1},
	};
	for (const auto& [name, scale] : UNITS) {
		if (name == unit) {
			return scale;
		}
	}
	return 0;
}

static Performance _performance_from_line(const mu::Str& file, const mu::Str& line) {
	Performance self { .file = file, .line = line };
	const auto comment = line.find('#');
	if (comment == mu::Str::npos || line.find_first_not_of(" #\r", comment) == mu::Str::npos) {
		_wrong_line(file, line, "no source");
	}
	std::istringstream words(std::string(line.substr(0, comment)));
	std::string what, weight, altitude, speed, configuration, value, more;
	words >> what;
	self.is_info = what == "info";
	if (self.is_info) {
		words >> what;
	}
	words >> weight >> altitude >> speed >> configuration >> value;
	if (value.empty() || words >> more) {
		_wrong_line(file, line, "too few or too many words");
	}
	self.what = what;

	const auto get = [&](const std::string& word, std::initializer_list<mu::StrView> units, mu::Str* unit_out = nullptr) {
		float number = 0;
		mu::Str unit;
		if (!_number(mu::Str(word), number, unit) || std::find(units.begin(), units.end(), mu::StrView(unit)) == units.end()) {
			_wrong_line(file, line, mu::str_tmpf("'{}' is no number with a unit that fits", word));
		}
		if (unit_out) {
			*unit_out = unit;
		}
		return number * _unit_scale(unit, self.altitude);
	};
	self.weight = get(weight, {"lb", "kg", "t"});
	self.altitude = get(altitude, {"ft", "m"});
	if (speed != "-") {
		self.speed = get(speed, {"kt", "mph", "km/h", "m/s", "M"});
	}
	if (what == "stall" || what == "top") {
		self.value = get(value, {"kt", "mph", "km/h", "m/s", "M"}, &self.unit);
	} else if (what == "climb") {
		self.value = get(value, {"fpm", "m/s"}, &self.unit);
	} else if (what == "run") {
		self.value = get(value, {"ft", "m"}, &self.unit);
		self.gear = 1;
	} else if (what == "hover") {
		self.value = get(value, {"ft", "m"}, &self.unit);
	} else if (what == "turn" || what == "roll") {
		self.value = get(value, {"dps"}, &self.unit);
	} else if (what == "aoa") {
		self.value = get(value, {"deg"}, &self.unit);
	} else if (what == "load") {
		self.value = get(value, {"g"}, &self.unit);
	} else if (what == "fuel") {
		self.value = get(value, {"lb/h", "kg/h", "kg/s"}, &self.unit);
	} else {
		_wrong_line(file, line, "nobody knows what to measure");
	}
	if (what != "stall" && what != "top" && what != "climb" && what != "run" && what != "hover" && self.speed < 0) {
		_wrong_line(file, line, "it needs a speed");
	}

	std::istringstream parts(configuration);
	for (std::string part; std::getline(parts, part, ',');) {
		const auto equal = part.find('=');
		float number = 0;
		mu::Str rest;
		const auto name = part.substr(0, equal);
		if (name == "wheels" && equal != std::string::npos) {
			self.wheels = get(part.substr(equal + 1), {"ft", "m"});
			continue;
		}
		if (equal != std::string::npos && (!_number(mu::Str(part.substr(equal + 1)), number, rest) || !rest.empty() || number < 0
				|| number > (name == "nose" ? 30 : 1))) {
			_wrong_line(file, line, "a part is from 0 to 1, and the nose is up by degrees");
		}
		if (part == "ab") {
			self.afterburner = true;
		} else if (part == "takeoff") {
			self.flap = 1;
		} else if (part == "landing") {
			self.flap = self.gear = 1;
		} else if (name == "flap" && equal != std::string::npos) {
			self.flap = number;
		} else if (name == "power" && equal != std::string::npos) {
			self.power = number;
		} else if (name == "nose" && equal != std::string::npos) {
			self.nose = number;
		} else if (part != "clean") {
			_wrong_line(file, line, "nobody knows that configuration");
		}
	}
	return self;
}

static mu::Vec<TestedType> _types_from_files() {
	mu::Vec<TestedType> types;
	for (const auto& path : dir_files(fixture_path("../realism"), "", ".txt")) {
		const auto file = path.substr(path.rfind('/') + 1);
		std::istringstream content(std::string(file_read(path)));
		for (std::string text; std::getline(content, text);) {
			const mu::Str line(text);
			const auto first = line.find_first_not_of(" \t\r");
			if (first == mu::Str::npos || line[first] == '#') {
				continue;
			}
			if (!line.starts_with("TYPE ")) {
				if (types.empty() || types.back().file != file) {
					_wrong_line(file, line, "no TYPE before it");
				}
				types.back().performances.push_back(_performance_from_line(file, line));
				continue;
			}
			const auto quote = line.find('"'), end = line.rfind('"');
			if (quote == mu::Str::npos || end == quote) {
				_wrong_line(file, line, "no name");
			}
			TestedType type { .file = file, .name = line.substr(quote + 1, end - quote - 1) };
			std::istringstream(std::string(line.substr(5, quote - 5))) >> type.short_name;
			for (const auto& other : types) {
				if (other.short_name == type.short_name || other.name == type.name) {
					_wrong_line(file, line, "it's there twice");
				}
			}
			types.push_back(type);
		}
	}
	return types;
}

// Wings that move by themselves are where they are at that speed, see _aircrafts_apply_physics()
static void _sweep_wings(Aircraft& self, float speed) {
	const auto [spread, swept] = std::pair{self.variable_wing_speeds[0], self.variable_wing_speeds[1]};
	const float position = self.auto_variable_wing ? 1 - clamp((speed - spread) / (swept - spread), 0.0f, 1.0f) : 0;
	self.controls.variable_wing = {position, position};
}

static void _configure(Aircraft& self, const Performance& performance) {
	self.controls.flap = {performance.flap, performance.flap};
	self.controls.gear = {performance.gear, performance.gear};
	self.controls.spoiler = {0, 0};
	_sweep_wings(self, 0);
	self.controls.throttle = self.engine.speed_percent = performance.power;
	self.controls.afterburner = performance.afterburner;
	self.engine.burner = performance.afterburner;
	self.rotor.speed = 1;
	float fuel_max = 0, clean = 0;
	mu_test(datmap_get_floats(self.dat, "WEIGFUEL", {&fuel_max}) && datmap_get_floats(self.dat, "WEIGHCLN", {&clean}));
	self.mass.clean = std::min(clean, performance.weight);
	self.mass.fuel = clamp(performance.weight - clean, 1.0f, fuel_max);
	self.mass.load = std::max(performance.weight - self.mass.clean - self.mass.fuel, 0.0f);
}

// The same with a rotor. What it lifts and what it pushes to the front is one thrust, which leans.
static float _climb_by_rotor(const Aircraft& self, const Performance& performance, float speed) {
	const float density = air_density_at(performance.altitude), weight = performance.weight * GRAVITY;
	float low = -30, high = 60;
	for (int i = 0; i < 30; i++) {
		const float climb = (low + high) / 2;
		const glm::vec2 velocity {speed, climb};
		const auto thrust = 0.5f * density * self.rotor.drag_area * glm::length(velocity) * velocity + glm::vec2{0, weight};
		const float along = glm::dot(velocity, glm::normalize(thrust)), across = std::sqrt(std::max(glm::dot(velocity, velocity) - along * along, 0.0f));
		const float needed = helicopter_power_needed(self, glm::length(thrust), across, along, 1e6, density);
		(needed < performance.power * helicopter_power_max(self, density) ? low : high) = climb;
	}
	return low;
}

// m, where all the power is what a hover takes
static float _hover_most(const Aircraft& self, const Performance& performance) {
	const float height = performance.wheels + self.landing_gear.rest_height + self.rotor.height;
	float low = 0, high = 10'000;
	for (int i = 0; i < 30; i++) {
		const float altitude = (low + high) / 2, density = air_density_at(altitude);
		const float needed = helicopter_power_needed(self, performance.weight * GRAVITY, 0, 0, height, density);
		(needed < performance.power * helicopter_power_max(self, density) ? low : high) = altitude;
	}
	return low;
}

// How fast it climbs (m/s) at that speed, while its wings carry so many g. -INFINITY if they can't
static float _climb(Aircraft& self, const Performance& performance, float speed, float load) {
	if (self.rotor.exists) {
		return _climb_by_rotor(self, performance, speed);
	}
	_sweep_wings(self, speed);
	constexpr float HIGH = 1e6; // no cushion of air below it
	const float density = air_density_at(performance.altitude), weight = performance.weight * GRAVITY;
	const float force = 0.5f * density * speed * speed * self.wing_area;
	const float thrust = aircraft_calc_thrust(self, performance.power, performance.afterburner, speed, density);
	const float slope = aircraft_calc_lift_coeff(self, 1) - aircraft_calc_lift_coeff(self, 0);
	float aoa = 0;
	for (int i = 0; i < 30; i++) {
		aoa = ((load * weight - thrust * std::sin(glm::radians(aoa))) / force - aircraft_calc_lift_coeff(self, 0)) / slope;
		aoa = clamp(aoa, -89.0f, 89.0f);
	}
	if (aoa > std::min(self.cl_consts.aoa_crit_pos, self.maneuver.pitch_input_max)) {
		return -INFINITY;
	}
	const float drag = force * aircraft_calc_drag_coeff(self, aoa, speed, density, HIGH);
	return (thrust * std::cos(glm::radians(aoa)) - drag) * speed / weight;
}

static float _climb_best(Aircraft& self, const Performance& performance) {
	float best = -INFINITY;
	for (float speed = 20; speed < 1000; speed += 0.5f) {
		best = std::max(best, _climb(self, performance, speed, 1));
	}
	return best;
}

static float _top_speed(Aircraft& self, const Performance& performance) {
	float top = 0;
	for (float speed = 20; speed < 1000; speed += 0.5f) {
		top = _climb(self, performance, speed, 1) >= 0 ? speed : top;
	}
	return top;
}

static float _load_most(Aircraft& self, const Performance& performance) {
	float low = 0, high = self.crash.load_max / LOAD_BREAKS;
	if (_climb(self, performance, performance.speed, high) >= 0) {
		return high;
	}
	for (int i = 0; i < 30; i++) {
		const float middle = (low + high) / 2;
		(_climb(self, performance, performance.speed, middle) >= 0 ? low : high) = middle;
	}
	return low;
}

static float _fuel_for_level_flight(Aircraft& self, const Performance& performance) {
	auto now = performance;
	float low = 0, high = 1;
	for (int i = 0; i < 30; i++) {
		now.power = (low + high) / 2;
		(_climb(self, now, now.speed, 1) < 0 ? low : high) = now.power;
	}
	self.engine.speed_percent = high;
	self.rotor.power = high * helicopter_power_max(self, air_density_at(performance.altitude));
	return aircraft_fuel_rate(self, performance.speed, air_density_at(performance.altitude));
}

// degrees, in level flight without what the engine lifts
static float _level_aoa(Aircraft& self, const Performance& performance) {
	_sweep_wings(self, performance.speed);
	const float force = 0.5f * air_density_at(performance.altitude) * performance.speed * performance.speed * self.wing_area;
	const float at_0 = aircraft_calc_lift_coeff(self, 0);
	return (performance.weight * GRAVITY / force - at_0) / (aircraft_calc_lift_coeff(self, 1) - at_0);
}

// radians/s, with the stick at its side
static float _roll_rate(Aircraft& self, const Performance& performance) {
	_sweep_wings(self, performance.speed);
	self.forces.dynamic = 0.5f * air_density_at(performance.altitude) * performance.speed * performance.speed * self.wing_area;
	self.forces.weight = performance.weight * GRAVITY;
	return aircraft_turning(self).roll_rate;
}

// From standing with all engines at that power until no wheel touches the ground anymore, m
static float _run(World& world, Aircraft& self, const Performance& performance) {
	mu_test(performance.altitude == 0); // the ground is at the sea
	aircraft_park(self, world_surface_at(world, self.translation));
	self.velocity = self.angular_velocity = {};
	self.controls.wheel_brake = false;
	const auto start = self.translation;

	// Real ones take off at 1.15 times the speed of a stall, or with the angle that their pilots shall not exceed
	const float crit = std::min(self.cl_consts.aoa_crit_pos, self.maneuver.pitch_input_max);
	const float at_0 = aircraft_calc_lift_coeff(self, 0), slope = aircraft_calc_lift_coeff(self, 1) - at_0;
	const float aoa = std::min(performance.nose, (aircraft_calc_lift_coeff(self, crit) / (1.15f * 1.15f) - at_0) / slope);
	const float rotate = 0.95f * std::sqrt(performance.weight * GRAVITY / (0.5f * air_density_at(0) * self.wing_area * (at_0 + slope * aoa)));

	// shortcut: guessed that pilots raise the nose by so much, some hold it longer on the ground
	constexpr float NOSE_UP = 6; // degrees/s
	float in_air = 0, distance = 0, wanted = glm::degrees(self.landing_gear.rest_pitch);
	for (float seconds = 0; seconds < 200; seconds += SIM_DT) {
		const bool pulls = aircraft_airspeed(self) > rotate;
		wanted = pulls ? std::min(wanted + NOSE_UP * (float) SIM_DT, aoa) : wanted;
		const float stick = wanted + 2 * std::max(wanted - aircraft_angle_of_attack(self), 0.0f);
		self.controls.elevator = pulls ? clamp(-stick / self.maneuver.pitch_input_max, -1.0f, 1.0f) : 0;
		self.mass.fuel = std::max(self.mass.fuel, 1.0f);
		fixture_hold_pedals(self);
		sys::_aircrafts_apply_physics(world);
		if (aircraft_on_ground(self)) {
			in_air = 0;
			distance = glm::distance(self.translation, start);
		} else {
			in_air += SIM_DT;
			if (in_air > 0.2f && pulls) {
				return distance;
			}
		}
	}
	return INFINITY;
}

static float _measure(World& world, Aircraft& self, const Performance& performance) {
	_configure(self, performance);
	if (performance.what == "stall") {
		return aircraft_stall_speed(self, air_density_at(performance.altitude));
	}
	if (performance.what == "top") {
		return _top_speed(self, performance);
	}
	if (performance.what == "climb") {
		return performance.speed < 0 ? _climb_best(self, performance) : _climb(self, performance, performance.speed, 1);
	}
	if (performance.what == "hover") {
		return _hover_most(self, performance);
	}
	if (performance.what == "run") {
		return _run(world, self, performance);
	}
	if (performance.what == "fuel") {
		return _fuel_for_level_flight(self, performance);
	}
	if (performance.what == "aoa") {
		return _level_aoa(self, performance);
	}
	if (performance.what == "roll") {
		return _roll_rate(self, performance);
	}
	const float load = _load_most(self, performance);
	return performance.what == "load" ? load : GRAVITY * std::sqrt(std::max(load * load - 1, 0.0f)) / performance.speed;
}

// Every type that has corrected numbers can do what is published for it. To add one see realism/aircraft/README.md and tests/realism/README.md.
// OPENYSF_REALISM_TYPES=f16,f15 looks only at these, and OPENYSF_REALISM_DIR=<directory> takes a copy of realism/, to try many numbers at once.
TEST_SUITE_REALISTIC(test_assets_realism_types) {
	TEST_NEEDS_ASSETS();
	const auto types = _types_from_files();
	if (const char* dir = getenv("OPENYSF_REALISM_DIR")) {
		realism_dir_set(dir);
	}
	std::set<mu::Str> wanted;
	if (const char* names = getenv("OPENYSF_REALISM_TYPES")) {
		std::istringstream parts(names);
		for (std::string name; std::getline(parts, name, ',');) {
			wanted.insert(mu::Str(name));
		}
	}

	const bool takes_all = wanted.empty();

	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
	int mistakes = 0;
	std::set<mu::Str> tested;
	for (const auto& type : types) {
		tested.insert(type.name);
		if (!takes_all && wanted.erase(type.short_name) == 0) {
			continue;
		}
		if (!world.aircraft_templates.contains(type.name)) {
			fmt::print(stderr, "! {}: no aircraft is called '{}'\n", type.file, type.name);
			mistakes++;
			continue;
		}
		world.aircrafts = {aircraft_new(world.aircraft_templates[type.name])};
		sim_advance(world, SIM_DT);
		auto& self = world.aircrafts[0];
		aircraft_unload_weapons(self);
		mu_test(self.is_realistic);

		if (self.rotor.exists) {
			const auto& rotor = self.rotor;
			fmt::print(stderr, "\n{} {}  radius {:.2f} m{}, hover takes {:.0f}% of the power, drag area {:.2f} m2\n", type.short_name, type.name, rotor.radius,
				rotor.is_tandem ? ", two rotors" : "", 100 * rotor.power_hover / rotor.power_max, rotor.drag_area);
		} else {
			self.controls.gear = self.controls.flap = {0, 0};
			const auto& cl = self.cl_consts;
			const auto& cd = self.cd_consts;
			const float lift_max = aircraft_calc_lift_coeff(self, std::min(cl.aoa_crit_pos, self.maneuver.pitch_input_max));
			const float by_lift = cd.induced / (cl.slope * cl.slope), glide = 0.5f / std::sqrt(cd.zero * by_lift);
			fmt::print(stderr, "\n{} {}  CLmax {:.2f}, Cd0 {:.4f}, K {:.3f}, glide {:.1f}, {}\n", type.short_name, type.name, lift_max, cd.zero, by_lift, glide,
				cd.wave_speed_to > 0 ? mu::str_tmpf("waves from Mach {:.2f}, most at {:.2f}", cd.wave_speed_from / SPEED_OF_SOUND_AT_SEA,
					cd.wave_speed_to / SPEED_OF_SOUND_AT_SEA) : mu::str_tmpf("no waves"));
			if (cd.zero < 0.012f || cd.zero > 0.07f || by_lift < 0.03f || by_lift > 0.3f) {
				fmt::print(stderr, "  ? a real wing has Cd0 0.012 to 0.07 and K 0.03 to 0.3\n");
			}
		}
		int count = 0;
		for (const auto& performance : type.performances) {
			const float is = _measure(world, self, performance);
			const float percent = (is / performance.value - 1) * 100, scale = _unit_scale(performance.unit, performance.altitude);
			const bool is_wrong = !(std::abs(percent) < 10) && !performance.is_info;
			fmt::print(stderr, "{} {:75} is {:9.2f} not {:9.2f} {:5} {:+6.1f}%\n", is_wrong ? "!" : performance.is_info ? "i" : " ",
				performance.line.substr(performance.is_info ? 5 : 0, performance.line.find('#') - (performance.is_info ? 5 : 0)).substr(0, 75),
				is / scale, performance.value / scale, performance.unit, percent);
			mistakes += is_wrong;
			count += !performance.is_info;
		}
		if (count < 3) {
			fmt::print(stderr, "! {} has fewer than three lines that are tested\n", type.short_name);
			mistakes++;
		}
		memory_reset_tmp();
	}
	for (const auto& name : wanted) {
		fmt::print(stderr, "! no file of tests/realism has a type '{}'\n", name);
		mistakes++;
	}

	// nobody has corrected numbers that nobody has looked at
	if (takes_all) {
		for (const auto& path : dir_files(realism_dir() + "/aircraft", "", ".dat")) {
			bool is_tested = false;
			for (auto [key, value] : datmap_from_dat_file(path).lines) {
				_str_unquote(value);
				if (key == "IDENTIFY") {
					is_tested |= tested.contains(value);
				}
			}
			if (!is_tested) {
				fmt::print(stderr, "! no file of tests/realism has a type of '{}'\n", path);
				mistakes++;
			}
		}
	}
	mu_test(mistakes == 0);
}

// metres to the right where it leaves the ground, at full throttle, and the most that the propeller pulled
static glm::vec2 _swing(World& world, mu::StrView name, bool pedals) {
	world.aircrafts = {aircraft_new(world.aircraft_templates[mu::Str(name)])};
	sim_advance(world, SIM_DT);
	auto& self = world.aircrafts[0];
	aircraft_unload_weapons(self);
	self.controls.wheel_brake = false;
	self.controls.flap = {0.5f, 0.5f};
	self.controls.throttle = 1;
	const float x = self.translation.x, rotate = 1.2f * aircraft_stall_speed(self, air_density_at(0));
	float most = 0;
	for (int i = 0; i < 90 * 60 && (i < 60 || aircraft_on_ground(self)); i++) {
		self.controls.elevator = aircraft_airspeed(self) > rotate ? -0.9f : 0;
		if (pedals) {
			fixture_hold_pedals(self);
		}
		sys::_aircrafts_apply_physics(world);
		most = std::max(most, std::abs(self.forces.propeller_pull));
	}
	mu_test(!aircraft_on_ground(self));
	return {self.translation.x - x, most};
}

// Who holds no pedals leaves a runway of 45 m with a fighter of the war, and not with a trainer
TEST_SUITE_REALISTIC(test_assets_realism_swing) {
	TEST_NEEDS_ASSETS()

	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
	for (const auto& [name, least, most] : {std::tuple{"P-51_MUSTANG", 23, 1000}, {"SPITFIRE", 23, 1000}, {"CESSNA_172R", 2, 22}, {"C-130_HERCULES", 2, 60}, {"F-16C_FIGHTINGFALCON", 0, 0}}) {
		const auto none = _swing(world, name, false), held = _swing(world, name, true);
		fmt::print(stderr, "{:20} pulls {:.2f}, {:+.1f} m beside, with pedals {:+.1f} m\n", name, none.y, none.x, held.x);
		mu_test(none.x <= -least + 0.1f && none.x >= -most - 0.1f && none.y <= 0.7f);
		mu_test(std::abs(held.x) < 5);
		memory_reset_tmp();
	}
}
