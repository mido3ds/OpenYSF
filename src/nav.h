#pragma once

#include <optional>

#include <glm/vec3.hpp>

#include <mu/utils.h>

#include "dat.h"

struct World;

constexpr float NAUTICAL_MILE = 1852; // metres

// What a ground object sends to the receivers of aircraft, from its .dat file.
struct NavAid {
	float vor_range, ndb_range, ils_range; // metres, 0 if it doesn't send that
	bool has_dme;                          // the VOR also tells the distance
	glm::vec3 ils_pos, ils_angles;         // in the ground object: start of the beam, that aircraft come down on
};

NavAid nav_aid_from_dat(const DATMap& dat);

enum class NavKind { VOR, NDB, ILS };

// a ground object that can be received, as it is now
struct NavStation {
	NavKind kind;
	int ground_obj; // index in World::ground_objs
	mu::Str name;
	glm::vec3 pos;
	float range;    // metres
	bool has_dme;
	float course;   // ILS: radians clockwise from true north, where aircraft that land fly to
	float slope;    // ILS: radians, how steep they come down
};

// nothing if the ground object isn't there, sends nothing of that kind or is destroyed
std::optional<NavStation> nav_station(const World& world, int ground_obj, bool ndb);

// The nearest first. ndb: those for the ADF, otherwise those for NAV1 and NAV2
mu::Vec<NavStation> nav_stations(const World& world, const glm::vec3& pos, bool ndb);

// Angles that turn the needle to the end of its scale, in radians. ICAO annex 10: half an ILS localizer is about 2.5 degrees
// wide, half a glide slope is 0.24 times as high as the glide path is steep, and a VOR shows 10 degrees to each side.
constexpr float NAV_VOR_FULL_SCALE        = 10 * RADIANS_MAX / DEGREES_MAX;
constexpr float NAV_LOCALIZER_FULL_SCALE  = 2.5f * RADIANS_MAX / DEGREES_MAX;
constexpr float NAV_GLIDE_SLOPE_FULL_SCALE = 0.24f; // of the slope

// what a receiver shows of a station
struct NavReading {
	bool received;     // the rest is empty without it
	float bearing;     // radians clockwise from true north, to the station
	float course;      // radians clockwise from true north: OBS, or of the runway of an ILS
	bool to;           // who flies that course has the station in front
	float deviation;   // -1..1, the needle, +ve -> the course is on the right
	std::optional<float> glide_slope; // -1..1, +ve -> the glide slope is higher than the aircraft
	std::optional<float> distance;    // nautical miles by DME, on the straight line and not over the ground
};

// pos: of the aircraft. course: radians clockwise from true north, that the pilot has set by OBS, an ILS has its own
NavReading nav_reading(const NavStation& self, const glm::vec3& pos, float course);

// radians clockwise from true north, 0..RADIANS_MAX
float nav_bearing(const glm::vec3& from, const glm::vec3& to);

// 0..RADIANS_MAX
float angle_wrap(float radians);

// -RADIANS_MAX/2..RADIANS_MAX/2, from one direction to the other by the shorter way
float angle_between(float from, float to);
