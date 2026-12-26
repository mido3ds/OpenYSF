#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "airport.h"

struct Aircraft;
struct World;

// What a computer flies. Whatever it is, a pilot that stands on the ground takes off first.
enum class PilotTask {
	NONE,          // a human has the controls, or nobody
	CIRCLE,        // the holding pattern, around where it was when it got the order
	STRAIGHT,      // and level
	HEADING,       // to PilotOrder::heading
	GO_TO,         // to PilotOrder::position, and circle there
	FLY_OVER,      // to PilotOrder::position by the shortest way and with steep turns, for races
	ROUTE,         // from one point of AirRoute PilotOrder::name to the next forever, lands at its airports
	LAND,          // on the runway or ship PilotOrder::name, or on the nearest one, and stay there
	FORMATION,     // fly at PilotOrder::position from the aircraft PilotOrder::target
	DOGFIGHT,      // shoot down the aircraft PilotOrder::target, then the nearest enemies
	COVER,         // shoot down who attacks the aircraft PilotOrder::target, else stay in formation with it
	GROUND_ATTACK, // shoot at the ground object PilotOrder::target, then at the nearest enemies
	BOMBING,       // the same from level flight with bombs
};

mu::StrView pilot_task_name(PilotTask task);

// NONE if there is no such name
PilotTask pilot_task_from_name(mu::StrView name);

// fields that a task doesn't name above mean nothing to it
struct PilotOrder {
	PilotTask task;
	ObjectId target;    // Aircraft::id or GroundObj::id, 0 -> the pilot looks for one
	glm::vec3 position; // of the world, or for FORMATION and COVER of the leader: x to its right, y down, z ahead
	float altitude;     // metres above y=0, 0 -> what it has now, or what is usual for the task
	float speed;        // m/s, 0 -> the same
	float heading;      // radians clockwise from north, as on a compass
	bool follows_heading_bug; // HEADING: to where the player has turned it, also later, in place of `heading`
	mu::Str name;
};

enum class PilotPhase {
	FLY,
	PARKED,    // on the ground, waits before it goes
	TAXI_OUT,  // to the runway
	TAKE_OFF,
	CLIMB_OUT, // straight ahead until it's high enough
	APPROACH,  // turns to the final
	FINAL,     // on the glide slope
	ROLL_OUT,  // brakes
	TAXI_IN,   // leaves the runway
	ARRIVED,   // stays there, LAND ends with it
};

mu::StrView pilot_phase_name(PilotPhase phase);

// A pilot flies by Aircraft::controls as a human does, sys::pilots_update() writes them before the physics reads them.
constexpr float PILOT_WAITS = -20; // seconds until it looks again
constexpr float PILOT_SKILL_MIN = 0.68f; // of level 1 in the menus, level 5 has 1

struct Pilot {
	PilotOrder order;
	bool ignores_radio;  // AIRFLAGS 1: traffic of the scenery
	float skill = 1;     // of the g that the aircraft can, how much it dares in a fight. With less it also sees and aims worse, see src/pilot_combat.cpp
	bool returns_to_base = true; // lands when fuel or weapons run out, unless it's the autopilot of the player

	// of a mission, see MissionIntention
	mu::Str home;        // tag of the ship that it returns to, empty -> the best runway
	float load_max;      // g that it pulls at most, 0 -> what the aircraft can
	float altitude_min;  // metres above y=0, it doesn't fight below
	bool never_evades;

	PilotPhase phase;
	float phase_time; // seconds that it's in the phase, or PILOT_WAITS if it's PARKED and has found no way to take off

	float altitude, speed;  // what it holds, see PilotOrder
	float heading;          // the same
	glm::vec3 center;       // of the holding pattern
	bool turns_left;        // there, and on the way to a runway

	// what the .dat file says, sys::pilots_update() reads it as long as fuel_capacity is 0
	float cruise_speed;     // m/s at sea level, where the air has the same pressure on the wings as in the cruise
	float landing_speed;    // m/s
	float fuel_capacity;    // kg

	Runway runway;          // to take off from or to land at
	bool lands_by_order;    // LAND by the pilot itself, because fuel or weapons ran out

	float final_length;     // metres before the runway where the final begins
	int times_too_fast;     // on final, so it went around

	mu::Vec<glm::vec3> taxi_path;
	int taxi_next;          // index of the point it goes to

	int route_next;         // index of AirRoute::points

	// of the terrain ahead, looked at about once a second
	double look_time;       // World::sim.time of the next look
	float climb_needed;     // slope that brings it over all that is ahead
	bool goes_around_terrain; // it can't climb that steep, so it goes to detour_heading
	float detour_heading;

	// of a fight
	ObjectId enemy;         // Aircraft::id or GroundObj::id
	double enemy_time;      // World::sim.time of the next look for a better one
	double fight_begin;     // World::sim.time when it chose this enemy
	double seen_time;       // World::sim.time when it saw this one the last time without looking behind
	bool is_leaving;        // away from the target, to come back for the next pass
	int bombs_of_pass;      // that it dropped in this one
	double ground_look_time; // World::sim.time of the next look for ground_ahead
	float ground_ahead;     // metres above y=0, the highest that it flies over in the next seconds
	bool ground_is_close;   // it's in the way, and nearer than a gentle climb can clear it
	float speed_safe;       // m/s, of a helicopter, any faster and it doesn't get over what is ahead
	double trigger_time;    // World::sim.time when it may shoot again

	glm::vec2 mouse_pull;   // how far the player moved the stick by the mouse in the last moments, 1 -> to its end
};

Pilot pilot_new(const PilotOrder& order);

// The same order from the beginning, because its aircraft is somewhere else now.
void pilot_restart(Pilot& self);

// Give it another order, whatever it does now. A landing aircraft goes around, one on the ground takes off when it has to.
void pilot_command(Aircraft& self, const PilotOrder& order);

// Give the controls back to the human: the stick stays where it is, by the trim.
void pilot_disengage(Aircraft& self);

// Why the autopilot can't do that now, empty if it can. Landing needs an ILS with a long enough runway and not much wind.
mu::StrView pilot_why_not(const World& world, const Aircraft& self, PilotTask task);

// Where it goes to land when nobody says where: the best runway, long enough if there is one, else a ship of its team where
// its brakes can stop it.
// False if there is none. for_autopilot: only what the autopilot of the manual takes
bool pilot_find_base(const World& world, const Aircraft& self, bool for_autopilot, Runway& runway);

/////////////////////////// how to fly, pilot_flight.cpp ///////////////////////////

// what the instruments show, and what the pilot knows about the aircraft
struct FlightState {
	glm::vec3 air_dir;      // unit, to where it flies in the air
	glm::vec3 up;           // unit, across air_dir, to where the wings pull
	float airspeed;         // m/s
	float altitude;         // metres above y=0
	float climb;            // m/s, +ve is up
	float air_climb;        // m/s, of the air around it, 0 if it isn't realistic
	float track;            // radians clockwise from north, over the ground
	float ground_speed;     // m/s, level
	float air_density;
	float mass;             // kg
	float stall_speed;      // m/s
	bool is_realistic;
	float excess;           // slope that it can climb with full throttle at this speed, without afterburner
	float load_max;         // g, the most that the wings can give now and the airframe may have
};

FlightState pilot_flight_state(const World& world, const Aircraft& self);

// From the leader to a place in his formation (right, down, front of him). It tilts with his wings, so that in a turn nobody
// is in the way of a wing.
glm::vec3 pilot_formation_offset(const Aircraft& leader, const glm::vec3& place);

// Move the stick and the pedals to bend the path of flight by accel (m/s^2, without gravity). It rolls the wings to there
// and pulls. Only what is across the path matters, see pilot_hold_speed() for the rest.
void pilot_steer(Aircraft& self, const FlightState& state, const glm::vec3& accel, float quickness = 2.5f);

// Move the throttle and the spoiler to fly at that airspeed.
void pilot_hold_speed(Aircraft& self, const FlightState& state, float speed, bool may_use_afterburner);

// Where to go in level turns that passengers like
struct Course {
	float track;        // radians clockwise from north
	float turn = 0;     // radians/s that the course itself turns, +ve -> to the right
	float climb = 0;    // m/s
	float speed;        // m/s
	float bank_max = 0.5f; // radians
	bool may_use_afterburner = false;
};

void pilot_follow(Aircraft& self, const FlightState& state, Course course);

// m/s to get to that altitude and stay there, not more than the engine and good manners allow
float pilot_climb_to(const FlightState& state, float altitude, float speed);

// The course onto and along a circle: from far away it's the tangent. turn: see Course
float pilot_circle_track(const FlightState& state, const glm::vec3& pos, const glm::vec3& center, float radius, bool turns_left, float& turn);

// The course onto and along a line through `point` to `track`
float pilot_line_track(const FlightState& state, const glm::vec3& pos, const glm::vec3& point, float track);

// metres, of a turn with that bank
float pilot_turn_radius(float speed, float bank);

