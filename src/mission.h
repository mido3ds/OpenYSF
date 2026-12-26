#pragma once

#include <optional>

#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "canvas.h"
#include "damage.h"
#include "field.h"
#include "flight_result.h"
#include "pilot.h"

struct Environment;
struct World;

///////////////////////////// .yfs files /////////////////////////////

// What a .yfs file says. A created flight is the same: fill one, then mission_start() or mission_save() it.
// Positions and angles are those of the world, see transformation_matrix().

// AIRPCMND for the beginning, RELDCMND for when it's supplied
struct MissionLoadout {
	std::optional<float> fuel;      // INITFUEL, 0..1 of what it has place for
	std::optional<float> smoke_oil; // SMOKEOIL, kg
	bool unloads = false;           // UNLOADWP, all but the rounds of the gun, before the items
	struct Item {
		mu::Str name;  // see aircraft_load_weapon()
		int count = 0;
		bool replaces = false; // INITIAAM and such: that many in place of what it has of the kind. Else LOADWEPN adds them.
	};
	mu::Vec<Item> items;
};

enum class MissionIntentionKind { DOGFIGHT, FORMATION, GROUND_ATTACK, GO_TO, LAND, DEFEND };

// INTENTIO: what a computer pilot does. An aircraft may have some, one after the other.
struct MissionIntention {
	MissionIntentionKind kind;
	float altitude_min; // MINIALTI, m
	mu::Str target;     // tag of AIRTARGT or GNDTARGT: what to attack or where to land, empty -> it finds something

	// DOGFIGHT G5.0 B20.0 W180.0 S5000m R5000m F1
	struct {
		float load_max;           // G: g, 0 -> what the aircraft can
		float tail_radar;         // B: degrees behind it where it sees who comes
		float wait_secs;          // W: on the ground
		float hold_until, wait_until; // S and R: m, in the air or on the ground, until the target is as near as that
		int partner = -1;         // F: index of its wingman in Mission::aircrafts, always mutual
		float give_up_distance;   // GIVEUPDS, m, 0 -> never
	} dogfight;

	// FORMATIO, and what comes later. Places are as in PilotOrder::position.
	struct {
		int leader;               // index in Mission::aircrafts
		glm::vec3 place;
		mu::Vec<glm::vec3> transitions; // FOM_TRNS: then there, and there...
		struct Follower { int aircraft; glm::vec3 place; };
		mu::Vec<Follower> followers;    // FOM_AFTR: then these others go there
		bool smoke_with_leader;   // FOM_SYNC
	} formation;

	bool never_evades;            // NOEVASIV
	float bomb_altitude;          // BOMBRALT, m, 0 -> no level bombing

	mu::Vec<glm::vec3> points;    // GOTOPOSI
	float speed;                  // AIRSPEED, m/s, 0 -> as it likes

	int landing[2];               // LANDING_, always 1 1, unknown

	// DEFENDER: a team that keeps enemies away from its base, each member has the same block
	struct {
		mu::Vec<mu::Str> team;    // TEAMLABEL, tags
		mu::Str readiness;        // READINESS, always READINESS_24HOUR
		int in_the_air = 1;       // NMUSTBEINTHEAIR
		int engage = 1;           // NENGAGE, so many fight at once
		float fuel_min;           // RTBFUELTHR, 0..1, goes home then
		bool returns_without_sam, returns_without_aam, returns_without_agm, returns_without_gun; // RTBRUNOUT*
		float fight_secs;         // DFTIMELIMIT, then another one goes on, 0 -> no limit
		bool defends_base;        // DEFENDBASE
		float altitude;           // HOLDINGALT, m
		float engage_radius;      // ENGRADIUS, m
		float alarm_radius;       // ADIZRADIUS, m, all take off when an enemy is as near as that
	} defender;
};

struct MissionAircraft {
	mu::Str name;       // of the template
	bool is_player = false;
	int iff = 0;        // IDENTIFY
	mu::Str tag;        // IDANDTAG
	int tag_id = 0;     // the number there, unknown
	mu::Str start;      // STARTPOS, name in the .stp file of the scenery. What is below replaces parts of it.
	int start_iff = 0;  // the number there, -1 for NA, unknown
	std::optional<glm::vec3> position, attitude; // POSITION, ATTITUDE
	std::optional<float> speed;                  // INITSPED, m/s
	std::optional<bool> landing_gear_is_out;     // CTLLDGEA
	bool ignores_radio = false; // AIRFLAGS 1
	float landed = 0;   // LANDLWFL, 0 or -1, unknown
	mu::Str home;       // HOMEBASE CARRIER, tag of the ship
	MissionLoadout loadout, supply;
	mu::Vec<MissionIntention> intentions;
};

enum class MissionGoalKind {
	DESTROY_GROUND,  // DESTROYGND, all that have the tag
	DESTROY_PRIMARY, // DESTROYPRMGND, that many primary targets of enemies
	DESTROY_ALL_AIR, // DESTROYALLAIR, all enemies that the mission brings
	DEFEND_GROUND,   // DEFGND, none that has the tag may be destroyed
	DEFEND_PRIMARY,  // DEFPRMGND, that many primary targets of the player's team have to be left
	DEFEND_AIR,      // DEFAIR, as DEFEND_GROUND
	OTHER_LANDS,     // MUSTLAND, the aircraft with the tag
	LAND,            // LAND, the player comes to a stop anywhere where aircraft land, after all else is done
	LAND_REGION,     // LAND RGN, on the airport with the tag
	LAND_CARRIER,    // LAND CARRIER, on the ship with the tag
};

struct MissionGoal {
	MissionGoalKind kind;
	mu::Str tag;
	int count;
};

// EVTBLOCK: the weather changes
struct MissionEvent {
	double time;        // seconds since the mission began
	float over_secs;    // the second number, always 0, unknown
	std::optional<float> visibility;               // VISCHG, m
	std::optional<mu::Vec<CloudLayer>> clouds;     // CLDCHG
};

// BEGINATC: a controller tells the player how to get to an ILS
struct MissionApproach {
	mu::Str type, destination, ils; // TYPE, always ILS. DEST and GROUND, tags of the airport and of its ILS
};

struct Mission {
	mu::Str file_path; // empty if it doesn't come from a file
	int version = 20141101;
	mu::Str title;

	mu::Str scenery;   // FIELDNAM
	glm::vec3 scenery_position {}, scenery_attitude {}; // always 0, nobody moves the scenery
	bool has_scenery_ground_objs = true; // else ground_objs are all there are
	bool has_scenery_traffic = true;     // LOADAIR
	std::optional<int> scenery_iff;      // IFF: of all its ground objects

	bool ground_fire = true;             // GNDFIRE and DSABLGND, do guns on the ground shoot?
	bool can_continue = true;            // CANCONTI, may the player begin again after a crash? Else the mission is lost.
	// ALLOWGUN, ALLOWAAM, ALLOWAGM, ALLOWBOM, ALLOWRKT
	struct { bool gun = true, aam = true, agm = true, bomb = true, rocket = true; } allowed;

	bool night = false;                  // ENVIRONM
	std::optional<glm::vec3> wind;       // CONSTWIND, see World::wind
	std::optional<float> visibility;     // VISIBILIT, m
	mu::Vec<CloudLayer> clouds;          // CLOUDCFG, CLDLYR

	mu::Vec<MissionAircraft> aircrafts;
	mu::Vec<GroundObjSpawn> ground_objs; // with path_points of their own, or path_tag
	mu::Vec<MissionGoal> goals;
	mu::Vec<MissionEvent> events;        // in the order of their time
	mu::Vec<MissionApproach> approaches;

	struct Text { mu::Str language, text; }; // TEXT has no language
	mu::Vec<Text> texts;                 // the briefing, line by line
	mu::Vec<mu::Str> pictures;           // BASE64PNG, .png files in base64
};

// What is wrong logs a warning and is skipped. False if there is no such file, or if it's no flight.
bool mission_from_yfs_file(mu::StrView path, Mission& out);

// Same format, false if that isn't possible.
bool mission_save(const Mission& self, mu::StrView path);

// All flights that come with YSFLIGHT, sorted.
mu::Vec<mu::Str> mission_paths();

// The file itself, or the one of these with that name if there is no such file.
mu::Str mission_path_find(mu::StrView path);

// The briefing in English, or whatever there is.
mu::Vec<mu::Str> mission_briefing(const Mission& self);

///////////////////////////// fly them /////////////////////////////

enum class MissionGoalState { PENDING, DONE, FAILED };

// The mission that the player flies now, World::mission. For reading only, World::flight_result says how it ended.
struct MissionRun {
	Mission data;           // of the last mission after it ended, for another try
	bool is_running;        // from mission_start() until mission_end() or until something else loads a scenery
	bool should_be_placed;  // the next sim_load() brings the aircraft, after the scenery
	double start_time;      // World::sim.time when the flight began, without a mission too

	mu::Vec<MissionGoalState> goals; // of each of Mission::goals
	bool player_is_lost;             // and the mission with him, see mission_may_respawn()
	int next_event;                  // index in Mission::events
	int next_text;                   // of the briefing, line by line
	double text_time;                // World::sim.time of the next lines

	// of each of Mission::aircrafts
	struct Crew {
		ObjectId id;             // 0 if it couldn't be placed. A respawned one stays the same crew.
		glm::vec3 base;          // where it began
		bool has_flown;
		bool should_be_supplied; // it has what the .dat file says, not what the mission does
		int intention;           // index in MissionAircraft::intentions, their number -> it's done with all
		double intention_time;   // World::sim.time when that began
		bool has_begun;          // the pilot has an order for it
		int step;                // of its points, or of the transitions of its formation
		double step_time;
		std::optional<glm::vec3> place; // another one in the formation, FOM_AFTR
		PilotOrder order;        // the last one from the mission. When the pilot has another one, by radio or because the
		                         // fuel runs out, the mission leaves it alone from then on.
	};
	mu::Vec<Crew> crews;

	// of MissionApproach
	struct {
		double time;             // World::sim.time of the next look
		int heading, altitude;   // that it said last, degrees from magnetic north and feet
		bool is_cleared;         // the ILS brings it down from there
	} controller;
};

// Fly it from the beginning. Loads the scenery and brings all aircraft with the next sim_load(), in the order of
// Mission::aircrafts. False if its scenery or the aircraft of the player isn't there, then nothing changes.
bool mission_start(World& world, const Mission& mission);

// "You don't have its field 'HAWAII'", empty if mission_start() would begin it
mu::Str mission_why_not_flown(const World& world, const Mission& mission);

// What the player finds when it begins, for who asks before that: his aircraft at its start, with fuel and weapons, for a flight as
// realistic as the user wants the next one. It isn't in the world, so aircraft_unload() it. False if he has none.
bool mission_player_load(const World& world, const Mission& mission, Aircraft& out);
Environment mission_environment(const Mission& mission);

// Those of the file. A dogfight that says nothing about goals is won like the others, and a free flight that was saved has no title and
// still no end.
mu::Vec<MissionGoal> mission_goals(const World& world, const Mission& mission);

// The flight goes on, but nobody judges it, and the computer pilots go on with what they do now.
void mission_end(World& world);

// The flight as it is now, to save it: with all ground objects where they are, without what is destroyed and the goals that are
// done. An air combat is a mission with the goal to shoot down all enemies.
Mission mission_from_world(const World& world);

// Why nobody could fly what mission_from_world() makes, for the user to read. Empty if it can be saved.
mu::StrView mission_why_not_saved(const World& world);

// Fuel and weapons of RELDCMND for an aircraft that lands to get some. False if the mission doesn't say what.
bool mission_supply(World& world, int index);

// Take off what the mission doesn't allow, if there is one.
void mission_rules_apply(const World& world, Aircraft& aircraft);

// "DESTROY ENEMY_CARRIER"
mu::Str mission_goal_text(const MissionGoal& goal);

// May who lost his aircraft get another one? Without CANCONTI the mission is lost with it, unless it was over before.
bool mission_may_respawn(const World& world);

// aircraft_respawn() made a new one of it
void mission_aircraft_respawned(World& world, ObjectId from, ObjectId to);

// The fields of the scenery are loaded but nothing is placed yet: put in and leave out what the mission says.
void mission_change_scenery(World& world);
