#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "damage.h"
#include "pilot.h"

struct HudPen;
struct World;

// Fly through all gates of a scenery, some times around. Gates are ground objects with RACECHKP, nothing touches them.
struct Race {
	// The files have no order for them, so it's a short way around that begins ahead of the start.
	struct Gate { glm::vec3 pos; float radius; }; // pos on the ground
	mu::Vec<Gate> gates;
	int laps;
	float altitude; // m above y=0, where computers are above all hills of the course

	// the clock of each begins at its first gate, wherever it took off
	struct Racer {
		ObjectId id;     // of the aircraft
		int passed;      // gates since the beginning, the first one again ends a lap
		double begin, lap_begin;    // World::sim.time
		float last_lap, best_lap;   // seconds, 0 -> none yet
		float time;      // seconds until now, or until the finish
		bool finished;
	};
	mu::Vec<Racer> racers; // the player is the first one
};

// Find the gates of the scenery. start and front: of the player. False if there are less than 2.
bool race_prepare(const World& world, Race& self, const glm::vec3& start, const glm::vec3& front);

// Look who passed a gate in this simulation step, and send the computers to their next one.
void race_update(World& world, Race& self);

// The order that brings a computer over its next gate.
PilotOrder race_order(const Race& self, const Race::Racer& racer, float speed);

const Race::Gate& race_next_gate(const Race& self, const Race::Racer& racer);

// 1 -> the first one, by the time and not by who arrives
int race_place(const Race& self, int racer);

// "1:23.4"
mu::Str race_time_text(float seconds);

// "LAP 1/2  GATE 3/22  1:23.4"
mu::Str race_status_text(const Race& self);

// To show the player where to fly: a ring in the world, and an arrow beside the HUD with the distance.
void way_ring_draw(World& world, const HudPen& pen, const glm::vec3& pos, float radius);
void way_arrow_draw(World& world, const HudPen& pen, const glm::vec3& pos, mu::StrView label);

// both for the next gate of the player
void race_draw(World& world, const Race& self, const HudPen& pen);
