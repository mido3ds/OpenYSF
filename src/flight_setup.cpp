#include "world.h"

#include <algorithm>

#include "flight_setup.h"
#include "realism.h"

constexpr float KNOTS = 3600.0f / NAUTICAL_MILE; // in a m/s

///////////////////////////// what an aircraft takes with it /////////////////////////////

// what needs the most special place first
constexpr WeaponKind LOADED[] {
	WeaponKind::FUEL, WeaponKind::AIM120, WeaponKind::AIM9X, WeaponKind::AIM9, WeaponKind::AGM65, WeaponKind::B500,
	WeaponKind::B500HD, WeaponKind::B250, WeaponKind::RKT, WeaponKind::FLR,
};

static float _fuel_capacity(const Aircraft& self) {
	float kg = 0;
	datmap_get_floats(self.dat, "WEIGFUEL", {&kg});
	return std::max(kg, self.mass.fuel);
}

FlightLoadout flight_loadout_of(const Aircraft& self) {
	const float capacity = _fuel_capacity(self);
	FlightLoadout out {
		.fuel = capacity > 0 ? (int) std::round(100 * self.mass.fuel / capacity) : 0,
		.flares = self.weapons.flares,
		.has_smoke = self.weapons.smoke_oil > 0,
	};
	for (const auto& hardpoint : self.weapons.hardpoints) {
		if (hardpoint.kind != WeaponKind::NONE) {
			out.counts[(int) hardpoint.kind] += hardpoint.kind == WeaponKind::FUEL ? 1 : hardpoint.count;
		}
	}
	return out;
}

static void _load(Aircraft& self, WeaponKind kind, int count) {
	constexpr int FULL = 1000000; // kg, as much as there is place for
	if (kind != WeaponKind::FUEL) {
		aircraft_load_weapon(self, weapon_spec(kind).name, count);
		return;
	}
	for (int i = 0; i < count && aircraft_load_weapon(self, weapon_spec(kind).name, FULL) > 0; i++) {}
}

void flight_fuel_apply(Aircraft& self, int percent) {
	self.mass.fuel = _fuel_capacity(self) * clamp(percent, 0, 100) / 100;
}

FlightLoadout flight_loadout_apply(Aircraft& self, const FlightLoadout& loadout) {
	constexpr float SMOKE_OIL = 100; // kg
	auto& weapons = self.weapons;

	flight_fuel_apply(self, loadout.fuel);
	const float radar_range = weapons.radar_range;
	aircraft_load_weapons(self); // the rounds of the guns
	weapons.radar_range = radar_range;
	weapons.smoke_oil = !loadout.has_smoke ? 0 : weapons.smoke_oil > 0 ? weapons.smoke_oil : SMOKE_OIL;
	aircraft_unload_weapons(self);
	aircraft_load_weapon(self, "IFLR", loadout.flares);
	for (const auto kind : LOADED) {
		_load(self, kind, loadout.counts[(int) kind]);
	}
	if (loadout.smoke_color > 0 && loadout.smoke_color < (int) std::size(SMOKE_COLORS)) {
		for (auto& generator : self.effects.smoke_generators) {
			generator.color = SMOKE_COLORS[loadout.smoke_color].color;
		}
	}
	aircraft_select_weapon(self, WeaponKind::GUN);

	auto out = flight_loadout_of(self);
	out.is_custom = loadout.is_custom;
	out.fuel = loadout.fuel; // not rounded
	out.smoke_color = loadout.smoke_color;
	return out;
}

int flight_loadout_max(Aircraft& self, const FlightLoadout& loadout, WeaponKind kind) {
	const auto weapons = self.weapons;
	const auto mass = self.mass;
	aircraft_unload_weapons(self);
	for (const auto other : LOADED) {
		if (other != kind) {
			_load(self, other, loadout.counts[(int) other]);
		}
	}
	// a file without places and without MAXNMAAM and such allows any number, so B747 may go to war. shortcut: 20 are fun enough
	constexpr int MANY = 1000, WITHOUT_LIMIT = 20;
	_load(self, kind, MANY);
	const int max = flight_loadout_of(self).counts[(int) kind];
	self.weapons = weapons;
	self.mass = mass;
	return max >= MANY ? WITHOUT_LIMIT : max;
}

///////////////////////////// weather /////////////////////////////

void flight_conditions_apply(World& world, const FlightConditions& conditions) {
	constexpr CloudLayer CLOUDS[] {{0.3f, 1200, 1700}, {0.6f, 1200, 1900}, {1, 1500, 2200}};
	world.environment = Environment {
		.hour = conditions.hour,
		.visibility = std::max(conditions.visibility, 1.0f),
		.turbulence = conditions.turbulence,
	};
	if (conditions.clouds > 0) {
		world.environment.clouds.push_back(CLOUDS[std::min(conditions.clouds, (int) std::size(CLOUDS)) - 1]);
	}
	world.wind = -heading_dir(glm::radians(conditions.wind_from)) * conditions.wind_speed / KNOTS;
}

FlightConditions flight_conditions_of(const World& world) {
	const auto& environment = world.environment;
	const float speed = glm::length(world.wind);
	const float coverage = environment.clouds.empty() ? 0 : environment.clouds[0].coverage;
	return FlightConditions {
		.hour = environment.hour,
		.wind_from = speed > 0 ? std::fmod(std::round(glm::degrees(heading_of(-world.wind))) + 360, 360.0f) : 0,
		.wind_speed = std::round(speed * KNOTS),
		.visibility = environment.visibility,
		.clouds = coverage <= 0 ? 0 : coverage < 0.45f ? 1 : coverage <= CLOUDS_OVERCAST ? 2 : 3,
		.turbulence = environment.turbulence,
	};
}

///////////////////////////// begin /////////////////////////////

FlightSetup flight_setup_default(const World& world) {
	const auto& settings = world.settings;
	FlightSetup self;
	if (const auto* scenery = templates_default(world.scenery_templates, settings.default_scenery)) {
		self.scenery = scenery->name;
	}
	if (const auto* aircraft = templates_default(world.aircraft_templates, settings.default_aircraft)) {
		self.player.aircraft = self.enemies[0].aircraft = aircraft->short_name;
	}
	self.player.start = settings.default_start;
	self.conditions.hour = settings.default_hour;
	self.conditions.visibility = settings.default_visibility;
	return self;
}

FlightSetup flight_setup_lesson(const World& world, LessonKind lesson) {
	auto self = flight_setup_default(world);
	self.mode = FlightMode::LESSON;
	self.lesson = lesson;
	self.conditions = {};
	self.player.start.clear(); // the first one of HAWAII is on a runway of 3.6 km beside the sea
	if (world.scenery_templates.contains("HAWAII")) {
		self.scenery = "HAWAII";
		self.runway = 0; // for the landing: the same, 61 m wide. Others there are 46 m, too little for who is slow
	}
	const bool fights = lesson == LessonKind::DOGFIGHT;
	const char* aircraft = fights ? "HAWK" : "CESSNA_172R", *enemy = "C-130_HERCULES"; // big and slow, and has no gun
	if (world.aircraft_templates.contains(aircraft)) {
		self.player.aircraft = aircraft;
	}
	if (fights && world.aircraft_templates.contains(enemy)) {
		self.enemies[0].aircraft = enemy;
	}
	return self;
}

glm::vec3 flight_formation_place(FlightFormation formation, int index) {
	constexpr float NEAR = 25; // m
	const float row = (float) (index / 2 + 1), side = index % 2 == 0 ? -1 : 1;
	if (formation == FlightFormation::DIAMOND) { // left, right, behind the leader, then behind those
		constexpr glm::vec2 PLACES[] {{-1, -1}, {1, -1}, {0, -2}, {-1, -3}, {1, -3}};
		const auto place = PLACES[index % std::size(PLACES)] * NEAR;
		return {place.x, -place.y / 8, place.y};
	} else if (formation == FlightFormation::DELTA) { // left, right, and so on
		return {side * row * NEAR, row * NEAR / 8, -row * NEAR};
	}
	return pilot_formation_place(index);
}

static void _aircraft_remove_all(World& world) {
	for (auto& aircraft : world.aircrafts) {
		aircraft.should_be_removed = true;
	}
	sim_load(world);
	world.projectiles.clear();
	effects_clear(world);
}

void flight_clear(World& world, const mu::Str& scenery) {
	if (const auto it = world.scenery_templates.find(scenery); it != world.scenery_templates.end()) {
		world.scenery.scenery_template = it->second;
	}
	world.scenery.should_be_loaded = true;
	_aircraft_remove_all(world);

	const auto color = world.instruments.hud_color;
	world.instruments = {};
	world.instruments.hud_color = color;
	world.pilot_menu = {};
	world.sub_window = {};
	world.sim.paused = false;
	world.input.elevator_by_mouse = world.input.aileron_by_mouse = false;
}

void flight_view_begin(World& world) {
	auto& camera = world.camera;
	camera.mode = CameraMode::Cockpit;
	camera.view_target = camera.camera_index = -1;
	camera.weapon = 0;
	std::fill(std::begin(camera.zoom_steps), std::end(camera.zoom_steps), 0);
}

// null if there is none, or it's for another team
static const StartInfo* _start_find(const World& world, mu::StrView name, int iff) {
	for (const auto& start : world.scenery.start_infos) {
		if (start.name == name && (start.iff == -1 || start.iff == iff)) {
			return &start;
		}
	}
	return nullptr;
}

static const StartInfo* _start_first(const World& world, int iff) {
	for (const auto& start : world.scenery.start_infos) {
		if (start.iff == -1 || start.iff == iff) {
			return &start;
		}
	}
	return nullptr;
}

// from the coordinates of a start to the ones of the world
static StartInfo _start_beside(const World& world, const StartInfo& start, const glm::vec3& place) {
	auto out = start;
	const auto front = heading_dir(heading_of(glm::vec3(transformation_matrix({}, start.attitude) * glm::vec4{0, 0, 1, 0})));
	out.position += glm::vec3{front.z, 0, -front.x} * place.x + front * place.z;
	const float ground = scenery_surface_at(world.scenery, start.position.x, start.position.z).y;
	const float ground_there = scenery_surface_at(world.scenery, out.position.x, out.position.z).y;
	if (start.speed == 0) {
		out.position.y += ground_there - ground; // stands there too
	} else {
		constexpr float ABOVE = 100; // m
		out.position.y = std::min(out.position.y + place.y, ground_there - ABOVE);
	}
	return out;
}

static bool _is_used(const World& world, mu::StrView start) {
	return std::any_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const Aircraft& aircraft) {
		return !aircraft.is_traffic && aircraft.has_start && aircraft.start.name == start;
	});
}

// NORTH10000_02 after NORTH10000_01, or null
static const StartInfo* _start_next(const World& world, const StartInfo& leader) {
	const auto group = [](mu::StrView name) { return name.substr(0, name.rfind('_')); };
	for (const auto& start : world.scenery.start_infos) {
		if (start.name != leader.name && start.name.find('_') != mu::Str::npos && group(start.name) == group(leader.name)
			&& start.iff == leader.iff && !_is_used(world, start.name)) {
			return &start;
		}
	}
	return nullptr;
}

// Head on, far enough to choose a weapon. shortcut: for sceneries without mountains between them, which nobody has complained about
static StartInfo _start_of_enemy(const World& world, const StartInfo& player, int index) {
	constexpr float DISTANCE = 8000, ABOVE_GROUND = 1500, SIDE = 300, SPEED = 200; // m, m/s
	auto out = _start_beside(world, player, {(index % 2 ? 1 : -1) * (index + 1) / 2 * SIDE, 0, DISTANCE});
	out.name.clear();
	out.carrier.clear();
	out.iff = -1;
	out.attitude = {player.attitude.x + RADIANS_MAX / 2, 0, 0};
	out.position.y = std::min(player.position.y, scenery_surface_at(world.scenery, out.position.x, out.position.z).y - ABOVE_GROUND);
	out.speed = SPEED;
	out.throttle = 0.9f;
	out.landing_gear_is_out = false;
	return out;
}

// index of the new aircraft, -1 if nobody knows it
static int _add(World& world, const FlightMember& member, const StartInfo& start, int iff, bool missiles) {
	const auto it = world.aircraft_templates.find(member.aircraft);
	if (it == world.aircraft_templates.end()) {
		mu::log_warning("no aircraft '{}'", member.aircraft);
		return -1;
	}
	const int index = world.aircrafts.size();
	auto& aircraft = aircraft_add(world, it->second);
	aircraft.iff = iff;
	aircraft_set_start(aircraft, start);
	sim_load(world);

	auto loadout = member.loadout.is_custom ? member.loadout : flight_loadout_of(world.aircrafts[index]);
	if (!missiles) {
		for (const auto kind : {WeaponKind::AIM9, WeaponKind::AIM9X, WeaponKind::AIM120}) {
			loadout.counts[(int) kind] = 0;
		}
	}
	if (member.loadout.is_custom || !missiles) {
		flight_loadout_apply(world.aircrafts[index], loadout);
	}
	return index;
}

mu::Str flight_setup_begin(World& world, const FlightSetup& setup) {
	if (!world.scenery_templates.contains(setup.scenery)) {
		return mu::str_format("There is no scenery '{}'", setup.scenery);
	}
	if (!world.aircraft_templates.contains(setup.player.aircraft)) {
		return mu::str_format("There is no aircraft '{}'", setup.player.aircraft);
	}
	flight_clear(world, setup.scenery);
	flight_conditions_apply(world, setup.conditions);

	constexpr int OURS = 0, THEIRS = 1;
	const bool combat = setup.mode == FlightMode::COMBAT;
	const bool missiles = !combat || setup.missiles;
	const auto* chosen = _start_find(world, setup.player.start, OURS);
	chosen = chosen ? chosen : _start_first(world, OURS);
	const StartInfo player_start = chosen ? *chosen : StartInfo { .name = "-" };

	if (setup.mode == FlightMode::FREE && !setup.drives.empty()) {
		auto near = player_start.position;
		if (Runway runway; player_start.speed != 0 && runway_find_nearest(world, near, 0, false, runway)) {
			near = runway.touchdown;
		}
		flight_view_begin(world);
		return vehicle_place(world, setup.drives, near) ? "" : "This field has no land for a vehicle, take another one";
	}

	const int player = _add(world, setup.player, player_start, OURS, missiles);
	world.camera.aircraft = &world.aircrafts[player];

	mu::Vec<int> wingmen, enemies;
	for (const auto& member : setup.wingmen) {
		if (member.aircraft.empty()) {
			continue;
		}
		const auto place = flight_formation_place(setup.formation, wingmen.size());
		const auto* start = _start_find(world, member.start, OURS);
		if (start == nullptr && player_start.speed == 0) {
			start = _start_next(world, player_start);
		}
		constexpr float PARKED = 1.5f; // more room than in the air
		const auto near = _start_beside(world, player_start, player_start.speed == 0 ? place * PARKED : place);
		if (const int index = _add(world, member, start ? StartInfo(*start) : near, OURS, missiles); index != -1) {
			wingmen.push_back(index);
		}
	}
	for (const auto& member : setup.enemies) {
		if (!combat || member.aircraft.empty()) {
			continue;
		}
		const auto* start = _start_find(world, member.start, THEIRS);
		if (const int index = _add(world, member, start ? StartInfo(*start) : _start_of_enemy(world, player_start, enemies.size()), THEIRS, missiles); index != -1) {
			enemies.push_back(index);
		}
	}

	const auto id = [&world](int index) { return world.aircrafts[index].id; };
	for (int i = 0; i < (int) wingmen.size(); i++) {
		auto& wingman = world.aircrafts[wingmen[i]];
		if (!enemies.empty()) {
			pilot_command(wingman, {.task = PilotTask::DOGFIGHT, .target = id(enemies[i % enemies.size()])});
		} else {
			// without a formation they stay near too, and help the player if somebody attacks
			const auto task = setup.formation == FlightFormation::NONE ? PilotTask::COVER : PilotTask::FORMATION;
			pilot_command(wingman, {.task = task, .target = id(player), .position = flight_formation_place(setup.formation, i)});
			wingman.pilot.returns_to_base = false;
		}
	}
	for (int i = 0; i < (int) enemies.size(); i++) {
		const int target = i % (wingmen.size() + 1);
		pilot_command(world.aircrafts[enemies[i]], {.task = PilotTask::DOGFIGHT, .target = id(target == 0 ? player : wingmen[target - 1])});
	}

	if (!enemies.empty()) {
		mu::Vec<ObjectId> ids;
		for (const int enemy : enemies) {
			ids.push_back(id(enemy));
		}
		mode_judge_combat(world, ids);
	}
	flight_view_begin(world);
	return {};
}

void flight_demo_begin(World& world, const mu::Str& aircraft, int num_wingmen) {
	_aircraft_remove_all(world);
	const auto* aircraft_template = templates_default(world.aircraft_templates, aircraft);
	if (aircraft_template == nullptr) {
		return;
	}

	constexpr float ALTITUDE = 700, SPEED = 110; // m above the ground, m/s if the file doesn't know the cruise
	constexpr float NEAR = 4000; // m, pilots see mountains in their way, but no ground objects
	const auto* first = world.scenery.start_infos.empty() ? nullptr : &world.scenery.start_infos[0];
	StartInfo start { .throttle = 0.7f, .landing_gear_is_out = false };
	if (first) {
		start.position = first->position;
		start.attitude.x = first->attitude.x;
	}
	const glm::vec2 place {start.position.x, start.position.z};
	float ground = scenery_surface_at(world.scenery, place.x, place.y).y;
	for (const auto& obj : world.ground_objs) { // above all of them, the first start of ATOLL is in a hall inside of a mountain
		const auto box = aabb_transform(obj.initial_aabb, local_euler_angles_matrix(obj.angles, obj.translation));
		if (glm::distance(place, glm::clamp(place, {box.min.x, box.min.z}, {box.max.x, box.max.z})) < NEAR) {
			ground = std::min(ground, box.min.y);
		}
	}
	start.position.y = ground - ALTITUDE;
	start.speed = SPEED;
	const auto dat = aircraft_dat(*aircraft_template, world.is_realistic);
	datmap_get_floats(dat, "REFVCRUS", {&start.speed});
	start.speed *= 0.8f;

	ObjectId leader = 0;
	for (int i = 0; i <= num_wingmen; i++) {
		constexpr float WIDE = 2.5f; // the camera flies around the leader
		const auto place = WIDE * flight_formation_place(FlightFormation::DIAMOND, std::max(i - 1, 0));
		auto& self = aircraft_add(world, *aircraft_template);
		aircraft_set_start(self, i == 0 ? start : _start_beside(world, start, place));
		if (i == 0) {
			leader = self.id;
			pilot_command(self, {.task = PilotTask::CIRCLE});
		} else {
			pilot_command(self, {.task = PilotTask::FORMATION, .target = leader, .position = place});
		}
		self.pilot.returns_to_base = false;
		if (i == 0) {
			world.camera.aircraft = &world.aircrafts.back();
		}
	}
	sim_load(world);
	auto& camera = world.camera;
	camera.mode = CameraMode::Orbit;
	camera.view_target = -1;
	std::fill(std::begin(camera.zoom_steps), std::end(camera.zoom_steps), 0);
}
