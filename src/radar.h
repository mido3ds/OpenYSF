#pragma once

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "damage.h"
#include "instruments.h"

struct HudPen;

// what the radar sees
struct RadarContact {
	glm::vec2 pos;    // nautical miles to the right and to the front
	float heading;    // radians clockwise from the front, where it flies to
	bool is_aircraft; // or a ground object
	bool is_friend;   // of the same team
};

// if the radar of self shows it at all, with a range that is long enough
bool radar_sees(const World& world, const Aircraft& self, const Aircraft& other);

// Of what the player has to fight, 0 if there is nothing: aircraft that the radar sees, and the tanks of a game mode. No traffic.
ObjectId radar_nearest_enemy(const World& world, const Aircraft& self);

// range: nautical miles
mu::Vec<RadarContact> radar_contacts(const World& world, const Aircraft& self, float range);

// a square with these sides
void radar_draw(const HudPen& pen, const World& world, const Aircraft& self, RadarMode mode, glm::vec2 center, float half);
