#include "world.h"
#include "round.h"

float sim_step_shown(const World& world) {
	if (world.headless || world.controlled || world.sim.paused) {
		return 1; // pictures show exactly what `state` says, and somebody may move things in a pause
	}
	return world.sim._time_remaining / SIM_DT;
}

Pose aircraft_pose_shown(const World& world, const Aircraft& self) {
	const float alpha = sim_step_shown(world);
	return alpha == 1 ? Pose { self.translation, self.orientation } : Pose {
		.translation = glm::mix(self.step_start.translation, self.translation, alpha),
		.orientation = glm::slerp(self.step_start.orientation, self.orientation, alpha),
	};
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
			TEXT_OVERLAY("burn = {:.2f}kg/s", aircraft_fuel_rate(self, aircraft_airspeed(self),
				air_density_at(world.scenery.root_fld.base_elevation - self.translation.y)));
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

			const auto placed = glm::translate(pose.translation - world.camera.position) * rotation;
			const float size = canvas_size_on_screen(world, placed, aircraft.initial_aabb);
			const int cascades = canvas_shadow_cascades(world, placed, aircraft.initial_aabb);
			const bool coarse = canvas_model_is_coarse(world, size, cascades) && !aircraft.coarse_model.meshes.empty();
			const auto& model = coarse ? aircraft.coarse_model : aircraft.model;
			// the shadow too, or the round shape would throw one on itself
			const bool round = !coarse && size > ROUND_MODEL_SIZE && world.settings.rendering.detail > (int) GraphicsQuality::LOW;
			if (round) {
				model_load_round_to_gpu(aircraft.model);
			}

			// also when it isn't in the picture
			if (cascades != 0) {
				meshes_foreach(model.meshes, [&](const Mesh& mesh) {
					if (mesh.visible) {
						const auto opaque = mesh_opaque(mesh, round);
						canvas_add(world.canvas, canvas::Shadow { opaque.handle, opaque.len, place(mesh), cascades });
					}
					return mesh.visible;
				});
			}

			if (const auto* eye = camera_eye_in_cockpit(world.camera); eye && &aircraft == world.camera.aircraft) {
				// Cockpits have the same coordinates as COCKPITP and the rest of the aircraft. The camera is at the eye.
				const auto cockpit = rotation * glm::translate(glm::identity<glm::mat4>(), -*eye);
				if (!aircraft.cockpit.is_made) {
					cockpit_make(aircraft);
				}
				// first, because they hide much of the walls and the floor
				for (const auto& part : aircraft.cockpit.parts) {
					canvas_add_mesh(world, part.mesh, cockpit * cockpit_part_place(part, aircraft.controls), CanvasMeshKind::COCKPIT);
				}
				meshes_foreach(aircraft.cockpit_model.meshes, [&](const Mesh& mesh) {
					canvas_add_mesh(world, mesh, cockpit * mesh.transformation, CanvasMeshKind::COCKPIT);
					return true;
				});
			} else if (size > TINY_MODEL_SIZE) {
				const bool in_water = aircraft.damage.destroyed && aircraft.crash.wreck == Wreck::IN_WATER;
				const float water_y = in_water
					? scenery_surface_at(world.scenery, pose.translation.x, pose.translation.z).y - world.camera.position.y : 1e6f;
				const int paint = canvas_add(world.canvas, aircraft_paint(world, aircraft));
				meshes_foreach(model.meshes, [&](const Mesh& mesh) {
					if (!mesh.visible) {
						return false;
					}

					if (mesh.render_cnt_axis) {
						canvas_add(world.canvas, canvas::Axis { mesh.transformation * glm::translate(mesh.cnt) });
					}

					if (mesh.render_pos_axis) {
						canvas_add(world.canvas, canvas::Axis { mesh.transformation });
					}

					canvas_add_mesh(world, mesh, place(mesh), CanvasMeshKind::AIRCRAFT, aircraft.damage.destroyed ? BURNT_BRIGHTNESS : 1, 1e6f, water_y, paint, round);
					return true;
				});
			}
		}
	}

} // namespace sys
