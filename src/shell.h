#pragma once

#include <memory>
#include <optional>

#include <mu/utils.h>

#include "flight_setup.h"
#include "input.h"
#include "menu.h"
#include "settings.h"
#include "shell_hooks.h"
#include "shell_ui.h"

struct ImTextureData;

// The menus around a flight: main menu, creating flights, options, pause, result. They have no rules of any game.
//
// A screen is a function that draws itself by the widgets of shell_ui.h in each frame, see SCREENS in shell.cpp. What it wants to
// load, or to end, it puts to Shell::request, and shell_update() does that between two frames.

// control.cpp and the tests call them by the names in SCREENS
enum class ShellScreen {
	NONE, // the flight
	MAIN, LESSONS, MODES, NEW_FLIGHT, AIR_COMBAT, ENDURANCE, INTERCEPT, CLOSE_AIR_SUPPORT, GROUND_TO_AIR, AIR_RACE, LANDING, BRIEFING, OPEN, SAVE, MAP, OPTIONS, CONTROLS, NETWORK,
	PAUSE, SUPPLY, PLAYERS, RESULT, // in a flight
	COUNT
};

enum class ShellRequest { NONE, FLY, LESSON, RETRY, OPEN, REPLAY, HOST, JOIN, RESUME, END_FLIGHT, MAIN_MENU, QUIT };

// the next key, button or axis that moves gets a function
struct ShellCapture {
	const ButtonFunction* button;
	const AxisFunction* axis;
	bool primary_joystick; // the one that moves flies
	float axes_before[INPUT_JOYSTICKS][16];
};

// the screen MAP
struct ShellMap {
	ShellScreen opened_from, came_from; // Shell::came_from of that screen
	glm::vec2 center;     // of what one sees, world x and z
	glm::vec2 user;       // where he was in the last frame of a flight, center goes with him
	float scale;          // metres for each point of the window, 0 -> to be chosen
	glm::vec2 seen;       // metres
	glm::vec2 corner;     // left and upper one, points of the window

	// The picture of the land takes longer than a frame: first it's coarse, and it keeps what it has when the map moves.
	struct Land {
		glm::ivec2 first; // its left upper pixel, how many of them east and south of the origin of the world
		float pixel;      // metres, 0 -> there is none yet
		int loads;        // Scenery::loads
		bool is_done;
	} land;
	mu::Vec<uint8_t> squares; // how fine each square of pixels is, see _land_update()
	std::shared_ptr<ImTextureData> picture; // null until it's needed
};

// the screen BRIEFING
struct ShellBriefing {
	MissionBriefing data;
	bool picture_is_loaded; // to `texture`, or it can't be
	glm::vec2 picture_part; // of `texture`, 0..1
	std::shared_ptr<ImTextureData> texture; // null until it's needed
};

struct Shell {
	bool enabled;         // The menus have the Escape key. Not in controlled games, until a script opens one.
	ShellScreen screen, came_from;
	bool in_flight;       // of the user, else what flies is only there to look at
	ShellRequest request;
	mu::Str error;        // what went wrong, until something else is done
	ShellUi ui;
	int tab;              // of the screen

	FlightSetup setup;
	bool setup_is_flown;  // `setup` is this flight, else it's a file or a game mode without one
	mu::Str opened_path;  // of OPEN, empty if the flight doesn't come from a file
	double begin_time;    // World::sim.time
	double result_seen;   // World::sim.time when somebody judged the flight, 0 before that
	bool result_was_shown;
	bool demo_is_there;
	int demo_wingmen;
	bool was_paused;      // before the menu

	mu::Str category;     // of aircraft to choose from, empty -> all
	mu::Map<mu::Str, mu::Str> categories; // aircraft -> CATEGORY, empty until they are needed
	mu::Str starts_of;    // scenery that `starts` are of
	mu::Vec<mu::Str> starts;
	mu::Vec<mu::Str> vehicles, drivable; // that shoot, and that drive. Empty until they are needed
	FlightLoadout supply;
	ShellMap map;
	ShellBriefing briefing;

	mu::Str file_name;    // to save or to open
	mu::Vec<mu::Str> files, records; // records: the best that the user did in each of them, or empty
	NetworkForm network;
	bool is_joining;      // until hook_network_state() has an answer

	ControlAssignment assignment; // that the user is changing
	ShellCapture capture;

	std::optional<Settings> settings_before; // before the quick configuration, which only lasts for one flight
	bool quick_menu_is_open;
};

inline bool shell_is_open(const Shell& self) { return self.screen != ShellScreen::NONE; }

// The game begins with the main menu, or in the flight that the command line asked for.
void shell_begin(World& world, bool in_flight = false);

void shell_open(World& world, ShellScreen screen);
void shell_back(World& world); // Escape
void shell_leave_picture(World& world); // Escape without a menu: pause a flight, or end a replay

// ENDURANCE for "endurance", COUNT if there is none
ShellScreen shell_screen_find(mu::StrView name);
const char* shell_screen_name(ShellScreen screen);

// what the user gave to the page, it's in the directory of his flights now
void shell_file_arrived(World& world, mu::StrView file_name);

// Do what the last frame asked for, open what keys ask for, and move the camera of the main menu. After events_collect().
void shell_update(World& world);

// One frame of the menus without a picture, so that keys and scripts reach their widgets.
void shell_frame_without_picture(World& world);

void shell_before_imgui_frame(World& world); // sys::imgui_rendering_begin() calls it
void shell_draw(World& world);               // inside of an ImGui frame

// A key that gets another function, before even ImGui sees it. Returns if it was one.
bool shell_capture_event(World& world, const SDL_Event& event);

// Before the game sees an event. Returns if it was for a menu.
bool shell_handle_event(World& world, const SDL_Event& event);

// is it only something to look at, without a HUD?
bool shell_shows_demo(const World& world);

// does a screen cover all of the picture?
bool shell_hides_picture(const World& world);

// see PerspectiveProjection::center, so that the aircraft isn't behind a menu
glm::vec2 shell_picture_center(const World& world);

// Ctrl in a flight
Menu quick_menu(const World& world);
void quick_menu_choose(World& world, int digit);
void quick_settings_end(World& world); // back to the ones that the user has chosen in the options

///////////////////////////// for its own files /////////////////////////////

void shell_draw_flight_setup(World& world);
void shell_draw_start(World& world); // only the start position, and the way to the map
void shell_draw_start_choice(World& world);
void shell_draw_mode_setup(World& world);
void shell_draw_supply(World& world);
void shell_draw_map(World& world); // shell_map.cpp
void shell_draw_briefing(World& world); // shell_briefing.cpp
void shell_draw_options(World& world);
void shell_draw_controls(World& world);

// what the user reads for a function of ctlassign.cfg, null if it has no label
const char* control_function_label(mu::StrView name, bool is_axis);

// The nearest one that is for the user, null if none is within radius. If `chosen` is there, the next one at the same place. at: world x and z
const StartInfo* map_start_at(const mu::Vec<StartInfo>& starts, glm::vec2 at, float radius, mu::StrView chosen);

mu::Vec<mu::Str> shell_aircraft_names(const World& world);
mu::Vec<mu::Str> shell_scenery_names(const World& world);
