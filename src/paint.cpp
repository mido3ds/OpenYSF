#include "paint.h"

#include <algorithm>
#include <cmath>
#include <functional>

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
}

canvas::Paint aircraft_paint(const World& world, const Aircraft& self) {
	canvas::Paint out {};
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
