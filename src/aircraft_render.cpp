#include "world.h"

float sim_step_shown(const World& world) {
	if (world.headless || world.controlled) {
		return 1; // pictures show exactly what `state` says
	}
	return world.sim._time_remaining / SIM_DT;
}

Pose aircraft_pose_shown(const World& world, const Aircraft& self) {
	const float alpha = sim_step_shown(world);
	return alpha == 1 ? Pose { self.translation, self.orientation } : Pose {
		.translation = glm::mix(self.previous_pose.translation, self.translation, alpha),
		.orientation = glm::slerp(self.previous_pose.orientation, self.orientation, alpha),
	};
}

// without the ones of its parents
static bool _mesh_is_shown(const Aircraft& aircraft, const Mesh& mesh) {
	if (!mesh.visible) {
		return false;
	}

	const bool enable_high_throttle = almost_equal(aircraft.controls.throttle, 1.0f);
	if (mesh.animation_type == AnimationClass::AIRCRAFT_HIGH_THROTTLE && enable_high_throttle == false) {
		return false;
	}
	if (mesh.animation_type == AnimationClass::AIRCRAFT_LOW_THROTTLE && enable_high_throttle && aircraft.has_high_throttle_mesh) {
		return false;
	}

	if (mesh.animation_type == AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT) {
		if (aircraft.controls.afterburner == false) {
			return false;
		}

		if (aircraft.controls.throttle < AFTERBURNER_THROTTLE_THRESHOLD) {
			return false;
		}
	}

	return true;
}

// lamps are bright faces and light sprites (ZL)
static bool _lights_are_on(const World& world, const Aircraft& aircraft, AnimationClass animation_type) {
	switch (animation_type) {
	case AnimationClass::AIRCRAFT_ANTI_COLLISION_LIGHTS:
		return aircraft.anti_coll_lights.visible;
	case AnimationClass::AIRCRAFT_STROBE_LIGHTS: // a short flash each second
		return std::fmod(world.sim.time, 1.0) < 0.1;
	case AnimationClass::AIRCRAFT_LANDING_LIGHTS:
	case AnimationClass::AIRCRAFT_LANDING_GEAR_LIGHTS:
		return aircraft.controls.gear.actual > 0.5f;
	default:
		return true;
	}
}

// The matrix that moves everything along the light to the ground under the aircraft, around the camera.
// False if there is no shadow.
// shortcut: the ground around the shadow is a plane, clip it by the terrain when shadows on slopes look wrong
static bool _shadow_matrix(const World& world, const glm::vec3& translation, glm::mat4& out, float& strength) {
	const auto& to_sun = world.canvas.atmosphere.sun_dir;

	auto surface = scenery_surface_at(world.scenery, translation.x, translation.z);
	strength = world.canvas.atmosphere.shadow_strength * (1 - (surface.y - translation.y) / SHADOW_ALTITUDE_MAX);
	if (!world.settings.rendering.shadows || strength <= 0.01f || glm::dot(surface.normal, to_sun) < 0.1f) {
		return false;
	}
	strength = std::min(strength, 1.0f);

	// the light may reach the ground at another height
	glm::vec3 point {translation.x, surface.y, translation.z};
	point = translation - to_sun * glm::dot(surface.normal, translation - point) / glm::dot(surface.normal, to_sun);
	surface = scenery_surface_at(world.scenery, point.x, point.z);
	point.y = surface.y;
	const auto& normal = surface.normal;
	const float slope = glm::dot(normal, to_sun);
	if (slope < 0.1f) {
		return false;
	}

	// v - to_sun * dot(normal, v - point) / slope
	point -= world.camera.position;
	for (int column = 0; column < 3; column++) {
		out[column] = glm::vec4{-to_sun * normal[column] / slope, 0};
		out[column][column] += 1;
	}
	out[3] = glm::vec4{to_sun * glm::dot(normal, point) / slope, 1};
	return true;
}

namespace sys {

	void aircrafts_prepare_render(World& world) {
		DEF_SYSTEM

		if (world.camera.aircraft) {
			const auto& self = *world.camera.aircraft;

			TEXT_OVERLAY("elevator = {}%", int(self.controls.elevator * 100));
			TEXT_OVERLAY("aileron = {}%", int(self.controls.aileron * 100));
			TEXT_OVERLAY("rudder = {}%", int(self.controls.rudder * 100));
			TEXT_OVERLAY("fuel = {:.1f}t", self.mass.fuel / 1000);
			float eff_burn = self.engine.fuel_mili + (self.controls.afterburner ? self.engine.fuel_abrn : 0);
			TEXT_OVERLAY("burn = {:.2f}kg/s", (self.engine.cutoff ? 0.0f : eff_burn * self.engine.speed_percent));
		}

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			const auto pose = aircraft_pose_shown(world, aircraft);
			const auto rotation = glm::mat4_cast(pose.orientation);

			if (aircraft.render_axes) {
				auto ang = aircraft_angles(aircraft);
				canvas_add(world.canvas, canvas::Vector {
					.label = "front",
					.p = pose.translation,
					.dir = ang.front,
					.len = 35.0f,
					.color = glm::vec4{1,0,0,0.3}
				});
				canvas_add(world.canvas, canvas::Vector {
					.label = "right",
					.p = pose.translation,
					.dir = glm::normalize(glm::cross(ang.front, ang.up)),
					.len = 20.0f,
					.color = glm::vec4{0,1,0,0.3}
				});
				canvas_add(world.canvas, canvas::Vector {
					.label = "up",
					.p = pose.translation,
					.dir = ang.up,
					.len = 10.0f,
					.color = glm::vec4{0,0,1,0.3}
				});
			}

			if (aircraft.render_total_force && world.settings.debug_ui) {
				auto total = aircraft_forces_total(aircraft);
				auto total_mag = glm::length(total);
				canvas_add(world.canvas, canvas::Vector {
					.label = mu::str_tmpf("total={}", total_mag),
					.p = pose.translation,
					.dir = normalize_or_zero(total),
					.len = std::min(total_mag / aircraft_mass_total(aircraft), 15.0f),
					.color = glm::vec4{1,1,0,0.3}
				});
			}

			// the simulation has placed the meshes, move them by what is between it and the shown pose
			const auto unplaced = glm::transpose(glm::mat3_cast(aircraft.orientation));
			const auto place = [&](const Mesh& mesh) {
				if (sim_step_shown(world) == 1) {
					return canvas_around_camera(world, mesh.transformation);
				}
				glm::mat4 in_aircraft {unplaced * glm::mat3(mesh.transformation)};
				in_aircraft[3] = glm::vec4{unplaced * (glm::vec3(mesh.transformation[3]) - aircraft.translation), 1};
				return glm::translate(pose.translation - world.camera.position) * rotation * in_aircraft;
			};

			const float size = canvas_size_on_screen(world,
				world.mats.projection_rotation * glm::translate(pose.translation - world.camera.position) * rotation, aircraft.initial_aabb);
			const auto& model = size < COARSE_MODEL_SIZE && !aircraft.coarse_model.meshes.empty() ? aircraft.coarse_model : aircraft.model;

			glm::mat4 shadow_matrix;
			float shadow_strength;
			if (_shadow_matrix(world, pose.translation, shadow_matrix, shadow_strength)) {
				const auto projection_shadow = world.mats.projection_rotation * shadow_matrix;
				const auto shadow_size = canvas_size_on_screen(world,
					projection_shadow * glm::translate(pose.translation - world.camera.position) * rotation, aircraft.initial_aabb);
				if (shadow_size > TINY_MODEL_SIZE) {
					meshes_foreach(model.meshes, [&](const Mesh& mesh) {
						if (!_mesh_is_shown(aircraft, mesh)) {
							return false;
						}
						canvas_add(world.canvas, canvas::Shadow {
							.vao = mesh.gl_buf.vao,
							.buf_len = mesh.num_opaque_vertices,
							.projection_view_model = projection_shadow * place(mesh),
							.strength = shadow_strength,
						});
						return true;
					});
				}
			}

			if (world.camera.mode == CameraMode::Cockpit && &aircraft == world.camera.aircraft) {
				// Cockpits have the same coordinates as COCKPITP and the rest of the aircraft. The camera is at COCKPITP.
				const auto cockpit = rotation * glm::translate(glm::identity<glm::mat4>(), -aircraft.cockpit_pos);
				meshes_foreach(aircraft.cockpit_model.meshes, [&](const Mesh& mesh) {
					canvas_add_mesh(world, mesh, cockpit * mesh.transformation, { .kind = CanvasMeshOptions::Kind::COCKPIT });
					return true;
				});
			} else if (size > TINY_MODEL_SIZE) {
				meshes_foreach(model.meshes, [&](const Mesh& mesh) {
					if (!_mesh_is_shown(aircraft, mesh)) {
						return false;
					}

					if (mesh.render_cnt_axis) {
						canvas_add(world.canvas, canvas::Axis { mesh.transformation * glm::translate(mesh.cnt) });
					}

					if (mesh.render_pos_axis) {
						canvas_add(world.canvas, canvas::Axis { mesh.transformation });
					}

					canvas_add_mesh(world, mesh, place(mesh), { .lights_on = _lights_are_on(world, aircraft, mesh.animation_type) });
					return true;
				});
			}
		}
	}

} // namespace sys
