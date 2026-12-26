#pragma once

#include <mu/utils.h>

#include "damage.h"

struct World;

enum class FlightOutcome {
	NONE,    // it goes on, or nobody judges it
	SUCCESS,
	FAILURE,
};

inline mu::StrView flight_outcome_name(FlightOutcome outcome) {
	return outcome == FlightOutcome::SUCCESS ? "success" : outcome == FlightOutcome::FAILURE ? "failure" : "none";
}

enum class Medal { NONE, BRONZE, SILVER, GOLD }; // in the order of what they are worth, records.cfg has them as these numbers

inline const char* medal_name(Medal medal) {
	return medal == Medal::GOLD ? "gold" : medal == Medal::SILVER ? "silver" : medal == Medal::BRONZE ? "bronze" : "none";
}

// How the flight of the player goes, or how it ended. Whoever has rules (missions, game modes) writes it, and whoever
// shows it only reads this one.
struct FlightResult {
	FlightOutcome outcome;
	mu::Str reason; // of the outcome, for the player
	int score;      // see flight_score()
	struct {
		int aircraft, ground_objs;
	} kills;        // of the player
	double time;    // simulated seconds until the outcome, or until now
	bool is_lesson; // there is no score for one
	mu::Str record; // what the best of all these flights is kept as, see records.h. Empty if there is nothing to compare
	struct {
		int success, place, time, landing, undamaged;
	} points;       // beside those of the kills, only for who has won. The last two when he comes home, also after the outcome
	Medal medal;    // of the score, NONE for who hasn't won
	ObjectId comes_home; // Aircraft::id of who has won and can still get the points for that, 0 -> nobody
};

// all the points together
int flight_score(const FlightResult& self);

// "500 success, 300 kills, 120 time", empty if there are none
mu::Str flight_points_text(const FlightResult& self);

// ", SILVER MEDAL", empty if there is none
const char* flight_medal_text(const FlightResult& self);

// It's judged: write World::flight_result, and tell everybody who plays. The kills, the place in a race and the time are there already.
void flight_finish(World& world, FlightOutcome outcome, const mu::Str& reason);

// The landing of the player is judged, World::landing has it.
void flight_landed(World& world);
