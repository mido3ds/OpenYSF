#pragma once

#include <glad/glad.h>
#include <glm/vec3.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include "math.h"

struct Settings {
	bool fullscreen = false;
	bool should_limit_fps = true;
	int fps_limit = 60;
	bool custom_aspect_ratio = false;
	float current_angle_max = DEGREES_MAX;
	bool handle_collision = true; // without it nothing crashes

	// "Game" options of the manual, same defaults as the flight.cfg that comes with YSFLIGHT
	bool mid_air_collision = true;
	bool no_tail_strike = true;
	bool can_land_anywhere = true;

	// Aircraft break by too many g and too much speed. Off, because the manual only knows of black-outs.
	bool overstress = false;

	float brake_coeff = 0.5f; // friction of a braked wheel on a dry runway
	bool debug_ui = true; // draw the debug windows, force vectors and world axis

	struct {
		int samples = 4; // of each pixel for anti-aliasing, 0 turns it off
		GLfloat hud_line_width = 1.5f; // pixels

		GLenum primitives_type = GL_TRIANGLES;
		GLenum polygon_mode    = GL_FILL;

		bool lighting = true;
		bool shadows = true; // on the ground
		bool solid_clouds = true; // CLOUDTYPE SOLID of config/flight.cfg, else they are flat
		float smoke_secs = 30; // SMOKETIME, how long the smoke stays that pilots draw in the sky
		int smoke_steps = 4;   // SMOKESTEP, less makes smooth curves of it, but the budget of trails is gone sooner
		glm::vec3 ambient_color {0.4f, 0.4f, 0.4f};
		glm::vec3 light_dir {0.0f, -0.866025f, -0.5f}; // to the sun, the default of LIGHTSRCD in config/flight.cfg

		bool fog_enabled = true; // see Environment::visibility
	} rendering;

	struct {
		bool enabled = true;
		bool geoms_demo = false;

		struct {
			glm::vec2 position {0.50f, 0.90f};
			float radius = 0.05f;
			glm::vec4 color {1,1,1,0.8f};
		} heading;

		struct {
			glm::vec2 position {0.185f, 0.50f};
			float radius = 0.15f;
			glm::vec4 color {1,1,1,0.8f};
			glm::vec4 arc_color {0.2f,0.2f,0.25f,0.6f};
		} vsi;

		struct {
			glm::vec2 position {0.50f, 0.50f};
			float radius = 0.156f;
			glm::vec4 color {1,1,1,0.9f};
		} adi;

		struct {
			glm::vec2 position {0.690f, 0.566f};
			float height = 0.20f;
			glm::vec4 tick_color {1, 1, 1, 0.6f};
			glm::vec4 label_color {1, 1, 1, 0.7f};
			glm::vec4 indicator_color {1, 0.6f, 0, 0.9f};
			glm::vec2 indicator_offset {0.025f, 0.0f};
		} aoa;
	} hud;

	struct {
		bool enabled = true;
		glm::vec2 position {-0.9f, -0.8f};
		float scale = 0.48f;
	} world_axis;
};

// Aircraft/physics constants
constexpr float PROPOLLER_MAX_ANGLE_SPEED = 10 * RADIANS_MAX;
constexpr float AFTERBURNER_THROTTLE_THRESHOLD = 0.80f;

constexpr float THROTTLE_SPEED = 1.0f;

constexpr float TRIM_SPEED = 0.2f; // of its whole travel to one side in a second

constexpr float ENGINE_PROPELLERS_RESISTENCE = 5.0f; // seconds that an engine takes from idle to full power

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
// and not at all below this one, which is about half a pixel
constexpr float TINY_MODEL_SIZE = 0.0007f;

// ground objects smaller than that have no shadow
constexpr float SHADOW_MODEL_SIZE = 0.01f;

constexpr float BURNT_BRIGHTNESS = 0.2f; // of the colors of wrecks

// shadows fade with the altitude of the aircraft and are gone at this one, in metres
constexpr float SHADOW_ALTITUDE_MAX = 600.0f;

// Of the whole travel of the stick to one side, for each pixel that the mouse moves. The manual says that the place of the
// cursor is the place of the stick, and from the middle of a window to its edge there are about that many pixels.
constexpr float MOUSE_SENSITIVITY = 1 / 300.0f;
