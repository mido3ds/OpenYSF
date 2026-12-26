#pragma once

#include <mu/utils.h>

struct World;

enum class FlightOutcome {
	NONE,    // it goes on, or nobody judges it
	SUCCESS,
	FAILURE,
};

inline mu::StrView flight_outcome_name(FlightOutcome outcome) {
	return outcome == FlightOutcome::SUCCESS ? "success" : outcome == FlightOutcome::FAILURE ? "failure" : "none";
}

// How the flight of the player goes, or how it ended. Whoever has rules (missions, game modes) writes it, and whoever
// shows it only reads this one.
struct FlightResult {
	FlightOutcome outcome;
	mu::Str reason; // of the outcome, for the player
	int score;
	struct {
		int aircraft, ground_objs;
	} kills;        // of the player
	double time;    // simulated seconds until the outcome, or until now
	mu::Str record; // what the best of all these flights is kept as, see records.h. Empty if there is nothing to compare
};

// points for the kills
int flight_score(const FlightResult& self);

// It's judged: write World::flight_result, and tell everybody who plays. The kills, their score and the time are there already.
void flight_finish(World& world, FlightOutcome outcome, const mu::Str& reason);
