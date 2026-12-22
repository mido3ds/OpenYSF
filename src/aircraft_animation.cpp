#include "world.h"

namespace sys {

	void _aircrafts_animate(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			// anti coll lights
			aircraft.anti_coll_lights.time_left_secs -= world.loop_timer.delta_time;
			if (aircraft.anti_coll_lights.time_left_secs < 0) {
				aircraft.anti_coll_lights.time_left_secs = ANTI_COLL_LIGHT_PERIOD;
				aircraft.anti_coll_lights.visible = ! aircraft.anti_coll_lights.visible;
			}

			const auto model_transformation = local_euler_angles_matrix(aircraft_angles(aircraft), aircraft.translation);
			for (auto& mesh : aircraft.model.meshes) {
				mesh.transformation = model_transformation;
			}

			meshes_foreach(aircraft.model.meshes, [&](Mesh& mesh) {
				if (mesh.animation_type == AnimationClass::AIRCRAFT_LANDING_GEAR && mesh.animation_states.size() > 1) {
					// ignore 3rd STA, it should always be 0 (TODO are they always 0??)
					const AnimationState& state_up   = mesh.animation_states[0];
					const AnimationState& state_down = mesh.animation_states[1];
					const float alpha = 1 - aircraft.controls.gear.actual; // 0 -> DOWN, 1 -> UP

					mesh.translation = mesh.initial_state.translation + state_down.translation * (1-alpha) +  state_up.translation * alpha;
					mesh.rotation = glm::eulerAngles(glm::slerp(glm::quat(mesh.initial_state.rotation), glm::quat(state_up.rotation), alpha));// ???

					float visibilty = (float) state_down.visible * (1-alpha) + (float) state_up.visible * alpha;
					mesh.visible = visibilty > 0.05;
				}

				if (mesh.visible == false) {
					return false;
				}

				if (mesh.animation_type == AnimationClass::AIRCRAFT_SPINNER_PROPELLER) {
					mesh.rotation.x += aircraft.engine.speed_percent * PROPOLLER_MAX_ANGLE_SPEED * world.loop_timer.delta_time;
				}
				if (mesh.animation_type == AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z) {
					mesh.rotation.z += aircraft.engine.speed_percent * PROPOLLER_MAX_ANGLE_SPEED * world.loop_timer.delta_time;
				}

				// apply mesh transformation
				mesh.transformation = glm::translate(mesh.transformation, mesh.translation);
				mesh.transformation = glm::rotate(mesh.transformation, mesh.rotation[2], glm::vec3{0, 0, 1});
				mesh.transformation = glm::rotate(mesh.transformation, mesh.rotation[1], glm::vec3{1, 0, 0});
				mesh.transformation = glm::rotate(mesh.transformation, mesh.rotation[0], glm::vec3{0, -1, 0});

				// push children
				for (auto& child : mesh.children) {
					child.transformation = mesh.transformation;
				}

				return true;
			});
		}
	}

} // namespace sys
