#pragma once

#include <glm/glm.hpp>

struct Aircraft;
struct World;

// What turns above a helicopter, from AIRCLASS, REFTCRUS and MAXSPEED of the .dat file: no key describes the blades.
// Made to be easy: the throttle asks for a climb and the stick for a lean, and with nobody at the stick it stops and hovers.
struct Rotor {
	bool exists;
	float hover_throttle; // REFTCRUS, more climbs and less sinks
	float speed_max;      // m/s, level with the stick at its end
};

// the .dat and the nozzles must be there already
void helicopter_load(Aircraft& self);

// Aircraft::forces of a helicopter in this step. ground_y: under it
void helicopter_forces_update(Aircraft& self, float ground_y, float air_density);

// How to turn (radians/s, as Aircraft::angular_velocity) so that something that hangs below its thrust leans to where the
// stick points, and brakes until it stands still if that is in the middle. Not faster than Aircraft::maneuver.hover_omega.
// stick: to the front and to the right, -1..1. velocity: m/s over the ground or deck
glm::vec3 hover_steer(const Aircraft& self, glm::vec2 stick, float rudder, const glm::vec3& velocity);
