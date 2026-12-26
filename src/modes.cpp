#include "modes.h"

#include <algorithm>

#include "hud_pen.h"
#include "realism.h"
#include "world.h"
#include "pilot_tasks.h"

// shortcut: distances and times of all modes are guessed, the manual has only the 15 minutes
constexpr float BASE_RADIUS = 6000; // m, what is nearer is a facility of the base
constexpr double WAVE_PAUSE = 8, WAVE_SECONDS = 240; // the next one comes so long after the last one is gone, or began
constexpr double REPLACE_SECONDS = 6;
constexpr int SCORE_PLACE = 100; // for each one that was slower in a race

constexpr struct { ModeKind kind; mu::StrView name; } NAMES[] {
	{ModeKind::FREE_FLIGHT, "free-flight"}, {ModeKind::AIR_COMBAT, "air-combat"}, {ModeKind::ENDURANCE, "endurance"},
	{ModeKind::INTERCEPT, "intercept"}, {ModeKind::CLOSE_AIR_SUPPORT, "close-air-support"},
	{ModeKind::GROUND_TO_AIR, "ground-to-air"}, {ModeKind::RACE, "race"}, {ModeKind::LESSON, "lesson"},
	{ModeKind::LANDING, "landing-practice"},
};

mu::StrView mode_name(ModeKind kind) {
	return std::find_if(std::begin(NAMES), std::end(NAMES), [kind](const auto& pair) { return pair.kind == kind; })->name;
}

bool mode_from_name(mu::StrView name, ModeKind& kind) {
	const auto pair = std::find_if(std::begin(NAMES), std::end(NAMES), [name](const auto& pair) { return pair.name == name; });
	if (pair == std::end(NAMES)) {
		return false;
	}
	kind = pair->kind;
	return true;
}

static bool _has_base(ModeKind kind) {
	return kind == ModeKind::INTERCEPT || kind == ModeKind::CLOSE_AIR_SUPPORT || kind == ModeKind::GROUND_TO_AIR;
}

///////////////////////////// who takes part /////////////////////////////

static ModeRun::Craft _craft_from_dat(const mu::Str& name, const DATMap& dat) {
	ModeRun::Craft out { .name = name, .cruise_speed = 100, .radar_cross_section = 1 };
	// CATEGORY FIGHTER
	out.category = datmap_get_str(dat, "CATEGORY");
	out.has_propeller = dat.map.contains("PROPELLR") || dat.map.contains("NREALPRP");
	// RADARCRS 0.1
	datmap_get_floats(dat, "RADARCRS", {&out.radar_cross_section});
	// REFVCRUS 480kt
	// REFACRUS 10000m
	float altitude = 0;
	datmap_get_floats(dat, "REFVCRUS", {&out.cruise_speed});
	datmap_get_floats(dat, "REFACRUS", {&altitude});
	out.cruise_speed *= std::sqrt(air_density_at(altitude) / air_density_at(0)); // of the same lift at the sea
	return out;
}

static const ModeRun::Craft& _craft_find(const ModeRun& self, const mu::Str& name) {
	const auto it = std::find_if(self.crafts.begin(), self.crafts.end(), [&name](const auto& craft) { return craft.name == name; });
	return it == self.crafts.end() ? self.crafts[0] : *it;
}

// One of the first category that somebody has with the same kind of engine as the player's, else what the player has.
static mu::Str _pick(const ModeRun& self, std::initializer_list<mu::StrView> categories, bool stealth = false) {
	const auto& settings = self.settings;
	if (!settings.opponent.empty()) {
		return settings.opponent;
	}
	const bool has_propeller = !settings.aircraft.empty() && _craft_find(self, settings.aircraft).has_propeller;
	for (const auto category : categories) {
		mu::Vec<const ModeRun::Craft*> found(mu::memory::tmp());
		for (const auto& craft : self.crafts) {
			if (craft.category == category && craft.has_propeller == has_propeller && (craft.radar_cross_section < 0.5f) == stealth) {
				found.push_back(&craft);
			}
		}
		if (!found.empty()) {
			return found[(self.spawned * 7 + settings.seed) % found.size()]->name;
		}
	}
	return !settings.aircraft.empty() ? settings.aircraft : self.crafts[0].name;
}

mu::Str mode_start(World& world, const ModeSettings& settings) {
	ModeRun self { .settings = settings, .is_running = true, .should_be_placed = true };
	auto& s = self.settings;
	s.opponents = clamp(s.opponents, s.kind == ModeKind::RACE ? 0 : 1, 5);
	s.wingmen = clamp(s.wingmen, 0, 2);
	s.wingman_level = clamp(s.wingman_level, 1, 5);
	s.opponent_level = clamp(s.opponent_level, 1, 5);
	s.waves = clamp(s.waves, 1, 100);
	s.laps = clamp(s.laps, 1, 100);
	s.minutes = clamp(s.minutes, 0.1f, 1000.0f);
	s.seed = std::abs(s.seed % 1000);

	const auto current = world.scenery.scenery_template;
	const auto scenery = world.scenery_templates.find(s.scenery);
	if (!s.scenery.empty() && scenery == world.scenery_templates.end()) {
		return mu::str_format("no scenery '{}'", s.scenery);
	}
	if (s.aircraft.empty() && world.camera.aircraft) {
		s.aircraft = world.camera.aircraft->aircraft_template.short_name;
	}
	if (s.kind == ModeKind::GROUND_TO_AIR) {
		s.aircraft.clear();
	} else if (!world.aircraft_templates.contains(s.aircraft)) {
		return mu::str_format("no aircraft '{}'", s.aircraft);
	}
	const bool against_tanks = s.kind == ModeKind::CLOSE_AIR_SUPPORT;
	if (!s.opponent.empty() && !(against_tanks ? world.ground_obj_templates.contains(s.opponent) : world.aircraft_templates.contains(s.opponent))) {
		return mu::str_format("no opponent '{}'", s.opponent);
	}

	for (const auto& [name, aircraft_template] : world.aircraft_templates) {
		self.crafts.push_back(_craft_from_dat(name, aircraft_dat(aircraft_template, world.settings.realistic_flight)));
	}
	std::sort(self.crafts.begin(), self.crafts.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
	if (self.crafts.empty()) {
		return "no aircraft";
	}

	if (against_tanks || s.kind == ModeKind::GROUND_TO_AIR) {
		mu::Vec<mu::Str> names(mu::memory::tmp());
		for (const auto& [name, _] : world.ground_obj_templates) {
			names.push_back(name);
		}
		std::sort(names.begin(), names.end());
		self.tank = s.opponent;
		self.vehicle = s.vehicle;
		bool drives = false;
		for (const auto& name : names) {
			const auto dat = datmap_from_dat_file(world.ground_obj_templates[name].dat);
			// GRNDTYPE TANK
			if (self.tank.empty() && datmap_get_str(dat, "GRNDTYPE") == "TANK") {
				self.tank = name;
			}
			// USERCTRL DRIVE GUN SAM
			const auto can = datmap_get_str(dat, "USERCTRL");
			if (s.vehicle.empty() && vehicle_can_shoot(dat) && !drives) {
				self.vehicle = name;
				drives = vehicle_can_drive(dat); // better than one that only stands there
			}
			if (name == s.vehicle && can.empty()) {
				return mu::str_format("nobody can drive '{}'", name);
			}
		}
		if (against_tanks && self.tank.empty()) {
			return "no ground object is a tank";
		}
		if (!against_tanks && !world.ground_obj_templates.contains(self.vehicle)) {
			return self.vehicle.empty() ? mu::Str("no ground object that the user can control has weapons") : mu::str_format("no ground object '{}'", self.vehicle);
		}
	}

	world.scenery.scenery_template = s.scenery.empty() ? current : scenery->second;
	world.scenery.should_be_loaded = true;
	for (auto& aircraft : world.aircrafts) {
		aircraft.should_be_removed = true;
	}
	vehicle_leave(world);
	mission_end(world);
	world.mode = std::move(self);
	return {};
}

// guns and missiles on the ground of his own team, else they win without the player. All of them for who practices
static void _silence_ground(World& world) {
	for (auto& ground_obj : world.ground_objs) {
		if (ground_obj.id != world.mode.player && (ground_obj.spawn.iff == world.mode.iff || mode_is_practice(world.mode.settings))) {
			for (auto& turret : ground_obj.turrets) {
				turret.weapon.rounds = 0;
			}
		}
	}
}

void mode_judge_combat(World& world, const mu::Vec<ObjectId>& opponents) {
	const auto& player = *world.camera.aircraft;
	auto& self = world.mode;
	self = ModeRun {
		.settings = {.kind = ModeKind::AIR_COMBAT, .scenery = world.scenery.scenery_template.name, .aircraft = player.aircraft_template.short_name},
		.is_running = true,
		.start_time = world.sim.time,
		.player = player.id,
		.iff = player.iff,
	};
	for (const auto id : opponents) {
		self.opponents.push_back({ .id = id });
		self.enemy_iff = world.aircrafts[world_find_aircraft(world, id)].iff;
	}
	world.flight_result.record = record_of_mode(self.settings.kind, self.settings.scenery);
	_silence_ground(world);
}

void mode_end(World& world) {
	lesson_end(world, world.mode.lesson);
	world.mode.is_running = world.mode.should_be_placed = false;
}

///////////////////////////// place them /////////////////////////////

// Another direction for each number, as far from the last ones as possible.
static float _direction(const ModeRun& self, int i) {
	constexpr float GOLDEN = 0.618034f;
	return std::fmod((i + self.settings.seed) * GOLDEN, 1.0f) * RADIANS_MAX;
}

// the ground there, or the deck above it: some islands are ground objects
static GroundSurface _surface(const World& world, const glm::vec3& pos) {
	constexpr float SKY = -10000;
	return world_surface_at(world, {pos.x, SKY, pos.z});
}

// height: metres above the ground and the sea
static glm::vec3 _above(const World& world, const glm::vec3& pos, float height) {
	return {pos.x, std::min(_surface(world, pos).y, 0.0f) - height, pos.z};
}

static StartInfo _in_the_air(const glm::vec3& pos, float heading, float speed) {
	return { .position = pos, .attitude = {-heading, 0, 0}, .speed = speed, .throttle = 0.7f, .landing_gear_is_out = false };
}

static float _speed(const ModeRun& self, const mu::Str& name) {
	return _craft_find(self, name).cruise_speed;
}

static ObjectId _aircraft_place(World& world, const mu::Str& name, const StartInfo& start, int iff) {
	auto& aircraft = aircraft_add(world, world.aircraft_templates[name]);
	aircraft_set_start(aircraft, start);
	aircraft_load(aircraft, world.is_realistic);
	aircraft.iff = iff;
	if (!world.mode.settings.missiles) {
		aircraft_unload_weapons(aircraft); // all but the gun
	}
	return aircraft.id;
}

static void _pilot_set(World& world, ObjectId id, const PilotOrder& order, int level) {
	auto& aircraft = world.aircrafts[world_find_aircraft(world, id)];
	aircraft.pilot = pilot_new(order);
	aircraft.pilot.skill = glm::mix(PILOT_SKILL_MIN, 1.0f, (level - 1) / 4.0f);
	aircraft.pilot.returns_to_base = false;
}

static int _ground_weapons(const Aircraft& self) {
	int count = 0;
	for (const auto kind : {WeaponKind::AGM65, WeaponKind::RKT, WeaponKind::B500, WeaponKind::B250, WeaponKind::B500HD}) {
		count += self.weapons.counts[(int) kind];
	}
	return count;
}

static void _opponent_add(World& world, const mu::Str& name, const StartInfo& start, const PilotOrder& order) {
	auto& self = world.mode;
	const auto id = _aircraft_place(world, name, start, self.enemy_iff);
	_pilot_set(world, id, order, self.settings.opponent_level);
	self.opponents.push_back({ .id = id, .is_armed = _ground_weapons(world.aircrafts.back()) > 0 });
	self.spawned++;
}

// where a new opponent of a dogfight begins
static StartInfo _start_around_player(const World& world, const mu::Str& name) {
	const auto& self = world.mode;
	constexpr float DISTANCE = 9000;
	const int player = world_find_aircraft(world, self.player);
	const auto center = player == -1 ? self.base : world.aircrafts[player].translation;
	const float heading = _direction(self, self.spawned);
	auto pos = _above(world, center + DISTANCE * heading_dir(heading), 1000);
	pos.y = std::min(pos.y, center.y);
	return _in_the_air(pos, heading + RADIANS_MAX / 2, _speed(self, name));
}

static ObjectId _next_target(const World& world) {
	const auto& self = world.mode;
	const int count = self.facilities.size();
	for (int i = 0; i < count; i++) {
		const auto id = self.facilities[(self.spawned * 5 + i) % count];
		if (const int index = world_find_ground_obj(world, id); index != -1 && !world.ground_objs[index].damage.destroyed) {
			return id;
		}
	}
	return 0;
}

static void _wave_of_aircraft(World& world) {
	auto& self = world.mode;
	const auto& settings = self.settings;
	const bool from_ground = settings.kind == ModeKind::GROUND_TO_AIR;
	const float distance = from_ground ? 14000 : 25000, height = from_ground ? 1200 : 2500;
	const float side = _direction(self, self.wave), inbound = side + RADIANS_MAX / 2;
	const auto center = self.base + distance * heading_dir(side);
	const auto right = heading_dir(inbound + RADIANS_MAX / 4);
	const auto place = [&](int i) { return _above(world, center + (float) i * 250.0f * right, height); };

	for (int i = 0; i < settings.opponents; i++) {
		const bool is_heavy = settings.attackers.heavy_bombers && i == 0;
		const auto name = is_heavy ? _pick(self, {"HEAVYBOMBER", "WW2BOMBER", "ATTACKER"}, settings.attackers.stealth)
			: settings.attackers.stealth ? _pick(self, {"ATTACKER", "FIGHTER"}, true)
			: _pick(self, {"ATTACKER", "WW2BOMBER", "FIGHTER", "WW2FIGHTER"});
		const bool at_player = from_ground && i == 0;
		_opponent_add(world, name, _in_the_air(place(i), inbound, _speed(self, name)), {
			.task = is_heavy || settings.attackers.bombs ? PilotTask::BOMBING : PilotTask::GROUND_ATTACK,
			.target = at_player ? self.player : _next_target(world), .speed = 0.8f * _speed(self, name),
		});
	}
	const int escorts = settings.attackers.escort ? 2 : 0;
	const auto first = self.opponents[self.opponents.size() - settings.opponents].id;
	for (int i = 0; i < escorts; i++) {
		const auto name = _pick(self, {"FIGHTER", "WW2FIGHTER"});
		const auto start = _in_the_air(place(-1 - i), inbound, _speed(self, name));
		if (from_ground) { // nobody to fight with
			_opponent_add(world, name, start, {.task = PilotTask::COVER, .target = first, .position = {i == 0 ? -60 : 60, -20, -60}});
			self.opponents.back().only_escorts = true;
		} else {
			_opponent_add(world, name, start, {.task = PilotTask::DOGFIGHT, .target = self.player});
		}
	}
	net_message_show(world, mu::str_tmpf("WAVE {} OF {}: {} ATTACKER{}{} FROM {:03}", self.wave, settings.waves,
		settings.opponents, settings.opponents == 1 ? "" : "S", escorts ? mu::str_tmpf(" AND {} ESCORTS", escorts) : mu::str_tmpf(""),
		nav_compass_degrees(world, side)), 12);
}

// Is all of the way there on land?
static bool _is_drivable(const World& world, const glm::vec3& from, const glm::vec3& to) {
	constexpr int STEPS = 25;
	for (int i = 0; i <= STEPS; i++) {
		const auto pos = glm::mix(from, to, (float) i / STEPS);
		if (scenery_surface_at(world.scenery, pos.x, pos.z).area == AreaKind::WATER) {
			return false;
		}
	}
	return true;
}

// Sceneries for this mode have regions where tanks come from, the others get them from any side that is dry. False if there is none,
// for any wave.
static bool _tank_start(World& world, glm::vec3& start) {
	const auto& self = world.mode;
	constexpr float DISTANCE = 5000, NEAREST = 2000; // m
	mu::Vec<glm::vec3> regions(mu::memory::tmp());
	for (const Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
		for (const auto& region : field->regions) {
			if (region.id == FieldID::ENEMY_TANK_GENERATOR) {
				const auto middle = (region.min + region.max) * 0.5f;
				regions.push_back(glm::vec3(field->transformation * region.transformation * glm::vec4{middle.x, 0, middle.y, 1}));
			}
		}
	}
	const auto nearer = [&](const glm::vec3& pos) { // else they need half an hour
		const auto way = pos - self.base;
		return self.base + way * std::min(DISTANCE / std::max(glm::length(way), 1.0f), 1.0f);
	};
	for (int i = 0; i < (int) regions.size(); i++) {
		start = nearer(regions[(self.wave + self.settings.seed + i) % regions.size()]);
		if (_is_drivable(world, start, self.base)) {
			return true;
		}
	}
	for (float distance = DISTANCE; distance >= NEAREST; distance -= 500) { // small islands
		constexpr int DIRECTIONS = 24;
		for (int i = 0; i < DIRECTIONS; i++) {
			start = self.base + distance * heading_dir(_direction(self, (self.wave + i) % DIRECTIONS));
			if (_is_drivable(world, start, self.base)) {
				return true;
			}
		}
	}
	return false;
}

static void _wave_of_tanks(World& world) {
	auto& self = world.mode;
	glm::vec3 start;
	_tank_start(world, start); // there was one when the mode began
	const float heading = heading_of(self.base - start);
	const auto right = heading_dir(heading + RADIANS_MAX / 4);
	for (int i = 0; i < self.settings.opponents; i++) {
		const auto offset = 40.0f * (float) i * right;
		auto pos = start + offset;
		pos.y = scenery_surface_at(world.scenery, pos.x, pos.z).y;
		auto& tank = world.ground_objs.emplace_back(ground_obj_new(world.ground_obj_templates[self.tank], transformation_matrix(pos, {-heading, 0, 0})));
		tank.spawn.iff = self.enemy_iff;
		tank.spawn.tag = "TANK";
		ground_obj_load(tank);
		tank.motion.path = {pos, self.base + offset};
		tank.motion.path_next = 1;
		self.opponents.push_back({ .id = tank.id });
		self.spawned++;
	}
	net_message_show(world, mu::str_tmpf("WAVE {} OF {}: {} TANK{} FROM {:03.0f}, {:.1f} KM", self.wave, self.settings.waves, self.settings.opponents,
		self.settings.opponents == 1 ? "" : "S", glm::degrees(angle_wrap(heading_of(start - self.base))), glm::distance(start, self.base) / 1000), 12);
}

static void _wave_begin(World& world) {
	auto& self = world.mode;
	// the wrecks of the last one
	for (const auto& opponent : self.opponents) {
		if (const int i = world_find_aircraft(world, opponent.id); i != -1 && world.aircrafts[i].damage.destroyed) {
			world.aircrafts[i].should_be_removed = true;
		}
		if (const int i = world_find_ground_obj(world, opponent.id); i != -1 && world.ground_objs[i].damage.destroyed) {
			world.ground_objs[i].should_be_removed = true;
		}
	}
	self.opponents.erase(std::remove_if(self.opponents.begin(), self.opponents.end(),
		[](const auto& opponent) { return opponent.gone_time > 0; }), self.opponents.end());

	self.wave++;
	self.wave_time = world.sim.time;
	self.settings.kind == ModeKind::CLOSE_AIR_SUPPORT ? _wave_of_tanks(world) : _wave_of_aircraft(world);
}

// where the ground is lowest on the next kilometres
static float _heading_over_low_ground(const World& world, const glm::vec3& pos) {
	constexpr float DISTANCE = 20000, STEP = 1000; // m
	float best = 0, lowest = INFINITY;
	for (float heading = 0; heading < RADIANS_MAX - 0.01f; heading += RADIANS_MAX / 8) {
		float highest = 0;
		for (float distance = STEP; distance <= DISTANCE; distance += STEP) {
			highest = std::max(highest, -_surface(world, pos + distance * heading_dir(heading)).y);
		}
		if (highest < lowest) {
			lowest = highest;
			best = heading;
		}
	}
	return best;
}

static StartInfo _start_of_player(const World& world) {
	const auto& self = world.mode;
	const auto& settings = self.settings;
	if (settings.kind == ModeKind::LESSON && settings.lesson >= LessonKind::STALL) {
		return _in_the_air(_above(world, self.base, 2500), _heading_over_low_ground(world, self.base), _speed(self, settings.aircraft));
	}
	const auto& starts = world.scenery.start_infos;
	const auto it = std::find_if(starts.begin(), starts.end(), [&](const auto& start) { return start.name == settings.start; });
	if (it != starts.end()) {
		return *it;
	}
	if (!settings.start.empty()) {
		mu::log_warning("'{}' has no start '{}'", world.scenery.scenery_template.name, settings.start);
	}
	const bool in_the_air = settings.kind == ModeKind::AIR_COMBAT || settings.kind == ModeKind::ENDURANCE || settings.kind == ModeKind::CLOSE_AIR_SUPPORT;
	if (in_the_air || starts.empty()) {
		return _in_the_air(_above(world, self.base, 2000), 0, _speed(self, settings.aircraft));
	}
	return starts[0];
}

static void _base_find(World& world, const glm::vec3& near) {
	auto& self = world.mode;
	self.base = near;
	if (Runway runway; runway_find_nearest(world, near, 0, false, runway)) {
		self.base = runway.touchdown + 0.5f * (runway.after - runway.before) * runway.dir;
	}
	self.base = _above(world, self.base, 0);
}

// It can't be played on this scenery, the flight goes on without rules.
static void _refuse(World& world, const char* why) {
	mu::log_error("mode '{}' on '{}': {}", mode_name(world.mode.settings.kind), world.scenery.scenery_template.name, why);
	world.mode.error = why;
	message_show(world, why);
	mode_end(world);
}

// The engine holds the speed that it begins with, height is above the ground
static void _begin_in_balance(const World& world, Aircraft& player, float height) {
	const float air_density = air_density_at(world.scenery.root_fld.base_elevation - player.translation.y), speed = player.start.speed;
	player.forces.drag = 0.5f * air_density * speed * speed * player.wing_area
		* aircraft_calc_drag_coeff(player, aircraft_level_aoa(player, air_density), speed, air_density, height);
	pilot_hold_speed(player, pilot_flight_state(world, player), speed, false);
	player.controls.spoiler = {};
	player.start.throttle = player.engine.speed_percent = player.controls.throttle;
}

// The player is as slow there as the computers are, with gear and flaps out, and the engine holds that speed. Returns why he can't land there, or null.
// shortcut: no decks, their way down is too steep for the wheels of real aircraft, see _glide_slope() of the pilots
static const char* _begin_on_final(World& world, Aircraft& player) {
	auto& self = world.mode;
	player.controls.flap = {1, 1};
	player.controls.wheel_brake = false; // or the key that shall stop it releases it
	player.pilot.landing_speed = player.horns.landing_speed;
	const float needed = player.rotor.exists ? 0 : pilot_landing_distance(player, pilot_flight_state(world, player));
	const auto& runways = world.airports.runways;
	const int index = self.settings.runway;
	mu::Vec<Runway> choices;
	if (Runway best; index < 0 && runway_find_nearest(world, player.translation, needed, false, best)) {
		choices.push_back(best);
	}
	for (int i = 0; i < (int) runways.size(); i++) {
		if (index < 0 || index == i) {
			choices.push_back(runways[i]);
		}
	}

	constexpr float DISTANCE = 5000; // m
	constexpr float FAR_TOO_SHORT = 1.5f; // computers want that much more than what the brakes need at least
	const char* why_not = "There is no such runway on land, take another field";
	Runway runway;
	glm::vec3 path, pos;
	for (const auto& choice : choices) {
		runway = choice;
		path = std::cos(runway.glide) * runway.dir + glm::vec3{0, std::sin(runway.glide), 0};
		pos = runway.touchdown - DISTANCE / std::cos(runway.glide) * path - glm::vec3{0, player.landing_gear.rest_height, 0};
		why_not = needed > FAR_TOO_SHORT * runway.after ? "This runway is far too short for this aircraft, take another one"
			: scenery_hides(world.scenery, pos, runway.touchdown) ? "Hills are before this runway, take another one" : nullptr;
		if (!why_not) {
			break;
		}
	}
	if (why_not) {
		return why_not;
	}
	self.base = runway.touchdown;

	const float air_density = air_density_at(world.scenery.root_fld.base_elevation - pos.y);
	const float speed = player.rotor.exists ? 0.5f * pilot_helicopter_cruise_speed(player)
		: std::max(1.3f * aircraft_stall_speed(player, air_density), player.horns.landing_speed);
	// over the ground it goes to the runway, so in the air the nose is a little in the wind
	const auto wind = player.rotor.exists ? glm::vec3{} : wind_steady_at(world, pos);
	const float from_behind = glm::dot(wind, path);
	const auto in_the_air = path * (from_behind + std::sqrt(std::max(speed * speed - glm::length2(wind) + from_behind * from_behind, 0.0f))) - wind;
	aircraft_set_start(player, {
		.position = pos, .attitude = {-heading_of(in_the_air), -std::asin(clamp(in_the_air.y / speed, -1.0f, 1.0f)), 0}, .speed = speed, .iff = player.start.iff,
	});
	if (!player.rotor.exists) {
		_begin_in_balance(world, player, runway.touchdown.y - pos.y);
	}
	return nullptr;
}

// Returns why it can't begin here, or null.
static const char* _lesson_begin(World& world) {
	auto& self = world.mode;
	const auto kind = self.settings.lesson;
	if (kind == LessonKind::LANDING) {
		if (const char* why_not = _begin_on_final(world, *world.camera.aircraft)) {
			return why_not;
		}
	} else if (kind != LessonKind::FIRST_FLIGHT) {
		_begin_in_balance(world, *world.camera.aircraft, 2500);
	}
	if (kind == LessonKind::DOGFIGHT) {
		// shortcut: distances, speed and strength are guessed. He flies straight on at any level, and is slow enough for everybody
		constexpr float AHEAD = 2500, BESIDE = 800, SPEED = 130; // m, m, m/s
		constexpr float STRENGTH = 25; // points, a missile takes 12 of them and he flies on for the gun
		auto& player = *world.camera.aircraft;
		aircraft_unload_weapons(player);
		aircraft_load_weapon(player, "AIM9", 2); // and the gun, so that one press chooses the other
		const float heading = heading_of(player.velocity);
		const auto pos = player.translation + AHEAD * heading_dir(heading) + BESIDE * heading_dir(heading + RADIANS_MAX / 4);
		_opponent_add(world, _pick(self, {"NORMAL", "FIGHTER"}), _in_the_air(pos, heading, SPEED), {.task = PilotTask::STRAIGHT, .speed = SPEED});
		auto& enemy = world.aircrafts.back();
		enemy.damage.strength = STRENGTH;
		aircraft_unload_weapons(enemy); // no flares
		enemy.weapons.gun_rounds = 0;
		for (auto& turret : enemy.turrets) {
			turret.weapon.rounds = 0;
		}
	}
	return lesson_prepare(world, self.lesson, kind, world.aircrafts[world_find_aircraft(world, self.player)],
		self.opponents.empty() ? 0 : self.opponents[0].id) ? nullptr : "This field doesn't begin on a long runway, take another one";
}

static void _place_all(World& world) {
	auto& self = world.mode;
	const auto& settings = self.settings;
	self.start_time = world.sim.time;
	_base_find(world, world.scenery.start_infos.empty() ? glm::vec3{} : world.scenery.start_infos[0].position);

	if (settings.kind == ModeKind::GROUND_TO_AIR) {
		if (!vehicle_place(world, self.vehicle, self.base)) {
			_refuse(world, "This field has no land for a vehicle, take another one");
			return;
		}
		self.player = world.vehicle.id;
		// shortcut: guessed, it can't get out of the way and one missile would end the game
		constexpr float VEHICLE_STRENGTH = 3;
		world.ground_objs[vehicle_index(world)].damage.strength *= VEHICLE_STRENGTH;
	} else {
		const auto start = _start_of_player(world);
		self.iff = std::max(start.iff, 0);
		self.player = _aircraft_place(world, settings.aircraft, start, self.iff);
		world.camera.aircraft = &world.aircrafts.back();
		if (start.speed == 0) {
			_base_find(world, start.position);
		}
	}
	self.enemy_iff = self.iff == 1 ? 0 : 1;
	if (settings.kind != ModeKind::FREE_FLIGHT) {
		_silence_ground(world);
	}
	if (settings.kind == ModeKind::LANDING) {
		if (const char* why_not = _begin_on_final(world, *world.camera.aircraft)) {
			_refuse(world, why_not);
			return;
		}
	}

	if (_has_base(settings.kind)) {
		for (auto& other : world.ground_objs) {
			if (other.id != self.player && other.spawn.iff == self.iff && other.can_be_target && other.visible && other.race_gate_radius == 0
				&& other.motion.path.empty() && glm::distance(other.translation, self.base) < BASE_RADIUS) {
				self.facilities.push_back(other.id);
			}
		}
		self.wave_time = world.sim.time;
		if (self.facilities.empty()) {
			_refuse(world, "This field has nothing to defend, take another one");
			return;
		}
		if (glm::vec3 start; settings.kind == ModeKind::CLOSE_AIR_SUPPORT && !_tank_start(world, start)) {
			_refuse(world, "Tanks can't drive to the base of this field, take another one");
			return;
		}
	}

	const int player = world_find_aircraft(world, self.player);
	for (int i = 0; i < settings.wingmen && !settings.aircraft.empty(); i++) {
		const glm::vec3 place {i == 0 ? 70 : -70, 10, -60};
		const auto& leader = world.aircrafts[player];
		const float heading = heading_of(aircraft_angles(leader).front);
		const auto in_formation = leader.translation + glm::mat3(transformation_matrix({}, {-heading, 0, 0})) * place;
		const bool is_parked = glm::length(leader.velocity) < 1;
		const auto pos = is_parked ? _above(world, in_formation, 600) : in_formation;
		const auto id = _aircraft_place(world, settings.aircraft,
			_in_the_air(pos, heading, is_parked ? _speed(self, settings.aircraft) : glm::length(leader.velocity)), self.iff);
		_pilot_set(world, id, {.task = PilotTask::COVER, .target = self.player, .position = place}, settings.wingman_level);
	}

	if (settings.kind == ModeKind::AIR_COMBAT || settings.kind == ModeKind::ENDURANCE) {
		const float heading = heading_of(aircraft_angles(world.aircrafts[player]).front);
		const bool is_flying = glm::length(world.aircrafts[player].velocity) > 1;
		for (int i = 0; i < settings.opponents; i++) { // no references, World::aircrafts moves
			const auto name = _pick(self, {"FIGHTER", "WW2FIGHTER"});
			auto start = _start_around_player(world, name);
			if (is_flying) { // they meet head-on
				const auto ahead = world.aircrafts[player].translation + 8000.0f * heading_dir(heading) + 300.0f * (float) i * heading_dir(heading + RADIANS_MAX / 4);
				start.position = _above(world, ahead, 500);
				start.position.y = std::min(start.position.y, world.aircrafts[player].translation.y);
				start.attitude = {-(heading + RADIANS_MAX / 2), 0, 0};
			}
			_opponent_add(world, name, start, {.task = PilotTask::DOGFIGHT, .target = self.player});
		}
	} else if (settings.kind == ModeKind::RACE) {
		const auto start = world.aircrafts[player].translation;
		const auto front = aircraft_angles(world.aircrafts[player]).front;
		if (!race_prepare(world, self.race, start, front)) {
			_refuse(world, "This field has no gates for a race, take another one");
			return;
		}
		for (size_t i = 0; i < self.race.gates.size(); i++) {
			constexpr float SPACE = 150; // metres on both sides, for whoever flies low from gate to gate
			const auto &from = self.race.gates[i].pos, &to = self.race.gates[(i+1) % self.race.gates.size()].pos;
			nature_clear(world.scenery.nature, {from.x, from.z}, {to.x, to.z}, SPACE);
		}
		self.race.laps = settings.laps;
		self.race.racers = {{ .id = self.player }};
		for (int i = 0; i < settings.opponents; i++) {
			const auto name = settings.opponent.empty() ? settings.aircraft : settings.opponent;
			const auto side = (i % 2 == 0 ? 1.0f : -1.0f) * 80.0f * (float) (i / 2 + 1) * heading_dir(heading_of(front) + RADIANS_MAX / 4);
			constexpr float SPEED_MAX = 130; // m/s, gates are too near to each other for the turns of faster ones
			float speed = std::min(_speed(self, name), SPEED_MAX) * (0.65f + 0.07f * settings.opponent_level);
			auto pos = start + side;
			pos.y = -self.race.altitude;
			const auto id = _aircraft_place(world, name, _in_the_air(pos, heading_of(front), speed), self.iff);
			if (auto& aircraft = world.aircrafts.back(); aircraft.is_realistic) {
				// slower the real wings of many jets don't carry the bank that it turns with, see FLY_OVER, and it misses the gates by wide turns
				constexpr float TURNS = 1.7f; // times the stall speed
				speed = std::max(speed, TURNS * aircraft_stall_speed(aircraft, air_density_at(world.scenery.root_fld.base_elevation - pos.y)));
				aircraft.start.speed = speed;
			}
			self.race.racers.push_back({ .id = id });
			_pilot_set(world, id, race_order(self.race, self.race.racers.back(), speed), settings.opponent_level);
		}
	} else if (settings.kind == ModeKind::LESSON) {
		if (const char* why_not = _lesson_begin(world)) {
			_refuse(world, why_not);
			return;
		}
	}
	mu::log_info("mode '{}' begins, base at {:.0f} {:.0f} with {} facilities", mode_name(settings.kind), self.base.x, self.base.z, self.facilities.size());
}

///////////////////////////// rules /////////////////////////////

int mode_opponents_left(const World& world) {
	int left = 0;
	for (const auto& opponent : world.mode.opponents) {
		left += opponent.gone_time == 0 && !opponent.only_escorts;
	}
	return left;
}

float mode_seconds_left(const World& world) {
	const auto& self = world.mode;
	return std::max(self.settings.minutes * 60 - (world.sim.time - self.start_time), 0.0);
}

static void _finish(World& world, FlightOutcome outcome, const mu::Str& reason) {
	mode_end(world);
	flight_finish(world, outcome, reason);
}

static void _result_update(World& world) {
	const auto& self = world.mode;
	auto& result = world.flight_result;
	if (const int player = world_find_aircraft(world, self.player); player != -1) {
		const auto& kills = world.aircrafts[player].weapons.kills;
		result.kills = {kills.aircraft, kills.ground_objs};
	} else {
		for (const auto& event : world.damage_events) {
			if (event.time == world.sim.time && event.kind == DamageEventKind::DESTROYED && event.attacker == self.player
				&& (event.is_aircraft ? world.aircrafts[event.index].iff : world.ground_objs[event.index].spawn.iff) != self.iff) {
				(event.is_aircraft ? result.kills.aircraft : result.kills.ground_objs)++;
			}
		}
	}
	result.score = flight_score(result);
	result.time = world.sim.time - self.start_time;
}

// Who of them is gone: destroyed, or went away without weapons.
static void _opponents_update(World& world) {
	auto& self = world.mode;
	for (auto& opponent : self.opponents) {
		if (opponent.gone_time > 0) {
			continue;
		}
		if (const int i = world_find_ground_obj(world, opponent.id); i != -1) {
			opponent.gone_time = world.ground_objs[i].damage.destroyed ? world.sim.time : 0;
			continue;
		}
		const int i = world_find_aircraft(world, opponent.id);
		if (i == -1 || world.aircrafts[i].damage.destroyed) {
			opponent.gone_time = std::max(world.sim.time, SIM_DT);
			continue;
		}
		auto& aircraft = world.aircrafts[i];
		constexpr float FAR = 30000;
		const bool goes = aircraft.pilot.order.task == PilotTask::GO_TO
			|| (opponent.only_escorts ? mode_opponents_left(world) == 0 : opponent.is_armed && _ground_weapons(aircraft) == 0);
		if (!goes) {
			continue;
		}
		if (aircraft.pilot.order.task != PilotTask::GO_TO) {
			const auto away = normalize_or_zero(glm::vec3{aircraft.translation.x - self.base.x, 0, aircraft.translation.z - self.base.z});
			pilot_command(aircraft, {.task = PilotTask::GO_TO, .position = self.base + 2 * FAR * away, .altitude = 3000});
		} else if (glm::distance(aircraft.translation, self.base) > FAR) {
			aircraft.should_be_removed = true;
		}
	}
}

static void _replace_opponents(World& world) {
	auto& self = world.mode;
	for (auto& opponent : self.opponents) {
		if (opponent.gone_time == 0 || world.sim.time < opponent.gone_time + REPLACE_SECONDS) {
			continue;
		}
		const int i = world_find_aircraft(world, opponent.id);
		if (i == -1) {
			continue;
		}
		self.spawned++;
		aircraft_set_start(world.aircrafts[i], _start_around_player(world, world.aircrafts[i].aircraft_template.short_name));
		aircraft_respawn(world, i);
		auto& fresh = world.aircrafts[i];
		if (!self.settings.missiles) {
			aircraft_unload_weapons(fresh);
		}
		opponent = { .id = fresh.id };
		net_message_show(world, "ANOTHER OPPONENT COMES");
	}
}

static bool _has_stopped(const Aircraft& self) {
	return aircraft_on_ground(self) && glm::length(self.velocity - self.deck_velocity) < 0.5f;
}

static void _base_update(World& world) {
	auto& self = world.mode;
	const bool is_over = mode_seconds_left(world) == 0;
	const int left = mode_opponents_left(world);
	const bool all_gone = left == 0 && self.wave == self.settings.waves;
	if (all_gone || is_over) {
		const auto& kills = world.flight_result.kills;
		if (kills.aircraft + kills.ground_objs == 0) { // he only looked on
			_finish(world, FlightOutcome::FAILURE, "THE BASE STANDS, BUT YOU STOPPED NOBODY");
		} else {
			_finish(world, FlightOutcome::SUCCESS, all_gone ? "THE BASE IS SAFE, ALL ATTACKERS ARE GONE" : "THE BASE IS SAFE");
		}
		return;
	}
	double gone_time = self.wave_time;
	for (const auto& opponent : self.opponents) {
		gone_time = std::max(gone_time, opponent.gone_time);
	}
	const double now = world.sim.time;
	if (self.wave < self.settings.waves && ((left == 0 && now > gone_time + WAVE_PAUSE) || (self.wave > 0 && now > self.wave_time + WAVE_SECONDS))) {
		_wave_begin(world);
		return;
	}

	self.facilities_lost = 0;
	for (const auto id : self.facilities) {
		const int i = world_find_ground_obj(world, id);
		self.facilities_lost += i == -1 || world.ground_objs[i].damage.destroyed;
	}
	if (self.facilities_lost * 2 > (int) self.facilities.size()) {
		_finish(world, FlightOutcome::FAILURE, "TOO MUCH OF THE BASE IS DESTROYED");
		return;
	}
	if (self.settings.kind == ModeKind::CLOSE_AIR_SUPPORT) {
		constexpr float INSIDE = 300; // m
		for (const auto& opponent : self.opponents) {
			const int i = world_find_ground_obj(world, opponent.id);
			if (opponent.gone_time == 0 && i != -1 && glm::distance(world.ground_objs[i].translation, self.base) < INSIDE) {
				_finish(world, FlightOutcome::FAILURE, "TANKS ARE IN THE BASE");
				return;
			}
		}
	}
}

// Until he's down and slow, he may fly around as often as he wants
static void _practice_update(World& world, const Aircraft& player) {
	constexpr float SLOW = 10, FAR = 15000; // m/s, m
	const auto& landing = world.landing;
	if (aircraft_on_ground(player) && glm::length(player.velocity - player.deck_velocity) < SLOW && landing.touches == 0) { // he has been told how it was
		if (landing.text.empty() || landing.on_runway) { // it's empty for the autopilot
			_finish(world, FlightOutcome::SUCCESS, "LANDED SAFELY");
		} else {
			_finish(world, FlightOutcome::FAILURE, "YOU MISSED THE RUNWAY");
		}
	} else if (glm::distance(player.translation, world.mode.base) > FAR) {
		_finish(world, FlightOutcome::FAILURE, "YOU FLEW AWAY");
	}
}

static void _rules_update(World& world) {
	auto& self = world.mode;
	const auto kind = self.settings.kind;
	if (kind == ModeKind::GROUND_TO_AIR) {
		const int vehicle = world_find_ground_obj(world, self.player);
		if (vehicle == -1 || world.ground_objs[vehicle].damage.destroyed) {
			_finish(world, FlightOutcome::FAILURE, "YOUR VEHICLE IS DESTROYED");
			return;
		}
	} else {
		const int player = world_find_aircraft(world, self.player);
		if (player == -1 || world.aircrafts[player].damage.destroyed) {
			const bool by_weapon = player != -1 && world.aircrafts[player].damage.cause == DamageCause::WEAPON;
			_finish(world, FlightOutcome::FAILURE, by_weapon ? "YOU WERE SHOT DOWN" : "YOU CRASHED");
			return;
		}
		self.has_flown |= !aircraft_on_ground(world.aircrafts[player]) && aircraft_altitude(world.aircrafts[player],
			world_surface_at(world, world.aircrafts[player].translation).y) > 30;
	}
	const bool has_landed = self.has_flown && _has_stopped(world.aircrafts[world_find_aircraft(world, self.player)]);

	_opponents_update(world);
	if (_has_base(kind)) {
		_base_update(world);
	} else if (kind == ModeKind::FREE_FLIGHT || kind == ModeKind::LESSON) {
		auto& lesson = self.lesson;
		if (kind == ModeKind::LESSON) {
			lesson_update(world, lesson, world.aircrafts[world_find_aircraft(world, self.player)]);
			if (lesson.outcome != FlightOutcome::NONE) {
				_finish(world, lesson.outcome, lesson.reason);
				return;
			}
		}
		if (has_landed && kind == ModeKind::LESSON && lesson.kind == LessonKind::LANDING && !world.landing.on_runway) {
			_finish(world, FlightOutcome::FAILURE, "YOU MISSED THE RUNWAY");
		} else if (has_landed) {
			_finish(world, FlightOutcome::SUCCESS, "LANDED SAFELY");
		}
	} else if (kind == ModeKind::LANDING) {
		_practice_update(world, world.aircrafts[world_find_aircraft(world, self.player)]);
	} else if (kind == ModeKind::AIR_COMBAT) {
		if (mode_opponents_left(world) == 0) {
			_finish(world, FlightOutcome::SUCCESS, "ALL ENEMIES ARE SHOT DOWN");
		}
	} else if (kind == ModeKind::ENDURANCE) {
		if (mode_seconds_left(world) > 0) {
			_replace_opponents(world);
		} else if (mode_opponents_left(world) == 0 && has_landed) {
			_finish(world, FlightOutcome::SUCCESS, "YOU SURVIVED AND LANDED");
		}
	} else if (kind == ModeKind::RACE) {
		auto& race = self.race;
		race_update(world, race);
		if (race.racers[0].finished) {
			const int place = race_place(race, 0), count = race.racers.size();
			world.flight_result.points.place = SCORE_PLACE * (count - place);
			_finish(world, FlightOutcome::SUCCESS, mu::str_format("{} LAP{} IN {}, BEST {}, PLACE {} OF {}", race.laps, race.laps == 1 ? "" : "S",
				race_time_text(race.racers[0].time), race_time_text(race.racers[0].best_lap), place, count));
		}
	}
}

///////////////////////////// show them /////////////////////////////

mu::Str mode_status_text(const World& world) {
	const auto& self = world.mode;
	if (!self.is_running || self.should_be_placed || world.replay.is_on) { // it only knows how the flight ended
		return "";
	}
	const int left = mode_opponents_left(world), seconds = std::ceil(mode_seconds_left(world));
	const auto time = mu::str_format("{}:{:02d}", seconds / 60, seconds % 60);
	const auto kind = self.settings.kind;
	if (_has_base(kind)) {
		return mu::str_format("WAVE {}/{}  ENEMIES {}  BASE {}/{}  {}", self.wave, self.settings.waves, left,
			self.facilities.size() - self.facilities_lost, self.facilities.size(), time);
	}
	switch (kind) {
	case ModeKind::AIR_COMBAT: return mu::str_format("ENEMIES {}", left);
	case ModeKind::ENDURANCE:
		return seconds > 0 ? mu::str_format("{}  KILLS {}", time, world.flight_result.kills.aircraft)
			: left > 0 ? mu::str_format("SHOOT DOWN THE LAST {}", left) : mu::Str("NOW LAND");
	case ModeKind::RACE: return race_status_text(self.race);
	case ModeKind::LESSON: return lesson_status_text(world, self.lesson);
	default: return "";
	}
}

void mode_draw(World& world, const HudPen& pen) {
	const auto text = mode_status_text(world);
	if (text.empty()) {
		return;
	}
	pen_text(pen, text, {0, 0.95f}, 0.04f, PenAlign::CENTER); // above the damage, and beside the weapons
	if (world.mode.settings.kind == ModeKind::RACE) {
		race_draw(world, world.mode.race, pen);
	} else if (world.mode.settings.kind == ModeKind::LESSON) {
		lesson_draw(world, world.mode.lesson, pen);
	}
}

namespace sys {

	void mode_load(World& world) {
		DEF_SYSTEM

		auto& self = world.mode;
		if (!self.should_be_placed) {
			return;
		}
		self.should_be_placed = false;
		world.flight_result = {.is_lesson = self.settings.kind == ModeKind::LESSON, .record = record_of_mode(self.settings.kind, world.scenery.scenery_template.name)};
		world.instruments.messages.clear();
		_place_all(world);
	}

	// after all damage of the step
	void mode_update(World& world) {
		DEF_SYSTEM

		if (world.mode.is_running) {
			_result_update(world);
			_rules_update(world);
		}
	}

} // namespace sys
