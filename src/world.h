#pragma once

#include <SDL.h>

#include <cstdint>

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "assets_dir.h"
#include "memory.h"
#include "settings.h"
#include "camera.h"
#include "sysmon.h"
#include "canvas.h"
#include "scenery.h"
#include "ground_obj.h"
#include "aircraft.h"
#include "audio.h"

// prints to stderr only, stdout belongs to the replies of control_loop()
struct ImGuiWindowLogger : public mu::ILogger {
	mu::memory::Arena _arena;
	mu::Vec<mu::Str> logs;

	bool auto_scrolling = true;
	bool wrapped = false;
	float last_scrolled_line = 0;

	virtual void log_debug(mu::StrView str) override {
		logs.push_back(mu::str_format(&_arena, "> {}\n", str));
		fmt::print(stderr, "[debug] {}\n", str);
	}

	virtual void log_info(mu::StrView str) override {
		auto formatted = mu::str_format(&_arena, "[info] {}\n", str);
		fmt::print(stderr, "{}", formatted);
		logs.push_back(std::move(formatted));
	}

	virtual void log_warning(mu::StrView str) override {
		auto formatted = mu::str_format(&_arena, "[warning] {}\n", str);
		fmt::print(stderr, "{}", formatted);
		logs.push_back(std::move(formatted));
	}

	virtual void log_error(mu::StrView str) override {
		auto formatted = mu::str_format(&_arena, "[error] {}\n", str);
		fmt::print(stderr, "{}", formatted);
		logs.push_back(std::move(formatted));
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
	bool rudder_center;
	bool trim_by_stick;
	int mouse_dx, mouse_dy;

	// happened once: stay set until the camera handles them
	bool cockpit_cycle; // cockpit, then the external cameras of the aircraft
	bool outside_cycle; // orbit, then chase
	bool tower_cycle;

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

	glm::ivec2 mouse_pos;

	bool keys_down[SDL_NUM_SCANCODES]; // what the keyboard looks like now, all the levels above come from it
};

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
	return SDL_GetTicks64();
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

struct World {
	// Hidden window that leaves the desktop, mouse, speakers and saved UI layout alone, and draws to an off-screen
	// framebuffer of headless_size pixels. Set them before game_init().
	bool headless;
	glm::ivec2 headless_size {1028, 680};

	bool controlled; // control_loop() runs, its commands are the only input

	SDL_Window* sdl_window;
	SDL_GLContext sdl_gl_context;

	ImGuiWindowLogger imgui_window_logger;
	mu::Str imgui_ini_file_path;
	mu::Vec<mu::Str> text_overlay_list;

	LoopTimer loop_timer;

	struct {
		double time;            // simulated seconds so far
		double _time_remaining; // given to sim_advance() but shorter than a step, so not simulated yet
		size_t _damage_events_seen; // that many at the start of damage_events are removed by the next sim_advance()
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

	mu::Vec<Collision> collisions; // of the last simulation step
	mu::Vec<DamageEvent> damage_events; // since the last but one sim_advance(), read them after each sim_advance()

	Camera camera;
	PerspectiveProjection projection;
	CachedMatrices mats;

	Signals signals;
	Events events;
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

// Load, place and remove all that is marked to be (should_be_loaded, should_be_removed), takes no simulated time.
// Every simulation step starts with it.
void sim_load(World& world);

// Advance the whole world by dt seconds without drawing or playing sounds.
// Runs whole steps of SIM_DT and keeps the rest of dt for the next call. Never touches OpenGL except to load
// models, and that is skipped without a window, see gl_buf_new().
// World::events is the input of all the steps, and one-shot events are handled by the first step only.
void sim_advance(World& world, double dt);

// Move the camera and draw the world as it is now, it doesn't change the simulation.
// Frees what is in mu::memory::tmp().
void render_frame(World& world);

// Add an aircraft and keep the camera on the same one as before.
Aircraft& aircraft_add(World& world, const AircraftTemplate& aircraft_template);

// Damage it, and make a wreck of it when that was too much. Anybody may call it during a simulation step, or between two.
// position: where it was hit, in the world
void aircraft_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position);
void ground_obj_damage(World& world, int index, float damage, DamageCause cause, const glm::vec3& position);

// Begin again with a new aircraft of the same kind, at the last start of this one. World::aircrafts stays in its order.
void aircraft_respawn(World& world, int index);

// Move a destroyed aircraft by one simulation step: it falls, slides and stays there.
void aircraft_wreck_advance(World& world, int index);

// The ground, or the deck of a ground object that is higher, under a point of the world. Decks are where YSFLIGHT lets
// aircraft stand on ships, bridges and islands. Up to 1 m above the point is still under it, because wheels sink in.
GroundSurface world_surface_at(const World& world, const glm::vec3& pos);

// The first aircraft or ground object, that isn't destroyed, on the way of something that was at `from` when the current
// simulation step began and is at `to` now. Both fast bullets and fast targets are seen.
// ignored_aircraft: index of the one that shot, or -1
bool world_segment_hit(const World& world, const glm::vec3& from, const glm::vec3& to, int ignored_aircraft, SegmentHit& hit);

// index of the aircraft that the user flies and the camera follows, -1 if none
int player_index(const World& world);

// Obey the commands that come from stdin and reply on stdout, until `quit` or the end of stdin.
// See control.cpp for the protocol.
void control_loop(World& world);

// Forward declarations for sys functions defined in separate .cpp files
namespace sys {
	void sdl_init(World& world);
	void sdl_free(World& world);

	void loop_timer_update(World& world);
	void events_collect(World& world);

	void audio_init(World& world);
	void audio_free(World& world);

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
	void cached_matrices_recalc(World& world);

	void aircrafts_init(World& world);
	void aircrafts_free(World& world);
	void _aircrafts_apply_user_controls(World& world);
	void _aircrafts_apply_physics(World& world);
	void _aircrafts_animate(World& world);
	void aircrafts_load(World& world);
	void aircrafts_update(World& world);
	void aircrafts_update_audio(World& world);
	void aircrafts_prepare_render(World& world);

	void hud_prepare_render(World& world);

	void ground_objs_init(World& world);
	void ground_objs_free(World& world);
	void _ground_objs_apply_physics(World& world);
	void ground_objs_load(World& world);
	void ground_objs_update(World& world);
	void ground_objs_prepare_render(World& world);

	void scenery_init(World& world);
	void scenery_free(World& world);
	void scenery_update(World& world);
	void scenery_prepare_render(World& world);

	void collisions_begin_step(World& world);
	void models_handle_collision(World& world);
	void aircrafts_handle_crashes(World& world);
	void collisions_prepare_render(World& world);

	void canvas_init(World& world);
	void canvas_free(World& world);
	void canvas_rendering_begin(World& world);
	void canvas_rendering_end(World& world);
	void canvas_render_ground(World& world);
	void canvas_render_gnd_pictures(World& world);
	void canvas_render_zlpoints(World& world);
	void canvas_render_meshes(World& world);
	void canvas_render_axes(World& world);
	void canvas_render_text(World& world);
	void canvas_render_hud_text(World& world);
	void canvas_render_hud_geoms(World& world);
	void canvas_render_lines(World& world);
}
