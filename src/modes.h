#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "damage.h"
#include "lesson.h"
#include "race.h"

struct HudPen;
struct World;

// Flights with rules of their own, for missions of files see .yfs files. World::flight_result says how they go and end.
enum class ModeKind {
	FREE_FLIGHT,       // nobody else, ends with a landing
	AIR_COMBAT,        // shoot down all opponents
	ENDURANCE,         // who is shot down is replaced for 15 minutes, then shoot down the rest and land
	INTERCEPT,         // take off, waves of aircraft attack the base
	CLOSE_AIR_SUPPORT, // waves of tanks drive to the base
	GROUND_TO_AIR,     // as INTERCEPT, in a ground vehicle
	RACE,              // through the gates of a race scenery
	LESSON,            // step by step, see LessonKind
	LANDING,           // begins on final to a runway, ends when it's down
};

mu::StrView mode_name(ModeKind kind); // "free-flight"
bool mode_from_name(mu::StrView name, ModeKind& kind);

struct ModeSettings {
	ModeKind kind;
	LessonKind lesson; // of LESSON
	mu::Str scenery;  // empty -> the one that is there now
	mu::Str aircraft; // of the player and his wingmen, empty -> what he has now
	mu::Str start;    // name in the .stp file, empty -> the first one, or in the air for a fight
	mu::Str vehicle;  // GROUND_TO_AIR: a ground object that the user can control, empty -> one that shoots
	mu::Str opponent; // aircraft or tank, empty -> what fits to the player and to `attackers`

	int opponents = 1;      // 1 to 5: at once, in each wave, or that race with the player
	int wingmen = 0;        // 0 to 2
	int wingman_level = 3;  // 1 to 5, how well they aim, see and turn
	int opponent_level = 3; // the same
	bool missiles = true;   // else all have only guns
	struct {
		bool stealth;       // hard to see by radar
		bool heavy_bombers; // the first one of each wave
		bool bombs;         // from level flight, else they dive at their targets
		bool escort;        // two fighters come with each wave
	} attackers;
	int waves = 3;          // of INTERCEPT, CLOSE_AIR_SUPPORT and GROUND_TO_AIR
	int laps = 2;           // of RACE
	float minutes = 15;     // of ENDURANCE, and how long a base has to survive
	int runway = -1;        // of LANDING: index in Airports::runways, -1 -> the best one
	int seed;               // another one brings them from other sides
};

// Nobody else shall be in the way or shoot. The first flight has always had the traffic of its field
inline bool mode_is_practice(const ModeSettings& self) {
	return self.kind == ModeKind::LANDING || (self.kind == ModeKind::LESSON && self.lesson != LessonKind::FIRST_FLIGHT);
}

// The mode that the player flies, World::mode. For reading only.
struct ModeRun {
	ModeSettings settings;  // stays for another try
	bool is_running;        // until World::flight_result has an outcome, or something else loads a scenery
	bool should_be_placed;  // the next sim_load() brings everybody, after the scenery
	mu::Str error;          // why it ended there: nobody can play it on this scenery

	double start_time;      // World::sim.time
	ObjectId player;        // of his aircraft or ground vehicle
	int iff, enemy_iff;
	bool has_flown;         // the player, else he didn't land

	struct Opponent {
		ObjectId id;        // of an aircraft, or of a tank
		double gone_time;   // when it was destroyed, 0 before
		bool is_armed;      // had something to attack the ground with, and goes away without it
		bool only_escorts;  // stays with those who attack and goes away after them, nobody has to stop it. Where the player has no aircraft
	};
	mu::Vec<Opponent> opponents;
	int spawned;            // so far
	int wave;               // 1 is the first one
	double wave_time;       // when that began

	glm::vec3 base;             // middle of it, on the ground
	mu::Vec<ObjectId> facilities; // ground objects there
	int facilities_lost;

	Race race;
	Lesson lesson;

	// What there is to choose from, by the .dat files. Sorted by name.
	struct Craft { mu::Str name, category; bool has_propeller; float cruise_speed, radar_cross_section; };
	mu::Vec<Craft> crafts;
	mu::Str tank, vehicle;
};

// Begin it with the next sim_load(), which loads the scenery again. Returns why that isn't possible, or nothing.
mu::Str mode_start(World& world, const ModeSettings& settings);

// AIR_COMBAT of the player against these aircraft, which are all there already.
void mode_judge_combat(World& world, const mu::Vec<ObjectId>& opponents);

// The flight goes on, but nobody judges it.
void mode_end(World& world);

int mode_opponents_left(const World& world); // that the player has to stop
float mode_seconds_left(const World& world); // of those with a time limit

// One line of what the player has to know, empty without a mode.
mu::Str mode_status_text(const World& world);
void mode_draw(World& world, const HudPen& pen);
