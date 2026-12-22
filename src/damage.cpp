#include "world.h"

#include <float.h>

#include <algorithm>
#include <tuple>

// m/s into the ground. Airliners are built for 10 ft/s and carrier aircraft for about 20 ft/s
// shortcut: guessed and the same for all aircraft, no .dat file has such a number, change when landings are compared to YSFLIGHT
constexpr float SINK_HARMLESS = 5;
constexpr float SINK_FATAL    = 10;

// m/s, 20 kt, "too fast" away from runways says the manual. Whatever slides slower than that on its belly survives.
constexpr float GROUND_SPEED_HARMLESS = 10.3f;

// parts of a landing gear that is folded more than that don't carry the aircraft
constexpr float GEAR_CARRIES = 0.5f;

// MAXSPEED is the speed never to exceed, and by 14 CFR 23.1505 it is at most 0.9 of the one that the aircraft is built for
constexpr float SPEED_BREAKS = 1 / 0.9f;

// shortcut: a wreck falls as a stone that never gets faster than that (m/s), and slides with the friction of metal on concrete
constexpr float WRECK_SPEED_MAX = 100;
constexpr float WRECK_FRICTION  = 0.6f;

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
	case DamageCause::WEAPON:        return "weapon";
	}
	mu_unreachable();
}

// Ultimate load, 1.5 of the biggest that is allowed: 14 CFR 23.303 and 23.337 for NORMAL, UTILITY and AEROBATIC.
// shortcut: typical numbers for the others, no .dat file has any
static float _load_max(mu::StrView category) {
	constexpr struct { mu::StrView category; float allowed; } LOADS[] = {
		{"NORMAL", 3.8f}, {"UTILITY", 4.4f}, {"AEROBATIC", 6}, {"TRAINER", 7.33f}, {"ATTACKER", 7.33f},
		{"FIGHTER", 9}, {"WW2FIGHTER", 8}, {"WW2BOMBER", 3}, {"HEAVYBOMBER", 3},
	};
	for (const auto& load : LOADS) {
		if (load.category == category) {
			return 1.5f * load.allowed;
		}
	}
	return 1.5f * LOADS[0].allowed;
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

	// WHELGEAR  0.0m -2.10m  1.75m  #WHEEL POSITION
	// LEFTGEAR -1.3m -2.00m -2.30m  #LEFT LANDING GEAR POSITION
	// RIGHGEAR  1.3m -2.00m -2.30m  #RIGHT LANDING GEAR POSITION
	auto& crash = self.crash;
	const char* KEYS[] = {"WHELGEAR", "LEFTGEAR", "RIGHGEAR"};
	for (int i = 0; i < 3; i++) {
		auto& wheel = crash.wheels[i];
		if (datmap_get_floats(self.dat, KEYS[i], {&wheel.x, &wheel.y, &wheel.z})) {
			wheel.y = -wheel.y; // files have +y up
		} else {
			wheel = {0, std::max(self.initial_aabb.max.y, 0.0f), 0};
		}
	}
	// RETRGEAR TRUE                 #HAS RETRACTABLE LANDING GEAR?
	crash.gear_is_fixed = datmap_get_str(self.dat, "RETRGEAR") == "FALSE";

	// cessna172r.dat and mu2.dat have wheels that end above the lowest point of the body
	auto down = normalize_or_zero(glm::cross(crash.wheels[0] - crash.wheels[1], crash.wheels[2] - crash.wheels[1]));
	if (std::abs(down.y) < 0.5f) {
		down = {0, 1, 0};
	}
	down = down.y < 0 ? -down : down;
	crash.body_depth = 0;
	for (const auto& v : self.collision_model.vertices) {
		crash.body_depth = std::max(crash.body_depth, glm::dot(v - crash.wheels[1], down));
	}
	crash.body_depth += 0.05f;

	crash.points = self.collision_model.vertices;
	std::sort(crash.points.begin(), crash.points.end(), [](const glm::vec3& a, const glm::vec3& b) {
		return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
	});
	crash.points.erase(std::unique(crash.points.begin(), crash.points.end()), crash.points.end());

	// CATEGORY FIGHTER
	crash.load_max = _load_max(datmap_get_str(self.dat, "CATEGORY"));
	crash.load_min = -0.4f * crash.load_max; // 14 CFR 23.337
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
	world.damage_events.push_back(event);
	return self.destroyed;
}

void aircraft_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position) {
	auto& self = world.aircrafts[index];
	const bool destroyed = _damage_add(world, self.damage, DamageEvent {
		.cause = cause, .is_aircraft = true, .index = index, .position = position, .velocity = self.velocity, .damage = damage,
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

void ground_obj_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position) {
	auto& self = world.ground_objs[index];
	// "GUN has no effect against a huge target like bridges and aircraft carriers", they have MINIDAMG 1,
	// "except the gun loaded on A-10A", it has GUNPOWER 5
	if (!(damage > self.min_damage)) {
		return;
	}
	const bool destroyed = _damage_add(world, self.damage, DamageEvent {
		.cause = cause, .is_aircraft = false, .index = index, .position = position,
		.velocity = self.angles.front * self.speed, .damage = damage,
	});
	if (destroyed) {
		mu::log_info("'{}' is destroyed, cause: {}", self.ground_obj_template.short_name, damage_cause_name(cause));
		self.speed = 0;
	}
}

void aircraft_respawn(World& world, int index) {
	auto& self = world.aircrafts[index];
	if (self.audio_playback_id != 0) {
		audio_device_stop_by_id(world.audio_device, self.audio_playback_id);
	}
	aircraft_unload(self);

	auto fresh = aircraft_new(self.aircraft_template);
	if (self.has_start) {
		aircraft_set_start(fresh, self.start);
	} else if (!world.scenery.start_infos.empty()) {
		aircraft_set_start(fresh, world.scenery.start_infos[0]);
	}
	self = std::move(fresh);
}

// Of some points of an aircraft, how deep (m) it is in the ground, less than 0 if it's above.
struct LowestPoint {
	float depth = -FLT_MAX;
	glm::vec3 local, pos;
};

template<typename Points>
static LowestPoint _lowest_point(const World& world, const Aircraft& self, const Points& points) {
	const auto transformation = aircraft_transformation(self);
	// from where the aircraft was, because what is deep in a deck isn't above it anymore
	const float y = std::min(self.translation.y, self.step_start.translation.y);
	LowestPoint out;
	for (const auto& local : points) {
		const auto pos = glm::vec3(transformation * glm::vec4(local, 1));
		const float depth = pos.y - world_surface_at(world, {pos.x, y, pos.z}).y;
		if (depth > out.depth) {
			out = LowestPoint { .depth = depth, .local = local, .pos = pos };
		}
	}
	return out;
}

void aircraft_wreck_advance(World& world, int index) {
	constexpr float DT = SIM_DT;
	auto& self = world.aircrafts[index];
	auto& on_ground = self.crash.was_on_ground;
	if (on_ground && self.velocity == glm::vec3(0, 0, 0)) {
		return;
	}

	const float drag = GRAVITY * glm::length2(self.velocity) / (WRECK_SPEED_MAX * WRECK_SPEED_MAX);
	self.acceleration = glm::vec3{0, GRAVITY, 0} - normalize_or_zero(self.velocity) * drag;
	self.velocity += self.acceleration * DT;
	self.translation += self.velocity * DT;
	if (const float omega = glm::length(self.angular_velocity); omega > 0.0001f) {
		self.orientation = glm::normalize(self.orientation * glm::angleAxis(omega * DT, self.angular_velocity / omega));
	}

	const auto lowest = _lowest_point(world, self, self.crash.points);
	if (lowest.depth >= 0) {
		if (!on_ground) {
			on_ground = true;
			world.damage_events.push_back(DamageEvent {
				.kind = DamageEventKind::WRECK_LANDED, .cause = self.damage.cause, .time = world.sim.time,
				.is_aircraft = true, .index = index, .position = lowest.pos, .velocity = self.velocity,
			});
		}
		self.translation.y -= lowest.depth;
		self.angular_velocity = {};
		self.velocity.y = 0;
		self.velocity -= normalize_or_zero(self.velocity) * std::min(WRECK_FRICTION * GRAVITY * DT, glm::length(self.velocity));
	}

	self.current_aabb = aabb_transform(self.initial_aabb, aircraft_transformation(self));
}

// on land, or at an airport whatever is around it
static bool _can_land_at(World& world, const glm::vec3& pos) {
	if (world_surface_at(world, pos).area == AreaKind::LAND) {
		return true;
	}
	for (const Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
		for (const auto& region : field->regions) {
			if (region.id != FieldID::RUNWAY && region.id != FieldID::TAXIWAY && region.id != FieldID::AIRPORT_AREA) {
				continue;
			}
			const auto local = glm::inverse(field->transformation * region.transformation) * glm::vec4(pos, 1);
			const auto low = glm::min(region.min, region.max), high = glm::max(region.min, region.max);
			if (local.x >= low.x && local.x <= high.x && local.z >= low.y && local.z <= high.y) {
				return true;
			}
		}
	}
	return false;
}

static void _aircraft_destroy(World& world, int index, DamageCause cause, const glm::vec3& position) {
	aircraft_damage(world, index, world.aircrafts[index].damage.strength, cause, position);
}

// What the pilot did to the aircraft with the ground. The physics already stopped it there, so the speed that matters
// is the one before the step.
static void _handle_ground(World& world, int index) {
	auto& self = world.aircrafts[index];
	auto& crash = self.crash;
	const auto surface = world_surface_at(world, self.translation);
	const bool was_on_ground = crash.was_on_ground;
	const float speed = glm::length(self.step_start.velocity);
	const float sink = -glm::dot(self.step_start.velocity, surface.normal);

	// shortcut: too high above the ground right under it to touch anything, wrong next to a cliff steeper than 84 degrees
	if (aircraft_altitude(self, surface.y) > 10 * self.collision_model.radius) {
		crash.was_on_ground = false;
		return;
	}

	const bool gear_is_down = crash.gear_is_fixed || self.controls.gear.actual > GEAR_CARRIES;
	const bool wheels_carry = gear_is_down && (self.orientation * glm::vec3{0, 1, 0}).y > 0; // not upside down
	const float wheels_depth = wheels_carry ? _lowest_point(world, self, crash.wheels).depth : 0;
	const auto body = _lowest_point(world, self, crash.points);

	const bool on_ground = aircraft_on_ground(self, surface.y) || wheels_depth > 0;
	// what is deeper in the ground than the wheels touches it, and suspensions move
	const bool on_body = body.depth - std::max(wheels_depth, 0.0f) > crash.body_depth || (on_ground && !wheels_carry);
	crash.was_on_ground = on_ground || on_body;

	if (on_body && speed > GROUND_SPEED_HARMLESS) {
		const float nose_up = -(self.orientation * glm::vec3{0, 0, 1}).y;
		const float bank = std::abs((self.orientation * glm::vec3{1, 0, 0}).y);
		const bool on_tail = wheels_carry && body.local.z < crash.wheels[1].z && nose_up > bank;
		if (!on_tail || !world.settings.no_tail_strike || sink > SINK_FATAL) {
			_aircraft_destroy(world, index, !gear_is_down ? DamageCause::GEAR_UP : on_tail ? DamageCause::TAIL_STRIKE : DamageCause::GROUND, body.pos);
			return;
		}
	}

	if (on_ground && !was_on_ground && sink > SINK_HARMLESS) {
		const float part = std::min((sink - SINK_HARMLESS) / (SINK_FATAL - SINK_HARMLESS), 1.0f);
		aircraft_damage(world, index, part * self.damage.strength, DamageCause::HARD_LANDING, body.pos);
	}

	if (on_ground && !world.settings.can_land_anywhere && speed > 1 && !_can_land_at(world, self.translation)) {
		_aircraft_destroy(world, index, DamageCause::NO_LANDING, body.pos);
	}
}

static void _handle_overstress(World& world, int index) {
	const auto& self = world.aircrafts[index];
	const float ground_y = world_surface_at(world, self.translation).y;
	const float load = aircraft_load_factor(self, ground_y);
	if (load > self.crash.load_max || load < self.crash.load_min || glm::length(self.velocity) > self.max_velocity * SPEED_BREAKS) {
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
			if (aircraft.visible && !aircraft.damage.destroyed) {
				_handle_ground(world, i);
			}
			if (aircraft.visible && !aircraft.damage.destroyed && world.settings.overstress) {
				_handle_overstress(world, i);
			}
		}
	}

} // namespace sys
