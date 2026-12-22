#include "world.h"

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

		for (int i = 0; i < world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			if (aircraft.render_axes) {
				auto ang = aircraft_angles(aircraft);
				canvas_add(world.canvas, canvas::Vector {
					.label = "front",
					.p = aircraft.translation,
					.dir = ang.front,
					.len = 35.0f,
					.color = glm::vec4{1,0,0,0.3}
				});
				canvas_add(world.canvas, canvas::Vector {
					.label = "right",
					.p = aircraft.translation,
					.dir = glm::normalize(glm::cross(ang.front, ang.up)),
					.len = 20.0f,
					.color = glm::vec4{0,1,0,0.3}
				});
				canvas_add(world.canvas, canvas::Vector {
					.label = "up",
					.p = aircraft.translation,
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
					.p = aircraft.translation,
					.dir = normalize_or_zero(total),
					.len = std::min(total_mag / aircraft_mass_total(aircraft), 15.0f),
					.color = glm::vec4{1,1,0,0.3}
				});
			}

			if (world.camera.mode == CameraMode::Cockpit) {
				glm::quat rot = aircraft.orientation * glm::quat(glm::radians(world.settings.rendering.cockpit_rotation_offset));
				glm::vec3 pos = world.camera.position + world.camera.front * world.settings.rendering.cockpit_forward_offset;
				glm::mat4 model = glm::translate(glm::mat4{1.0f}, pos)
								* glm::mat4_cast(rot);
				glm::mat4 pvm = world.mats.projection_view * model;
				glm::mat3 model_normal = glm::transpose(glm::inverse(glm::mat3(model)));
				meshes_foreach(aircraft.cockpit_model.meshes, [&](Mesh& mesh) {
					canvas_add(world.canvas, canvas::Cockpit{
						.vao = mesh.gl_buf.vao,
						.buf_len = mesh.gl_buf.len,
						.projection_view_model = pvm,
						.model_normal = model_normal,
					});
					return true;
				});
			} else {
				meshes_foreach(aircraft.model.meshes, [&](const Mesh& mesh) {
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

					if (mesh.render_cnt_axis) {
						canvas_add(world.canvas, canvas::Axis { mesh.transformation * glm::translate(mesh.cnt) });
					}

					if (mesh.render_pos_axis) {
						canvas_add(world.canvas, canvas::Axis { mesh.transformation });
					}

					canvas_add(world.canvas, canvas::Mesh {
						.vao = mesh.gl_buf.vao,
						.buf_len = mesh.gl_buf.len,
						.projection_view_model = world.mats.projection_view * mesh.transformation,
						.model_normal = glm::transpose(glm::inverse(glm::mat3(mesh.transformation)))
					});

					// ZL
					if (mesh.animation_type != AnimationClass::AIRCRAFT_ANTI_COLLISION_LIGHTS || aircraft.anti_coll_lights.visible) {
						for (size_t zlid : mesh.zls) {
							const Face& face = mesh.faces[zlid];
							canvas_add(world.canvas, canvas::ZLPoint {
								.center = mesh.transformation * glm::vec4{face.center.x, face.center.y, face.center.z, 1.0f},
								.color = face.color
							});
						}
					}

					return true;
				});
			}
		}
	}

} // namespace sys
