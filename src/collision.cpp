#include "world.h"

// m/s, slower things only stop each other
constexpr float TOUCH_SPEED_HARMLESS = 1;

// shortcut: damage by each m/s above it, guessed so that all but slow taxiing destroys an aircraft (most have STRENGTH 10),
// change when compared to YSFLIGHT
constexpr float TOUCH_DAMAGE = 1;

// an aircraft or a ground object, from the start to the end of the simulation step
struct Body {
	const CollisionModel* model;
	glm::mat4 from, to; // from its own coordinates to the ones of the world
	glm::vec3 velocity;
};

static Body _body(const Aircraft& self) {
	return Body {
		.model = &self.collision_model,
		.from = local_euler_angles_matrix(local_euler_angles_from_quat(self.step_start.orientation), self.step_start.translation),
		.to = aircraft_transformation(self),
		.velocity = self.velocity,
	};
}

static Body _body(const GroundObj& self) {
	return Body {
		.model = &self.collision_model,
		.from = local_euler_angles_matrix(self.step_start.angles, self.step_start.translation),
		.to = local_euler_angles_matrix(self.angles, self.translation),
		.velocity = self.angles.front * self.speed,
	};
}

template<typename T>
static bool _can_touch(const T& self) {
	return self.visible && !self.damage.destroyed;
}

// it stops at the first building, tree or house on its way
static bool _is_flying_wreck(const Aircraft& self) {
	return self.visible && self.damage.destroyed && self.crash.wreck == Wreck::FLIES;
}

// how close the segment comes to the origin
static float _distance_to_origin(const glm::vec3& from, const glm::vec3& to) {
	const auto way = to - from;
	const float length2 = glm::length2(way);
	return glm::length(length2 > 0 ? from + way * clamp(-glm::dot(from, way) / length2, 0.0f, 1.0f) : from);
}

// the spheres around both, on their whole way
template<typename A, typename B>
static bool _spheres_touch(const A& a, const B& b) {
	return _distance_to_origin(a.step_start.translation - b.step_start.translation, a.translation - b.translation)
		<= a.collision_model.radius + b.collision_model.radius;
}

static bool _bodies_touch(const Body& a, const Body& b, Collision& collision) {
	const auto from = glm::inverse(b.from) * a.from, to = glm::inverse(b.to) * a.to;
	glm::vec3 point;
	if (!collision_models_touch(*a.model, *b.model, from, to, point)) {
		return false;
	}
	collision.point = glm::vec3(b.to * glm::vec4(point, 1));
	collision.speed = glm::length(a.velocity - b.velocity);
	collision.began = !collision_models_touch(*a.model, *b.model, from, from, point);
	return true;
}

// go on from where the step began, together with what it hit
static void _aircraft_bounce(Aircraft& self, const glm::vec3& velocity) {
	self.velocity = velocity;
	self.orientation = self.step_start.orientation;
	self.translation = self.step_start.translation + velocity * (float) SIM_DT;
}

static void _handle_collision(World& world, const Collision& collision) {
	if (!collision.began) {
		return;
	}
	const float damage = (collision.speed - TOUCH_SPEED_HARMLESS) * TOUCH_DAMAGE;
	auto& a = world.aircrafts[collision.aircraft];

	if (collision.other_is_aircraft) {
		auto& b = world.aircrafts[collision.other];
		const float mass_a = aircraft_mass_total(a), mass_b = aircraft_mass_total(b);
		aircraft_damage(world, collision.aircraft, damage, DamageCause::AIRCRAFT, collision.point);
		aircraft_damage(world, collision.other, damage, DamageCause::AIRCRAFT, collision.point);
		const auto velocity = (a.velocity * mass_a + b.velocity * mass_b) / (mass_a + mass_b);
		// away from each other, else wings that touch hold both until they fall into the ground. No faster than what is harmless,
		// because they may touch again.
		const auto way = a.translation - b.translation;
		const auto apart = glm::length(way) > 0.1f ? 0.5f * TOUCH_SPEED_HARMLESS * glm::normalize(way) : glm::vec3{};
		_aircraft_bounce(a, velocity + apart);
		_aircraft_bounce(b, velocity - apart);
	} else {
		// shortcut: the ground object stays as it is, the manual only says what happens to aircraft
		const auto& b = world.ground_objs[collision.other];
		const bool was_wreck = a.damage.destroyed;
		aircraft_damage(world, collision.aircraft, damage, DamageCause::GROUND_OBJECT, collision.point);
		_aircraft_bounce(a, b.angles.front * b.speed);
		if (was_wreck) {
			aircraft_wreck_stop(a);
		}
	}
}

// the deck of the ground object under pos if it is above y, which becomes its height then
static bool _deck_under(const GroundObj& self, const glm::vec3& pos, float& y, glm::vec3& normal) {
	constexpr float STEP = 1;
	if (self.deck.vertices.empty() || !_can_touch(self) || y <= pos.y - STEP
		|| glm::length(glm::vec2(pos.x - self.translation.x, pos.z - self.translation.z)) > self.deck.radius) {
		return false;
	}
	const auto transformation = local_euler_angles_matrix(self.angles, self.translation);
	const auto inverse = glm::inverse(transformation);
	const glm::vec3 from {pos.x, pos.y - STEP, pos.z}, to {pos.x, y, pos.z};
	float t;
	if (!collision_model_segment_hit(self.deck, glm::vec3(inverse * glm::vec4(from, 1)), glm::vec3(inverse * glm::vec4(to, 1)), t, normal)) {
		return false;
	}
	y = glm::mix(from.y, to.y, t);
	normal = glm::mat3(transformation) * normal;
	return true;
}

GroundSurface world_surface_at(const World& world, const glm::vec3& pos) {
	auto surface = scenery_surface_at(world.scenery, pos.x, pos.z);
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (_deck_under(world.ground_objs[i], pos, surface.y, surface.normal)) {
			surface.area = AreaKind::LAND;
			surface.deck = i;
		}
	}
	return surface;
}

bool world_segment_hit(const World& world, const glm::vec3& from, const glm::vec3& to, int ignored_aircraft, SegmentHit& hit, int ignored_ground_obj) {
	bool found = false;
	const auto test = [&](const auto& target, bool is_aircraft, int index) {
		if (!_can_touch(target)
			|| _distance_to_origin(from - target.step_start.translation, to - target.translation) > target.collision_model.radius) {
			return;
		}
		// as the target sees it
		const auto body = _body(target);
		const auto local_from = glm::vec3(glm::inverse(body.from) * glm::vec4(from, 1));
		const auto local_to = glm::vec3(glm::inverse(body.to) * glm::vec4(to, 1));
		float t;
		glm::vec3 normal;
		if (collision_model_segment_hit(*body.model, local_from, local_to, t, normal) && (!found || t < hit.t)) {
			found = true;
			hit = SegmentHit {
				.t = t,
				.point = glm::mix(from, to, t),
				.normal = glm::mat3(body.to) * normal,
				.is_aircraft = is_aircraft,
				.index = index,
			};
		}
	};
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		if (i != ignored_aircraft) {
			test(world.aircrafts[i], true, i);
		}
	}
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (i != ignored_ground_obj) {
			test(world.ground_objs[i], false, i);
		}
	}
	return found;
}

// trees and houses destroy whoever touches them, and stay as they are
static void _handle_nature(World& world) {
	glm::vec3 point;
	const auto cause_of = [](NatureKind kind) { return kind == NatureKind::TREE ? DamageCause::TREE : DamageCause::HOUSE; };
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		auto& aircraft = world.aircrafts[i];
		const bool is_wreck = _is_flying_wreck(aircraft);
		if (!is_wreck && (!_can_touch(aircraft) || aircraft.is_remote)) {
			continue;
		}
		const auto body = _body(aircraft);
		if (const auto kind = nature_touched(world.scenery, *body.model, body.from, body.to, point); kind == NatureKind::NONE) {
			continue;
		} else if (is_wreck) {
			aircraft_wreck_stop(aircraft);
		} else {
			aircraft_damage(world, i, aircraft.damage.strength + 1, cause_of(kind), point);
		}
	}
	if (const int index = vehicle_index(world); index != -1 && _can_touch(world.ground_objs[index])) {
		const auto& vehicle = world.ground_objs[index];
		const auto body = _body(vehicle);
		if (const auto kind = nature_touched(world.scenery, *body.model, body.from, body.to, point); kind != NatureKind::NONE) {
			ground_obj_damage(world, index, vehicle.damage.strength + vehicle.min_damage + 1, cause_of(kind), point);
		}
	}
}

namespace sys {

	// after everything is loaded and put in its place, before anything moves
	void collisions_begin_step(World& world) {
		DEF_SYSTEM

		for (auto& a : world.aircrafts) {
			a.step_start = { .translation = a.translation, .velocity = a.velocity, .orientation = a.orientation };
		}
		for (auto& g : world.ground_objs) {
			g.step_start = { .translation = g.translation, .angles = g.angles };
		}
	}

	void models_handle_collision(World& world) {
		DEF_SYSTEM

		world.collisions.clear();

		if (!world.settings.handle_collision) {
			return;
		}

		const auto test = [&world](int i, const auto& other, bool other_is_aircraft, int j) {
			const auto& aircraft = world.aircrafts[i];
			const bool can_touch = _can_touch(aircraft) || (!other_is_aircraft && _is_flying_wreck(aircraft));
			if (!can_touch || !_can_touch(other) || !_spheres_touch(aircraft, other)) {
				return;
			}
			Collision collision { .aircraft = i, .other = j, .other_is_aircraft = other_is_aircraft };
			auto other_body = _body(other);
			if constexpr (std::is_same_v<decltype(other), const GroundObj&>) {
				float y = aircraft.translation.y + aircraft.collision_model.radius;
				glm::vec3 normal;
				if (_deck_under(other, aircraft.translation, y, normal)) {
					other_body.model = &other.obstacles; // wheels and aircrafts_handle_crashes() take care of the deck
				}
			}
			if (_bodies_touch(_body(aircraft), other_body, collision)) {
				world.collisions.push_back(collision);
				_handle_collision(world, collision);
			}
		};
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			for (int j = i+1; j < (int) world.aircrafts.size() && world.settings.mid_air_collision; j++) {
				test(i, world.aircrafts[j], true, j);
			}
			for (int j = 0; j < (int) world.ground_objs.size(); j++) {
				test(i, world.ground_objs[j], false, j);
			}
		}
		_handle_nature(world);
	}

	void collisions_prepare_render(World& world) {
		DEF_SYSTEM

		if (!world.settings.handle_collision) {
			return;
		}

		for (const auto& c : world.collisions) {
			TEXT_OVERLAY("{}[air] collided with {}[{}]", world.aircrafts[c.aircraft].aircraft_template.short_name,
				c.other_is_aircraft ? world.aircrafts[c.other].aircraft_template.short_name : world.ground_objs[c.other].ground_obj_template.short_name,
				c.other_is_aircraft ? "air":"gro");
		}

		// render boxes as lines (12 edges per aabb)
		const auto add_box = [&world](const AABB& aabb, int index, bool is_aircraft) {
			constexpr glm::vec3 RED {1,0,0};
			constexpr glm::vec3 BLU {0,0,1};

			bool collided = false;
			for (const auto& c : world.collisions) {
				collided = collided
					|| (is_aircraft && c.aircraft == index)
					|| (is_aircraft == c.other_is_aircraft && c.other == index);
			}
			canvas_add(world.canvas, canvas::Box {
				.translation = aabb.min,
				.scale = aabb.max - aabb.min,
				.color = collided ? RED : BLU,
			});
		};
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			const auto& a = world.aircrafts[i];
			if (a.visible && a.render_aabb) {
				add_box(a.current_aabb, i, true);
			}
		}
		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			const auto& g = world.ground_objs[i];
			if (g.visible && g.render_aabb) {
				add_box(g.current_aabb, i, false);
			}
		}
	}

} // namespace sys
