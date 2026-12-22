#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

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
	WEAPON,
};

mu::StrView damage_cause_name(DamageCause cause);

// what an aircraft or a ground object went through
struct Damage {
	float strength = 10; // STRENGTH of .dat, that much damage destroys it. Most aircraft have 10.
	float taken;
	bool destroyed;
	DamageCause cause;  // of the last damage
};

enum class DamageEventKind {
	HIT,          // took damage and goes on
	DESTROYED,    // explodes
	WRECK_LANDED, // hits the ground after it was destroyed in the air
};

// For effects and sounds. World::damage_events has the ones of the last sim_advance().
struct DamageEvent {
	DamageEventKind kind;
	DamageCause cause;
	double time;                  // World::sim.time of the step that it happened in
	bool is_aircraft;
	int index;                    // in World::aircrafts or World::ground_objs at that time, it may be removed since
	glm::vec3 position, velocity; // where it was hit, and how fast it was then
	float damage;
};
