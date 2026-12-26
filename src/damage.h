#pragma once

#include <cstdint>

#include <glm/vec3.hpp>
#include <mu/utils.h>

// Every aircraft, ground object and projectile has its own as long as the program runs, 0 is nobody.
// Indices in World::aircrafts and World::ground_objs change when something is removed, these don't.
using ObjectId = uint32_t;
ObjectId object_id_next();

enum class DamageCause {
	NONE,
	AIRCRAFT,      // touched another aircraft
	GROUND_OBJECT, // touched a ground object
	GROUND,        // something else than wheels touched the ground
	TAIL_STRIKE,   // the tail did, while the wheels were down
	GEAR_UP,       // landed without wheels
	HARD_LANDING,  // sank too fast
	NO_LANDING,    // rolled over water, or where nobody can land
	OVERSTRESS,    // too many g, or too fast
	TREE,
	HOUSE,         // of a village, see nature.h
	WEAPON,
};

mu::StrView damage_cause_name(DamageCause cause);

// What a destroyed aircraft does. It never goes from one of them back to an earlier one.
enum class Wreck : uint8_t {
	FLIES,    // on its way as before, nobody holds it anymore
	FALLS,    // it ran into something: straight down
	LIES,     // on the ground, a deck or a roof
	IN_WATER, // goes down until all of it is under the surface
};

// What fails in an aircraft before it's destroyed, in a realistic flight only. Bits of Damage::broken.
enum class AircraftPart : uint8_t {
	ENGINE    = 1 << 0, // less power, no afterburner
	FUEL_TANK = 1 << 1, // leaks
	ELEVATOR  = 1 << 2, // pulls less
	AILERONS  = 1 << 3, // roll slower
	FLAPS     = 1 << 4, // stay where they are
	GEAR      = 1 << 5, // goes down, but not up again
};
constexpr uint8_t AIRCRAFT_PARTS_ALL = (1 << 6) - 1;

// what an aircraft or a ground object went through
struct Damage {
	float strength = 10; // STRENGTH of .dat, that much damage destroys it. Most aircraft have 10.
	float taken;
	bool destroyed;
	uint8_t broken;      // see AircraftPart
	DamageCause cause;  // of the last damage
};

inline bool damage_broke(const Damage& self, AircraftPart part) { return self.broken & (uint8_t) part; }

// "ENGINE  FLAPS", empty if all works
mu::Str damage_parts_text(const Damage& self);

enum class DamageEventKind {
	HIT,          // took damage and goes on
	DESTROYED,    // explodes
	WRECK_LANDED, // hits the ground after it was destroyed in the air
};

// For effects and sounds, which read World::damage_events after each sim_advance().
struct DamageEvent {
	DamageEventKind kind;
	DamageCause cause;
	double time;                  // World::sim.time of the step that it happened in
	bool is_aircraft;
	int index;                    // in World::aircrafts or World::ground_objs at that time, it may be removed since
	glm::vec3 position, velocity; // where it was hit, and how fast it was then
	float damage;
	ObjectId attacker;            // who shot at it, or 0. The one with DESTROYED gets the kill.
	ObjectId target;              // Aircraft::id or GroundObj::id
	bool from_network;            // another computer says so, see network.h
};
