#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "lesson.h"
#include "weapons.h"

struct World;
struct Aircraft;

// What the user chooses before a flight, the menus edit it. It has no rules of any game mode.

constexpr int FLIGHT_WINGMEN_MAX = 5, FLIGHT_ENEMIES_MAX = 5;

enum class FlightMode { FREE, COMBAT, ENDURANCE, INTERCEPT, CLOSE_AIR_SUPPORT, GROUND_TO_AIR, RACE, LESSON, LANDING, COUNT };

enum class FlightFormation { NONE, DIAMOND, DELTA, COUNT };

// what an aircraft takes with it
struct FlightLoadout {
	bool is_custom = false; // else what its .dat file says
	int fuel = 100; // percent of its tanks
	int counts[WEAPON_KINDS] {}; // of each, tanks of FUEL. Not of GUN and SMOKE
	int flares = 0; // in the aircraft
	bool has_smoke = false; // oil to draw in the sky
	int smoke_color = 0; // in SMOKE_COLORS
};

// the first one is what the aircraft has
struct SmokeColor { const char* name; glm::vec3 color; };
constexpr SmokeColor SMOKE_COLORS[] {
	{"Of the aircraft"}, {"White", {1, 1, 1}}, {"Red", {1, 0.1f, 0.1f}}, {"Orange", {1, 0.5f, 0.1f}}, {"Yellow", {1, 0.9f, 0.1f}},
	{"Green", {0.1f, 0.8f, 0.2f}}, {"Blue", {0.1f, 0.3f, 1}}, {"Purple", {0.6f, 0.1f, 0.9f}}, {"Black", {0.1f, 0.1f, 0.1f}},
};

struct FlightMember {
	mu::Str aircraft; // empty -> nobody
	mu::Str start;    // empty, or one that the scenery doesn't have -> near the player, enemies in front of him
	FlightLoadout loadout;
};

struct FlightConditions {
	float hour = 12;       // 0..24
	float wind_from = 0;   // degrees clockwise from north, where the wind comes from
	float wind_speed = 0;  // kt
	float visibility = 20000; // metres
	int clouds = 0;        // 0 none, 1 some, 2 many, 3 overcast
	float turbulence = 0;  // m/s
};

struct FlightSetup {
	FlightMode mode = FlightMode::FREE;
	LessonKind lesson = LessonKind::FIRST_FLIGHT; // of LESSON
	mu::Str scenery;
	FlightMember player;
	FlightMember wingmen[FLIGHT_WINGMEN_MAX], enemies[FLIGHT_ENEMIES_MAX];
	FlightFormation formation = FlightFormation::NONE;
	bool missiles = true; // air to air, for everybody
	FlightConditions conditions;

	// of the other modes, as the command line of the manual has them
	int num_wingmen = 1, num_enemies = 3; // enemies at once, or who races with the player
	int wingman_level = 3, enemy_level = 3; // 1 to 5
	int laps = 2;
	int runway = -1; // of LANDING, see ModeSettings
	bool stealth = true, escort = true, heavy_bombers = false, bombs = true;
	mu::Str vehicle; // GroundObjTemplate::short_name, of GROUND_TO_AIR
	mu::Str drives;  // same, of FREE: what the user drives in place of the aircraft, empty -> he flies
};

// The settings of the user as a flight. Names that nobody has are replaced by the first ones.
FlightSetup flight_setup_default(const World& world);

// A lesson for a beginner, on a calm day.
FlightSetup flight_setup_lesson(const World& world, LessonKind lesson);

// what is loaded in an aircraft now
FlightLoadout flight_loadout_of(const Aircraft& self);

// Take off everything and load that. Returns what there was place for.
FlightLoadout flight_loadout_apply(Aircraft& self, const FlightLoadout& loadout);

// only its own tanks, percent: 0..100
void flight_fuel_apply(Aircraft& self, int percent);

// that many could be there, if all the others stay
int flight_loadout_max(Aircraft& self, const FlightLoadout& loadout, WeaponKind kind);

void flight_conditions_apply(World& world, const FlightConditions& conditions);
FlightConditions flight_conditions_of(const World& world);

// wingman 0 is the first one: metres to the right, down and in front of the leader
glm::vec3 flight_formation_place(FlightFormation formation, int index);

// Remove all aircraft, load the scenery again, and add the ones of FREE and COMBAT with their orders. The player sits in the
// cockpit when it returns, or in the vehicle, and World::mode judges a COMBAT. Returns what went wrong, or an empty string.
mu::Str flight_setup_begin(World& world, const FlightSetup& setup);

// Nobody is there anymore and nothing burns, and the scenery is as in the beginning. If a mission or a game mode has just been
// started it's the scenery of that, with all its aircraft.
void flight_clear(World& world, const mu::Str& scenery);

// The player sits in the cockpit and sees it as usual.
void flight_view_begin(World& world);

// Only aircraft that fly in circles, to look at behind a menu. The scenery stays.
void flight_demo_begin(World& world, const mu::Str& aircraft, int num_wingmen);
