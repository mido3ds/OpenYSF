#include "world.h"

// shortcut: guessed, change when compared to YSFLIGHT
constexpr float HIGH_THROTTLE = 0.5f; // engine speed that blurs the blades of a propeller

// bay doors make way before the gear moves, and close after it
static float _gear_doors_alpha(float gear) {
	return std::min(4 * gear, 1.0f);
}

// neutral, then for stick or pedal to the back or left, then for front or right
static void _control_surface_animate(Mesh& mesh, float position) {
	mesh_animate(mesh, 0, position < 0 ? 1 : 2, std::abs(position));
}

static void _turret_animate(Mesh& mesh, const mu::Vec<Turret>& turrets) {
	for (const auto& turret : turrets) {
		const bool heading = mesh.name == turret.heading_mesh, pitch = mesh.name == turret.pitch_mesh;
		if (heading || pitch) {
			mesh.animation = transformation_matrix({}, {heading ? turret.actual.x : 0, pitch ? turret.actual.y : 0, 0});
		}
	}
}

static void _aircraft_mesh_animate(Mesh& mesh, const Aircraft& aircraft, double time) {
	const auto& controls = aircraft.controls;
	const auto& engine = aircraft.engine;
	const bool engine_is_fast = engine.speed_percent >= HIGH_THROTTLE;

	// a third STA is there sometimes, always the same as one of the first two, but control surfaces and steering need it
	switch (mesh.animation_type) {
	case AnimationClass::AIRCRAFT_LANDING_GEAR:           mesh_animate(mesh, 0, 1, controls.gear.actual); break;
	case AnimationClass::AIRCRAFT_INSIDE_GEAR_BAY:
	case AnimationClass::AIRCRAFT_GEAR_DOORS:             mesh_animate(mesh, 0, 1, _gear_doors_alpha(controls.gear.actual)); break;
	case AnimationClass::AIRCRAFT_GEAR_DOORS_TRANSITION:
		mesh_animate(mesh, 0, 1, _gear_doors_alpha(std::min(controls.gear.actual, 1 - controls.gear.actual)));
		break;
	case AnimationClass::AIRCRAFT_VARIABLE_GEOMETRY_WING: mesh_animate(mesh, 0, 1, controls.variable_wing.actual); break;
	case AnimationClass::AIRCRAFT_AIRBRAKE:               mesh_animate(mesh, 0, 1, controls.spoiler.actual);       break;
	case AnimationClass::AIRCRAFT_FLAPS:                  mesh_animate(mesh, 0, 1, controls.flap.actual);          break;
	case AnimationClass::AIRCRAFT_BOMB_BAY_DOORS:         mesh_animate(mesh, 0, 1, controls.bomb_bay.actual);      break;
	case AnimationClass::AIRCRAFT_VTOL_NOZZLE:            mesh_animate(mesh, 0, 1, controls.nozzle.actual);        break;
	case AnimationClass::AIRCRAFT_THRUST_REVERSE:         mesh_animate(mesh, 0, 1, controls.reverser.actual);      break;
	case AnimationClass::AIRCRAFT_BRAKE_ARRESTER:         mesh_animate(mesh, 0, 1, controls.arrester.actual);      break;
	case AnimationClass::PLAYER_GROUND_LEFT_DOOR:         mesh_animate(mesh, 0, 1, controls.left_door.actual);     break;
	case AnimationClass::PLAYER_GROUND_RIGHT_DOOR:        mesh_animate(mesh, 0, 1, controls.right_door.actual);    break;
	case AnimationClass::PLAYER_GROUND_REAR_DOOR:         mesh_animate(mesh, 0, 1, controls.rear_door.actual);     break;

	// The visor of Concorde goes down in the first half of the travel, and its nose in the second, and back in the opposite
	// order. shortcut: half and half is guessed
	case AnimationClass::AIRCRAFT_THRUST_VECTOR_ANIMATION_SHORT: mesh_animate(mesh, 0, 1, 2 * controls.nozzle.actual);     break;
	case AnimationClass::AIRCRAFT_THRUST_VECTOR_ANIMATION_LONG:  mesh_animate(mesh, 0, 1, 2 * controls.nozzle.actual - 1); break;

	case AnimationClass::AIRCRAFT_ELEVATOR: _control_surface_animate(mesh, clamp(controls.elevator + controls.trim, -1.0f, 1.0f)); break;
	case AnimationClass::AIRCRAFT_AILERONS: _control_surface_animate(mesh, controls.aileron); break;
	case AnimationClass::AIRCRAFT_RUDDER:
	case AnimationClass::AIRCRAFT_STEERING: _control_surface_animate(mesh, controls.rudder);  break;

	case AnimationClass::AIRCRAFT_ROTATING_WHEELS:
		mesh.animation = glm::mat4{1.0f};
		mesh_animate(mesh, 0, 1, controls.gear.actual); // some are hidden with the gear up
		if (mesh.wheel_radius > 0) {
			mesh.animation = glm::rotate(mesh.animation, -std::fmod(aircraft.wheel_distance / mesh.wheel_radius, RADIANS_MAX), glm::vec3{1, 0, 0});
		}
		break;
	case AnimationClass::AIRCRAFT_SPINNER_PROPELLER:
		mesh.animation = glm::rotate(engine.propeller_angle, glm::vec3{0, -1, 0});
		break;
	case AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z:
		mesh.animation = glm::rotate(engine.propeller_angle, glm::vec3{0, 0, 1});
		break;

	case AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT: mesh_animate_switch(mesh, controls.afterburner && !engine.cutoff); break;
	case AnimationClass::AIRCRAFT_LOW_THROTTLE:       mesh_animate_switch(mesh, !engine_is_fast || !aircraft.has_high_throttle_mesh); break;
	case AnimationClass::AIRCRAFT_HIGH_THROTTLE:      mesh_animate_switch(mesh, engine_is_fast || !aircraft.has_low_throttle_mesh);   break;

	case AnimationClass::AIRCRAFT_NAV_LIGHTS: mesh_animate_switch(mesh, controls.lights.nav); break;
	case AnimationClass::AIRCRAFT_ANTI_COLLISION_LIGHTS:
		mesh_animate_switch(mesh, controls.lights.beacon && std::fmod(time, BEACON_PERIOD) < BEACON_FLASH);
		break;
	case AnimationClass::AIRCRAFT_STROBE_LIGHTS:
		mesh_animate_switch(mesh, controls.lights.strobe && std::fmod(time, STROBE_PERIOD) < STROBE_FLASH);
		break;
	case AnimationClass::AIRCRAFT_LANDING_LIGHTS:      mesh_animate_switch(mesh, controls.lights.landing); break;
	case AnimationClass::AIRCRAFT_LANDING_GEAR_LIGHTS: mesh_animate_switch(mesh, controls.lights.landing && controls.gear.actual == 1); break;

	default:
		break;
	}

	_turret_animate(mesh, aircraft.turrets); // b29.dnm has turrets of another class
}

namespace sys {

	void _aircrafts_animate(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			aircraft.engine.propeller_angle += aircraft.engine.speed_percent * PROPOLLER_MAX_ANGLE_SPEED * SIM_DT;
			aircraft.engine.propeller_angle = std::fmod(aircraft.engine.propeller_angle, RADIANS_MAX);

			const double lights_time = world.sim.time + i * 0.37; // aircraft don't blink together
			const auto animate = [&](Mesh& mesh) {
				_aircraft_mesh_animate(mesh, aircraft, lights_time);
				return true;
			};

			for (auto* model : {&aircraft.model, &aircraft.coarse_model}) {
				meshes_foreach(model->meshes, animate);
				meshes_transform(model->meshes, local_euler_angles_matrix(aircraft_angles(aircraft), aircraft.translation));
			}
		}
	}

} // namespace sys
