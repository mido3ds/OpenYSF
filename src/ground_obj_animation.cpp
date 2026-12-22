#include "world.h"

constexpr double RADAR_SLOW_PERIOD = 3, RADAR_FAST_PERIOD = 2; // seconds of a turn

// shortcut: guns and launchers (classes 1 to 6, 12 and 21) stay where STA 0 or POS has them, turn them to their targets when
// ground objects can shoot. Doors, brake lights and headlights stay closed and off, because nobody drives.
static void _ground_obj_mesh_animate(Mesh& mesh, const GroundObj& ground_obj, double time) {
	const auto spin = [&](double period) {
		mesh.animation = glm::rotate((float) (std::fmod(time, period) / period) * RADIANS_MAX, glm::vec3{0, 1, 0});
	};

	switch (mesh.animation_type) {
	case AnimationClass::GROUND_SPINNING_RADAR_SLOW: spin(RADAR_SLOW_PERIOD); break;
	case AnimationClass::GROUND_SPINNING_RADAR_FAST: spin(RADAR_FAST_PERIOD); break;
	case AnimationClass::AIRCRAFT_ROTATING_WHEELS:
		if (mesh.wheel_radius > 0) {
			mesh.animation = glm::rotate(-std::fmod(ground_obj.wheel_distance / mesh.wheel_radius, RADIANS_MAX), glm::vec3{1, 0, 0});
		}
		break;
	case AnimationClass::AIRCRAFT_BRAKE_ARRESTER:
	case AnimationClass::AIRCRAFT_LANDING_LIGHTS:
		mesh_animate_switch(mesh, false);
		break;
	default:
		mesh_animate(mesh, 0, 0, 0);
		break;
	}
}

namespace sys {

	void _ground_objs_animate(World& world) {
		DEF_SYSTEM

		for (auto& ground_obj : world.ground_objs) {
			if (!ground_obj.visible) {
				continue;
			}
			ground_obj.wheel_distance += ground_obj.speed * (float) SIM_DT;
			meshes_foreach(ground_obj.model.meshes, [&](Mesh& mesh) {
				_ground_obj_mesh_animate(mesh, ground_obj, world.sim.time);
				return true;
			});
		}
	}

} // namespace sys
