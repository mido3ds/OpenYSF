#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "airport.h"

struct Aircraft;
struct HudPen;
struct World;

// The first flight of somebody who has never flown: once around the runway and back to it. Rings show the way, and one message says
// what to do next and by which key. It only looks at what the aircraft does, so whoever knows better may do it in his own way.
enum class LessonStep {
	POWER,
	LIFT_OFF,
	CLIMB,
	BESIDE, // to the first ring, beside the runway and back
	BEFORE, // to the second one, before the runway
	FINAL,  // to the third one, where the way down begins
	LAND,
	STOP,
	COUNT
};

struct Lesson {
	LessonStep step;
	Runway runway;
	float altitude;     // m above the runway, of all rings
	glm::vec3 rings[3]; // of BESIDE, BEFORE and FINAL
	float pass_radius;  // m, how far beside a ring one may be, at any height
	mu::Str text;       // that the player reads now

	// what it asks for until that is done, and not again before it's far off, or two messages would take turns
	bool rolls, levels;
	int nose;           // 1 up, -1 down
	double nose_time;   // World::sim.time when it asked for that last
	int power;          // 1 more, -1 less
	float throttle;     // that power asks for
	float drag;         // N, the mean of some seconds
};

// Plan the way around the runway that the aircraft stands on. False if that isn't one, or too short.
bool lesson_prepare(const World& world, Lesson& self, const Aircraft& player);

// Look how far the player is, and tell him what comes next. Once in each simulation step.
void lesson_update(World& world, Lesson& self, const Aircraft& player);

// nobody has to do anymore what it said
void lesson_end(World& world, Lesson& self);

// the next ring, or the runway
glm::vec3 lesson_target(const Lesson& self);

// "FIRST FLIGHT  STEP 3/8"
mu::Str lesson_status_text(const Lesson& self);

void lesson_draw(World& world, const Lesson& self, const HudPen& pen);
