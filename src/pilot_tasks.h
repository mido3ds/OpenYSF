#pragma once

// between pilot.cpp, pilot_runway.cpp and pilot_combat.cpp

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

// pilot_follow() that avoids terrain and other aircraft. by_plan: Aircraft::id of one that it wants to be near
void pilot_follow_safely(World& world, int index, const FlightState& state, Course course, float terrain_margin, ObjectId by_plan = 0);

// fly the holding pattern, or go there
void pilot_hold(World& world, int index, const FlightState& state, const glm::vec3& center, float altitude, float speed);

// nullptr if the scenery has none with the name of the order
const AirRoute* pilot_air_route(const World& world, const Pilot& self);
void pilot_route_advance(const World& world, Aircraft& self);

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

// if a missile comes near
void pilot_dispense_flares(World& world, int index);
