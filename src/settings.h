#pragma once

#include <glm/vec3.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>
#include <mu/utils.h>

#include "math.h"

// How good pictures look and how fast they are drawn, see settings_set_graphics()
enum class GraphicsQuality { LOW, MEDIUM, HIGH };

// To add one that the user can change give it a line in SETTINGS of config.cpp too, and a row in shell_options.cpp
struct Settings {
	bool fullscreen = false;
	bool should_limit_fps = true;
	int fps_limit = 60;
	bool remember_window = true;    // where the window is and how big
	glm::ivec2 window_pos {-1, -1}, window_size {0, 0}; // when the game ended, size 0 if unknown
	bool window_maximized = true;
	float ui_scale = 1; // of the menus, they grow with the window too
	bool sound = true;
	float volume = 1;   // 0..1
	bool opening_demo = true; // something flies behind the main menu

	// what the program and the menus begin with. If the user doesn't have it the first one by name is taken.
	mu::Str default_scenery = "SMALL_MAP", default_start, default_aircraft = "YS-11";
	float default_hour = 12;
	float default_visibility = 20000; // metres
	bool custom_aspect_ratio = false;
	float current_angle_max = DEGREES_MAX;
	bool handle_collision = true; // without it nothing crashes

	// What the user wants, from the next flight on. The simulation asks World::is_realistic, which is what this one has.
	bool realistic_flight = true;

	// "Game" options of the manual, same defaults as the flight.cfg that comes with YSFLIGHT
	bool mid_air_collision = true;
	bool no_tail_strike = true;
	bool can_land_anywhere = true;

	bool traffic = true; // aircraft of the scenery, from the next one that is loaded on

	bool buffet_shake = true; // the view from the cockpit, before and in a stall
	bool vibration = true;    // of the game controller, joystick or phone

	// Aircraft break by too many g and too much speed. Off, because the manual only knows of black-outs.
	bool overstress = false;

	float brake_coeff = 0.5f; // friction of a braked wheel on a dry runway
	bool debug_ui = false; // draw the debug windows, force vectors and world axis. Shift and F11 change it

	struct {
		int samples = 4; // of each pixel for anti-aliasing, 0 turns it off
		float resolution = 1; // only in a browser: how much of the page's width and height the picture has. Menus are always sharp
		float hud_line_width = 2.0f; // pixels, more in pictures that are higher than 680

		bool wireframe = false; // only the edges of meshes, to look for mistakes

		bool lighting = true;
		bool shadows = true;
		bool clouds = true;
		int models = 0; // coarse ones of what is far away, or 1 -> never, 2 -> always. See coarse_model_size()
		float smoke_secs = 30; // SMOKETIME, how long the smoke stays that pilots draw in the sky
		int smoke_steps = 4;   // SMOKESTEP, less makes smooth curves of it, but the budget of trails is gone sooner
		int detail = 1; // GraphicsQuality of all that is made by code, like shadows
		glm::vec3 light_dir {0.0f, -0.866025f, -0.5f}; // to the sun at noon, the default of LIGHTSRCD in config/flight.cfg

		bool fog_enabled = true; // see Environment::visibility
	} rendering;

	struct {
		bool enabled = true;
		bool geoms_demo = false;

		// options of the manual, same defaults as the flight.cfg that comes with YSFLIGHT
		bool always = false;            // also when the camera is outside of the aircraft
		bool simple = false;            // fewer and bigger letters
		bool panel = true;              // instrument panels for the aircraft that have one, otherwise they get a HUD too
		bool indicated_airspeed = true; // and not the true one
		bool blackout = true;           // by too many g
		bool gunsight = true;           // that shows where to aim at
		float radar_altitude_min = 304.8f; // metres above the ground, radars don't see far away aircraft below it
	} hud;

	struct {
		bool enabled = true;
		glm::vec2 position {-0.9f, -0.8f};
		float scale = 0.48f;
	} world_axis;
};

// anti-aliasing, shadows, clouds and fog together
void settings_set_graphics(Settings& self, GraphicsQuality quality);

// what a phone begins with. pixels: of its screen, however it is held
void settings_for_phone(Settings& self, glm::ivec2 pixels);

// Aircraft/physics constants
constexpr float PROPOLLER_MAX_ANGLE_SPEED = 10 * RADIANS_MAX;
constexpr float AFTERBURNER_THROTTLE_THRESHOLD = 0.80f;

constexpr float THROTTLE_SPEED = 1.0f;

constexpr float TRIM_SPEED = 0.2f; // of its whole travel to one side in a second
constexpr float TRIM_MAX = 0.8f;   // that the game sets by itself, so that the stick can still pull where it's too slow to fly

constexpr float ENGINE_PROPELLERS_RESISTENCE = 5.0f; // seconds that any engine takes from idle to full power, see _engine_step() for a realistic flight

constexpr float CTRL_SURFACE_SPEED = 1.9f; // stick and pedals by keys, of their whole travel in a second
constexpr float STICK_SENSITIVITY_STEP = 0.25f; // of the whole travel by a key press
constexpr float TURRET_KEY_SPEED = 1.0f; // radians/s
constexpr float TURRET_MOUSE_SENSITIVITY = 0.003f; // pixels -> radians
constexpr float ADVERSE_YAW_COEFF  = 0.2f; // sideslip by a full aileron, of MXIPTSSA

// ground handling
constexpr float MAX_WHEEL_STEER_ANGLE = 0.5f;   // ~30° max nose-wheel deflection

// lights
constexpr float LIGHT_RADIUS = 0.2f; // metres
constexpr float LIGHT_MIN_PIXELS = 3.0f; // width of a light that is far away
// Opacity that is left of one that would be smaller than that. By day the sun outshines them, otherwise they cover the
// whole runway from far away.
constexpr float LIGHT_MIN_STRENGTH_NIGHT = 0.7f, LIGHT_MIN_STRENGTH_DAY = 0.0f;

// models smaller than this part of the height of the picture are drawn by their coarse one
constexpr float COARSE_MODEL_SIZE = 0.05f;
inline float coarse_model_size(const Settings& self) {
	return self.rendering.models == 0 ? COARSE_MODEL_SIZE : self.rendering.models == 1 ? 0 : INFINITY;
}
// their round parts get more triangles above this one, below it nobody sees corners
constexpr float ROUND_MODEL_SIZE = 0.1f;
// and not at all below this one, which is about half a pixel
constexpr float TINY_MODEL_SIZE = 0.0007f;

constexpr float BURNT_BRIGHTNESS = 0.2f; // of the colors of wrecks

// Of the whole travel of the stick to one side, for each pixel that the mouse moves. The manual says that the place of the
// cursor is the place of the stick, and from the middle of a window to its edge there are about that many pixels.
constexpr float MOUSE_SENSITIVITY = 1 / 300.0f;
