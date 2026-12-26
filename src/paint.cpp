#include "paint.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <optional>

#include "world.h"

// Pieces of the mesh whose faces hang together, seen from behind: a flame or the end of an engine is one of them.
static void _engine_ends_add(const Mesh& mesh, mu::Vec<glm::vec4>& soot, const std::function<bool(const Face&)>& is_end) {
	mu::Vec<AABB> pieces(mu::memory::tmp());
	for (const auto& face : mesh.faces) {
		if (!is_end(face)) {
			continue;
		}
		AABB piece {glm::vec3(INFINITY), glm::vec3(-INFINITY)};
		for (const auto id : face.vertices_ids) {
			const auto place = glm::vec3(mesh.at_rest * glm::vec4(mesh.vertices[id], 1));
			piece = { glm::min(piece.min, place), glm::max(piece.max, place) };
		}
		std::erase_if(pieces, [&piece](const AABB& other) {
			constexpr float SAME = 0.01f; // metres
			const glm::vec2 gap = glm::max(glm::vec2(other.min - piece.max), glm::vec2(piece.min - other.max));
			if (std::max(gap.x, gap.y) > SAME) {
				return false;
			}
			piece = { glm::min(piece.min, other.min), glm::max(piece.max, other.max) };
			return true;
		});
		pieces.push_back(piece);
	}
	for (const auto& piece : pieces) {
		const auto size = piece.max - piece.min;
		const float radius = 0.5f * std::max(size.x, size.y);
		const glm::vec4 end {glm::vec2(piece.min + piece.max) / 2.0f, piece.max.z, std::min(radius, 1.0f)};
		const bool is_known = std::any_of(soot.begin(), soot.end(), [&end](const glm::vec4& other) {
			return glm::distance(glm::vec2(end), glm::vec2(other)) < 0.5f * other.w; // the core of a flame is another mesh
		});
		if (radius > 0.15f && !is_known) {
			soot.push_back(end);
		}
	}
}

static bool _is_gear(const Mesh& mesh) {
	const auto& states = mesh.animation_states;
	if (states.size() < 2 || (states[0].translation == states[1].translation && states[0].rotation == states[1].rotation && states[0].visible == states[1].visible)) {
		return false; // the body of most models has the class of the gear, 0, and never moves
	}
	switch (mesh.animation_type) {
	case AnimationClass::AIRCRAFT_LANDING_GEAR: case AnimationClass::AIRCRAFT_GEAR_DOORS_TRANSITION: case AnimationClass::AIRCRAFT_INSIDE_GEAR_BAY:
	case AnimationClass::AIRCRAFT_GEAR_DOORS: case AnimationClass::AIRCRAFT_ROTATING_WHEELS: case AnimationClass::AIRCRAFT_STEERING:
		return true;
	default:
		return false;
	}
}

static float _propeller_radius(const Mesh& mesh) {
	float radius = 0;
	const auto add = [&](const Mesh& part) {
		for (const auto& v : part.vertices) {
			radius = std::max(radius, glm::length(glm::vec3(part.at_rest * glm::vec4(v, 1)) - glm::vec3(mesh.at_rest[3])));
		}
		return true;
	};
	add(mesh);
	meshes_foreach(mesh.children, add);
	return radius;
}

static bool _is_propeller(const Mesh& mesh) {
	return mesh.animation_type == AnimationClass::AIRCRAFT_SPINNER_PROPELLER || mesh.animation_type == AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z;
}

// shortcut: guessed by the propeller, no file says where the exhausts of the engine behind it are, change when somebody misses them on a bomber
static void _exhausts_add(const Mesh& propeller, bool is_only_one, mu::Vec<glm::vec4>& soot) {
	const auto hub = glm::vec3(propeller.at_rest[3]);
	const float radius = _propeller_radius(propeller);
	if (is_only_one) { // on both sides of the nose
		soot.push_back({hub + glm::vec3{-0.25f, 0, -0.65f} * radius, 0.1f * radius});
		soot.push_back({hub + glm::vec3{+0.25f, 0, -0.65f} * radius, 0.1f * radius});
	} else {
		soot.push_back({hub + glm::vec3{0, 0.25f, -0.8f} * radius, 0.12f * radius});
	}
}

// shortcut: guessed by the size, no file says how something is built
static float _panel(const AABB& box) {
	return clamp(0.6f + 0.028f * (box.max.z - box.min.z), 0.7f, 2.4f);
}

// Points of the model that can have a hole: spread over all faces of what isn't a wheel, a propeller, a flame, glass or a lamp
static mu::Vec<glm::vec3> _skin(const Model& model, std::optional<AnimationClass> only = {}) {
	mu::Vec<glm::vec3> out(mu::memory::tmp());
	meshes_foreach(model.meshes, [&](const Mesh& mesh) {
		if (_is_gear(mesh) || _is_propeller(mesh) || mesh.animation_type == AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT) {
			return false;
		}
		if (only && mesh.animation_type != *only) {
			return true;
		}
		for (const auto& face : mesh.faces) {
			if (face.color.a < 1 || face.bright || face.is_glass) {
				continue;
			}
			for (size_t i = 0; i+2 < face.vertices_ids.size(); i += 3) {
				const auto &a = mesh.vertices[face.vertices_ids[i]], &b = mesh.vertices[face.vertices_ids[i+1]], &c = mesh.vertices[face.vertices_ids[i+2]];
				constexpr int PARTS = 4; // of each edge
				for (int u = 0; u <= PARTS; u++) {
					for (int v = 0; u + v <= PARTS; v++) {
						out.push_back(glm::vec3(mesh.at_rest * glm::vec4(a + (b - a) * (u / (float) PARTS) + (c - a) * (v / (float) PARTS), 1)));
					}
				}
			}
		}
		return true;
	});
	return out;
}

// the one that is the lowest by some number
static glm::vec3 _best_of(const mu::Vec<glm::vec3>& points, const std::function<float(const glm::vec3&)>& badness) {
	glm::vec3 best {};
	float lowest = INFINITY;
	for (const auto& point : points) {
		if (const float bad = badness(point); bad < lowest) {
			best = point;
			lowest = bad;
		}
	}
	return best;
}

// Everybody has to see the same holes, and Damage only says which parts are broken. So each part has one place, always on the same side.
// shortcut: it isn't where the aircraft was hit, change when Damage remembers that, which needs another REPLAY_VERSION and NET_VERSION
static void _holes_place(Aircraft& self) {
	auto& paint = self.paint;
	const auto& box = self.initial_aabb;
	const auto middle = (box.min + box.max) / 2.0f, half = (box.max - box.min) / 2.0f;
	const float size = clamp(0.045f * 2 * half.z, 0.3f, 1.6f);
	const auto skin = _skin(self.model);
	const auto near = [&](const glm::vec3& place) { return _best_of(skin, [&place](const glm::vec3& p) { return glm::distance(p, place); }); };
	const auto at = [&](float side, float up, float front) { return near(middle + half * glm::vec3(side, -up, front)); };
	// The outer end of its rear edge, where a piece breaks off. Few models have no part of its own for the surface, they lose something of the wing or the tail.
	const auto end_of = [&](AnimationClass surface, float side, float from, float to) {
		auto points = _skin(self.model, surface);
		if (points.empty()) {
			points = skin;
			std::erase_if(points, [&](const glm::vec3& p) { return p.z < middle.z + from * half.z || p.z > middle.z + to * half.z; });
		}
		const auto outer = _best_of(points, [side](const glm::vec3& p) { return -side * p.x; });
		return _best_of(points, [&](const glm::vec3& p) { return p.z + 4 * std::max(0.8f * side * outer.x - side * p.x, 0.0f); });
	};

	paint.scar = {at(-0.25f, 0.1f, 0.35f), 0.5f * size};
	paint.holes = {};
	const auto set = [&paint](AircraftPart part, const glm::vec3& place, float radius) { paint.holes[std::countr_zero((uint8_t) part)] = {place, radius}; };
	const auto exhaust = std::max_element(paint.soot.begin(), paint.soot.end(), [](const glm::vec4& a, const glm::vec4& b) { return a.w < b.w; });
	const auto engine = exhaust == paint.soot.end() ? at(0.2f, 1, -0.5f) : glm::vec3(*exhaust) + glm::vec3(0, 0, self.has_propellers ? 0 : 2.5f * exhaust->w);
	set(AircraftPart::ENGINE, near(engine + glm::vec3(0, -size, 0)), 0.8f * size);
	set(AircraftPart::FUEL_TANK, at(0.3f, 0.4f, 0), size);
	set(AircraftPart::ELEVATOR, end_of(AnimationClass::AIRCRAFT_ELEVATOR, 1, -1, -0.6f), 1.1f * size);
	set(AircraftPart::AILERONS, end_of(AnimationClass::AIRCRAFT_AILERONS, 1, -0.6f, 0.6f), 1.4f * size);
	set(AircraftPart::FLAPS, end_of(AnimationClass::AIRCRAFT_FLAPS, -1, -0.6f, 0), 1.2f * size);
	set(AircraftPart::GEAR, near(self.landing_gear.wheels[0] + glm::vec3(0, -size, 0)), 0.7f * size);
}

void aircraft_load_paint(Aircraft& self) {
	auto& paint = self.paint;
	paint = {};

	paint.panel = _panel(self.initial_aabb);

	const auto add_all = [&](const std::function<void(const Mesh&)>& f) {
		meshes_foreach(self.model.meshes, [&f](const Mesh& mesh) {
			f(mesh);
			return true;
		});
	};
	if (self.has_propellers && !self.rotor.exists) {
		int count = 0;
		add_all([&count](const Mesh& mesh) { count += _is_propeller(mesh); });
		add_all([&](const Mesh& mesh) {
			if (_is_propeller(mesh)) {
				_exhausts_add(mesh, count == 1, paint.soot);
			}
		});
	}
	if (paint.soot.empty()) {
		add_all([&](const Mesh& mesh) {
			if (mesh.animation_type == AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT) {
				_engine_ends_add(mesh, paint.soot, [](const Face&) { return true; });
			}
		});
	}
	if (paint.soot.empty()) { // something black that looks back is the end of an engine, if it isn't a tire
		meshes_foreach(self.model.meshes, [&](const Mesh& mesh) {
			if (_is_gear(mesh)) {
				return false;
			}
			_engine_ends_add(mesh, paint.soot, [&mesh](const Face& face) {
				const float back = -(glm::mat3(mesh.at_rest) * face.normal).z;
				return back > 0.8f * glm::length(face.normal) && std::max({face.color.r, face.color.g, face.color.b}) < 0.15f;
			});
			return true;
		});
	}
	if (self.weapons.gun_rounds > 0) {
		for (const auto& gun : self.weapons.guns) {
			paint.soot.push_back({gun, 0.12f});
		}
	}
	_holes_place(self);
}

// The more damage the more holes, and all of them get wider.
static void _holes_add(const Aircraft& self, canvas::Paint& out) {
	const auto& damage = self.damage;
	if (!(damage.taken > 0)) {
		return;
	}
	const float part = damage.destroyed ? 1 : std::min(damage.taken / damage.strength, 1.0f);
	const auto add = [&out](const glm::vec4& hole, float size) {
		out.holes[out.holes_count++] = {glm::vec3(hole), hole.w * size};
	};
	add(self.paint.scar, 0.5f + std::min(2 * part, 1.0f));

	auto open = damage.destroyed ? AIRCRAFT_PARTS_ALL : damage.broken;
	if (!self.is_realistic) { // nothing breaks there, so each quarter of the damage opens one of these
		int left = 4 * part;
		for (const auto next : {AircraftPart::AILERONS, AircraftPart::ENGINE, AircraftPart::ELEVATOR}) {
			open |= left-- > 0 ? (uint8_t) next : 0;
		}
	}
	for (size_t i = 0; i < self.paint.holes.size(); i++) {
		if (open >> i & 1) {
			add(self.paint.holes[i], 0.7f + 0.4f * part);
		}
	}
}

canvas::Paint aircraft_paint(const World& world, const Aircraft& self) {
	canvas::Paint out {};
	const auto pose = aircraft_pose_shown(world, self);
	out.eye = glm::inverse(pose.orientation) * (world.camera.position - pose.translation);
	_holes_add(self, out); // on slow computers too, one has to see whom one has hit
	if (world.settings.rendering.detail > (int) GraphicsQuality::LOW) {
		out.panel = self.paint.panel;
		out.dirt = 1;
		out.soot_count = std::min(self.paint.soot.size(), out.soot.size());
		std::copy_n(self.paint.soot.begin(), out.soot_count, out.soot.begin());
	}
	return out;
}

canvas::Paint ground_obj_paint(const World& world, const GroundObj& self) {
	canvas::Paint out {};
	if (world.settings.rendering.detail > (int) GraphicsQuality::LOW) {
		out.panel = 2 * _panel(self.initial_aabb); // plates are bigger, and stains() has the dirt
	}
	return out;
}
