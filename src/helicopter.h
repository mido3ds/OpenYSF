#pragma once

#include <glm/glm.hpp>

struct Aircraft;
struct World;

// What turns above a helicopter, from AIRCLASS, REFTCRUS and MAXSPEED of the .dat file, and in a realistic flight from PROPELLR, PROPEFCY and
// REFACRUS too: no key describes the blades.
// Made to be easy: the throttle asks for a climb and the stick for a lean, and with nobody at the stick it stops and hovers.
struct Rotor {
	bool exists;
	float hover_throttle; // REFTCRUS, more climbs and less sinks
	float speed_max;      // m/s, level with the stick at its end

	// all that follows is only for realistic flight
	float radius;       // m, of each one
	bool is_tandem;     // there are two of them
	float height;       // m, above the origin of the aircraft
	float weight;       // N, empty and with full tanks: what power_hover and drag_area are for
	float power_hover;  // W, of the engine, to hover with that weight at the sea and far from the ground
	float power_max;    // W, PROPELLR
	float density_full; // kg/m^3, the engine has less in thinner air
	float drag_area;    // m^2, times the pressure of the air is the drag of the body
	float speed;        // 1 -> turns as fast as it should
	float power;        // W, what the engine gives now
	float ring;         // 0..1, how much of a vortex ring is around it
	float swings;       // how much the nose turns to the right by itself, 1 -> a whole pedal can just hold it
};

// the .dat and the nozzles must be there already
void helicopter_load(Aircraft& self);

// Aircraft::forces of a helicopter in this step. ground_y: under it
void helicopter_forces_update(Aircraft& self, float ground_y, float air_density);

// W that the engine has to give so that the rotor pushes with this thrust (N). across, along: m/s through the air, in the plane of the
// rotor and to where it pushes. height: m of the rotor above the ground
float helicopter_power_needed(const Aircraft& self, float thrust, float across, float along, float height, float air_density);

// W that the engine has
float helicopter_power_max(const Aircraft& self, float air_density);

// How to turn (radians/s, as Aircraft::angular_velocity) so that something that hangs below its thrust leans to where the
// stick points, and brakes until it stands still if that is in the middle. Not faster than Aircraft::maneuver.hover_omega.
// stick: to the front and to the right, -1..1. velocity: m/s over the ground or deck
glm::vec3 hover_steer(const Aircraft& self, glm::vec2 stick, float rudder, const glm::vec3& velocity);

// radians, the pitch with which the thrust points straight up
float hover_pitch(const Aircraft& self);

// For pilots, the other way round: the stick that asks for this pitch and bank (radians),
glm::vec2 helicopter_stick_for(const Aircraft& self, const glm::vec2& attitude, const glm::vec3& velocity);
// and the throttle that climbs so fast (m/s)
float helicopter_throttle_for(const Aircraft& self, float climb);
