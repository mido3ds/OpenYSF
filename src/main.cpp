// without the following define, SDL will come with its main()
#define SDL_MAIN_HANDLED
#include "world.h"
#include "net_launch.h"

static int _usage() {
	fmt::print(stderr,
		"usage: open-ysf [<mission.yfs>] [--assets <dir with YSFLIGHT files>] [--headless [--size <width>x<height>]] [--control]\n"
		"  <mission.yfs>  fly it, a file or the name of one in assets/mission. `-flyyfs <mission.yfs>` is the same\n"
		"  --headless  hidden window, no sound, draws to a picture of the given size\n"
		"  --control   obey commands from stdin, one per line, send `help` to list them\n"
	);
	fmt::print(stderr, "{}", NET_LAUNCH_USAGE);
	return 1;
}

static bool _parse_size(const char* str, glm::ivec2& out) {
	constexpr int MAX = 8192;
	char rest;
	return sscanf(str, "%5dx%5d%c", &out.x, &out.y, &rest) == 2 && out.x > 0 && out.y > 0 && out.x <= MAX && out.y <= MAX;
}

int main(int argc, char* argv[]) {
	World world {};
	bool size_given = false;
	mu::Str mission_path;
	NetLaunch multiplayer {};

	for (int i = 1; i < argc; i++) {
		const mu::StrView arg = argv[i];
		if (arg == "--assets" && i+1 < argc) {
			assets_dir_set(argv[++i]);
		} else if (arg == "--headless") {
			world.headless = true;
		} else if (arg == "--size" && i+1 < argc && _parse_size(argv[i+1], world.headless_size)) {
			size_given = true;
			i++;
		} else if (arg == "--control") {
			world.controlled = true;
		} else if (net_launch_parse(multiplayer, argc, argv, i)) {
			continue;
		} else if (arg == "-flyyfs" && i+1 < argc) { // by the manual
			mission_path = argv[++i];
		} else if (arg.ends_with(".yfs")) {
			mission_path = arg;
		} else {
			return _usage();
		}
	}
	if (size_given && !world.headless) {
		return _usage();
	}

	if (const auto msg = assets_missing_message(); !msg.empty()) {
		fmt::print(stderr, "{}", msg);
		return 1;
	}

	mu::log_global_logger = (mu::ILogger*) &world.imgui_window_logger;

	if (multiplayer.what == NetLaunch::DEDICATED) {
		return net_dedicated_run(world, multiplayer);
	}
	Mission mission;
	if (!mission_path.empty() && !mission_from_yfs_file(mission_path_find(mission_path), mission)) {
		return 1;
	}

	game_init(world);
	mu_defer(game_free(world));
	const bool flies = !mission_path.empty() && mission_start(world, mission);
	if (flies) {
		sim_load(world);
	}
	if (const auto error = net_launch(world, multiplayer); !error.empty()) {
		mu::log_error("{}", error);
		return 1;
	}

	signal_listen(world.signals.quit);

	if (world.controlled) {
		control_loop(world);
		return 0;
	}

	shell_begin(world, flies || multiplayer.what != NetLaunch::NOTHING);
	while (!signal_handle(world.signals.quit)) {
		sys::loop_timer_update(world);
		if (!world.loop_timer.ready) {
			time_delay_millis(1);
			continue;
		}

		sys::events_collect(world);
		shell_update(world);
		sim_advance(world, world.loop_timer.delta_time);
		sys::network_update(world);
		render_frame(world);
		sys::sounds_update(world);
	}

	return 0;
}
