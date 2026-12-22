#include "world.h"

// put the mesh between two of its STAs, alpha: 0 is at `from`, 1 is at `to`
static void _mesh_animate(Mesh& self, size_t from, size_t to, float alpha) {
	if (std::max(from, to) >= self.animation_states.size()) {
		return;
	}
	const auto& a = self.animation_states[from];
	const auto& b = self.animation_states[to];

	const auto rotation = glm::slerp(
		glm::quat_cast(transformation_matrix({}, a.rotation)), glm::quat_cast(transformation_matrix({}, b.rotation)), alpha);
	self.animation = glm::translate(glm::identity<glm::mat4>(), glm::mix(a.translation, b.translation, alpha)) * glm::mat4_cast(rotation);
	self.visible = glm::mix((float) a.visible, (float) b.visible, alpha) > 0.05f;
}

namespace sys {

	void _aircrafts_animate(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			// anti coll lights
			aircraft.anti_coll_lights.time_left_secs -= SIM_DT;
			if (aircraft.anti_coll_lights.time_left_secs < 0) {
				aircraft.anti_coll_lights.time_left_secs = ANTI_COLL_LIGHT_PERIOD;
				aircraft.anti_coll_lights.visible = ! aircraft.anti_coll_lights.visible;
			}

			aircraft.engine.propeller_angle += aircraft.engine.speed_percent * PROPOLLER_MAX_ANGLE_SPEED * SIM_DT;
			aircraft.engine.propeller_angle = std::fmod(aircraft.engine.propeller_angle, RADIANS_MAX);

			// shortcut: arrester hooks, turrets, wheels and vectored nozzles stand still, add them with their controls
			const auto& controls = aircraft.controls;
			const auto animate = [&](Mesh& mesh) {
				switch (mesh.animation_type) {
				// a third STA is there sometimes, always the same as one of these two
				case AnimationClass::AIRCRAFT_LANDING_GEAR:
				case AnimationClass::AIRCRAFT_INSIDE_GEAR_BAY:
				case AnimationClass::AIRCRAFT_GEAR_DOORS:
					_mesh_animate(mesh, 0, 1, controls.gear.actual);
					break;
				case AnimationClass::AIRCRAFT_GEAR_DOORS_TRANSITION:
					_mesh_animate(mesh, 0, 1, std::min(1.0f, 4 * std::min(controls.gear.actual, 1 - controls.gear.actual)));
					break;
				case AnimationClass::AIRCRAFT_VARIABLE_GEOMETRY_WING: _mesh_animate(mesh, 0, 1, controls.variable_wing.actual); break;
				case AnimationClass::AIRCRAFT_AIRBRAKE:               _mesh_animate(mesh, 0, 1, controls.spoiler.actual);       break;
				case AnimationClass::AIRCRAFT_FLAPS:                  _mesh_animate(mesh, 0, 1, controls.flap.actual);          break;
				case AnimationClass::AIRCRAFT_BOMB_BAY_DOORS:         _mesh_animate(mesh, 0, 1, controls.bomb_bay.actual);      break;
				case AnimationClass::AIRCRAFT_VTOL_NOZZLE:            _mesh_animate(mesh, 0, 1, controls.nozzle.actual);        break;
				case AnimationClass::AIRCRAFT_THRUST_REVERSE:         _mesh_animate(mesh, 0, 1, controls.reverser.actual);      break;

				// STAs: neutral, then for stick or pedal to the back or left, then for front or right
				case AnimationClass::AIRCRAFT_ELEVATOR: _mesh_animate(mesh, 0, controls.elevator < 0 ? 1 : 2, std::abs(controls.elevator)); break;
				case AnimationClass::AIRCRAFT_AILERONS: _mesh_animate(mesh, 0, controls.aileron < 0 ? 1 : 2, std::abs(controls.aileron));   break;
				case AnimationClass::AIRCRAFT_RUDDER:   _mesh_animate(mesh, 0, controls.rudder < 0 ? 1 : 2, std::abs(controls.rudder));     break;

				case AnimationClass::AIRCRAFT_SPINNER_PROPELLER:
					mesh.animation = glm::rotate(aircraft.engine.propeller_angle, glm::vec3{0, -1, 0});
					break;
				case AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z:
					mesh.animation = glm::rotate(aircraft.engine.propeller_angle, glm::vec3{0, 0, 1});
					break;
				default:
					break;
				}
				return true;
			};

			for (auto* model : {&aircraft.model, &aircraft.coarse_model}) {
				meshes_foreach(model->meshes, animate);
				meshes_transform(model->meshes, local_euler_angles_matrix(aircraft_angles(aircraft), aircraft.translation));
			}
		}
	}

} // namespace sys
