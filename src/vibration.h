#pragma once

#include "damage.h"

struct World;

// What shakes the hands of the user: his own gun, hits that he takes, wheels that touch the ground, and the air before a stall.
struct Vibration {
	float strength;      // 0..1, what the devices are asked for now
	float kick, seconds; // how strong the last sudden one is, and how long it goes on
	ObjectId aircraft;   // seen in the last frame, 0 if none was
	bool on_ground;      // it was then
	float sink;          // m/s, of then, because the wheels have stopped it once they are on the ground
};

// nothing shakes, until the next sys::vibration_update()
void vibration_stop(World& world);

namespace sys {
	void vibration_update(World& world); // once after each sim_advance(), as sounds_update()
}
