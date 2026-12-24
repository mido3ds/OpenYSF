#include "world.h"

#include <float.h>

#include <algorithm>
#include <span>
#include <tuple>

// m/s into the ground. Airliners are built for 10 ft/s and carrier aircraft for about 20 ft/s
// shortcut: guessed and the same for all aircraft, no .dat file has such a number, change when landings are compared to YSFLIGHT
constexpr float SINK_HARMLESS = 5;
constexpr float SINK_FATAL    = 10;

// m/s, 20 kt, "too fast" away from runways says the manual. Whatever slides slower than that on its belly survives.
constexpr float GROUND_SPEED_HARMLESS = 10.3f;
constexpr float SPEED_STANDING = 1;

// parts of a landing gear that is folded more than that don't carry the aircraft
constexpr float GEAR_CARRIES = 0.5f;

// MAXSPEED is the speed never to exceed, and by 14 CFR 23.1505 it is at most 0.9 of the one that the aircraft is built for
constexpr float SPEED_BREAKS = 1 / 0.9f;

// shortcut: a wreck falls as a stone that never gets faster than that (m/s), and slides with the friction of metal on concrete
constexpr float WRECK_SPEED_MAX = 100;
constexpr float WRECK_FRICTION  = 0.6f;
constexpr float WRECK_FALL_OVER_SPEED = 2; // radians/s, less the flatter it lies

ObjectId object_id_next() {
	static ObjectId last;
	return ++last;
}

mu::StrView damage_cause_name(DamageCause cause) {
	switch (cause) {
	case DamageCause::NONE:          return "none";
	case DamageCause::AIRCRAFT:      return "aircraft";
	case DamageCause::GROUND_OBJECT: return "ground object";
	case DamageCause::GROUND:        return "ground";
	case DamageCause::TAIL_STRIKE:   return "tail strike";
	case DamageCause::GEAR_UP:       return "gear up";
	case DamageCause::HARD_LANDING:  return "hard landing";
	case DamageCause::NO_LANDING:    return "no landing";
	case DamageCause::OVERSTRESS:    return "overstress";
	case DamageCause::TREE:          return "tree";
	case DamageCause::HOUSE:         return "house";
	case DamageCause::WEAPON:        return "weapon";
	}
	mu_unreachable();
	return {}; // it does nothing in a Release build
}

// Biggest load that is allowed (g): 14 CFR 23.337 for NORMAL, UTILITY and AEROBATIC.
// shortcut: typical numbers for the others, no .dat file has any
static float _load_max(mu::StrView category) {
	constexpr struct { mu::StrView category; float allowed; } LOADS[] = {
		{"NORMAL", 3.8f}, {"UTILITY", 4.4f}, {"AEROBATIC", 6}, {"TRAINER", 7.33f}, {"ATTACKER", 7.33f},
		{"FIGHTER", 9}, {"WW2FIGHTER", 8}, {"WW2BOMBER", 3}, {"HEAVYBOMBER", 3},
	};
	for (const auto& load : LOADS) {
		if (load.category == category) {
			return load.allowed;
		}
	}
	return LOADS[0].allowed;
}

void aircraft_load_crash(Aircraft& self) {
	self.collision_model = collision_model_from_file(self.aircraft_template.collision);
	if (self.collision_model.vertices.empty()) {
		mu::log_warning("'{}' has no collision model, take the box around it", self.aircraft_template.short_name);
		self.collision_model = collision_model_from_box(self.initial_aabb);
	}
	// HTRADIUS  8.0m                #OUTSIDE SPHERE RADIUS
	// many are smaller than the model, only the biggest of both never misses
	float radius = 0;
	datmap_get_floats(self.dat, "HTRADIUS", {&radius});
	self.collision_model.radius = std::max(self.collision_model.radius, radius);

	// STRENGTH 10
	self.damage = {};
	datmap_get_floats(self.dat, "STRENGTH", {&self.damage.strength});

	auto& crash = self.crash;
	const auto* wheels = self.landing_gear.wheels;

	// cessna172r.dat and mu2.dat have wheels that end above the lowest point of the body
	auto down = normalize_or_zero(glm::cross(wheels[2] - wheels[0], wheels[1] - wheels[0]));
	if (std::abs(down.y) < 0.5f) {
		down = {0, 1, 0};
	}
	down = down.y < 0 ? -down : down;
	crash.body_depth = 0;
	for (const auto& v : self.collision_model.vertices) {
		crash.body_depth = std::max(crash.body_depth, glm::dot(v - wheels[0], down));
	}
	crash.body_depth += 0.05f;

	crash.points = self.collision_model.vertices;
	std::sort(crash.points.begin(), crash.points.end(), [](const glm::vec3& a, const glm::vec3& b) {
		return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
	});
	crash.points.erase(std::unique(crash.points.begin(), crash.points.end()), crash.points.end());

	// CATEGORY FIGHTER
	crash.load_max = LOAD_BREAKS * _load_max(datmap_get_str(self.dat, "CATEGORY"));
	crash.load_min = -0.4f * crash.load_max; // 14 CFR 23.337

	// MAXSPEED 480km/h              #MAXIMUM SPEED
	float speed_max = INFINITY;
	datmap_get_floats(self.dat, "MAXSPEED", {&speed_max});
	crash.speed_max = speed_max * SPEED_BREAKS;
}

void ground_obj_load_crash(GroundObj& self) {
	self.collision_model = collision_model_from_file(self.ground_obj_template.coll_srf);
	if (self.collision_model.vertices.empty()) {
		mu::log_warning("'{}' has no collision model, take the box around it", self.ground_obj_template.short_name);
		self.collision_model = collision_model_from_box(self.initial_aabb);
	}
	float radius = 0;
	datmap_get_floats(self.dat, "HTRADIUS", {&radius});
	self.collision_model.radius = std::max(self.collision_model.radius, radius);

	self.damage = {};
	datmap_get_floats(self.dat, "STRENGTH", {&self.damage.strength});
	// MINIDAMG 1
	self.min_damage = 0;
	datmap_get_floats(self.dat, "MINIDAMG", {&self.min_damage});

	// CARRIER ground/carrier.acp
	// ships, bridges, elevated runways and whole islands, the first line of that file is the model of the deck
	self.deck = self.obstacles = collision_model_new({});
	if (const auto acp = datmap_get_str(self.dat, "CARRIER"); !acp.empty()) {
		parser_try(acp, [&] {
			auto parser = parser_from_file(assets_path(acp), mu::memory::tmp());
			self.deck = collision_model_from_file(assets_path(parser_token_str(parser, mu::memory::tmp())));
		});

		// shortcut: nothing low stands in the way on a deck with slopes, because its highest place counts everywhere
		constexpr float MARGIN = 1.5f;
		const float top = self.deck.aabb.min.y - MARGIN;
		const auto& all = self.collision_model.vertices;
		mu::Vec<glm::vec3> vertices;
		for (size_t i = 0; i + 2 < all.size(); i += 3) {
			if (std::min({all[i].y, all[i+1].y, all[i+2].y}) < top) {
				vertices.insert(vertices.end(), &all[i], &all[i] + 3);
			}
		}
		self.obstacles = collision_model_new(std::move(vertices));
	}
}

// true if it's the end of it
static bool _damage_add(World& world, Damage& self, DamageEvent event) {
	if (self.destroyed || !(event.damage > 0)) {
		return false;
	}
	self.taken += event.damage;
	self.cause = event.cause;
	self.destroyed = self.taken >= self.strength;

	event.kind = self.destroyed ? DamageEventKind::DESTROYED : DamageEventKind::HIT;
	event.time = world.sim.time;
	event.from_network = world.network.is_applying;
	world.damage_events.push_back(event);
	if (self.destroyed) {
		const int attacker = world_find_aircraft(world, event.attacker);
		const int iff = event.is_aircraft ? world.aircrafts[event.index].iff : world.ground_objs[event.index].spawn.iff;
		if (attacker != -1 && world.aircrafts[attacker].iff != iff) { // nobody gets points for his friends or himself
			auto& kills = world.aircrafts[attacker].weapons.kills;
			(event.is_aircraft ? kills.aircraft : kills.ground_objs)++;
		}
	}
	return self.destroyed;
}

void aircraft_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position, ObjectId attacker) {
	if (!net_may_damage(world, true, index, cause)) {
		return;
	}
	auto& self = world.aircrafts[index];
	const bool destroyed = _damage_add(world, self.damage, DamageEvent {
		.cause = cause, .is_aircraft = true, .index = index, .position = position, .velocity = self.velocity, .damage = damage,
		.attacker = attacker, .target = self.id,
	});
	if (destroyed) {
		mu::log_info("'{}' is destroyed, cause: {}", self.aircraft_template.short_name, damage_cause_name(cause));
		self.controls.throttle = self.engine.speed_percent = 0;
		self.controls.afterburner = false;
		self.engine.cutoff = true;
		self.forces = {};
		if (!self.crash.was_on_ground) {
			self.angular_velocity += glm::vec3{-0.3f, 0, 1.5f}; // nobody holds it anymore: the nose falls and it rolls
		}
	}
}

void ground_obj_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position, ObjectId attacker) {
	auto& self = world.ground_objs[index];
	// "GUN has no effect against a huge target like bridges and aircraft carriers", they have MINIDAMG 1,
	// "except the gun loaded on A-10A", it has GUNPOWER 5
	if (!(damage > self.min_damage) || !net_may_damage(world, false, index, cause)) {
		return;
	}
	const bool destroyed = _damage_add(world, self.damage, DamageEvent {
		.cause = cause, .is_aircraft = false, .index = index, .position = position,
		.velocity = self.angles.front * self.speed, .damage = damage, .attacker = attacker, .target = self.id,
	});
	if (destroyed) {
		mu::log_info("'{}' is destroyed, cause: {}", self.ground_obj_template.short_name, damage_cause_name(cause));
		self.speed = 0;
	}
}

void aircraft_respawn(World& world, int index) {
	auto& self = world.aircrafts[index];
	aircraft_unload(self);

	auto fresh = aircraft_new(self.aircraft_template);
	for (auto& other : world.aircrafts) {
		if (other.pilot.order.target == self.id) {
			other.pilot.order.target = fresh.id; // its wingmen come back to it, and its enemies too
		}
	}
	mission_aircraft_respawned(world, self.id, fresh.id);
	fresh.tag = self.tag;
	fresh.is_traffic = self.is_traffic;
	if (index != player_index(world)) {
		fresh.pilot = self.pilot;
		pilot_restart(fresh.pilot);
	}
	if (self.has_start) {
		aircraft_set_start(fresh, self.start);
	} else if (!world.scenery.start_infos.empty()) {
		aircraft_set_start(fresh, world.scenery.start_infos[0]);
	}
	fresh.iff = self.iff; // not of the start
	fresh.own_iff = self.own_iff;
	fresh.weapons.kills = self.weapons.kills;
	self = std::move(fresh);

	// now, because a frame may be drawn before the next step
	aircraft_load(self, world.is_realistic);
	sys::aircrafts_park(world);
}

// Of some points of an aircraft, how deep (m) it is in the ground, less than 0 if it's above.
struct LowestPoint {
	float depth = -FLT_MAX;
	glm::vec3 local, pos;
	glm::vec3 normal; // of the ground there
	bool at_wall = false; // others are in something so steep that it can't be the ground
};

// look_for_walls: leave out what is deeper than it can get in one step, unless everything is
template<typename Points>
static LowestPoint _lowest_point(const World& world, const Aircraft& self, const Points& points, bool look_for_walls = false) {
	const auto transformation = aircraft_transformation(self);
	// from where the aircraft was, because what is deep in a deck isn't above it anymore
	const float y = std::min(self.translation.y, self.step_start.translation.y);
	LowestPoint out, in_wall;
	for (const auto& local : points) {
		const auto pos = glm::vec3(transformation * glm::vec4(local, 1));
		const auto ground = world_surface_at(world, {pos.x, y, pos.z});
		const float depth = pos.y - ground.y;
		const float slope = glm::length(glm::vec2(ground.normal.x, ground.normal.z)) / -ground.normal.y;
		const bool too_deep = look_for_walls && depth > 1 + 2 * glm::length(self.velocity) * (float) SIM_DT * (1 + slope);
		auto& lowest = too_deep ? in_wall : out;
		if (depth > lowest.depth) {
			lowest = LowestPoint { .depth = depth, .local = local, .pos = pos, .normal = ground.normal };
		}
	}
	if (out.depth == -FLT_MAX) {
		return in_wall;
	}
	out.at_wall = in_wall.depth > 0;
	return out;
}

// Nothing of it can touch the ground, so nobody has to look for all of its corners.
// shortcut: by the ground right under it, wrong next to a cliff steeper than 84 degrees
static bool _is_high(const Aircraft& self, const GroundSurface& surface) {
	return aircraft_altitude(self, surface.y) > 10 * self.collision_model.radius;
}

void aircraft_wreck_advance(World& world, int index) {
	constexpr float DT = SIM_DT;
	auto& self = world.aircrafts[index];
	auto& on_ground = self.crash.was_on_ground;
	if (on_ground && self.velocity == glm::vec3(0, 0, 0) && self.angular_velocity == glm::vec3(0, 0, 0)) {
		return;
	}

	const float drag = GRAVITY * glm::length2(self.velocity) / (WRECK_SPEED_MAX * WRECK_SPEED_MAX);
	self.acceleration = glm::vec3{0, GRAVITY, 0} - normalize_or_zero(self.velocity) * drag;
	self.velocity += self.acceleration * DT;
	const auto before = self.translation;
	self.translation += self.velocity * DT;
	if (const float omega = glm::length(self.angular_velocity); omega > 0.0001f) {
		self.orientation = glm::normalize(self.orientation * glm::angleAxis(omega * DT, self.angular_velocity / omega));
	}

	LowestPoint lowest;
	if (!_is_high(self, world_surface_at(world, self.translation))) {
		lowest = _lowest_point(world, self, self.crash.points, true);
	}
	if (lowest.at_wall) {
		self.translation = {before.x, self.translation.y, before.z};
		self.velocity.x = self.velocity.z = 0;
		lowest = _lowest_point(world, self, self.crash.points, true);
	}
	self.forces.ground = lowest.depth >= 0 ? aircraft_mass_total(self) * GRAVITY : 0;
	if (lowest.depth >= 0) {
		if (!on_ground) {
			on_ground = true;
			world.damage_events.push_back(DamageEvent {
				.kind = DamageEventKind::WRECK_LANDED, .cause = self.damage.cause, .time = world.sim.time,
				.is_aircraft = true, .index = index, .position = lowest.pos, .velocity = self.velocity, .target = self.id,
			});
		}
		// The ground takes all of the speed into it, and friction a part of that from the speed along it. So steep mountains
		// stop it, and what weight does in each step makes it slide less far.
		const auto& normal = lowest.normal;
		self.translation -= normal * (lowest.depth * normal.y); // the shortest way out
		const float into_ground = std::max(-glm::dot(self.velocity, normal), 0.0f);
		self.velocity += into_ground * normal;
		const float speed = glm::length(self.velocity), friction = WRECK_FRICTION * into_ground;
		self.velocity *= speed > friction ? 1 - friction / speed : 0.0f;

		// falls over until it lies on its belly or its back
		const auto up = self.orientation * glm::vec3{0, -1, 0};
		const auto target = glm::dot(up, normal) < 0 ? -normal : normal;
		const auto axis = glm::cross(up, target); // as long as the sine of the angle
		self.angular_velocity = glm::length(axis) < 0.01f ? glm::vec3{}
			: glm::inverse(self.orientation) * axis * WRECK_FALL_OVER_SPEED;
	}

	self.current_aabb = aabb_transform(self.initial_aabb, aircraft_transformation(self));
}

static void _aircraft_destroy(World& world, int index, DamageCause cause, const glm::vec3& position) {
	aircraft_damage(world, index, world.aircrafts[index].damage.strength, cause, position);
}

// What the pilot did to the aircraft with the ground. The physics already stopped it there, so the speed that matters
// is the one before the step.
static void _handle_ground(World& world, int index) {
	auto& self = world.aircrafts[index];
	auto& crash = self.crash;
	const bool was_on_ground = crash.was_on_ground;
	const auto velocity = self.step_start.velocity - self.deck_velocity; // over the deck if it's on a ship
	const float speed = glm::length(velocity);

	// nothing below breaks it that slow, and the ground under each point of many parked aircraft costs milliseconds
	if (speed <= SPEED_STANDING) {
		crash.was_on_ground = aircraft_on_ground(self);
		return;
	}

	const auto surface = world_surface_at(world, self.translation);
	const float sink = -glm::dot(velocity, surface.normal);

	if (_is_high(self, surface)) {
		crash.was_on_ground = false;
		return;
	}

	const bool gear_is_down = self.controls.gear.actual > GEAR_CARRIES;
	const float up = (self.orientation * glm::vec3{0, 1, 0}).y; // 1 -> level, 0 -> on its side, -1 -> on its back
	const bool wheels_carry = gear_is_down && up > 0;
	const float wheels_depth = wheels_carry ? _lowest_point(world, self, std::span(self.landing_gear.wheels, 3)).depth : 0;
	const auto body = _lowest_point(world, self, crash.points);

	const bool on_ground = aircraft_on_ground(self);
	// what is deeper in the ground than the wheels touches it, and suspensions move
	const bool on_body = body.depth - std::max(wheels_depth, 0.0f) > crash.body_depth || (on_ground && !wheels_carry);
	crash.was_on_ground = on_ground || on_body;

	if (on_body && speed > GROUND_SPEED_HARMLESS) {
		const float nose_up = -(self.orientation * glm::vec3{0, 0, 1}).y;
		const float bank = std::abs((self.orientation * glm::vec3{1, 0, 0}).y);
		const bool on_tail = wheels_carry && body.local.z < self.landing_gear.wheels[0].z && nose_up > bank;
		if (!on_tail || !world.settings.no_tail_strike || sink > SINK_FATAL) {
			// The physics has put it on the ground, on top of a cliff too. Go back, the wreck gets there by its own.
			const auto back = self.step_start.translation - self.translation;
			self.translation = self.step_start.translation;
			self.orientation = self.step_start.orientation;
			self.velocity = self.step_start.velocity;

			// wheels would have saved it only if it came as if to land
			const bool was_cliff = std::max(body.depth, glm::length(back)) > 1 + 2 * speed * (float) SIM_DT;
			const bool as_if_to_land = up > 0.9f && -glm::dot(velocity, body.normal) <= SINK_FATAL && !was_cliff;
			_aircraft_destroy(world, index, on_tail ? DamageCause::TAIL_STRIKE
				: !gear_is_down && as_if_to_land ? DamageCause::GEAR_UP : DamageCause::GROUND, body.pos + back);
			return;
		}
	}

	if (on_ground && !was_on_ground && sink > SINK_HARMLESS) {
		const float part = std::min((sink - SINK_HARMLESS) / (SINK_FATAL - SINK_HARMLESS), 1.0f);
		aircraft_damage(world, index, part * self.damage.strength, DamageCause::HARD_LANDING, body.pos);
	}

	if (on_ground && !world.settings.can_land_anywhere
		&& surface.area != AreaKind::LAND && surface.region == FieldID::NONE) {
		_aircraft_destroy(world, index, DamageCause::NO_LANDING, body.pos);
	}
}

float aircraft_breaking_speed(const Aircraft& self, float air_density) {
	const auto& cd = self.cd_consts;
	const bool is_mach = self.is_realistic && cd.wave_speed_to > 0;
	return std::max(self.crash.speed_max, is_mach ? SPEED_BREAKS * cd.wave_speed_end * speed_of_sound_in(air_density) / SPEED_OF_SOUND_AT_SEA : 0);
}

static void _handle_overstress(World& world, int index) {
	const auto& self = world.aircrafts[index];
	const float air_density = air_density_at(world.scenery.root_fld.base_elevation - self.translation.y);
	const float load = self.forces.airlift / (aircraft_mass_total(self) * GRAVITY); // of the wings, wheels carry the rest
	if (load > self.crash.load_max || load < self.crash.load_min || aircraft_airspeed(self) > aircraft_breaking_speed(self, air_density)) {
		_aircraft_destroy(world, index, DamageCause::OVERSTRESS, self.translation);
	}
}

namespace sys {

	void aircrafts_handle_crashes(World& world) {
		DEF_SYSTEM

		if (!world.settings.handle_collision) {
			return;
		}

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			const auto& aircraft = world.aircrafts[i];
			if (aircraft.is_remote) {
				continue; // whoever simulates it says when it crashes
			}
			if (aircraft.visible && !aircraft.damage.destroyed) {
				_handle_ground(world, i);
			}
			if (aircraft.visible && !aircraft.damage.destroyed && world.settings.overstress) {
				_handle_overstress(world, i);
			}
		}
	}

} // namespace sys
