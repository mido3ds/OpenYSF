#pragma once

#include <mu/utils.h>

#include "damage.h"

struct World;

// How the player comes down when he flies himself. He is told a moment later, and his softest one is a record.
struct Landing {
	ObjectId id;       // of his aircraft
	bool was_high;     // since it stood on the ground, what is lower is only a hop
	bool on_runway, on_deck; // where it touched first
	int touches;       // that count, 0 -> nothing to tell
	float sink;        // m/s, of the hardest one
	double touch_time, contact_time; // World::sim.time of the last touch, and when it was on the ground the last time
	mu::Str text;      // of the last landing, "smooth, 240 ft/min, 1 bounce"
	int points = -1;   // of the score for it, as long as he stays there. -1 -> he is in the air, or not on a runway
};

namespace sys {
	void landing_update(World& world); // after aircrafts_handle_crashes()
}
