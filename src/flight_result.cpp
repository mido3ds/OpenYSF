#include "world.h"

#include <algorithm>

// shortcut: all numbers of the score are made up, the manual has none. landing.cpp has those of a landing, modes.cpp that of a place in a race
constexpr int SCORE_AIRCRAFT = 100, SCORE_GROUND = 50, SCORE_SUCCESS = 500, SCORE_UNDAMAGED = 100;
constexpr int SCORE_TIME = 200; // who is that fast, and nothing after `minutes`

// The score that each medal needs. It's found by the beginning of FlightResult::record, a flight without a line has only the points of kills and success.
// shortcut: guessed. Bronze is for who has won and done his part of it, silver for who has done more or came home too, gold for who did nearly all of it well
constexpr struct { mu::StrView record; float minutes; int bronze, silver, gold; } MEDALS[] {
	{"score air-combat ",        10, 600,  800, 1000},
	{"score endurance ",          0, 800, 1200, 1600}, // it lasts as long as he wanted
	{"score intercept ",         15, 800, 1200, 1600},
	{"score close-air-support ", 15, 700,  950, 1200}, // tanks are worth half of an aircraft
	{"score ground-to-air ",     15, 800, 1100, 1500}, // nobody has to land
	{"lap ",                      0, 600,  800, 1000}, // who is fast has the points of his place
	{"score landing-practice ",   0, 600,  700,  750}, // hard, firm, smooth
	{"score mission ",           20, 600,  800, 1000},
};

constexpr double SECONDS = 20; // that one can read it

static const auto* _medals_of(const FlightResult& self) {
	const auto it = std::find_if(std::begin(MEDALS), std::end(MEDALS), [&](const auto& row) { return self.record.starts_with(row.record); });
	return it == std::end(MEDALS) ? nullptr : it;
}

static int _kill_points(const FlightResult& self) {
	return self.is_lesson ? 0 : SCORE_AIRCRAFT * self.kills.aircraft + SCORE_GROUND * self.kills.ground_objs;
}

int flight_score(const FlightResult& self) {
	const auto& points = self.points;
	return _kill_points(self) + points.success + points.place + points.time + points.landing + points.undamaged;
}

mu::Str flight_points_text(const FlightResult& self) {
	const auto& points = self.points;
	const std::pair<const char*, int> PARTS[] {
		{"success", points.success}, {"kills", _kill_points(self)}, {"place", points.place}, {"time", points.time}, {"landing", points.landing}, {"undamaged", points.undamaged},
	};
	mu::Str text;
	for (const auto& [name, count] : PARTS) {
		if (count > 0) {
			text += mu::str_format("{}{} {}", text.empty() ? "" : ", ", count, name);
		}
	}
	return text;
}

const char* flight_medal_text(const FlightResult& self) {
	return self.medal == Medal::GOLD ? ", GOLD MEDAL" : self.medal == Medal::SILVER ? ", SILVER MEDAL" : self.medal == Medal::BRONZE ? ", BRONZE MEDAL" : "";
}

static void _score_tell(World& world) {
	auto& result = world.flight_result;
	result.score = flight_score(result);
	if (const auto* row = _medals_of(result); row && result.outcome == FlightOutcome::SUCCESS && result.score >= row->bronze) {
		result.medal = result.score >= row->gold ? Medal::GOLD : result.score >= row->silver ? Medal::SILVER : Medal::BRONZE;
		record_offer(world, record_of_medal(result.record), (int) result.medal);
	}
	const bool is_best = result.record.starts_with("score ") && result.score > 0 && record_offer(world, result.record, result.score);
	net_message_show(world, mu::str_tmpf("SCORE {}{}{}   AIRCRAFT {}   GROUND {}   TIME {}", result.score, flight_medal_text(result), is_best ? ", YOUR BEST" : "",
		result.kills.aircraft, result.kills.ground_objs, race_time_text(result.time)), SECONDS);
}

// He has won, and stands on a runway after a landing of his own.
static bool _comes_home(World& world) {
	auto& result = world.flight_result;
	const int player = world_find_aircraft(world, result.comes_home);
	if (player == -1 || world.landing.id != result.comes_home || world.landing.points < 0) {
		return false;
	}
	result.points.landing = world.landing.points;
	result.points.undamaged = world.aircrafts[player].damage.taken == 0 ? SCORE_UNDAMAGED : 0;
	result.comes_home = 0;
	return true;
}

void flight_finish(World& world, FlightOutcome outcome, const mu::Str& reason) {
	auto& result = world.flight_result;
	const bool success = outcome == FlightOutcome::SUCCESS;
	result.outcome = outcome;
	result.reason = reason;
	result.points.success = success && !result.is_lesson ? SCORE_SUCCESS : 0;
	if (const auto* row = _medals_of(result); row && success) {
		result.points.time = row->minutes > 0 ? SCORE_TIME * std::max(1 - result.time / (60 * row->minutes), 0.0) : 0;
		if (const int vehicle = vehicle_index(world); vehicle != -1) {
			result.points.undamaged = world.ground_objs[vehicle].damage.taken == 0 ? SCORE_UNDAMAGED : 0;
		} else if (world.camera.aircraft) {
			result.comes_home = world.camera.aircraft->id;
			_comes_home(world);
		}
	}

	const auto headline = success ? "WELL DONE" : "MISSION FAILED";
	net_message_show(world, reason.empty() ? mu::Str(headline) : mu::str_format("{}: {}", headline, reason), SECONDS);
	if (!result.is_lesson) {
		_score_tell(world);
	}
	mu::log_info("the flight ends: {} {}, {} points: {}", flight_outcome_name(outcome), reason, result.score, flight_points_text(result));
}

void flight_landed(World& world) {
	if (world.flight_result.outcome == FlightOutcome::SUCCESS && _comes_home(world)) {
		_score_tell(world);
	}
}
