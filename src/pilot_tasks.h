#pragma once

// between pilot.cpp, pilot_runway.cpp, pilot_combat.cpp and pilot_helicopter.cpp

#include "pilot.h"

constexpr float HOLDING_BANK        = 0.4363f; // radians, 25 degrees
constexpr float TERRAIN_MARGIN      = 150;     // metres above what is ahead
constexpr float AUTOLAND_RUNWAY_MIN = 2000;    // metres, by the manual
constexpr float AUTOLAND_WIND_MAX   = 10;      // m/s, "when the wind is strong", shortcut: guessed

void pilot_set_phase(Pilot& self, PilotPhase phase);

// m/s of the cruise in the air that is there now
float pilot_cruise_speed(const Pilot& self, const FlightState& state);

// change the course where it leads into something
void pilot_avoid_terrain(const World& world, Aircraft& self, const FlightState& state, Course& course, float margin);

// Go over or under who comes too near. by_plan: Aircraft::id of one that it wants to be near
void pilot_avoid_aircraft(const World& world, int index, Course& course, ObjectId by_plan);

// pilot_follow() that avoids terrain and other aircraft. by_plan: Aircraft::id of one that it wants to be near
void pilot_follow_safely(World& world, int index, const FlightState& state, Course course, float terrain_margin, ObjectId by_plan = 0);

// fly the holding pattern, or go there
void pilot_hold(World& world, int index, const FlightState& state, const glm::vec3& center, float altitude, float speed);

// nullptr if the scenery has none with the name of the order
const AirRoute* pilot_air_route(const World& world, const Pilot& self);
void pilot_route_advance(const World& world, Aircraft& self);
// It stands at the airport where its route begins, so it goes to the one after that. False if there is no such route.
bool pilot_route_begin(const World& world, Aircraft& self);

// where to land at that point of a route, false if it isn't an airport or a ship
bool pilot_route_runway(const World& world, int index, const AirRoute::Point& point, Runway& runway);

void pilot_return_to_base(World& world, int index);

// pilot_runway.cpp: all phases but FLY
void pilot_use_runway(World& world, int index, const FlightState& state);

// Land at Pilot::runway. distance: metres from it where the final begins, 0 -> what fits the aircraft
void pilot_begin_approach(World& world, int index, const FlightState& state, float distance);

// to choose one to land at, less is better
float pilot_runway_cost(const World& world, int index, const Runway& runway, float final_length);

// metres that it needs from the touchdown on
float pilot_landing_distance(const Aircraft& self, const FlightState& state);

// pilot_combat.cpp, false if there is no enemy
bool pilot_fight(World& world, int index, const FlightState& state);

// Pull up if the ground comes nearer than so many metres, whatever else it wants. True if it does.
bool pilot_stay_above_ground(const World& world, Aircraft& self, const FlightState& state, float margin);

// pilot_helicopter.cpp: all orders and phases of an aircraft with a rotor
void pilot_fly_helicopter(World& world, int index, const FlightState& state);
float pilot_helicopter_cruise_speed(const Aircraft& self); // m/s

// Move over the ground by velocity (m/s, only what is level of it counts), and slower where hills are ahead. altitude: metres above y=0,
// it stays above the trees anyway. heading: of the nose as long as it's slow
void pilot_helicopter_go(World& world, int index, const FlightState& state, const glm::vec3& velocity, float altitude, float heading, ObjectId by_plan = 0);

// Point the nose there to aim, whatever speed that gives. dir: unit
void pilot_helicopter_point(World& world, int index, const FlightState& state, const glm::vec3& dir, float altitude);

// if a missile comes near
void pilot_dispense_flares(World& world, int index);
