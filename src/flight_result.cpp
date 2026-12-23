#include "world.h"

// shortcut: all numbers of the score are made up, the manual has none
constexpr int SCORE_AIRCRAFT = 100, SCORE_GROUND = 50, SCORE_SUCCESS = 500;

int flight_score(const FlightResult& self) {
	return SCORE_AIRCRAFT * self.kills.aircraft + SCORE_GROUND * self.kills.ground_objs;
}

void flight_finish(World& world, FlightOutcome outcome, const mu::Str& reason) {
	auto& result = world.flight_result;
	const bool success = outcome == FlightOutcome::SUCCESS;
	result.outcome = outcome;
	result.reason = reason;
	result.score += success ? SCORE_SUCCESS : 0;

	constexpr double SECONDS = 20;
	const auto headline = success ? "WELL DONE" : "MISSION FAILED";
	net_message_show(world, reason.empty() ? mu::Str(headline) : mu::str_format("{}: {}", headline, reason), SECONDS);
	net_message_show(world, mu::str_tmpf("SCORE {}   AIRCRAFT {}   GROUND {}   TIME {}", result.score, result.kills.aircraft, result.kills.ground_objs,
		race_time_text(result.time)), SECONDS);
	mu::log_info("the flight ends: {} {}", flight_outcome_name(outcome), reason);
}
