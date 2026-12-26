// What was fired: how it flies, what it follows and what it hits.

#include <algorithm>

#include "world.h"

constexpr float DT = SIM_DT;
constexpr float SECS_MAX = 300; // whatever flies that long is lost

// shortcut: guessed, measure them in YSFLIGHT when somebody can. Players tell each other to drop one 1 to 1.5 seconds before
// the missile hits, and a missile flies 1500 m in that time.
constexpr float FLARE_SECS = 4;
constexpr float FLARE_DISTANCE = 1500; // m, a missile that is further away doesn't care

///////////////////////////// fly /////////////////////////////

// bombs, tanks and flares
static void _fall(WeaponKind kind, glm::vec3& position, glm::vec3& velocity, const glm::vec3& wind, float dt) {
	// drag grows with the squared speed, and is as strong as the weight at the terminal speed
	const auto air = velocity - wind;
	const float terminal_speed = weapon_spec(kind).terminal_speed;
	const float drag = GRAVITY * glm::length(air) / (terminal_speed * terminal_speed) * air_density_at(-position.y) / air_density_at(0);
	const auto accel = glm::vec3{0, GRAVITY, 0} - air * std::min(drag, 1 / dt);
	position += velocity * dt + accel * (0.5f * dt * dt);
	velocity += accel * dt;
}

static void _turn_to(Projectile& self, const glm::vec3& direction, float angle_max) {
	const auto front = self.orientation * glm::vec3{0, 0, 1};
	const auto axis = glm::cross(front, normalize_or_zero(direction));
	const float sine = glm::length(axis);
	if (sine > 1e-6f) {
		const float angle = std::atan2(sine, glm::dot(front, glm::normalize(direction)));
		self.orientation = glm::normalize(glm::angleAxis(std::min(angle, angle_max), axis / sine) * self.orientation);
	}
}

static bool _is_in_view(const Projectile& self, const glm::vec3& position) {
	const auto way = position - self.position;
	return glm::dot(self.orientation * glm::vec3{0, 0, 1}, way) >= std::cos(self.seeker_angle) * glm::length(way);
}

// what a missile follows in this step, sets Projectile::target
static void _seeker_update(const World& world, Projectile& self) {
	if (self.wanted == 0) {
		return;
	}
	glm::vec3 position, velocity;
	const bool exists = world_target_at(world, self.wanted, position, velocity);

	if (weapon_spec(self.kind).seeker == WeaponSeeker::AIRCRAFT) {
		// The hottest thing between it and the target is a flare. Whoever turns away leaves them there.
		float distance = std::min(FLARE_DISTANCE, exists ? glm::distance(self.position, position) : INFINITY);
		ObjectId flare = 0;
		for (const auto& other : world.projectiles) {
			if (other.kind == WeaponKind::FLR && self.target != 0 && _is_in_view(self, other.position)) {
				if (const float d = glm::distance(self.position, other.position); d < distance) {
					distance = d;
					flare = other.id;
				}
			}
		}
		if (flare != 0) {
			self.target = flare;
			return;
		}
	}

	const bool sees_it = exists && self.target == self.wanted && _is_in_view(self, position) && !scenery_hides(world.scenery, self.position, position);
	const auto shooter_sees_it = [&] {
		const int shooter = world_find_aircraft(world, self.shooter);
		return shooter != -1 && world.aircrafts[shooter].weapons.locked_target == self.wanted;
	};
	self.target = sees_it || (exists && weapon_spec(self.kind).reacquires && shooter_sees_it()) ? self.wanted : 0;
}

// missiles and rockets
static void _fly(const World& world, Projectile& self) {
	float speed = glm::length(self.velocity);
	if (speed < self.speed_max) { // otherwise the aircraft was faster
		speed = std::min(speed + weapon_spec(self.kind).accel * DT, self.speed_max);
	}

	_seeker_update(world, self);
	glm::vec3 target, target_velocity;
	if (self.target != 0 && world_target_at(world, self.target, target, target_velocity)) {
		// To where the target will be, but not so far ahead of it that the seeker loses it. The speed is the one that it
		// flies with for the most time, a slow one just after the launch needs far too much lead.
		const auto way = target - self.position;
		glm::vec3 point = target; // if it can't get there
		intercept_point(self.position, self.speed_max, target, target_velocity, point);
		auto lead = point - target;
		if (const float max = std::sin(0.8f * self.seeker_angle) * glm::length(way); glm::length(lead) > max) {
			lead = glm::normalize(lead) * max;
		}
		_turn_to(self, way + lead, self.turn_rate * DT);
	}

	self.velocity = self.orientation * glm::vec3{0, 0, speed};
	self.position += self.velocity * DT;
}

///////////////////////////// hit /////////////////////////////

// all that can be hit is in one of them
struct Sphere {
	glm::vec3 center;
	float radius;
};

static bool _is_near_any(const mu::Vec<Sphere>& spheres, const glm::vec3& from, const glm::vec3& to) {
	// of the segment, by hand because glm is slow in debug builds and there are many rounds
	const float x = (from.x + to.x) / 2, y = (from.y + to.y) / 2, z = (from.z + to.z) / 2;
	const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
	const float half = std::sqrt(dx*dx + dy*dy + dz*dz) / 2;
	for (const auto& sphere : spheres) {
		const float sx = sphere.center.x - x, sy = sphere.center.y - y, sz = sphere.center.z - z;
		const float r = sphere.radius + half;
		if (sx*sx + sy*sy + sz*sz <= r*r) {
			return true;
		}
	}
	return false;
}

// t: where on the way, 0..1
static bool _ground_hit(const Scenery& scenery, const glm::vec3& from, const glm::vec3& to, float& t) {
	const auto is_below = [&](const glm::vec3& p) {
		return p.y >= scenery.ground.top && p.y >= scenery_surface_at(scenery, p.x, p.z).y;
	};
	if (!is_below(to)) {
		return false;
	}
	float above = 0;
	t = 1;
	for (int i = 0; i < 6; i++) {
		const float middle = (above + t) / 2;
		(is_below(glm::mix(from, to, middle)) ? t : above) = middle;
	}
	return true;
}

static float _distance_to_box(const AABB& box, const glm::vec3& point) {
	return glm::distance(point, glm::clamp(point, box.min, box.max));
}

// Damage what is around the explosion. hit: what it touched, or null, it takes all of the damage.
static void _explode(World& world, const Projectile& self, const SegmentHit* hit) {
	// tanks and guns shoot at each other for kilometres, whoever stands behind their enemy is safe from his own team
	const int gunner = world_find_ground_obj(world, self.shooter);
	const auto is_spared = [&](int iff) { return gunner != -1 && world.ground_objs[gunner].spawn.iff == iff; };
	if (hit && !is_spared(hit->is_aircraft ? world.aircrafts[hit->index].iff : world.ground_objs[hit->index].spawn.iff)) {
		(hit->is_aircraft ? aircraft_damage : ground_obj_damage)(world, hit->index, self.damage, DamageCause::WEAPON, self.position, self.shooter);
	}
	const float fuse_radius = weapon_spec(self.kind).fuse_radius;
	const float radius = std::max(fuse_radius, self.blast_radius);
	if (radius <= 0) {
		return;
	}
	const auto damage_at = [&](const AABB& box) {
		const float distance = _distance_to_box(box, self.position);
		return distance <= fuse_radius ? self.damage : self.damage * std::max(1 - distance / radius, 0.0f);
	};
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		if (world.aircrafts[i].visible && !is_spared(world.aircrafts[i].iff) && !(hit && hit->is_aircraft && hit->index == i)) {
			aircraft_damage(world, i, damage_at(world.aircrafts[i].current_aabb), DamageCause::WEAPON, self.position, self.shooter);
		}
	}
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (world.ground_objs[i].visible && !is_spared(world.ground_objs[i].spawn.iff) && !(hit && !hit->is_aircraft && hit->index == i)) {
			ground_obj_damage(world, i, damage_at(world.ground_objs[i].current_aabb), DamageCause::WEAPON, self.position, self.shooter);
		}
	}
}

// how far on its way of this step (0..1) a missile comes near enough to what it follows
static bool _fuse(const World& world, const Projectile& self, float& t) {
	const float radius = weapon_spec(self.kind).fuse_radius;
	glm::vec3 target, target_velocity;
	if (radius <= 0 || self.target == 0 || !world_target_at(world, self.target, target, target_velocity)) {
		return false;
	}
	// flares may not have moved yet in this step, a missile that comes near one doesn't notice
	const auto from = self.step_start - (target - target_velocity * DT), way = self.position - target - from;
	const float length2 = glm::length2(way);
	t = length2 > 0 ? clamp(-glm::dot(from, way) / length2, 0.0f, 1.0f) : 0;
	return glm::length(from + way * t) <= radius;
}

// true if it's gone after this step
static bool _projectile_update(World& world, Projectile& self, const mu::Vec<Sphere>& spheres) {
	self.step_start = self.position;
	self.secs += DT;

	switch (self.kind) {
	case WeaponKind::GUN: // shortcut: no gravity and no drag, a round needs less than 2 s for its range
		self.position += self.velocity * DT;
		break;
	case WeaponKind::AIM9:
	case WeaponKind::AIM9X:
	case WeaponKind::AIM120:
	case WeaponKind::AGM65:
	case WeaponKind::RKT:
		_fly(world, self);
		break;
	default:
		_fall(self.kind, self.position, self.velocity, wind_at(world, self.position), DT);
		_turn_to(self, self.velocity, 1 * DT); // fins turn the nose to where it flies
		break;
	}
	if (self.kind == WeaponKind::FLR) {
		return self.secs > FLARE_SECS;
	}

	auto hit_kind = WeaponHit::NOTHING;
	float t = 2; // the first of all that it hits
	if (float fuse_t; _fuse(world, self, fuse_t)) {
		t = fuse_t;
	}
	SegmentHit hit;
	bool has_hit = false;
	if (_is_near_any(spheres, self.step_start, self.position)
		&& world_segment_hit(world, self.step_start, self.position, world_find_aircraft(world, self.shooter), hit,
			world_find_ground_obj(world, self.shooter))
		&& hit.t < t) {
		t = hit.t;
		has_hit = true;
		hit_kind = hit.is_aircraft ? WeaponHit::AIRCRAFT : WeaponHit::GROUND_OBJECT;
	}
	if (float ground_t; _ground_hit(world.scenery, self.step_start, self.position, ground_t) && ground_t < t) {
		t = ground_t;
		has_hit = false;
		hit_kind = WeaponHit::GROUND;
	}
	if (t <= 1) {
		self.position = glm::mix(self.step_start, self.position, t);
		if (hit_kind == WeaponHit::GROUND && scenery_surface_at(world.scenery, self.position.x, self.position.z).area == AreaKind::WATER) {
			hit_kind = WeaponHit::WATER;
		}
		world.weapon_events.push_back(WeaponEvent {
			.kind = WeaponEventKind::EXPLODED,
			.weapon = self.kind,
			.hit = hit_kind,
			.time = world.sim.time,
			.projectile = self.id,
			.shooter = self.shooter,
			.position = self.position,
			.velocity = self.velocity,
		});
		_explode(world, self, has_hit ? &hit : nullptr);
		return true;
	}

	self.range_left -= glm::distance(self.step_start, self.position);
	return self.range_left <= 0 || self.secs > SECS_MAX;
}

bool aircraft_bomb_impact(const World& world, const Aircraft& self, WeaponKind kind, glm::vec3& point) {
	constexpr float STEP = SIM_DT; // as the bomb falls, longer ones miss by metres with a high drag bomb
	if (!weapon_is_bomb(kind)) {
		return false;
	}
	auto position = self.translation, velocity = self.velocity;
	float ground = 0, look_again = 0;
	for (float secs = 0; secs < 60; secs += STEP) {
		if (secs >= look_again) { // it's slow, and the ground doesn't change much in half a second
			const float height = wind_height_at(world, position);
			ground = height < WIND_FREE_HEIGHT ? position.y + height : INFINITY; // it isn't asked how far exactly
			look_again = secs + 0.5f;
		}
		const auto from = position;
		_fall(kind, position, velocity, wind_at_height(world, ground - position.y), STEP);
		if (float t; _ground_hit(world.scenery, from, position, t)) {
			point = glm::mix(from, position, t);
			return true;
		}
	}
	return false;
}

namespace sys {

	// after everything else has moved
	void projectiles_update(World& world) {
		DEF_SYSTEM

		if (world.projectiles.empty()) {
			return;
		}

		mu::Vec<Sphere> spheres(mu::memory::tmp());
		spheres.reserve(world.aircrafts.size() + world.ground_objs.size());
		const auto add = [&spheres](const auto& target) {
			if (target.visible && !target.damage.destroyed) {
				spheres.push_back({target.translation, target.collision_model.radius + glm::distance(target.translation, target.step_start.translation)});
			}
		};
		for (const auto& aircraft : world.aircrafts) {
			add(aircraft);
		}
		for (const auto& ground_obj : world.ground_objs) {
			add(ground_obj);
		}

		// all fly before any is removed, so that indices stay
		mu::Vec<ObjectId> gone(mu::memory::tmp());
		for (auto& projectile : world.projectiles) {
			if (_projectile_update(world, projectile, spheres)) {
				gone.push_back(projectile.id);
			}
		}
		std::erase_if(world.projectiles, [&](const Projectile& projectile) {
			return std::find(gone.begin(), gone.end(), projectile.id) != gone.end();
		});
	}

} // namespace sys
