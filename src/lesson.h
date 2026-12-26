#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "airport.h"
#include "flight_result.h"

struct Aircraft;
struct HudPen;
struct World;

// Flights for who has never done that. One message at a time says what to do next and by which key. They only look at what the aircraft
// does, so whoever knows better may do it in his own way.
enum class LessonKind {
	FIRST_FLIGHT, // once around the runway and back to it, rings show the way
	LANDING,      // only the end of that. Who misses the runway flies around it, as in the first flight
	STALL,        // and a spin, which only a realistic flight has
	DOGFIGHT,     // a missile, then the gun, at somebody who flies straight on
	COUNT
};

const char* lesson_name(LessonKind kind); // "stall"

enum class LessonStep {
	POWER,
	LIFT_OFF,
	CLIMB,
	BESIDE, // to the first ring, beside the runway and back
	BEFORE, // to the second one, before the runway
	FINAL,  // to the third one, where the way down begins
	LAND,
	STOP,

	SLOW_DOWN,
	STALL,
	RECOVER,
	SPIN_BEGIN,
	SPIN,
	SPIN_END,
	PULL_OUT,

	FIND,
	MISSILE,
	GUN,
};

struct Lesson {
	LessonKind kind;
	LessonStep step;
	double step_time;   // World::sim.time when that began
	mu::Str text;       // that the player reads now
	FlightOutcome outcome; // that isn't a landing or a crash, the mode ends with it
	const char* reason;

	Runway runway;
	float altitude;     // m above the runway, of all rings
	glm::vec3 rings[3]; // of BESIDE, BEFORE and FINAL
	float pass_radius;  // m, how far beside a ring one may be, at any height

	ObjectId enemy;     // of a DOGFIGHT

	// what it asks for until that is done, and not again before it's far off, or two messages would take turns
	bool turns, rolls, levels; // turns: the direction isn't right yet
	int nose;           // 1 up, -1 down
	double nose_time, roll_time; // World::sim.time when it asked for that last
	int power;          // 1 more, -1 less
	float throttle;     // that power asks for
	float drag;         // N, the mean of some seconds
};

// The player and his enemy are where they begin. Of the first two it plans the way around the runway that the aircraft stands on or comes down
// to, and is false if that isn't one, or too short.
bool lesson_prepare(const World& world, Lesson& self, LessonKind kind, const Aircraft& player, ObjectId enemy);

// Look how far the player is, and tell him what comes next. Once in each simulation step.
void lesson_update(World& world, Lesson& self, const Aircraft& player);

// nobody has to do anymore what it said
void lesson_end(World& world, Lesson& self);

// the next ring, or the runway
glm::vec3 lesson_target(const Lesson& self);

// 1 is the first one of this lesson
int lesson_step_number(const Lesson& self);

// "FIRST FLIGHT  STEP 3/8"
mu::Str lesson_status_text(const World& world, const Lesson& self);

void lesson_draw(World& world, const Lesson& self, const HudPen& pen);
