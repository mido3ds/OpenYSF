// Weapons that hang on aircraft and that fly. Trails, explosions and smoke are particles, somebody else draws them from
// World::projectiles, World::weapon_events and AircraftWeapons::smoke_on.

#include <filesystem>

#include "world.h"

constexpr float ATTACHED_DISTANCE_MAX = 3000; // m, too small to see further away
constexpr AABB WEAPON_BOX {{-0.5f, -0.5f, -2}, {0.5f, 0.5f, 2}}; // around the biggest of them

// Files of misc/, without .srf. "s" is the one that hangs on an aircraft, with a cold engine or folded fins.
struct WeaponShape {
	const char *flying, *attached, *coarse;
	float length, radius; // m, for users who don't have them
};

static WeaponShape _shape_of(WeaponKind kind) {
	switch (kind) {
	case WeaponKind::AIM9:   return {"aim9", "aim9s", "aim_coarse", 2.9f, 0.07f};
	case WeaponKind::AIM9X:  return {"aim9x", "aim9xs", "aim9x_coarse", 2.9f, 0.07f};
	case WeaponKind::AIM120: return {"aim120", "aim120s", "aim120_coarse", 3.6f, 0.09f};
	case WeaponKind::AGM65:  return {"agm65", "agm65s", "agm_coarse", 2.5f, 0.15f};
	case WeaponKind::RKT:    return {"rocket", "rockets", "rocket_coarse", 2, 0.18f};
	case WeaponKind::B500:   return {"bomb", "bomb", "bomb_coarse", 2.2f, 0.14f};
	case WeaponKind::B250:   return {"bomb250", "bomb250", "bomb250_coarse", 1.3f, 0.12f};
	case WeaponKind::B500HD: return {"bomb500hd", "bomb500hds", "bomb500hd_coarse", 2.2f, 0.14f};
	case WeaponKind::FLR:    return {"flarepod", "flarepod", "flarepod", 2.4f, 0.18f};
	case WeaponKind::FUEL:   return {"fueltank", "fueltank", "fueltank", 4.1f, 0.33f};
	default: mu_unreachable();
	}
}

// a tube of six sides with a point at the front
static Model _model_generate(float length, float radius) {
	constexpr int SIDES = 6;
	mu::Str srf = "SURF\n";
	mu::str_push(srf, "V 0 0 {}\n", length / 2);
	for (const float z : {length * 0.35f, -length / 2}) {
		for (int i = 0; i < SIDES; i++) {
			const float angle = RADIANS_MAX * i / SIDES;
			mu::str_push(srf, "V {:.4f} {:.4f} {:.4f}\n", radius * std::cos(angle), radius * std::sin(angle), z);
		}
	}
	for (int i = 0; i < SIDES; i++) {
		const int a = 1 + i, b = 1 + (i + 1) % SIDES;
		mu::str_push(srf, "F\nC 160 160 165\nV 0 {} {}\nE\n", a, b);
		mu::str_push(srf, "F\nC 200 200 205\nV {} {} {} {}\nE\n", a, a + SIDES, b + SIDES, b);
	}
	srf += "F\nC 60 60 60\nV 7 8 9 10 11 12\nE\nE\n";

	Model model;
	auto parser = parser_from_str(srf);
	model.meshes.push_back(_mesh_from_srf_str(parser, "weapon"));
	model.meshes[0].visible = true;
	_model_adjust_after_loading(model);
	return model;
}

// loads it when it's drawn first
static const Model& _model_of(World& world, const mu::Str& path, const WeaponShape& shape) {
	const auto it = world.weapon_models.find(path);
	if (it != world.weapon_models.end()) {
		return it->second;
	}
	auto& model = world.weapon_models[path];
	if (std::filesystem::exists(path.c_str())) {
		model = model_from_srf_file(path);
	}
	if (model.meshes.empty()) {
		mu::log_warning("no weapon model '{}', draw a simple one", path);
		model = _model_generate(shape.length, shape.radius);
	}
	for (auto& mesh : model.meshes) {
		mesh_load_to_gpu(mesh);
	}
	meshes_transform(model.meshes, glm::identity<glm::mat4>());
	return model;
}

// placed: around the camera
static void _draw(World& world, WeaponKind kind, bool flies, const mu::Str& tank_shape, const glm::mat4& placed) {
	const float size = canvas_size_on_screen(world, world.mats.projection_rotation * placed, WEAPON_BOX);
	if (size < TINY_MODEL_SIZE) {
		return;
	}
	const auto shape = _shape_of(kind);
	const auto path = kind == WeaponKind::FUEL && !tank_shape.empty() ? tank_shape
		: assets_path(mu::str_tmpf("misc/{}.srf", size < COARSE_MODEL_SIZE ? shape.coarse : flies ? shape.flying : shape.attached));
	meshes_foreach(_model_of(world, path, shape).meshes, [&](const Mesh& mesh) {
		canvas_add_mesh(world, mesh, placed * mesh.transformation);
		return true;
	});
}

static void _draw_attached(World& world, const Aircraft& aircraft) {
	const auto pose = aircraft_pose_shown(world, aircraft);
	const auto from_camera = pose.translation - world.camera.position;
	if (glm::length(from_camera) > ATTACHED_DISTANCE_MAX) {
		return;
	}
	const auto placed = glm::translate(from_camera) * glm::mat4_cast(pose.orientation);
	for (const auto& hardpoint : aircraft.weapons.hardpoints) {
		if (hardpoint.kind == WeaponKind::NONE || hardpoint.internal) {
			continue;
		}
		const bool is_pod = hardpoint.kind == WeaponKind::RKT || hardpoint.kind == WeaponKind::FLR;
		// more than one hang in rows of two
		// shortcut: files don't say where, compare when somebody has B500*5 on a screenshot of YSFLIGHT
		constexpr float GAP = 0.5f; // m
		const int count = is_pod ? 1 : hardpoint.count;
		for (int i = 0; i < count; i++) {
			const glm::vec3 offset = count == 1 ? glm::vec3{} : glm::vec3{(i % 2 - 0.5f) * GAP, i / 2 * GAP, 0};
			_draw(world, hardpoint.kind, false, aircraft.weapons.tank_shape, placed * glm::translate(hardpoint.pos + offset));
		}
	}
}

namespace sys {

	void weapons_prepare_render(World& world) {
		DEF_SYSTEM

		for (const auto& aircraft : world.aircrafts) {
			// the cockpit is drawn in place of the aircraft
			const bool from_inside = world.camera.mode == CameraMode::Cockpit && &aircraft == world.camera.aircraft;
			if (aircraft.visible && !aircraft.damage.destroyed && !from_inside) {
				_draw_attached(world, aircraft);
			}
		}

		for (const auto& projectile : world.projectiles) {
			const auto position = glm::mix(projectile.step_start, projectile.position, sim_step_shown(world));
			if (projectile.kind == WeaponKind::GUN) {
				constexpr float TRACER_SECS = 0.01f; // that long is the line
				canvas_add(world.canvas, canvas::Line {
					.p0 = position - projectile.velocity * std::min(TRACER_SECS, projectile.secs),
					.p1 = position,
					.color = {1, 0.85f, 0.4f, 1},
				});
			} else if (projectile.kind == WeaponKind::FLR) {
				canvas_add(world.canvas, canvas::ZLPoint { .center = position - world.camera.position, .color = {1, 0.9f, 0.7f} });
			} else {
				_draw(world, projectile.kind, true, projectile.shape,
					glm::translate(position - world.camera.position) * glm::mat4_cast(projectile.orientation));
			}
		}
	}

	void weapons_free(World& world) {
		for (auto& [_, model] : world.weapon_models) {
			for (auto& mesh : model.meshes) {
				mesh_unload_from_gpu(mesh);
			}
		}
		world.weapon_models.clear();
	}

} // namespace sys
