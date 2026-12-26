#pragma once

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "model.h"

struct Aircraft;
struct AircraftControls;

// What moves a part. A yoke turns on top of its column, a wheel sits on a shaft that slides in and out of the board
enum class CockpitControl { NONE, STICK, COLUMN, YOKE, WHEEL, THROTTLE, COLLECTIVE, LEFT_PEDAL, RIGHT_PEDAL };

struct CockpitPart {
	Mesh mesh; // around the pivot, or the hub of a yoke
	CockpitControl control;
	glm::vec3 pivot; // in the aircraft
	glm::vec3 hub;   // of a yoke, from the pivot of its column
};

// What the cockpit model of an aircraft lacks: most have bare walls and a floor, and nothing else. Made by code for the picture only, nothing in
// the simulation knows of it.
struct Cockpit {
	bool is_made;
	mu::Vec<CockpitPart> parts;
};

// The first picture from inside makes it, because most aircraft are never seen from there.
void cockpit_make(Aircraft& self);
void cockpit_free(Cockpit& self);

// where a part is now, from its own coordinates to the ones of the aircraft
glm::mat4 cockpit_part_place(const CockpitPart& part, const AircraftControls& controls);
