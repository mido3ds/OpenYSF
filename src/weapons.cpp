#include <algorithm>

#include "world.h"

// Where the numbers come from:
// - Community measurements of YSFLIGHT, forum.ysfhq.com t=5798: mass, damage, radius, range, turns and seekers of all weapons.
// - Speeds of missiles are the Mach numbers of the same page.
// shortcut: drag areas, accelerations, terminal speeds and repeat times are typical ones of the real weapons, nobody measured
// them in YSFLIGHT. Replace them when somebody does.
constexpr float MACH = 340.29f;
constexpr float DEGREE = RADIANS_MAX / 360;

static const WeaponSpec SPECS[] = {
	{.name = "GUN", .label = "GUN", .damage = 1, .speed = 1700, .range = 3000,
		.seeker_angle = 30 * DEGREE, .lock_range = 3000, .repeat_secs = 0.075f, .seeker = WeaponSeeker::AIRCRAFT},
	{.name = "AIM9", .label = "AAM", .mass = 90, .drag_area = 0.02f, .damage = 12, .fuse_radius = 18,
		.speed = 3 * MACH, .accel = 300, .range = 5000, .turn_rate = 90 * DEGREE,
		.seeker_angle = 30 * DEGREE, .lock_range = 5000, .seeker = WeaponSeeker::AIRCRAFT},
	{.name = "AIM9X", .label = "A-AAM", .mass = 90, .drag_area = 0.02f, .damage = 12, .fuse_radius = 23,
		.speed = 3 * MACH, .accel = 300, .range = 5000, .turn_rate = 80 * DEGREE,
		.seeker_angle = 30 * DEGREE, .lock_range = 5000, .reacquires = true, .seeker = WeaponSeeker::AIRCRAFT},
	{.name = "AIM120", .label = "AAM(Mid)", .mass = 150, .drag_area = 0.025f, .damage = 12, .fuse_radius = 25,
		.speed = 4 * MACH, .accel = 250, .range = 30000, .turn_rate = 55 * DEGREE,
		.seeker_angle = 30 * DEGREE, .lock_range = 30000, .reacquires = true, .seeker = WeaponSeeker::AIRCRAFT},
	// It only explodes by a hit. Models may have holes, so what comes that close counts as one.
	{.name = "AGM65", .label = "AGM", .mass = 300, .drag_area = 0.06f, .damage = 12, .fuse_radius = 2,
		.speed = MACH, .accel = 100, .range = 5000, .turn_rate = 90 * DEGREE,
		.seeker_angle = 20 * DEGREE, .lock_range = 20000, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "RKT", .label = "RKT", .mass = 10, .drag_area = 0.08f, .damage = 10,
		.speed = 800, .accel = 400, .range = 10000, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "B500", .label = "BOM(500lb)", .mass = 249.5f, .drag_area = 0.04f, .damage = 50, .blast_radius = 122,
		.terminal_speed = 500, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "B250", .label = "BOM(250lb)", .mass = 120, .drag_area = 0.025f, .damage = 35, .blast_radius = 79.5f,
		.terminal_speed = 450, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "B500HD", .label = "BOM(500lb-HD)", .mass = 249.5f, .drag_area = 0.04f, .damage = 35, .blast_radius = 79.5f,
		.terminal_speed = 80, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "FLR", .label = "FLR", .drag_area = 0.05f, .terminal_speed = 40, .repeat_secs = 0.5f},
	{.name = "SMOKE", .label = "SMOKE"},
	{.name = "FUEL", .label = "FUEL", .mass = 150, .drag_area = 0.1f, .terminal_speed = 150},
};
static_assert(std::size(SPECS) == WEAPON_KINDS);

const WeaponSpec& weapon_spec(WeaponKind kind) {
	mu_assert(kind != WeaponKind::NONE);
	return SPECS[(int) kind];
}

WeaponKind weapon_kind_find(mu::StrView name) {
	for (int i = 0; i < WEAPON_KINDS; i++) {
		if (name == SPECS[i].name) {
			return (WeaponKind) i;
		}
	}
	return WeaponKind::NONE;
}

///////////////////////////// find /////////////////////////////

template<typename T>
static int _find(const mu::Vec<T>& all, ObjectId id) {
	for (int i = 0; id != 0 && i < (int) all.size(); i++) {
		if (all[i].id == id) {
			return i;
		}
	}
	return -1;
}

int world_find_aircraft(const World& world, ObjectId id)   { return _find(world.aircrafts, id); }
int world_find_ground_obj(const World& world, ObjectId id) { return _find(world.ground_objs, id); }
int world_find_projectile(const World& world, ObjectId id) { return _find(world.projectiles, id); }

int aircraft_iff(const Aircraft& self) {
	return std::max(self.start.iff, 0); // -1 is a start for everybody
}

static glm::mat4 _transformation(const GroundObj& self) {
	return local_euler_angles_matrix(self.angles, self.translation);
}

bool world_target_at(const World& world, ObjectId target, glm::vec3& position, glm::vec3& velocity) {
	if (const int i = world_find_aircraft(world, target); i != -1) {
		const auto& aircraft = world.aircrafts[i];
		position = aircraft.translation;
		velocity = aircraft.velocity;
		return aircraft.visible && !aircraft.damage.destroyed;
	}
	if (const int i = world_find_ground_obj(world, target); i != -1) {
		const auto& ground_obj = world.ground_objs[i];
		position = glm::vec3(_transformation(ground_obj) * glm::vec4(ground_obj.aim_at, 1));
		velocity = ground_obj.angles.front * ground_obj.speed;
		return ground_obj.visible && !ground_obj.damage.destroyed;
	}
	if (const int i = world_find_projectile(world, target); i != -1) {
		position = world.projectiles[i].position;
		velocity = world.projectiles[i].velocity;
		return true;
	}
	return false;
}

///////////////////////////// radar /////////////////////////////

// "OFF -> 5 miles -> 10 miles -> 50 miles -> (repeat)", nautical ones
constexpr float RADAR_RANGES[] = {0, 5 * 1852, 10 * 1852, 50 * 1852};

static int _radar_range_index(float range) {
	int i = std::size(RADAR_RANGES) - 1;
	while (i > 0 && range < RADAR_RANGES[i]) {
		i--;
	}
	return i;
}

void aircraft_next_radar_range(Aircraft& self) {
	auto& range = self.weapons.radar_range;
	range = RADAR_RANGES[(_radar_range_index(range) + 1) % std::size(RADAR_RANGES)];
}

float aircraft_radar_cross_section(const Aircraft& self) {
	const auto& weapons = self.weapons;
	for (const auto& hardpoint : weapons.hardpoints) {
		if (hardpoint.kind != WeaponKind::NONE && !hardpoint.internal) {
			return std::max(weapons.radar_cross_section, 1.0f);
		}
	}
	return weapons.radar_cross_section + weapons.bay_cross_section * (self.controls.bomb_bay.actual + self.controls.gear.actual);
}

bool aircraft_on_radar(const World& world, const glm::vec3& from, const Aircraft& target) {
	constexpr float ALTITUDE_MIN = 304.8f; // RADARALTI of config/flight.cfg
	constexpr float STEALTH_ALTITUDE = 1000; // that much more if its radar cross section is 0
	// shortcut: "far" says the manual, this is the shortest range of the radar
	constexpr float FAR_AWAY = RADAR_RANGES[1];

	if (glm::distance(from, target.translation) < FAR_AWAY) {
		return true;
	}
	const float stealth = 1 - std::min(aircraft_radar_cross_section(target), 1.0f);
	const float ground_y = scenery_surface_at(world.scenery, target.translation.x, target.translation.z).y;
	return aircraft_altitude(target, ground_y) >= ALTITUDE_MIN + STEALTH_ALTITUDE * stealth;
}

// how much further or nearer than others can one be locked on
static float _lock_range_factor(const Aircraft& self) {
	return std::min(aircraft_radar_cross_section(self), 1.25f);
}

// what the seeker of the selected weapon sees, the nearest to the nose
// shortcut: it sees through mountains, test the way when somebody hides behind one
static ObjectId _seek(const World& world, const Aircraft& self) {
	if (self.weapons.selected == WeaponKind::NONE) {
		return 0;
	}
	const auto& spec = weapon_spec(self.weapons.selected);
	const auto front = self.orientation * glm::vec3{0, 0, 1};
	const int iff = aircraft_iff(self);

	ObjectId found = 0;
	float found_cos = std::cos(spec.seeker_angle);
	const auto look_at = [&](ObjectId id, const glm::vec3& position, float range) {
		if (self.weapons.wanted_target != 0 && id != self.weapons.wanted_target) {
			return;
		}
		const auto way = position - self.translation;
		const float distance2 = glm::dot(way, way), along = glm::dot(way, front);
		if (along <= 0 || distance2 > range * range) {
			return;
		}
		if (const float cos = along / std::sqrt(distance2); cos > found_cos) {
			found = id;
			found_cos = cos;
		}
	};

	if (spec.seeker == WeaponSeeker::AIRCRAFT) {
		for (const auto& other : world.aircrafts) {
			if (&other != &self && other.visible && !other.damage.destroyed && aircraft_iff(other) != iff) {
				look_at(other.id, other.translation, spec.lock_range * _lock_range_factor(other));
			}
		}
	} else if (spec.seeker == WeaponSeeker::GROUND_OBJECT) {
		for (const auto& other : world.ground_objs) {
			if (other.can_be_target && other.visible && !other.damage.destroyed && other.spawn.iff != iff) {
				look_at(other.id, other.translation, spec.lock_range);
			}
		}
	}
	return found;
}

bool aircraft_is_locked_on(const World& world, const Aircraft& self) {
	for (const auto& other : world.aircrafts) {
		if (other.weapons.locked_target == self.id && weapon_is_aam(other.weapons.selected)) {
			return true;
		}
	}
	return aircraft_missile_incoming(world, self) != -1;
}

int aircraft_missile_incoming(const World& world, const Aircraft& self) {
	int nearest = -1;
	float distance = INFINITY;
	for (int i = 0; i < (int) world.projectiles.size(); i++) {
		const auto& projectile = world.projectiles[i];
		if (projectile.target == self.id) {
			if (const float d = glm::distance(projectile.position, self.translation); d < distance) {
				nearest = i;
				distance = d;
			}
		}
	}
	return nearest;
}

///////////////////////////// aim /////////////////////////////

bool intercept_point(const glm::vec3& from, float speed, const glm::vec3& target, const glm::vec3& target_velocity, glm::vec3& point) {
	// |target + target_velocity * t - from| = speed * t
	const auto way = target - from;
	const float a = glm::dot(target_velocity, target_velocity) - speed * speed;
	const float b = glm::dot(way, target_velocity);
	const float c = glm::dot(way, way);
	float t;
	if (std::abs(a) < 1e-3f) { // same speed
		t = b < 0 ? -c / (2 * b) : -1;
	} else {
		const float root = b * b - a * c;
		if (root < 0) {
			return false;
		}
		const float t0 = (-b - std::sqrt(root)) / a, t1 = (-b + std::sqrt(root)) / a;
		t = std::min(t0, t1) >= 0 ? std::min(t0, t1) : std::max(t0, t1);
	}
	if (!(t >= 0)) {
		return false;
	}
	point = target + target_velocity * t;
	return true;
}

bool aircraft_gun_lead(const World& world, const Aircraft& self, ObjectId target, glm::vec3& point) {
	const auto& gun = weapon_spec(WeaponKind::GUN);
	glm::vec3 position, velocity;
	// seen from the aircraft, because rounds have its speed too
	return world_target_at(world, target, position, velocity)
		&& glm::distance(self.translation, position) <= gun.range
		&& intercept_point(self.translation, gun.speed, position, velocity - self.velocity, point);
}

// Point it to the target, true if it points there and the target is in range.
static bool _turret_aim(const World& world, Turret& self, const glm::mat4& owner, const glm::vec3& owner_velocity, ObjectId target) {
	auto& weapon = self.weapon;
	weapon.target = target;
	weapon.trigger = false;

	glm::vec3 position, velocity;
	if (weapon.rounds <= 0 || !world_target_at(world, target, position, velocity)) {
		self.command = self.neutral;
		return false;
	}

	position += (velocity - owner_velocity) * (float) SIM_DT; // it fires after both have moved, see sys::weapons_update()
	const auto base = owner * transformation_matrix(weapon.pos, weapon.angles);
	const glm::vec3 from(base[3]);
	const bool is_missile = weapon.kind != WeaponKind::GUN;
	float range = weapon.range;
	auto point = position;
	if (is_missile) {
		if (const int i = world_find_aircraft(world, target); i != -1) {
			range *= aircraft_on_radar(world, from, world.aircrafts[i]) ? _lock_range_factor(world.aircrafts[i]) : 0;
		}
	} else if (!intercept_point(from, weapon.speed, position, velocity - owner_velocity, point)) {
		range = 0;
	}

	// see transformation_matrix() for the signs
	const auto dir = normalize_or_zero(glm::transpose(glm::mat3(base)) * (point - from));
	const glm::vec2 wanted {std::atan2(-dir.x, dir.z), std::asin(clamp(-dir.y, -1.0f, 1.0f))};
	self.command = glm::clamp(wanted, self.min, self.max);

	const auto actual = glm::mat3(transformation_matrix({}, {self.actual, 0})) * glm::vec3{0, 0, 1};
	const float tolerance = glm::radians(is_missile ? 5.0f : 1.0f); // whoever flies low is safe from a launcher that points up
	return weapon.trigger = glm::distance(from, position) <= range && glm::dot(actual, dir) >= std::cos(tolerance);
}

bool aircraft_turret_aim(World& world, int aircraft, int turret, ObjectId target) {
	auto& self = world.aircrafts[aircraft];
	return _turret_aim(world, self.turrets[turret], aircraft_transformation(self), self.velocity, target);
}

bool ground_obj_turret_aim(World& world, int ground_obj, int turret, ObjectId target) {
	auto& self = world.ground_objs[ground_obj];
	return _turret_aim(world, self.turrets[turret], _transformation(self), self.angles.front * self.speed, target);
}

///////////////////////////// fire /////////////////////////////

constexpr float RELOAD_SECS_MIN = 0.5f; // of what has no WeaponSpec::repeat_secs

// of a part of a second that isn't there anymore, so 0.04 s between two rounds are 25 rounds each second
static void _reload(float& secs, float interval) {
	secs = std::max(secs, (float) -SIM_DT) + std::max(interval, (float) SIM_DT);
}

static bool _is_reloading(float secs) {
	return secs > 1e-4f;
}

static Projectile& _projectile_add(World& world, WeaponKind kind, ObjectId shooter, const glm::vec3& position,
		const glm::vec3& velocity, const glm::quat& orientation) {
	const auto& spec = weapon_spec(kind);
	auto& self = world.projectiles.emplace_back(Projectile {
		.id = object_id_next(),
		.kind = kind,
		.position = position,
		.velocity = velocity,
		.orientation = orientation,
		.step_start = position,
		.shooter = shooter,
		.damage = spec.damage,
		.blast_radius = spec.blast_radius,
		.speed_max = spec.speed,
		.turn_rate = spec.turn_rate,
		.seeker_angle = spec.seeker_angle,
		.range_left = spec.range > 0 ? spec.range : INFINITY,
	});
	world.weapon_events.push_back(WeaponEvent {
		.kind = WeaponEventKind::FIRED,
		.weapon = kind,
		.time = world.sim.time,
		.projectile = self.id,
		.shooter = shooter,
		.position = position,
		.velocity = velocity,
	});
	return self;
}

static bool _turret_fire(World& world, Turret& self, const glm::mat4& owner, const glm::vec3& owner_velocity, ObjectId shooter) {
	auto& weapon = self.weapon;
	glm::vec3 position, velocity;
	const bool is_missile = weapon.kind != WeaponKind::GUN;
	if (weapon.rounds <= 0 || _is_reloading(weapon.reload_secs)
		|| (is_missile && !world_target_at(world, weapon.target, position, velocity))) {
		return false;
	}

	// No random numbers, the same fight always ends in the same way. Multiples of the golden angle and ratio are spread
	// evenly over the circle, https://en.wikipedia.org/wiki/Fermat%27s_spiral
	const float part = std::fmod(weapon.shots * 0.618034f, 1.0f);
	const float miss = weapon.spread * std::sqrt(part), around = std::fmod(weapon.shots * 2.399963f, RADIANS_MAX);
	const auto aim = owner * transformation_matrix(weapon.pos, weapon.angles) * transformation_matrix({}, {self.actual, 0});
	const auto dir = glm::normalize(glm::mat3(aim) * glm::vec3{std::cos(around) * std::sin(miss), std::sin(around) * std::sin(miss), std::cos(miss)});
	const auto muzzle = weapon.muzzles.empty() ? glm::vec3{} : weapon.muzzles[weapon.shots % weapon.muzzles.size()];

	const float launch_speed = is_missile ? glm::length(owner_velocity) : weapon.speed;
	auto& projectile = _projectile_add(world, weapon.kind, shooter, glm::vec3(aim * glm::vec4(muzzle, 1)),
		is_missile ? dir * launch_speed : owner_velocity + dir * launch_speed, glm::normalize(glm::quat_cast(glm::mat3(aim))));
	if (is_missile) {
		projectile.target = projectile.wanted = weapon.target;
		projectile.speed_max = weapon.speed;
		projectile.turn_rate = weapon.turn_rate;
		projectile.seeker_angle = weapon.seeker_angle;
		projectile.range_left = 20000; // see SPECS
	} else {
		projectile.damage = weapon.power;
	}

	_reload(weapon.reload_secs, weapon.interval_max > weapon.interval ? glm::mix(weapon.interval, weapon.interval_max, part) : weapon.interval);
	weapon.rounds--;
	weapon.shots++;
	return true;
}

static bool _guns_fire(World& world, Aircraft& self) {
	auto& weapons = self.weapons;
	auto& reload = weapons.reload_secs[(int) WeaponKind::GUN];
	const auto transformation = aircraft_transformation(self);
	bool fired = false;
	if (weapons.gun_rounds > 0 && !_is_reloading(reload)) {
		for (const auto& pos : weapons.guns) {
			if (weapons.gun_rounds == 0) {
				break;
			}
			auto& round = _projectile_add(world, WeaponKind::GUN, self.id, glm::vec3(transformation * glm::vec4(pos, 1)),
				self.velocity + self.orientation * weapons.gun_dir * weapon_spec(WeaponKind::GUN).speed, self.orientation);
			round.damage = weapons.gun_power;
			weapons.gun_rounds--;
		}
		_reload(reload, weapons.gun_interval);
		fired = true;
	}
	for (auto& turret : self.turrets) {
		if (turret.by_pilot) {
			fired = _turret_fire(world, turret, transformation, self.velocity, self.id) || fired;
		}
	}
	return fired;
}

static bool _flare_fire(World& world, Aircraft& self) {
	auto& weapons = self.weapons;
	Hardpoint* pod = nullptr;
	if (weapons.flares > 0) {
		weapons.flares--;
	} else {
		for (auto& hardpoint : weapons.hardpoints) {
			if (hardpoint.kind == WeaponKind::FLR && hardpoint.count > 0) {
				pod = &hardpoint;
			}
		}
		if (pod == nullptr) {
			return false;
		}
		pod->count--;
	}
	AircraftWeapons::FlareDispenser from { .pos = pod ? pod->pos : glm::vec3{}, .velocity = {} };
	if (const int count = weapons.flare_dispensers.size(); !pod && count > 0) {
		from = weapons.flare_dispensers[weapons.next_flare_dispenser++ % count];
	}
	_projectile_add(world, WeaponKind::FLR, self.id, glm::vec3(aircraft_transformation(self) * glm::vec4(from.pos, 1)),
		self.velocity + self.orientation * from.velocity, self.orientation);
	return true;
}

bool aircraft_fire_weapon(World& world, int index, WeaponKind kind) {
	auto& self = world.aircrafts[index];
	auto& weapons = self.weapons;
	if (self.damage.destroyed || kind == WeaponKind::NONE || kind == WeaponKind::SMOKE) {
		return false;
	}
	if (kind == WeaponKind::GUN) {
		const bool fired = _guns_fire(world, self);
		aircraft_count_weapons(self);
		return fired;
	}
	const auto& spec = weapon_spec(kind);
	auto& reload = weapons.reload_secs[(int) kind];
	if (_is_reloading(reload)) {
		return false;
	}
	if (kind == WeaponKind::FLR) {
		if (!_flare_fire(world, self)) {
			return false;
		}
		_reload(reload, spec.repeat_secs);
		aircraft_count_weapons(self);
		return true;
	}

	// BOMINBAY TRUE
	if (weapon_is_bomb(kind) && self.has.bomb_bay && self.controls.bomb_bay.actual < 1) {
		return false;
	}
	Hardpoint* from = nullptr; // where most are left, that keeps both sides even
	for (auto& hardpoint : weapons.hardpoints) {
		if (hardpoint.kind == kind && hardpoint.count > 0 && (from == nullptr || hardpoint.count > from->count)) {
			from = &hardpoint;
		}
	}
	if (from == nullptr) {
		return false;
	}

	const bool has_engine = spec.accel > 0;
	auto& projectile = _projectile_add(world, kind, self.id, glm::vec3(aircraft_transformation(self) * glm::vec4(from->pos, 1)),
		has_engine ? self.orientation * glm::vec3{0, 0, glm::length(self.velocity)} : self.velocity, self.orientation);
	if (spec.turn_rate > 0 && weapons.selected != WeaponKind::NONE && weapon_spec(weapons.selected).seeker == spec.seeker) {
		projectile.target = projectile.wanted = weapons.locked_target;
	}
	if (kind == WeaponKind::FUEL) {
		projectile.damage = from->fuel / 80; // see SPECS
		projectile.blast_radius = from->fuel / 33.6f;
		projectile.shape = weapons.tank_shape;
		from->fuel = 0;
	}
	from->count--;
	_reload(reload, spec.repeat_secs > 0 ? spec.repeat_secs : RELOAD_SECS_MIN);
	aircraft_count_weapons(self);
	return true;
}

///////////////////////////// select /////////////////////////////

static bool _has_weapon(const Aircraft& self, WeaponKind kind) {
	if (kind == WeaponKind::FUEL) { // empty ones can be dropped too
		const auto& hardpoints = self.weapons.hardpoints;
		return std::any_of(hardpoints.begin(), hardpoints.end(), [](const Hardpoint& hardpoint) { return hardpoint.kind == WeaponKind::FUEL; });
	}
	return kind != WeaponKind::NONE && self.weapons.counts[(int) kind] > 0;
}

bool aircraft_select_weapon(Aircraft& self, WeaponKind kind) {
	if (!_has_weapon(self, kind)) {
		return false;
	}
	if (self.weapons.selected != kind) {
		self.weapons.selected = kind;
		self.weapons.locked_target = 0; // the new one has to look first
	}
	return true;
}

void aircraft_select_next_weapon(Aircraft& self) {
	const int from = self.weapons.selected == WeaponKind::NONE ? -1 : (int) self.weapons.selected;
	for (int i = 1; i <= WEAPON_KINDS; i++) {
		if (aircraft_select_weapon(self, (WeaponKind) ((from + i) % WEAPON_KINDS))) {
			return;
		}
	}
}

// Fire the first of these that it has. One with a seeker is only selected at first, so that it can look for a target.
// shortcut: guessed, nobody says what FIREAAM and the others do while another weapon is selected
static void _fire_one_of(World& world, int index, std::initializer_list<WeaponKind> kinds) {
	auto& self = world.aircrafts[index];
	for (const auto kind : kinds) {
		if (self.weapons.selected == kind && _has_weapon(self, kind)) {
			aircraft_fire_weapon(world, index, kind);
			return;
		}
	}
	for (const auto kind : kinds) {
		if (_has_weapon(self, kind)) {
			if (weapon_spec(kind).turn_rate > 0) {
				aircraft_select_weapon(self, kind);
			} else {
				aircraft_fire_weapon(world, index, kind);
			}
			return;
		}
	}
}

namespace sys {

	// of the player, World::camera.aircraft
	void _weapons_apply_user_controls(World& world) {
		const auto& events = world.events;
		const int index = player_index(world);
		auto& self = world.aircrafts[index];
		auto& weapons = self.weapons;

		if (events.select_weapon) {
			aircraft_select_next_weapon(self);
		}
		weapons.trigger = weapons.trigger || events.fire_weapon;
		weapons.trigger_gun = weapons.trigger_gun || events.fire_gun;
		weapons.trigger_smoke = weapons.trigger_smoke || events.smoke;
		if (events.fire_aam) {
			_fire_one_of(world, index, {WeaponKind::AIM9, WeaponKind::AIM9X, WeaponKind::AIM120});
		}
		if (events.fire_agm) {
			_fire_one_of(world, index, {WeaponKind::AGM65});
		}
		if (events.fire_rocket) {
			_fire_one_of(world, index, {WeaponKind::RKT});
		}
		if (events.drop_bomb) {
			_fire_one_of(world, index, {WeaponKind::B500, WeaponKind::B250, WeaponKind::B500HD});
		}
		if (events.dispense_flare) {
			aircraft_fire_weapon(world, index, WeaponKind::FLR);
		}

		if (events.radar_range_cycle) {
			aircraft_next_radar_range(self);
		}
		if (events.radar_range_up || events.radar_range_down) {
			const int range = _radar_range_index(weapons.radar_range) + events.radar_range_up - events.radar_range_down;
			weapons.radar_range = RADAR_RANGES[clamp(range, 0, (int) std::size(RADAR_RANGES) - 1)];
		}
	}

	// After everything has moved: look for targets and fire what the triggers want.
	void weapons_update(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			auto& self = world.aircrafts[i];
			auto& weapons = self.weapons;
			if (!self.damage.destroyed) {
				for (auto& secs : weapons.reload_secs) {
					secs = std::max(secs - (float) SIM_DT, (float) -SIM_DT);
				}
				weapons.locked_target = _seek(world, self);

				if (weapons.trigger_gun || (weapons.trigger && weapons.selected == WeaponKind::GUN)) {
					aircraft_fire_weapon(world, i, WeaponKind::GUN);
				}
				if (weapons.trigger && weapons.selected != WeaponKind::NONE && weapons.selected != WeaponKind::GUN
					&& (!weapons.trigger_was || weapon_spec(weapons.selected).repeat_secs > 0)) {
					aircraft_fire_weapon(world, i, weapons.selected);
				}
				// shortcut: the oil never runs out, burn it when somebody knows how fast
				weapons.smoke_on = weapons.smoke_oil > 0
					&& (weapons.trigger_smoke || (weapons.trigger && weapons.selected == WeaponKind::SMOKE));

				bool turrets_fired = false;
				for (auto& turret : self.turrets) {
					turret.weapon.reload_secs = std::max(turret.weapon.reload_secs - (float) SIM_DT, (float) -SIM_DT);
					if (turret.weapon.trigger) {
						turrets_fired = _turret_fire(world, turret, aircraft_transformation(self), self.velocity, self.id) || turrets_fired;
					}
				}
				if (turrets_fired) {
					aircraft_count_weapons(self);
				}
			} else {
				weapons.locked_target = 0;
				weapons.smoke_on = false;
			}
			weapons.trigger_was = weapons.trigger;
			weapons.trigger = weapons.trigger_gun = weapons.trigger_smoke = false;
			for (auto& turret : self.turrets) {
				turret.weapon.trigger = false;
			}
		}

		for (auto& self : world.ground_objs) {
			for (auto& turret : self.turrets) {
				if (!self.damage.destroyed) {
					turret_advance(turret, SIM_DT);
					turret.weapon.reload_secs = std::max(turret.weapon.reload_secs - (float) SIM_DT, (float) -SIM_DT);
					if (turret.weapon.trigger) {
						_turret_fire(world, turret, _transformation(self), self.angles.front * self.speed, self.id);
					}
				}
				turret.weapon.trigger = false;
			}
		}
	}

} // namespace sys
