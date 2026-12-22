// without the following define, SDL will come with its main()
#define SDL_MAIN_HANDLED
#include "world.h"

int main(int argc, char* argv[]) {
	World world {};

	for (int i = 1; i < argc; i++) {
		const mu::StrView arg = argv[i];
		if (arg == "--assets" && i+1 < argc) {
			assets_dir_set(argv[++i]);
		} else if (arg == "--headless") {
			world.headless = true;
		} else {
			fmt::print(stderr, "usage: open-ysf [--assets <dir with YSFLIGHT files>] [--headless]\n");
			return 1;
		}
	}

	if (const auto msg = assets_missing_message(); !msg.empty()) {
		fmt::print(stderr, "{}", msg);
		return 1;
	}

	mu::log_global_logger = (mu::ILogger*) &world.imgui_window_logger;

	game_init(world);
	mu_defer(game_free(world));

	signal_listen(world.signals.quit);
	while (!signal_handle(world.signals.quit)) {
		sys::loop_timer_update(world);
		if (!world.loop_timer.ready) {
			time_delay_millis(1);
			continue;
		}

		sys::events_collect(world);
		sim_advance(world, world.loop_timer.delta_time);
		render_frame(world);
		sys::aircrafts_update_audio(world);
	}

	return 0;
}
