#include "world.h"
#include "config.h"

// longest real time to catch up with after a slow frame, otherwise a slow simulation would never finish catching up
constexpr double MAX_FRAME_SECS = 0.25;

namespace sys {

	void loop_timer_update(World& world) {
		DEF_SYSTEM

		auto& self = world.loop_timer;

		const uint64_t now_millis = time_now_millis();
		const uint64_t elapsed_millis = now_millis - self._last_time_millis;
#ifdef __EMSCRIPTEN__
		const uint64_t min_millis = 1; // the browser asks for as many pictures as the screen shows, leaving some out would halve that
#else
		const auto& settings = world.settings;
		const uint64_t min_millis = settings.should_limit_fps ? 1000 / std::max(settings.fps_limit, 1) : 1;
#endif

		self.ready = elapsed_millis >= std::max<uint64_t>(min_millis, 1);
		if (self.ready) {
			self._last_time_millis = now_millis;
			self.delta_time = std::min(elapsed_millis / 1000.0, MAX_FRAME_SECS);
		}
	}

} // namespace sys

void game_init(World& world) {
	config_load(world);
	world.environment.hour = world.settings.default_hour;
	world.environment.visibility = world.settings.default_visibility;

	sys::sdl_init(world);
	sys::input_init(world);
	sys::projection_init(world);
	sys::imgui_init(world);
	sys::canvas_init(world);
	sys::audio_init(world);
	sys::scenery_init(world);
	sys::aircrafts_init(world);
	sys::ground_objs_init(world);

	sim_advance(world, SIM_DT); // loads scenery, aircrafts and ground objects

	signal_fire(world.signals.wnd_configs_changed); // the window may not have the size that was asked for
	world.loop_timer._last_time_millis = time_now_millis();
}

void game_free(World& world) {
	net_leave(world);
	window_remember(world);
	quick_settings_end(world); // only of the flight
	if (const auto error = config_save(world); !error.empty()) {
		mu::log_error("{}", error);
	}

	sys::weapons_free(world);
	sys::ground_objs_free(world);
	sys::aircrafts_free(world);
	sys::scenery_free(world);
	sys::audio_free(world);
	sys::canvas_free(world);
	sys::imgui_free(world);
	sys::input_free(world);
	sys::sdl_free(world);
}

void sim_load(World& world) {
	if (world.scenery.should_be_loaded) { // another flight begins
		replay_stop(world);
		if (!world.mode.should_be_placed) {
			mode_end(world);
		}
	}
	sys::scenery_update(world);
	sys::aircrafts_load(world);
	sys::ground_objs_load(world);
	sys::mission_load(world); // before the traffic, so its aircraft are the first ones
	sys::airports_load(world);
	sys::mode_load(world);
	sys::aircrafts_park(world); // on decks too
	sys::nature_update(world);

	world.collisions.clear(); // has indices of what may be gone
}

static void _sim_step(World& world) {
	sys::network_receive(world);
	sim_load(world);
	sys::collisions_begin_step(world);
	sys::mission_update(world);
	sys::aircrafts_update(world);
	sys::vehicle_update(world);
	sys::ground_objs_update(world);
	sys::models_handle_collision(world);
	sys::aircrafts_handle_crashes(world);
	sys::landing_update(world);
	sys::projectiles_update(world);
	sys::weapons_update(world);
	sys::mode_update(world); // after all that damages
	sys::instruments_update(world);
	sys::effects_update(world);
	sys::replay_record(world);

	events_clear_once(world.events);

	world.sim.time += SIM_DT;
}

void sim_advance(World& world, double dt) {
	// sums of dt like 1.0/144 aren't exact, don't miss a step because of that
	constexpr double EPSILON = 1e-9;

	// everybody saw them after the last call
	const auto erase_seen = [](auto& events, size_t seen) {
		events.erase(events.begin(), events.begin() + std::min(seen, events.size()));
	};
	erase_seen(world.damage_events, world.sim._damage_events_seen);
	erase_seen(world.weapon_events, world.sim._weapon_events_seen);

	if (world.sim.paused) {
		sim_load(world);
		events_clear_once(world.events); // must not happen all at once when the pause ends
	} else {
		auto& remaining = world.sim._time_remaining;
		remaining += dt;
		while (remaining > SIM_DT - EPSILON) {
			world.replay.is_on ? replay_advance(world) : _sim_step(world);
			remaining -= SIM_DT;
		}
	}
	world.sim._damage_events_seen = world.damage_events.size();
	world.sim._weapon_events_seen = world.weapon_events.size();
}

// what World::camera sees, to the lists of the canvas
static void _view_prepare(World& world) {
	sys::cached_matrices_recalc(world);
	world.canvas.atmosphere = canvas_atmosphere(world);
	canvas_shadows_place(world);

	sys::scenery_prepare_render(world);
	sys::nature_prepare_render(world);
	sys::aircrafts_prepare_render(world);
	sys::ground_objs_prepare_render(world);
	sys::weapons_prepare_render(world);
	sys::carriers_prepare_render(world);
	sys::collisions_prepare_render(world);
	sys::effects_prepare_render(world);
}

// same, to the picture. The cockpit hides the most, and the ground is only needed where nothing else is
static void _view_draw(World& world) {
	sys::canvas_render_cockpit(world);
	sys::canvas_render_scenery(world); // before what stands on its pictures, which are drawn a little nearer than they are
	sys::canvas_render_nature(world);
	sys::canvas_render_meshes(world);
	sys::canvas_render_ground(world);
	sys::canvas_render_gnd_pictures(world);
	sys::canvas_render_in_water(world);
	sys::canvas_render_zlpoints(world);
	sys::canvas_render_transparent(world);
	sys::canvas_render_axes(world);
	sys::canvas_render_lines(world);
	sys::canvas_render_text(world);
}

// again from the camera of the sub window, in a corner and without a HUD
static void _sub_window_draw(World& world) {
	auto& self = world.sub_window;
	const auto projection = world.projection;
	const auto mats = world.mats;
	const auto atmosphere = world.canvas.atmosphere;
	const auto texts = world.text_overlay_list.size();
	std::swap(world.camera, self.camera);
	const auto size = glm::max(window_drawable_size(world) / 3, glm::ivec2{1, 1});
	world.projection.aspect = (float) size.x / size.y;

	sys::canvas_lists_clear(world);
	_view_prepare(world);
	sys::canvas_sub_window_begin(world, size);
	_view_draw(world);
	sys::canvas_sub_window_end(world);

	std::swap(world.camera, self.camera);
	world.projection = projection;
	world.mats = mats;
	world.canvas.atmosphere = atmosphere;
	world.text_overlay_list.resize(texts); // it's about the big picture
}

void render_frame(World& world) {
	TEXT_OVERLAY("fps: {:.2f}", 1.0f/world.loop_timer.delta_time);

	sys::projection_update(world);
	sys::camera_update(world);

	if (shell_hides_picture(world)) {
		sys::canvas_rendering_begin(world, true); // a map needs all the time that there is
	} else {
		sys::terrain_windows_move(world);
		_view_prepare(world);
		if (!shell_shows_demo(world)) {
			instrument_panel_board_prepare_render(world); // the sub window has no gauges
		}
		sys::canvas_rendering_begin(world);
		_view_draw(world);
		if (sub_window_is_shown(world)) {
			_sub_window_draw(world); // empties the lists of the canvas
		}
		sys::canvas_render_glow(world);

		// above the sub window too, it is where the HUD has gauges
		if (!shell_shows_demo(world)) {
			sys::hud_prepare_render(world);
			if (!shell_is_open(world.shell)) {
				sys::input_prepare_render(world);
			}
			sys::network_prepare_render(world);
			sys::bomb_sight_prepare_render(world);
		}
		sys::hud_geoms_demo(world);
		sys::canvas_render_hud_geoms(world);
		sys::canvas_render_hud_text(world);
	}
	sys::canvas_resolve(world);

	sys::imgui_rendering_begin(world);
	if (world.settings.debug_ui) {
		sys::imgui_debug_window(world);
		sys::imgui_logs_window(world);
		sys::imgui_overlay_text(world);
	}
	shell_draw(world);
	sys::imgui_rendering_end(world);

	sys::canvas_rendering_end(world);

	world.text_overlay_list = mu::Vec<mu::Str>(mu::memory::tmp());
	memory_reset_tmp();
}
