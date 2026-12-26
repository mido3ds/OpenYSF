#pragma once

#include <glm/vec4.hpp>
#include <mu/utils.h>

#include "canvas.h"

struct Aircraft;
struct GroundObj;
struct World;

// Where an aircraft gets dirty. Only for the picture.
struct AircraftPaint {
	float panel;                // metres, about how big those of its surface are
	mu::Vec<glm::vec4> soot;    // see canvas::Paint
	glm::vec4 scar;             // same as canvas::Paint::holes: what the first hits leave
	mu::Arr<glm::vec4, 6> holes; // same, of each AircraftPart, in the order of its bits
};

// the model, the .dat, the weapons and the effects must be there already
void aircraft_load_paint(Aircraft& self);

// what it looks like now
canvas::Paint aircraft_paint(const World& world, const Aircraft& self);

// same for a vehicle or a ship
canvas::Paint ground_obj_paint(const World& world, const GroundObj& self);
