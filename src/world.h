#pragma once

#include <SDL3/SDL.h>

#include <cstdint>

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "assets_dir.h"
#include "memory.h"
#include "settings.h"
#include "camera.h"
#include "sysmon.h"
#include "input.h"
#include "canvas.h"
#include "scenery.h"
#include "ground_obj.h"
#include "aircraft.h"
#include "effects.h"
#include "flight_result.h"
#include "records.h"
#include "landing.h"
#include "instruments.h"
#include "mission.h"
#include "replay.h"
#include "pilot_menu.h"
#include "shell.h"
#include "airport.h"
#include "pilot.h"
#include "audio.h"
#include "vehicle.h"
#include "modes.h"
#include "network.h"
#include "vibration.h"

// prints to stderr only, stdout belongs to the replies of control_loop()
struct ImGuiWindowLogger : public mu::ILogger {
	mu::memory::Arena _arena;
	mu::Vec<mu::Str> logs;

	bool auto_scrolling = true;
	bool wrapped = false;
	float last_scrolled_line = 0;

	virtual void log_debug(mu::StrView str) override   { _add("[debug]", str); }
	virtual void log_info(mu::StrView str) override    { _add("[info]", str); }
	virtual void log_warning(mu::StrView str) override { _add("[warning]", str); }
	virtual void log_error(mu::StrView str) override   { _add("[error]", str); }

	void clear() {
		logs.clear();
		arena_reset(_arena);
		last_scrolled_line = 0;
	}

	void _add(const char* level, mu::StrView str) {
		constexpr size_t LINES_MAX = 10000; // a server may run for weeks
		if (logs.size() >= LINES_MAX) {
			clear();
		}
		logs.push_back(mu::str_format(&_arena, "{} {}\n", level, str));
		fmt::print(stderr, "{}", logs.back());
	}
};

// What the user wants now. Input and scripts write it, the simulation and the camera read it.
struct Events {
	// happened once: stay set until the next simulation step handles them
	bool afterburner_toggle;
	bool brake; // on or off, for wheels and air
	bool landing_gear_toggle;
	bool flap_toggle, flap_step_up, flap_step_down;
	bool bomb_bay_toggle;
	bool reverser_toggle;
	bool nozzle_to_cruise, nozzle_to_vertical;
	bool elevator_center, aileron_center, rudder_center;
	bool trim_by_stick;
	int mouse_dx, mouse_dy;
	bool flap_to_up, flap_to_down;
	bool throttle_to_idle, throttle_to_max, throttle_half_step_up, throttle_half_step_down;
	bool spoiler_toggle, spoiler_extend, spoiler_retract;
	bool wheel_brake_toggle, wheel_brake_on, wheel_brake_off;
	bool variable_wing_extend, variable_wing_retract;
	bool doors_toggle, left_door_toggle, right_door_toggle, rear_door_toggle;
	bool lights_toggle, nav_lights_toggle, beacon_toggle, strobe_toggle, landing_lights_toggle;
	bool sensitivity_up, sensitivity_down, sensitivity_cycle;
	bool smoke_selector_cycle;
	bool turret_center;
	bool nav_menu, adf_menu, nav_switch; // stations of NAV1, NAV2, ADF and heading bug in turn, or of ADF. NAV1 or NAV2 is current
	bool hud_color_cycle, velocity_vector_toggle;
	int turret_mouse_dx, turret_mouse_dy;
	bool supply;  // fuel and weapons for the player
	bool respawn; // the player, if it's destroyed
	bool autopilot_menu, radio_menu;
	bool quick_menu; // shell_update() handles this one and `supply`, also in a pause
	std::optional<int> menu_digit; // 0..9, for the menu that is open, see menu_takes_digit(). Then the key does nothing else
	bool select_weapon, fire_aam, fire_agm, fire_rocket, drop_bomb, dispense_flare;
	bool radar_range_cycle, radar_range_up, radar_range_down;
	bool chat; // write to the other players, events_collect() handles it too
	bool pause_toggle; // the only one that events_collect() handles itself, because nothing else runs in a pause

	// a lever of the joystick has moved to there: stay set until the next simulation step handles them, 0..1
	std::optional<float> throttle_lever, flap_lever, gear_lever, nozzle_lever, variable_wing_lever;
	std::optional<float> spoiler_brake_lever, spoiler_lever, brake_lever;
	std::optional<float> trim_lever; // -1..1

	// happened once: stay set until the camera handles them
	bool cockpit_cycle; // cockpit, then the external cameras of the aircraft
	bool outside_cycle; // chase, with Shift fixed point, variable point
	bool outside_angle_toggle; // orbit, or the same from a fixed angle
	bool outside_relative;     // orbit
	bool computer_cycle;       // from another aircraft to the player
	bool tower_cycle, ils_cycle;
	bool view_target_cycle;    // the aircraft that is seen
	bool observer_view;
	bool weapon_view;
	bool sub_window_menu;      // open or close it
	bool zoom_in, zoom_out;
	int observer_mouse_dx, observer_mouse_dy;

	// aircraft control, as long as it's pressed
	bool stick_right;
	bool stick_left;
	bool stick_front;
	bool stick_back;
	bool rudder_right;
	bool rudder_left;
	bool throttle_increase;
	bool throttle_decrease;
	bool trim_up;
	bool trim_down;
	bool turret_left, turret_right, turret_up, turret_down;
	bool fire_weapon, fire_gun, smoke;
	bool obs_left, obs_right; // of the current NAV, or the heading bug

	// where the joystick is now, -1..1, empty if none has that function. +ve is to the right or back
	std::optional<float> aileron_axis, elevator_axis, rudder_axis, turret_heading_axis, turret_pitch_axis;

	bool cycle_backward; // Shift: views and aircraft to look at go to the previous one

	// where the pilot looks, more than one at once is between them, as long as it's pressed
	bool look_forward, look_back, look_left, look_right, look_up, look_down;
	std::optional<float> look_x_axis, look_x_180_axis, look_y_axis; // -1..1, a turn by up to 90, 180 and 90 degrees

	// camera control, as long as it's pressed
	bool camera_tracking_up;
	bool camera_tracking_down;
	bool camera_tracking_right;
	bool camera_tracking_left;
	bool camera_flying_up;
	bool camera_flying_down;
	bool camera_flying_right;
	bool camera_flying_left;
	bool camera_flying_rotate_enabled;
	bool observer_forward, observer_back; // trigger, and what chooses weapons otherwise

	glm::ivec2 mouse_pos;

	bool keys_down[SDL_SCANCODE_COUNT]; // what the keyboard looks like now
};

// A second picture in the corner of the first one, from a camera of its own that has the same player.
struct SubWindow {
	bool is_open;
	bool menu_is_open; // sub_window_menu()
	Camera camera;
	Events events;     // of its camera only
};

// it needs a player
bool sub_window_is_shown(const World& world);

Menu sub_window_menu();

// Does what Events::menu_digit says if the menu is open. events_collect() calls it, because it works in a pause too.
void sub_window_menu_choose(World& world);

// of what had `index` in a list that lost its element `removed`, -1 if it was that one
inline int index_after_removal(int index, int removed) {
	return index == removed ? -1 : index > removed ? index - 1 : index;
}

struct Signal {
	uint16_t _num_listeners, _num_handles;
};

inline void signal_listen(Signal& self) {
	self._num_listeners++;
}

inline bool signal_handle(Signal& self) {
	mu_assert_msg(self._num_listeners > 0, "signal has no registered listeners");

	if (self._num_handles > 0) {
		self._num_handles--;
		return true;
	}
	return false;
}

inline void signal_fire(Signal& self) {
	mu_assert_msg(self._num_listeners > 0, "signal has no registered listeners");

	self._num_handles = self._num_listeners;
}

// same as Events but don't get reset each frame (to be able to handle at any frame)
struct Signals {
	Signal quit;
	Signal wnd_configs_changed;
	Signal scenery_loaded;
};

struct LoopTimer {
	uint64_t _last_time_millis;

	// real seconds since previous frame, for camera and UI, the simulation has SIM_DT
	double delta_time;

	bool ready;
};

inline uint64_t time_now_millis() {
	return SDL_GetTicks();
}

inline void time_delay_millis(uint32_t millis) {
	SDL_Delay(millis);
}

// The simulation always moves by steps of that many seconds, so its result doesn't depend on the frame rate.
constexpr double SIM_DT = 1.0 / 60;

// two things that touch each other, always an aircraft and something else
struct Collision {
	int aircraft; // index in World::aircrafts
	int other;    // index in World::aircrafts or World::ground_objs
	bool other_is_aircraft;
	bool began;      // didn't touch at the start of the step. False for what was put into something else.
	glm::vec3 point; // where they touch
	float speed;     // m/s, of one seen from the other
};

// what a bullet hits
struct SegmentHit {
	float t;                 // 0 at the start of the segment, 1 at its end
	glm::vec3 point, normal; // normal points to where the segment comes from
	bool is_aircraft;
	int index;               // in World::aircrafts or World::ground_objs
};

// Time of day and weather, see wind_at() and canvas_atmosphere()
struct Environment {
	float hour = 12; // 0..24, the sun rises at 6 and sets at 18
	float visibility = 20000; // metres, 5% of the color of a thing is left there. The default of config/flight.cfg
	mu::Vec<CloudLayer> clouds;
	float turbulence; // m/s, the wind changes by about that much from place to place, more in clouds. See wind_at() for the gusts that it makes by itself
};

// lamps are on
inline bool environment_is_night(const Environment& self) {
	return self.hour < 5.7f || self.hour > 18.3f;
}

struct World {
	// Hidden window that leaves the desktop, mouse, speakers and saved UI layout alone, and draws to an off-screen
	// framebuffer of headless_size pixels. Set them before game_init().
	bool headless;
	glm::ivec2 headless_size {1028, 680};

	bool controlled; // control_loop() runs, its commands are the only input

	// Aircraft fly as real ones, see docs/realism.md. It's Settings::realistic_flight of when the scenery was loaded, or what the
	// server has, and stays so in the whole flight. Only sys::scenery_update() and a client who is welcomed set it.
	bool is_realistic;

	SDL_Window* sdl_window;

	ImGuiWindowLogger imgui_window_logger;
	mu::Str imgui_ini_file_path;
	mu::Vec<mu::Str> text_overlay_list;

	LoopTimer loop_timer;

	struct {
		double time;            // simulated seconds so far
		bool paused;            // time stands still, see sim_advance()
		double _time_remaining; // given to sim_advance() but shorter than a step, so not simulated yet
		size_t _damage_events_seen; // that many at the start of damage_events are removed by the next sim_advance()
		size_t _weapon_events_seen; // same
	} sim;

	// name -> templates
	mu::Map<mu::Str, AircraftTemplate> aircraft_templates;
	mu::Map<mu::Str, SceneryTemplate> scenery_templates;
	mu::Map<mu::Str, GroundObjTemplate> ground_obj_templates;

	AudioDevice audio_device;
	mu::Map<mu::Str, AudioBuffer> audio_buffers; // "engine2" -> AudioBufer{...}

	mu::Vec<Aircraft> aircrafts;
	mu::Vec<GroundObj> ground_objs;
	Scenery scenery;
	Airports airports;
	PilotMenu pilot_menu;
	glm::vec3 wind; // m/s, where the free air goes to, high up and without gusts, see wind_at()
	Environment environment;
	Instruments instruments; // of the player
	MissionRun mission;
	ModeRun mode;
	Vehicle vehicle; // that the user drives in place of an aircraft
	Replay replay; // the recording of this flight, and how it is shown again
	FlightResult flight_result;
	Records records; // of all flights
	Landing landing; // of the player

	mu::Vec<Collision> collisions; // of the last simulation step
	Effects effects;
	Network network; // multiplayer
	mu::Vec<DamageEvent> damage_events; // since the last but one sim_advance(), read them after each sim_advance()

	mu::Vec<Projectile> projectiles;
	mu::Vec<WeaponEvent> weapon_events; // same as damage_events
	mu::Map<mu::Str, Model> weapon_models; // .srf file -> model, only rendering uses and fills it

	Camera camera;
	SubWindow sub_window;
	PerspectiveProjection projection;
	CachedMatrices mats;

	Signals signals;
	Input input;
	Vibration vibration; // of what the user holds
	Events events;
	Shell shell;
	Settings settings;

	Canvas canvas;

	// if not empty, render_frame() saves the frame to this .png and clears the path, it stays set if that failed
	mu::Str screenshot_path;

	SysMon sysmon;
};

#define TEXT_OVERLAY(...) world.text_overlay_list.push_back(mu::str_tmpf(__VA_ARGS__))

// Open the window and load everything. The first simulation step is done, so the world can be rendered.
void game_init(World& world);
void game_free(World& world);

// Size of the picture in pixels. Not of the window, which has fewer on high DPI screens and isn't used when headless.
glm::ivec2 window_drawable_size(const World& world);

// size and place to the settings, for the next start
void window_remember(World& world);

// what Settings::fullscreen says
void window_fullscreen_update(World& world);
bool window_has_fullscreen(); // iPhones have none

// Load, place and remove all that is marked to be (should_be_loaded, should_be_removed), takes no simulated time.
// Every simulation step starts with it.
void sim_load(World& world);

// Advance the whole world by dt seconds without drawing or playing sounds.
// Runs whole steps of SIM_DT and keeps the rest of dt for the next call. Never touches the GPU except to load
// models, and that is skipped without a window, see gpu.h.
// World::events is the input of all the steps, and one-shot events are handled by the first step only.
// Only loads and removes, see sim_load(), as long as World::sim.paused.
void sim_advance(World& world, double dt);

// Move the camera and draw the world as it is now, it doesn't change the simulation.
// Frees what is in mu::memory::tmp().
void render_frame(World& world);

// Frames are drawn between two simulation steps, otherwise motion is uneven on screens that aren't at 60 Hz.
// How much of the last step is shown, 0..1. Always all of it when headless or controlled.
float sim_step_shown(const World& world);

// where to draw the aircraft now, cameras must follow this one and not Aircraft::translation
Pose aircraft_pose_shown(const World& world, const Aircraft& self);

// Add an aircraft and keep the camera on the same one as before.
Aircraft& aircraft_add(World& world, const AircraftTemplate& aircraft_template);

// Damage it, and make a wreck of it when that was too much. Anybody may call it during a simulation step, or between two.
// position: where it was hit, in the world
// attacker: who gets the kill, if anybody shot
void aircraft_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position, ObjectId attacker = 0);
void ground_obj_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position, ObjectId attacker = 0);

// Begin again with a new aircraft of the same kind, at the last start of this one. World::aircrafts stays in its order.
// It's loaded and stands there when this returns.
void aircraft_respawn(World& world, int index);

// Move a destroyed aircraft by one simulation step: it flies on until it hits something, and goes no further than that.
void aircraft_wreck_advance(World& world, int index);

// It ran into something, and falls straight down from where it is.
void aircraft_wreck_stop(Aircraft& self);

// The aircraft of the event came down in water, where nothing explodes or burns.
bool damage_is_in_water(const World& world, const DamageEvent& event);

// m/s, where the air goes to at a point of the world, with gusts. What flies must use it and not World::wind. In a realistic flight the wind
// itself makes some near the ground, Environment::turbulence comes on top of them. Aircraft ask wind_around().
glm::vec3 wind_at(const World& world, const glm::vec3& pos);
// the same without gusts, for what will be there for a while
glm::vec3 wind_steady_at(const World& world, const glm::vec3& pos);

// Metres above the ground from which on the wind is World::wind. It's weaker below, but only in a realistic flight.
constexpr float WIND_FREE_HEIGHT = 600;
// wind_steady_at() in two steps, for who asks often: looking for the ground is slow
float wind_height_at(const World& world, const glm::vec3& pos);
glm::vec3 wind_at_height(const World& world, float height);

// For an aircraft, whose air also follows the slopes. half: from pos to the middle of the right half of the wing, 0 if nobody asks for left and right
struct WindAround {
	glm::vec3 middle;
	glm::vec3 left, right; // how much more than that there is at each half
};
WindAround wind_around(const World& world, const glm::vec3& pos, const glm::vec3& half);

// How much of the view the clouds around a point hide, 0..1. Clouds go with the wind.
float cloud_density_at(const World& world, const glm::vec3& pos);

// The ground, or the deck of a ground object that is higher, under a point of the world. Decks are where YSFLIGHT lets
// aircraft stand on ships, bridges and islands. Up to 1 m above the point is still under it, because wheels sink in.
GroundSurface world_surface_at(const World& world, const glm::vec3& pos);

// The first aircraft or ground object, that isn't destroyed, on the way of something that was at `from` when the current
// simulation step began and is at `to` now. Both fast bullets and fast targets are seen.
// ignored_aircraft, ignored_ground_obj: index of the one that shot, or -1
bool world_segment_hit(const World& world, const glm::vec3& from, const glm::vec3& to, int ignored_aircraft, SegmentHit& hit,
	int ignored_ground_obj = -1);


// index of the aircraft that the user flies and the camera follows, -1 if none
int player_index(const World& world);

// Aircraft::id of it, or GroundObj::id of World::vehicle, 0 if the user has neither. Events say by it who shot and who was hit
inline ObjectId user_id(const World& world) {
	return world.camera.aircraft ? world.camera.aircraft->id : world.vehicle.id;
}

// Obey the commands that come from stdin and reply on stdout, until `quit` or the end of stdin.
// See control.cpp for the protocol.
void control_loop(World& world);
// before the first command
void control_begin(World& world);
// one command, returns its line of JSON
mu::Str control_run(World& world, mu::StrView line);

// Forward declarations for sys functions defined in separate .cpp files
namespace sys {
	void sdl_init(World& world);
	void sdl_free(World& world);

	void loop_timer_update(World& world);
	void input_init(World& world);
	void input_free(World& world);
	void events_collect(World& world);
	void input_prepare_render(World& world);

	void audio_init(World& world);
	void audio_free(World& world);
	void sounds_update(World& world); // once after each sim_advance() and after the camera has moved

	void imgui_init(World& world);
	void imgui_free(World& world);
	void imgui_rendering_begin(World& world);
	void imgui_rendering_end(World& world);
	void imgui_logs_window(World& world);
	void imgui_overlay_text(World& world);
	void imgui_debug_window(World& world);
	void hud_geoms_demo(World& world);

	void projection_init(World& world);
	void projection_update(World& world);
	void camera_update(World& world);
	void bomb_sight_prepare_render(World& world);
	void cached_matrices_recalc(World& world);

	void aircrafts_init(World& world);
	void aircrafts_free(World& world);
	void _aircrafts_apply_user_controls(World& world);
	void pilots_update(World& world);
	void gunners_update(World& world);
	void pilot_menu_update(World& world);
	void _aircrafts_update_systems(World& world);
	void _aircrafts_apply_physics(World& world);
	void _aircrafts_animate(World& world);
	void aircrafts_load(World& world);
	void aircrafts_park(World& world);
	void aircrafts_update(World& world);
	void aircrafts_prepare_render(World& world);

	void _weapons_apply_user_controls(World& world);
	void projectiles_update(World& world);
	void weapons_update(World& world);
	void weapons_prepare_render(World& world);
	void weapons_free(World& world);

	void mission_load(World& world);
	void mission_update(World& world);
	void mode_load(World& world);
	void mode_update(World& world);
	void replay_record(World& world);

	void vehicle_update(World& world);
	void instruments_update(World& world);
	void hud_prepare_render(World& world);

	void ground_objs_init(World& world);
	void ground_objs_free(World& world);
	void _ground_objs_animate(World& world);
	void _ground_objs_apply_physics(World& world);
	void ground_objs_load(World& world);
	void airports_load(World& world);
	void ground_objs_update(World& world);
	void ground_objs_prepare_render(World& world);
	void carriers_prepare_render(World& world);

	void scenery_init(World& world);
	void scenery_free(World& world);
	void scenery_update(World& world);
	void terrain_windows_move(World& world);
	void scenery_prepare_render(World& world);

	void collisions_begin_step(World& world);
	void models_handle_collision(World& world);
	void aircrafts_handle_crashes(World& world);
	void collisions_prepare_render(World& world);

	void effects_update(World& world);
	void effects_prepare_render(World& world);

	void canvas_init(World& world);
	void canvas_free(World& world);
	void canvas_rendering_begin(World& world, bool is_empty = false); // is_empty: only a menu is drawn, no view
	void canvas_rendering_end(World& world);
	void canvas_lists_clear(World& world); // forget what was added
	void canvas_sub_window_begin(World& world, glm::ivec2 size);
	void canvas_sub_window_end(World& world);
	void canvas_render_glow(World& world); // after both views, and before all that has to stay sharp
	void canvas_resolve(World& world);
	void canvas_render_ground(World& world);
	void canvas_render_gnd_pictures(World& world);
	void canvas_render_zlpoints(World& world);
	void canvas_render_scenery(World& world);
	void canvas_render_nature(World& world);
	void canvas_render_meshes(World& world);
	void canvas_render_cockpit(World& world);
	void canvas_render_in_water(World& world);
	void canvas_render_transparent(World& world);
	void canvas_render_axes(World& world);
	void canvas_render_text(World& world);
	void canvas_render_hud_text(World& world);
	void canvas_render_hud_geoms(World& world);
	void canvas_render_lines(World& world);
}
