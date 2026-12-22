// without the following define, SDL will come with its main()
#define SDL_MAIN_HANDLED
#include "world.h"

int main(int argc, char* argv[]) {
	for (int i = 1; i < argc; i++) {
		const mu::StrView arg = argv[i];
		if (arg == "--assets" && i+1 < argc) {
			assets_dir_set(argv[++i]);
		} else {
			fmt::print(stderr, "usage: open-ysf [--assets <dir with YSFLIGHT files>]\n");
			return 1;
		}
	}

	if (const auto msg = assets_missing_message(); !msg.empty()) {
		fmt::print(stderr, "{}", msg);
		return 1;
	}

	World world {};
	mu::log_global_logger = (mu::ILogger*) &world.imgui_window_logger;

	sys::sdl_init(world);
	mu_defer(sys::sdl_free(world));

	sys::projection_init(world);

	sys::imgui_init(world);
	mu_defer(sys::imgui_free(world));

	sys::canvas_init(world);
	mu_defer(sys::canvas_free(world));

	sys::audio_init(world);
	mu_defer(sys::audio_free(world));

	sys::scenery_init(world);
	mu_defer(sys::scenery_free(world));

	sys::aircrafts_init(world);
	mu_defer(sys::aircrafts_free(world));

	sys::ground_objs_init(world);
	mu_defer(sys::ground_objs_free(world));

	signal_listen(world.signals.quit);
	while (!signal_handle(world.signals.quit)) {
		sys::loop_timer_update(world);
		if (!world.loop_timer.ready) {
			time_delay_millis(2);
			continue;
		}
		TEXT_OVERLAY("fps: {:.2f}", 1.0f/world.loop_timer.delta_time);

		sys::events_collect(world);

		sys::projection_update(world);
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);

		sys::scenery_update(world);
		sys::scenery_prepare_render(world);

		sys::aircrafts_update(world);
		sys::aircrafts_prepare_render(world);
		sys::hud_prepare_render(world);

		sys::ground_objs_update(world);
		sys::ground_objs_prepare_render(world);

		sys::models_handle_collision(world);

		sys::canvas_rendering_begin(world); {
			sys::canvas_render_ground(world);
			sys::canvas_render_gnd_pictures(world);
			sys::canvas_render_zlpoints(world);
			sys::canvas_render_meshes(world);
			sys::canvas_render_axes(world);
			sys::canvas_render_lines(world);
			sys::canvas_render_text(world);
			sys::canvas_render_hud_text(world);
			if (world.settings.hud.geoms_demo) {
				auto& c = world.canvas;
				canvas_add(c, canvas::hud::Circle{{0.5f, 0.5f}, 0.4f, {0,1,1,0.8f}});
				canvas_add(c, canvas::hud::Circle{{0.2f, 0.2f}, 0.15f, {1,1,0,0.6f}});

				canvas_add(c, canvas::hud::Line{{0.05f,0.05f}, {0.45f,0.45f}, {0,1,0,0.8f}});
				canvas_add(c, canvas::hud::Line{{0.55f,0.05f}, {0.95f,0.45f}, {0,1,0,0.5f}});

				canvas_add(c, canvas::hud::LineStrip{
					{1,0,0,0.8f},
					{{0.05f,0.7f}, {0.25f,0.85f}, {0.45f,0.7f}, {0.65f,0.85f}, {0.85f,0.7f}}
				});

				canvas_add(c, canvas::hud::FilledArc{{0.7f, 0.7f}, 0.2f, 0.0f, glm::pi<float>(), {0.5f,0,0.5f,0.7f}});
				canvas_add(c, canvas::hud::FilledArc{{0.7f, 0.7f}, 0.12f, -glm::pi<float>()/2.0f, glm::pi<float>()/2.0f, {1,0.5f,0,0.7f}});
				canvas_add(c, canvas::hud::FilledArc{{0.7f, 0.7f}, 0.06f, 0.0f, 2.0f*glm::pi<float>(), {1,1,1,0.7f}});

				canvas_add(c, canvas::hud::FilledTriangle{{0.2f,0.55f}, {0.4f,0.95f}, {0.5f,0.6f}, {0,1,0,0.6f}});
				canvas_add(c, canvas::hud::FilledTriangle{{0.55f,0.2f}, {0.65f,0.45f}, {0.9f,0.15f}, {0,0.5f,1,0.6f}});
			}
			sys::canvas_render_hud_geoms(world);

			sys::imgui_rendering_begin(world); {
				sys::imgui_debug_window(world);
				sys::imgui_logs_window(world);
				sys::imgui_overlay_text(world);
			}
			sys::imgui_rendering_end(world);
		}
		sys::canvas_rendering_end(world);

		mu::memory::reset_tmp();
	}

	return 0;
}
