#pragma once

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "instruments.h"

struct HudPen;

// what the radar sees
struct RadarContact {
	glm::vec2 pos;    // nautical miles to the right and to the front
	float heading;    // radians clockwise from the front, where it flies to
	bool is_aircraft; // or a ground object
	bool is_friend;   // of the same team
};

// range: nautical miles
mu::Vec<RadarContact> radar_contacts(const World& world, const Aircraft& self, float range);

// Where a bomb without drag, that falls now, hits the ground.
// shortcut: real ones are slower than that, ask the simulation of bombs when there is one
glm::vec3 bomb_impact(const World& world, const Aircraft& self);

// a square with these sides
void radar_draw(const HudPen& pen, const World& world, const Aircraft& self, RadarMode mode, glm::vec2 center, float half);
