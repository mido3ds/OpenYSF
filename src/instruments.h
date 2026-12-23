#pragma once

#include <optional>

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "menu.h"
#include "nav.h"

struct World;
struct Aircraft;

///////////////////////////// what they measure /////////////////////////////

// Degrees. Heading is clockwise from +z towards +x, 0..360, pitch is nose up, bank is right wing down.
struct Attitude {
	float heading, pitch, bank;
};

Attitude attitude_from_orientation(const glm::quat& orientation);
glm::quat orientation_from_attitude(const Attitude& self);

// what the instruments of an aircraft show, in their units
struct FlightData {
	float airspeed;        // kt, indicated or true, see Settings::hud
	float mach;
	float altitude;        // ft above the sea
	float radio_altitude;  // ft above the ground or the deck under it
	float vertical_speed;  // ft/min
	float load;            // g
	float heading;         // degrees like Attitude, but from magnetic north
	float pitch, bank;     // degrees, see Attitude
	float turn_rate;       // degrees/s, to the right
	float slip;            // -1..1, the ball of the turn coordinator, +ve -> it's on the right
	float throttle, rpm;   // 0..1
	float fuel;            // 0..1, of what fits in
	glm::vec3 direction;   // unit vector, to where the aircraft flies: right, down and front of it. The front if it stands
};

FlightData flight_data(const World& world, const Aircraft& self);

// m/s that a pitot tube shows at true airspeed in m/s and altitude in metres above the sea
float indicated_airspeed(float airspeed, float altitude);
// m/s, at metres above the sea
float speed_of_sound(float altitude);

///////////////////////////// receivers, radar and warnings /////////////////////////////

// In the order that key L goes through them. The first three have a station.
enum class NavSource { NAV1, NAV2, ADF, HEADING_BUG, COUNT };

constexpr int NAV_MENU_ROWS = 6; // stations at once: 7 and 8 turn the OBS also while the menu is open, 9 is the next page

constexpr float RADAR_RANGES[] {0, 5, 10, 50}; // nautical miles, 0 is off. AircraftWeapons::radar_range is one of them in metres

// key 9 goes through them
// shortcut: nobody says which ones YSFLIGHT has, only that they can be changed
constexpr glm::vec3 HUD_COLORS[] {{0.2f, 1, 0.3f}, {1, 1, 1}, {1, 0.75f, 0.1f}, {0.3f, 0.95f, 1}, {0.05f, 0.05f, 0.05f}};

// a line of text that the player reads for some seconds
struct Message {
	mu::Str text;
	double until; // World::sim.time
	bool is_heard; // the sound for it was played
};

// Of the aircraft that the user flies. sys::instruments_update() changes it once in each simulation step.
struct Instruments {
	int stations[3] {-1, -1, -1};  // of NAV1, NAV2 and ADF: index in World::ground_objs, -1 if not tuned
	int obs[2] {};                 // of NAV1 and NAV2, degrees from magnetic north, 0..359
	int heading_bug;               // same
	NavSource current;             // which one 7 and 8 turn
	int turn_steps;                // simulation steps that 7 or 8 is held

	bool menu_is_open;             // stations of `current`, digits choose one, see Events::menu_digit
	int menu_page;

	int hud_color;                 // in HUD_COLORS
	bool velocity_vector = true;

	float strain;                  // of the pilot by g, 1 -> black-out, -1 -> red-out, he sees less the nearer it is
	bool stall, pull_up;           // warnings, for the HUD and whoever makes the sound of them

	mu::Vec<Message> messages;     // the oldest first
};

// Show it to the player, whatever he looks at. Anybody may call it, also between two simulation steps.
void message_show(World& world, mu::StrView text, double seconds = 8);

// World::ground_objs loses this one, the ones after it move by one
void instruments_ground_obj_removed(Instruments& self, int ground_obj);

// stations for the current one, "1 AOMORI VOR 12NM"
Menu nav_menu(const World& world);

// radians clockwise from true north
float heading_bug_course(const World& world);

// what the receiver of NAV1, NAV2 or ADF shows, empty if it isn't tuned to a station that is there
std::optional<NavStation> nav_station_tuned(const World& world, NavSource source);
NavReading nav_reading_tuned(const World& world, NavSource source);

// g that the pilot feels for dt seconds change Instruments::strain
float strain_advance(float strain, float load, float dt);

// the ground in front is too near to do nothing, the aircraft isn't about to land
bool ground_is_close_ahead(const World& world, const Aircraft& self);

///////////////////////////// weapons /////////////////////////////

enum class RadarMode { AIR, GROUND, BOMBING };

// What the HUD and the radar show of the weapons.
struct WeaponsShown {
	struct Item {
		const char* name;
		int count;
		bool selected;
	};
	mu::Vec<Item> items;
	RadarMode radar_mode;
	float bullet_speed; // m/s, 0 -> no gunsight, because the aircraft has none or another weapon is selected

	struct Target {
		glm::vec3 pos, velocity;
		mu::Str name;
	};
	std::optional<Target> target;
};

WeaponsShown weapons_shown(const World& world, const Aircraft& self);

// Where to aim at, in the world, to hit what flies on like that. Everything in m and m/s. Empty if bullets are too slow.
// shortcut: bullets fly straight and don't get slower, add their fall when they do fall
std::optional<glm::vec3> gun_lead(const glm::vec3& gun_pos, const glm::vec3& gun_velocity, float bullet_speed,
	const glm::vec3& target_pos, const glm::vec3& target_velocity);
