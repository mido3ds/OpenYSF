#include "world.h"
#include "pilot_tasks.h"

#include <algorithm>

constexpr float LOOK_PERIOD = 1.5f; // seconds between two looks for a better target

// What a pilot of level 1 does worse than the one of level 5, who makes none of these mistakes. The others have a part of each, see _lack().
// How hard they turn is Pilot::skill itself. shortcut: guessed, and tried out in duels of all levels
constexpr float AIM_SWAY      = 0.35f; // degrees that he aims beside the target, to both sides
constexpr float AIM_TOLERANCE = 1;     // times the size of the target that his gun may point further away from there when he fires
constexpr float AIM_DISTANCE  = 100;   // metres that he stays further behind it
constexpr float HEAD_ON_LATE  = 0.8f;  // of the range of the gun that he lets one come nearer who flies towards him, else he would win by firing too early
constexpr float SEES_ENEMY    = 4;     // seconds until he finds out who is behind him, and more until he looks for a better target
constexpr float SEES_TURN     = 0.5f;  // seconds until he sees that the target turns another way
constexpr float SEES_MISSILE  = 5;     // seconds after somebody has fired it at him
constexpr float SEES_LOCK     = 6;     // seconds that he has a target in sight before he fires a missile, and more between two of them
constexpr float MISSILE_RANGE = 0.25f; // of the range that he fires one from further away, where it may not get there
constexpr float DODGES_FROM   = 40;    // metres that he stays further away from others. No mistake, but without it bad pilots touch each other more often

// 1 -> level 1, 0 -> level 5
static float _lack(const Aircraft& self) {
	return (1 - self.pilot.skill) / (1 - PILOT_SKILL_MIN);
}

static bool _is_hostile(const Aircraft& self, const Aircraft& other) {
	return other.id != self.id && other.iff != self.iff && !other.damage.destroyed && other.visible;
}

static float _angle(const glm::vec3& a, const glm::vec3& b) {
	return std::acos(clamp(glm::dot(normalize_or_zero(a), normalize_or_zero(b)), -1.0f, 1.0f));
}

// its nose is on the other one, or its orders are to shoot it down
static bool _attacks(const Aircraft& self, const Aircraft& other) {
	constexpr float DISTANCE = 6000, ANGLE = 0.4f;
	const auto way = other.translation - self.translation;
	return !aircraft_on_ground(self) && glm::length(way) < DISTANCE
		&& (self.pilot.enemy == other.id || _angle(self.orientation * glm::vec3{0, 0, 1}, way) < ANGLE);
}

/////////////////////////////// weapons ///////////////////////////////

static bool _has(const Aircraft& self, WeaponKind kind) {
	return self.weapons.counts[(int) kind] > 0;
}

static bool _can_fight_aircraft(const Aircraft& self) {
	return _has(self, WeaponKind::AIM120) || _has(self, WeaponKind::AIM9X) || _has(self, WeaponKind::AIM9) || self.weapons.gun_rounds > 0;
}

static WeaponKind _bomb(const Aircraft& self) {
	for (const auto kind : {WeaponKind::B500, WeaponKind::B250, WeaponKind::B500HD}) {
		if (_has(self, kind)) {
			return kind;
		}
	}
	return WeaponKind::NONE;
}

static bool _can_fight_ground(const Aircraft& self) {
	return _has(self, WeaponKind::AGM65) || _has(self, WeaponKind::RKT) || _bomb(self) != WeaponKind::NONE || self.weapons.gun_rounds > 0;
}

// Those of its missiles that are still on the way there will do.
static bool _missiles_are_enough(const World& world, const Aircraft& self, ObjectId target) {
	float damage = 0;
	for (const auto& projectile : world.projectiles) {
		if (projectile.shooter == self.id && projectile.target == target && weapon_spec(projectile.kind).seeker != WeaponSeeker::NONE) {
			damage += projectile.damage;
		}
	}
	const int aircraft = world_find_aircraft(world, target), ground_obj = world_find_ground_obj(world, target);
	const auto* state = aircraft != -1 ? &world.aircrafts[aircraft].damage : ground_obj != -1 ? &world.ground_objs[ground_obj].damage : nullptr;
	return damage > 0 && (!state || state->taken + damage >= state->strength);
}

static void _fire_missile(World& world, int index, WeaponKind kind, const glm::vec3& way, float range_min, float range_max, float angle_max) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	constexpr float PAUSE = 4; // seconds, to see what the last one does
	if (!aircraft_select_weapon(self, kind)) {
		return;
	}
	const float distance = glm::length(way), hesitates = SEES_LOCK * _lack(self);
	const bool is_in_sight = self.weapons.locked_target == pilot.enemy && distance > range_min && distance < range_max * (1 + MISSILE_RANGE * _lack(self))
		&& _angle(self.orientation * glm::vec3{0, 0, 1}, way) < angle_max;
	if (!is_in_sight) {
		pilot.trigger_time = std::max(pilot.trigger_time, world.sim.time + hesitates);
	} else if (world.sim.time >= pilot.trigger_time && !_missiles_are_enough(world, self, pilot.enemy) && aircraft_fire_weapon(world, index, kind)) {
		pilot.trigger_time = world.sim.time + PAUSE + hesitates;
	}
}

// The nearest one that follows it, -1 if there is none that the pilot knows of.
static int _missile_seen(const World& world, const Aircraft& self) {
	const int missile = aircraft_missile_incoming(world, self);
	return missile != -1 && world.projectiles[missile].secs >= SEES_MISSILE * _lack(self) ? missile : -1;
}

void pilot_dispense_flares(World& world, int index) {
	const auto& self = world.aircrafts[index];
	constexpr float DISTANCE = 2500; // m, flares burn only for seconds
	const int missile = _missile_seen(world, self);
	if (missile != -1 && _has(self, WeaponKind::FLR) && glm::distance(world.projectiles[missile].position, self.translation) < DISTANCE) {
		aircraft_fire_weapon(world, index, WeaponKind::FLR);
	}
}

/////////////////////////////// targets ///////////////////////////////

// 0 if there is none
static ObjectId _find_aircraft(const World& world, const Aircraft& self) {
	const auto& order = self.pilot.order;
	const int by_order = world_find_aircraft(world, order.target);
	const auto* leader = order.task == PilotTask::COVER && by_order != -1 ? &world.aircrafts[by_order] : nullptr;

	constexpr float RANGE = 60000;
	float best = RANGE;
	ObjectId found = 0;
	for (const auto& other : world.aircrafts) {
		if (!_is_hostile(self, other) || aircraft_on_ground(other) || other.id == order.target
			|| (leader && !_attacks(other, *leader) && !_attacks(other, self))) {
			continue;
		}
		const auto way = other.translation - self.translation;
		// metres. What is ahead is easier to get, who attacks can't wait, and it takes time to change to another one
		float cost = glm::length(way) * (1 + 0.5f * _angle(self.velocity, way));
		cost *= _attacks(other, self) ? 0.5f : 1;
		cost *= other.id == self.pilot.enemy ? 0.7f : 1;
		if (cost < best) {
			best = cost;
			found = other.id;
		}
	}

	// the one of the order first, unless another one is on its tail
	if (!leader && by_order != -1 && _is_hostile(self, world.aircrafts[by_order]) && !aircraft_on_ground(world.aircrafts[by_order])) {
		const int other = world_find_aircraft(world, found);
		if (other == -1 || best > 3000 || !_attacks(world.aircrafts[other], self)) {
			return order.target;
		}
	}
	return found;
}

static ObjectId _find_ground_obj(const World& world, const Aircraft& self) {
	const auto& order = self.pilot.order;
	if (const int index = world_find_ground_obj(world, order.target); index != -1 && !world.ground_objs[index].damage.destroyed) {
		return order.target;
	}
	constexpr float RANGE = 40000;
	float best = RANGE;
	ObjectId found = 0;
	for (const auto& other : world.ground_objs) {
		if (other.damage.destroyed || !other.visible || !other.can_be_target || other.spawn.iff == self.iff) {
			continue;
		}
		float cost = glm::distance(other.translation, self.translation);
		cost *= other.spawn.is_primary_target ? 0.2f : !other.turrets.empty() ? 0.5f : 1;
		cost *= other.id == self.pilot.enemy ? 0.5f : 1;
		// each one takes another target, else they are in each other's way
		cost *= std::any_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const Aircraft& friendly) {
			return friendly.id != self.id && friendly.iff == self.iff && !friendly.damage.destroyed && friendly.pilot.enemy == other.id;
		}) ? 3 : 1;
		if (cost < best) {
			best = cost;
			found = other.id;
		}
	}
	return found;
}

/////////////////////////////// maneuvers ///////////////////////////////

// m/s where it turns best: slower ones have weak wings, and faster ones break or black out
static float _corner_speed(const Aircraft& self, const FlightState& state) {
	return state.stall_speed * std::sqrt(self.crash.load_max / LOAD_BREAKS);
}

// g that it may pull without getting too slow for the rest of the fight
static float _load_limit(const Aircraft& self, const FlightState& state, float skill) {
	const float slow = 1.4f * state.stall_speed, fast = std::max(0.75f * _corner_speed(self, state), 1.1f * slow);
	const float energy = clamp((state.airspeed - slow) / (fast - slow), 0.3f, 1.0f);
	return std::max(1.2f + (0.95f * skill * state.load_max - 1.2f) * energy, 1.1f);
}

bool pilot_stay_above_ground(const World& world, Aircraft& self, const FlightState& state, float margin) {
	auto& pilot = self.pilot;
	const float load = std::max(0.7f * std::min(state.load_max, 6.0f), 1.3f);
	const float airspeed = std::max(state.airspeed, 1.0f);
	if (world.sim.time >= pilot.ground_look_time) {
		pilot.ground_look_time = world.sim.time + 0.25;
		pilot.ground_ahead = pilot.altitude_min > 0 ? pilot.altitude_min - margin : -INFINITY;
		pilot.ground_is_close = false;
		const float climb_max = pilot_climb_to(state, INFINITY, 1.5f * state.stall_speed); // of the gentle way up below
		for (float seconds = 0; seconds <= 7; seconds += 0.5f) {
			if (!self.is_realistic && seconds != 0 && seconds != 2 && seconds != 4 && seconds != 7) {
				continue; // a ridge fits between two of these
			}
			const auto pos = self.translation + seconds * self.velocity;
			const float ground = -scenery_surface_at(world.scenery, pos.x, pos.z).y;
			pilot.ground_ahead = std::max(pilot.ground_ahead, ground);
			// pilot_follow() pulls half a g more than level flight needs, and who climbs steeper than that has to go down to it
			const float climb = std::min(state.climb + 0.5f * (0.5f * GRAVITY) * seconds, climb_max);
			pilot.ground_is_close |= self.is_realistic && ground + margin / 2 > state.altitude + climb * seconds;
		}
		// Not into a valley where it can't turn. The wings also carry it in the turn, and little is left for that where they are weak.
		const float across = self.is_realistic ? std::sqrt(load * load - 1) : load; // g
		for (int i = 0; i < 8; i++) {
			const auto pos = self.translation + 1.5f * airspeed * airspeed / (GRAVITY * across) * heading_dir(i * RADIANS_MAX / 8);
			pilot.ground_ahead = std::max(pilot.ground_ahead, -scenery_surface_at(world.scenery, pos.x, pos.z).y);
		}
	}
	// First it rolls until the wings pull up, and until then they may pull down. Then it's a part of a circle until it flies level.
	const auto turning = aircraft_turning(self);
	float reaction = 0.8f; // seconds
	float weight = 0;      // m/s^2, it bends the way down too when they can't carry it, that is beyond 60 degrees of bank with 2 g
	if (self.is_realistic) {
		reaction = std::max(reaction, turning.pitch_damper / std::max(turning.pitch_spring, 0.1f)); // the nose of a big one follows the stick later
		weight = clamp(1 + 2 * state.up.y, 0.0f, 1.0f) * GRAVITY;
	}
	const float roll = reaction + 1.3f * _angle(state.up, {0, -1, 0}) / std::max(turning.roll_rate, 0.2f);
	const float turned = (std::max(state.up.y, 0.0f) * std::abs(self.forces.airlift) / state.mass + weight) / airspeed * roll / 2;
	const float dive = clamp(std::asin(clamp(-state.climb / airspeed, 0.0f, 1.0f)) + turned, 0.0f, RADIANS_MAX / 4);
	const float radius = airspeed * airspeed / (GRAVITY * (load - 1));
	const float needed = radius * (1 - std::cos(dive)) + roll * std::sin(dive) * airspeed + margin;
	const float height = state.altitude - pilot.ground_ahead;
	if (height > needed) {
		return false;
	}
	constexpr float STEEP = 0.1f;
	if (dive < STEEP && !pilot.ground_is_close) {
		// it only has to climb, and who pulls hard at that gets too slow for it
		Course course {
			.track = state.track, .climb = pilot_climb_to(state, pilot.ground_ahead + margin + 100, 1.5f * state.stall_speed),
			.speed = _corner_speed(self, state), .bank_max = 1.2f, .may_use_afterburner = true,
		};
		pilot_avoid_terrain(world, self, state, course, margin / 2); // around the hills that are too steep for it
		pilot_follow(self, state, course);
		return true;
	}
	// harder if that isn't enough
	const float radius_max = std::max(height - margin / 2, 1.0f) / std::max(1 - std::cos(dive), 0.001f);
	const float pull = clamp(airspeed * airspeed / (GRAVITY * radius_max) + 1, load, std::max(0.95f * state.load_max, load));
	// away from the ground, as far as wings can: in a steep dive that is to the horizon
	const glm::vec3 up {0, -1, 0};
	const auto across = up - glm::dot(up, state.air_dir) * state.air_dir;
	pilot_steer(self, state, (glm::length(across) > 0.05f ? glm::normalize(across) : state.up) * pull * GRAVITY);
	pilot_hold_speed(self, state, _corner_speed(self, state), true);
	return true;
}

// Who climbs steeply comes to the top of it without the speed that wings need, so it bends the path down before that. True if it does.
static bool _go_over_the_top(Aircraft& self, const FlightState& state) {
	constexpr float STEEP = 0.5f, PULL = 2; // g across the path, gravity is a part of it
	const float slope = -state.air_dir.y;
	if (!self.is_realistic || slope < STEEP) {
		return false;
	}
	// about what is left of the speed then: with so much g it's exp(-(1 - cos(angle)) / PULL)
	const float at_top = std::exp((std::sqrt(std::max(1 - slope * slope, 0.0f)) - 1) / PULL) * state.airspeed;
	if (at_top > 1.4f * state.stall_speed) {
		return false;
	}
	const auto down = glm::vec3{0, 1, 0} + slope * state.air_dir;
	pilot_steer(self, state, PULL * GRAVITY * (glm::length(down) > 0.05f ? glm::normalize(down) : state.up));
	pilot_hold_speed(self, state, _corner_speed(self, state), true);
	return true;
}

constexpr float QUICKNESS = 4; // who aims at something needs quicker hands than who follows a route

// Turn the nose to aim_at. turns: radians/s that the line to there turns already, in the world
static void _point_nose(Aircraft& self, const FlightState& state, const glm::vec3& way, const glm::vec3& turns) {
	const auto nose = self.orientation * glm::vec3{0, 0, 1};
	const auto to = normalize_or_zero(way);
	const float angle = _angle(nose, to);
	const float limit = _load_limit(self, state, self.pilot.skill) * GRAVITY;

	constexpr float GAIN = 1.5f; // 1/s, slower than it rolls
	auto side = normalize_or_zero(to - glm::dot(to, nose) * nose);
	if (side == glm::vec3{0, 0, 0} && angle > 1) {
		side = state.up; // right behind it
	}
	auto accel = state.airspeed * (GAIN * std::min(angle, 1.5f) * side + glm::cross(turns, to));
	if (glm::length(accel) > limit) {
		accel *= limit / glm::length(accel);
	}
	pilot_steer(self, state, accel, QUICKNESS);
}

// Two that fly at each other don't have to die. True if it gets out of the way of the first one that it would hit.
static bool _avoid_collision(const World& world, Aircraft& self, const FlightState& state) {
	constexpr float SECONDS = 2.5f, SECONDS_BESIDE = 6, SECONDS_OF_ENEMY = 2, DISTANCE = 45; // the enemy is in the gunsight until then
	float soonest = INFINITY;
	glm::vec3 miss {}, beside {}; // where it is when it's the nearest, and now if both chase the same one and come together slowly
	for (const auto& other : world.aircrafts) {
		const auto way = other.translation - self.translation, velocity = other.velocity - self.velocity;
		const float time = -glm::dot(way, velocity) / std::max(glm::length2(velocity), 1.0f);
		const bool is_beside = other.id != self.pilot.enemy && glm::dot(self.velocity, other.velocity) > 0;
		const float ahead = is_beside ? SECONDS_BESIDE : other.id == self.pilot.enemy ? SECONDS_OF_ENEMY : SECONDS;
		if (other.id != self.id && other.visible && time > 0 && time < std::min(soonest, ahead)
			&& glm::length(way + time * velocity) < DISTANCE + DODGES_FROM * _lack(self)) {
			soonest = time;
			miss = way + time * velocity;
			beside = is_beside ? way : glm::vec3{};
		}
	}
	if (soonest == INFINITY) {
		return false;
	}
	// The other one does the same to the other side. If it would hit the middle, two beside each other go back to where
	// they come from, and head-on it's to the right, as in 14 CFR 91.113.
	constexpr float MIDDLE = 5;
	const auto away_from = [&state](const glm::vec3& way) { return glm::dot(way, state.air_dir) * state.air_dir - way; };
	const auto right = glm::cross(state.air_dir, glm::vec3{0, -1, 0});
	auto away = glm::length(away_from(miss)) > MIDDLE ? away_from(miss) : away_from(beside);
	away = glm::length(away) > MIDDLE ? away : glm::length(right) > 0.1f ? right : state.up;
	pilot_steer(self, state, glm::normalize(away) * _load_limit(self, state, 1) * GRAVITY); // everybody wants to live
	pilot_hold_speed(self, state, state.airspeed, false);
	return true;
}

// A missile can't turn as well as an aircraft that flies across its way, and flares do the rest.
static bool _evade_missile(const World& world, Aircraft& self, const FlightState& state) {
	const int missile = _missile_seen(world, self);
	if (missile == -1 || self.pilot.never_evades) {
		return false;
	}
	constexpr float SECONDS = 6, LAST_SECONDS = 2.5f;
	const auto way = world.projectiles[missile].position - self.translation;
	const float speed = std::max(glm::length(world.projectiles[missile].velocity - self.velocity), 1.0f);
	const float time = glm::length(way) / speed;
	if (time > SECONDS) {
		return false;
	}
	const auto to = normalize_or_zero(way);
	auto across = state.air_dir - glm::dot(state.air_dir, to) * to;
	across = glm::length(across) > 0.1f ? glm::normalize(across) : state.up;
	if (time < LAST_SECONDS) {
		// as hard as it can, away from where the missile expects it
		pilot_steer(self, state, normalize_or_zero(glm::cross(to, state.air_dir) + 0.3f * state.up) * 0.95f * state.load_max * GRAVITY);
	} else {
		_point_nose(self, state, across, {});
	}
	pilot_hold_speed(self, state, 1.2f * _corner_speed(self, state), true);
	return true;
}

// Metres from where the gun has to point to where the pilot points it some seconds from now. Nothing about it is random, see gunner_sway().
static glm::vec3 _aim_miss(const World& world, int index, float distance, const glm::vec3& target_accel, float seconds = 0) {
	const auto& self = world.aircrafts[index];
	const auto sway = glm::radians(AIM_SWAY * _lack(self)) * gunner_sway(world.sim.time + seconds, index, 0);
	const auto turned = SEES_TURN * _lack(self) * target_accel; // m/s, that he doesn't know of
	return distance * (self.orientation * glm::vec3{sway, 0}) - distance / weapon_spec(WeaponKind::GUN).speed * turned;
}

// Unit, to where the pilot has to point the gun some seconds from now if nobody moves his stick until then. Rounds fly straight on.
static glm::vec3 _gun_lead_soon(const World& world, int index, const Aircraft& enemy, float seconds) {
	const auto& self = world.aircrafts[index];
	const auto accel = enemy.acceleration - self.acceleration;
	const auto way = enemy.translation - self.translation + seconds * (enemy.velocity - self.velocity) + 0.5f * seconds * seconds * accel;
	const auto velocity = enemy.velocity - self.velocity + seconds * accel;
	auto to = way;
	for (int i = 0; i < 3; i++) {
		const float time = glm::length(to) / weapon_spec(WeaponKind::GUN).speed;
		to = way + time * velocity + 0.5f * time * time * enemy.acceleration;
	}
	return normalize_or_zero(to + _aim_miss(world, index, glm::length(to), enemy.acceleration, seconds));
}

// Keep the gun on one that turns too. _point_nose() is always behind him, and rolls past him when it's nearly there.
static void _aim_gun(World& world, int index, const FlightState& state, const Aircraft& enemy) {
	auto& self = world.aircrafts[index];
	// shortcut: tried out in duels, how fast it corrects (1/s) and how long wings need to follow (s)
	constexpr float GAIN = 3, REACTION = 0.5f, DT = 0.1f;
	const auto to = _gun_lead_soon(world, index, enemy, 0);
	const auto turns = glm::cross(to, _gun_lead_soon(world, index, enemy, DT)) / DT; // radians/s
	const auto gun = self.orientation * self.weapons.gun_dir;
	const auto gun_turns = self.orientation * glm::vec3{self.angular_velocity.x, self.angular_velocity.y, 0};
	const auto error = glm::cross(gun, to) + REACTION * (turns - gun_turns); // when the wings have followed
	auto accel = state.airspeed * glm::cross(GAIN * error + turns, state.air_dir);
	const float limit = _load_limit(self, state, self.pilot.skill) * GRAVITY;
	if (glm::length(accel) > limit) {
		accel *= limit / glm::length(accel);
	}
	pilot_steer(self, state, accel, QUICKNESS);
}

static void _fight_aircraft(World& world, int index, const FlightState& state, int enemy_index) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto& enemy = world.aircrafts[enemy_index];
	const auto way = enemy.translation - self.translation;
	const auto velocity = enemy.velocity - self.velocity;
	const float distance = std::max(glm::length(way), 1.0f);
	const float enemy_speed = glm::length(enemy.velocity);
	const float corner = _corner_speed(self, state);

	self.weapons.wanted_target = pilot.enemy;

	// Who doesn't look behind flies straight on until he finds out that somebody is there. Then he knows it for as long as that one is.
	constexpr float BEHIND = 2.2f, NOSE_ON_HIM = 0.6f; // 126 and 34 degrees
	if (_angle(self.velocity, way) < BEHIND || _angle(enemy.orientation * glm::vec3{0, 0, 1}, -way) > NOSE_ON_HIM) {
		pilot.seen_time = world.sim.time;
	} else if (world.sim.time - pilot.seen_time < SEES_ENEMY * _lack(self)) {
		pilot_steer(self, state, {});
		pilot_hold_speed(self, state, corner, true);
		return;
	}

	constexpr float GUN_DISTANCE = 1000, HEAD_ON_DISTANCE = 3000, SHORT_RANGE = 4000;
	const auto short_range = _has(self, WeaponKind::AIM9X) ? WeaponKind::AIM9X : WeaponKind::AIM9;
	const bool has_missiles = _has(self, short_range) || _has(self, WeaponKind::AIM120);
	// Not head-on: both would fire at the first sight of each other, and nobody survives that. Who wants to win has to turn better.
	const float crossing = _angle(enemy.velocity, way); // 0 -> it's right behind the enemy
	constexpr float CROSSING_MAX = 1.75f; // 100 degrees
	if (crossing > CROSSING_MAX) {
		// only guns
	} else if (distance > SHORT_RANGE && _has(self, WeaponKind::AIM120)) {
		_fire_missile(world, index, WeaponKind::AIM120, way, SHORT_RANGE, 15000, 0.35f);
	} else if (_has(self, short_range)) {
		_fire_missile(world, index, short_range, way, 500, SHORT_RANGE, 0.35f);
	} else if (_has(self, WeaponKind::AIM120)) {
		_fire_missile(world, index, WeaponKind::AIM120, way, 1000, SHORT_RANGE, 0.35f);
	}

	// The line to the enemy turns faster the nearer it is, and wings need a moment to follow: head-on the nose would always be behind.
	constexpr float REACTION = 0.7f; // seconds
	const float soon = std::max(glm::length(way + REACTION * velocity), 0.5f * distance);
	const auto turns = glm::cross(way, velocity) / (soon * std::min(soon, distance));
	glm::vec3 lead;
	const bool can_shoot = self.weapons.gun_rounds > 0 && distance < GUN_DISTANCE && aircraft_gun_lead(world, self, pilot.enemy, lead);
	auto aim = way;
	if (can_shoot) {
		aim = self.is_realistic ? distance * _gun_lead_soon(world, index, enemy, 0) : lead - self.translation + _aim_miss(world, index, distance, enemy.acceleration);
		const auto gun_dir = self.orientation * self.weapons.gun_dir;
		const float size = std::max(enemy.collision_model.radius, 4.0f);
		const float range = crossing > CROSSING_MAX ? GUN_DISTANCE * (1 - HEAD_ON_LATE * _lack(self)) : GUN_DISTANCE;
		if (distance < range && _angle(gun_dir, aim) < std::atan((0.6f + AIM_TOLERANCE * _lack(self)) * size / distance)) {
			self.weapons.trigger_gun = true;
		}
	} else if (crossing > CROSSING_MAX && distance < HEAD_ON_DISTANCE && self.weapons.gun_rounds > 0 && !_can_fight_aircraft(enemy)
		&& intercept_point(self.translation, weapon_spec(WeaponKind::GUN).speed, enemy.translation, velocity, lead)) {
		aim = lead - self.translation; // at a bomber there are few seconds to shoot, so it points there before
	} else if (distance > 1500) {
		// to where they meet
		const float time = std::min(distance / std::max(state.airspeed, 50.0f), 10.0f);
		aim = way + 0.7f * time * enemy.velocity;
	}
	if (distance < 900 && crossing > 0.9f && crossing < 2.2f && glm::length(velocity) > 0.8f * state.airspeed && !can_shoot) {
		aim = way - 1.0f * enemy.velocity; // behind it, else it flies past
	}
	// who climbs after a target at the stall falls down
	if (state.airspeed < 1.4f * state.stall_speed) {
		aim.y = std::max(aim.y, 0.05f * distance);
	}
	constexpr float AIMS_FROM = 2000, AIM_ANGLE = 0.5f; // the gun is on him when he comes into its range
	// Head-on who hits first is only luck, and a bad pilot has as much of it as a good one. So only at a bomber, which doesn't shoot back,
	// and after a while, because two that turn equally well would meet head-on again and again.
	constexpr float HEAD_ON = 2.5f, LONG = 120; // 143 degrees, seconds
	const bool aims_at_all = crossing < HEAD_ON || world.sim.time - pilot.fight_begin > LONG || !_can_fight_aircraft(enemy);
	const bool aims = self.is_realistic && aims_at_all && self.weapons.gun_rounds > 0 && distance < AIMS_FROM
		&& state.airspeed >= 1.4f * state.stall_speed && _angle(self.orientation * self.weapons.gun_dir, _gun_lead_soon(world, index, enemy, 0)) < AIM_ANGLE;
	if (aims) {
		_aim_gun(world, index, state, enemy);
	} else {
		_point_nose(self, state, aim, distance < 2500 ? turns : glm::vec3{});
	}

	float speed = std::max(1.15f * corner, enemy_speed + 80);
	if (distance < 2000 && crossing < 1) {
		// behind the enemy: come closer, but don't overtake
		speed = std::max(enemy_speed + clamp(0.12f * (distance - (has_missiles ? 700 : 250) - AIM_DISTANCE * _lack(self)), -40.0f, 120.0f), 1.3f * state.stall_speed);
	} else if (distance < 3000) {
		// it would never catch one that circles faster, and who fights back comes by himself
		// Slow down for one that turns, but not in front of the turrets of a bomber.
		const bool may_turn = _attacks(enemy, self) && _can_fight_aircraft(enemy);
		speed = may_turn ? 1.1f * corner : std::max(1.1f * corner, enemy_speed + (_can_fight_aircraft(enemy) ? 20 : 80));
	}
	pilot_hold_speed(self, state, std::min(speed, 0.9f * self.crash.speed_max), true);
}

static void _attack_ground(World& world, int index, const FlightState& state, const glm::vec3& target, const glm::vec3& target_velocity) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto way = target - self.translation;
	const float distance = std::max(glm::length(way), 1.0f);
	const float level_distance = glm::length(glm::vec2(way.x, way.z));
	const float ground = -target.y;
	const float speed = clamp(2.6f * state.stall_speed, 60.0f, 0.75f * self.crash.speed_max); // to aim
	const float fast = std::max(speed, std::min(0.7f * self.crash.speed_max, 250.0f)); // the rest of the time, guns shoot at it too
	const float bank = std::min(1.25f, std::acos(1 / std::max(0.75f * state.load_max, 1.1f)));
	const float turn_radius = pilot_turn_radius(fast, bank);

	const bool has_missiles = _has(self, WeaponKind::AGM65), has_rockets = _has(self, WeaponKind::RKT);
	const bool is_done = _missiles_are_enough(world, self, pilot.enemy); // a missile finds the way by itself
	const bool stays_low = has_missiles || is_done;
	const float leave_at = has_missiles ? 1800 : has_rockets ? 1200 : 1000; // who flies over it gets shot down
	const float height = stays_low ? 180 : 700; // of the approach, launchers of ships can't point at who flies that low
	const float dive_at = 3.5f * height;
	const float margin = std::min(100.0f, height / 2); // above terrain

	const float off = std::abs(angle_between(state.track, heading_of(way)));
	const bool is_beside = off > 0.6f && level_distance < dive_at + 2 * turn_radius; // it would be over it before it points there

	self.weapons.wanted_target = pilot.enemy;
	if (!pilot.is_leaving && (distance < leave_at || is_beside || is_done)) {
		pilot.is_leaving = true;
	} else if (pilot.is_leaving && level_distance > dive_at + 3 * turn_radius) {
		pilot.is_leaving = false;
	}
	if (pilot.is_leaving) {
		pilot_follow_safely(world, index, state, {
			.track = level_distance < 300 ? state.track : heading_of(-way), .climb = pilot_climb_to(state, ground + height + (stays_low ? 0 : 200), fast),
			.speed = fast, .bank_max = 1.35f, .may_use_afterburner = true,
		}, margin);
		return;
	}

	if (has_missiles) {
		_fire_missile(world, index, WeaponKind::AGM65, way, 1000, 4500, 0.3f);
	}
	if (level_distance > dive_at || off > 0.6f) {
		// slower in time for the dive
		const float to_dive = level_distance - dive_at;
		const float approach = has_missiles || to_dive > 15 * fast ? fast : speed;
		pilot_follow_safely(world, index, state, {
			.track = heading_of(way), .climb = pilot_climb_to(state, ground + height, approach), .speed = approach, .bank_max = bank + 0.1f,
			.may_use_afterburner = true,
		}, margin);
		return;
	}

	// dive at it
	const auto kind = has_rockets ? WeaponKind::RKT : WeaponKind::GUN;
	const float range = has_rockets ? 2500 : 1800;
	auto aim = way;
	const float round_speed = has_rockets ? 600 : weapon_spec(kind).speed + state.airspeed;
	if (glm::vec3 point; intercept_point(self.translation, round_speed, target, target_velocity, point)) {
		aim = point - self.translation;
	}
	aim += _aim_miss(world, index, distance, {});
	if (!has_missiles && distance < range && _angle(self.orientation * glm::vec3{0, 0, 1}, aim) < std::atan(8 / distance)) {
		if (has_rockets) {
			aircraft_select_weapon(self, WeaponKind::RKT);
			aircraft_fire_weapon(world, index, WeaponKind::RKT);
		} else {
			self.weapons.trigger_gun = true;
		}
	}
	_point_nose(self, state, aim, glm::cross(way, target_velocity - self.velocity) / (distance * distance));
	pilot_hold_speed(self, state, speed, false);
}

static void _drop_bombs(World& world, int index, const FlightState& state, WeaponKind kind, const glm::vec3& target, const glm::vec3& target_velocity) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto way = target - self.translation;
	const float distance = glm::length(glm::vec2(way.x, way.z));
	// the blast of the biggest one reaches 122 m
	constexpr float HEIGHT_MIN = 400, HEIGHT = 700;
	const float altitude = std::max(pilot.order.altitude > 0 ? pilot.order.altitude : HEIGHT - target.y, HEIGHT_MIN - target.y);
	const float speed = clamp(pilot.order.speed > 0 ? pilot.order.speed : 2.4f * state.stall_speed, 1.4f * state.stall_speed, 0.8f * self.crash.speed_max);
	const float turn_radius = pilot_turn_radius(speed, 0.7f);
	const float run = 4000; // metres straight ahead before it drops them

	self.weapons.wanted_target = pilot.enemy;
	aircraft_select_weapon(self, kind);
	self.controls.bomb_bay.command = !pilot.is_leaving && distance < run + 2000;

	glm::vec3 impact;
	if (!pilot.is_leaving && distance < 8000 && std::abs(state.climb) < 0.2f * state.airspeed && aircraft_bomb_impact(world, self, kind, impact)) {
		const float seconds = std::sqrt(2 * std::max(state.altitude + target.y, 0.0f) / GRAVITY);
		const auto miss = target + seconds * target_velocity - impact;
		const float along = glm::dot(miss, heading_dir(state.track));
		const float across = glm::length(glm::vec2(miss.x, miss.z) - along * glm::vec2(heading_dir(state.track).x, heading_dir(state.track).z));
		if (across < 60 && std::abs(along) < 0.3f * state.ground_speed) {
			if (aircraft_fire_weapon(world, index, kind)) {
				pilot.bombs_of_pass++;
			}
		}
		if (along < -0.3f * state.ground_speed || pilot.bombs_of_pass >= 2) {
			pilot.is_leaving = true; // over it
		}
	} else if (!pilot.is_leaving && distance < 300) {
		pilot.is_leaving = true;
	}
	if (pilot.is_leaving && distance > run + 3 * turn_radius) {
		pilot.is_leaving = false;
		pilot.bombs_of_pass = 0;
	}

	const auto meet = way + target_velocity * (distance / std::max(state.ground_speed, 1.0f));
	pilot_follow_safely(world, index, state, {
		.track = !pilot.is_leaving ? heading_of(meet) : distance < 1500 ? state.track : heading_of(-way),
		.climb = pilot_climb_to(state, altitude, speed), .speed = speed, .bank_max = 0.8f, .may_use_afterburner = true,
	}, 100);
}

// A helicopter hovers as far away as its missiles reach. For guns and rockets it flies at the target with the nose on it, turns away before it's
// there and comes back.
static void _attack_by_helicopter(World& world, int index, const FlightState& state, const glm::vec3& target, const glm::vec3& target_velocity, bool at_ground) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto way = target - self.translation, level = glm::vec3{way.x, 0, way.z};
	const float distance = std::max(glm::length(way), 1.0f), level_distance = glm::length(level);
	const auto to = normalize_or_zero(level);
	constexpr float HEIGHT = 80, MISSILE_RANGE = 3500, BEGIN = 1300, LEAVE = 450; // metres. shortcut: guessed
	const float altitude = std::max(-target.y + (at_ground ? HEIGHT : 0), pilot.altitude_min);

	self.weapons.wanted_target = pilot.enemy;
	for (int i = 0; i < (int) self.turrets.size(); i++) {
		if (self.turrets[i].by_pilot && self.turrets[i].weapon.rounds > 0) {
			aircraft_turret_aim(world, index, i, pilot.enemy);
		}
	}
	const auto missile = at_ground ? WeaponKind::AGM65 : _has(self, WeaponKind::AIM9X) ? WeaponKind::AIM9X : WeaponKind::AIM9;
	const bool has_missiles = _has(self, missile), has_rockets = at_ground && _has(self, WeaponKind::RKT);
	const float cruise = pilot_helicopter_cruise_speed(self);
	if (has_missiles || (at_ground && _missiles_are_enough(world, self, pilot.enemy))) {
		_fire_missile(world, index, missile, way, 500, 1.1f * MISSILE_RANGE, 0.3f);
		pilot_helicopter_go(world, index, state, (level_distance > MISSILE_RANGE ? cruise : 0) * to, altitude, heading_of(way), pilot.enemy);
		return;
	}

	if (level_distance < LEAVE) {
		pilot.is_leaving = true;
	} else if (level_distance > BEGIN) {
		pilot.is_leaving = false;
	}
	if (pilot.is_leaving || level_distance > 1.2f * BEGIN) {
		pilot_helicopter_go(world, index, state, (pilot.is_leaving ? -cruise : cruise) * to, altitude, heading_of(pilot.is_leaving ? -way : way), pilot.enemy);
		return;
	}
	// what it fires has its speed too, which isn't where the nose points
	auto aim = way;
	if (glm::vec3 point; intercept_point(self.translation, has_rockets ? 600 : weapon_spec(WeaponKind::GUN).speed, target, target_velocity - self.velocity, point)) {
		aim = point - self.translation;
	}
	aim += _aim_miss(world, index, distance, {});
	const auto nose = self.orientation * glm::vec3{0, 0, 1}, gun = has_rockets ? nose : self.orientation * self.weapons.gun_dir;
	if (_angle(gun, aim) < std::atan(4 / distance)) {
		if (has_rockets) {
			aircraft_select_weapon(self, WeaponKind::RKT);
			aircraft_fire_weapon(world, index, WeaponKind::RKT);
		} else {
			self.weapons.trigger_gun = true;
		}
	}
	pilot_helicopter_point(world, index, state, glm::normalize(glm::normalize(aim) + nose - gun), altitude);
}

bool pilot_fight(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto task = pilot.order.task;
	const bool at_ground = task == PilotTask::GROUND_ATTACK || task == PilotTask::BOMBING;

	// gear and flaps of the takeoff would slow it down
	self.controls.gear.command = self.controls.flap.command = 0;

	// without weapons
	if (at_ground ? !_can_fight_ground(self) : !_can_fight_aircraft(self)) {
		if (pilot.returns_to_base && task != PilotTask::COVER) {
			pilot_return_to_base(world, index);
			return true;
		}
		return false;
	}

	if (world.sim.time >= pilot.enemy_time) {
		pilot.enemy_time = world.sim.time + LOOK_PERIOD + (at_ground ? 0 : SEES_ENEMY * _lack(self));
		const auto enemy = at_ground ? _find_ground_obj(world, self) : _find_aircraft(world, self);
		if (enemy != pilot.enemy) {
			pilot.seen_time = pilot.enemy == 0 ? world.sim.time : pilot.seen_time; // before that nobody was there to look at
			pilot.enemy = enemy;
			pilot.fight_begin = world.sim.time;
			pilot.is_leaving = false;
			pilot.bombs_of_pass = 0;
			pilot.trigger_time = world.sim.time;
		}
	}

	glm::vec3 target, target_velocity;
	if (pilot.enemy == 0 || !world_target_at(world, pilot.enemy, target, target_velocity)) {
		pilot.enemy = 0;
		self.weapons.wanted_target = 0;
		return false;
	}
	pilot.center = self.translation; // where it circles when there is nobody left
	if (self.rotor.exists) {
		_attack_by_helicopter(world, index, state, target, target_velocity, at_ground);
		return true;
	}

	const auto bomb = _bomb(self);
	const bool bombs = task == PilotTask::BOMBING ? bomb != WeaponKind::NONE
		: at_ground && bomb != WeaponKind::NONE && !_has(self, WeaponKind::AGM65) && !_has(self, WeaponKind::RKT) && self.weapons.gun_rounds <= 0;
	if (bombs) {
		_drop_bombs(world, index, state, bomb, target, target_velocity);
		return true;
	}
	if (pilot_stay_above_ground(world, self, state, at_ground ? 60 : 150)) {
		return true;
	}
	if (_avoid_collision(world, self, state) || _go_over_the_top(self, state) || _evade_missile(world, self, state)) {
		return true;
	}
	if (at_ground) {
		_attack_ground(world, index, state, target, target_velocity);
	} else {
		_fight_aircraft(world, index, state, world_find_aircraft(world, pilot.enemy));
	}
	return true;
}
