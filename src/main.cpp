#include "world.h"
#include "config.h"
#include "net_launch.h"
#ifdef __EMSCRIPTEN__
	#include "web.h"
#endif

static int _usage() {
	fmt::print(stderr,
		"usage: open-ysf [<mission.yfs>] [--assets <dir with YSFLIGHT files>] [--headless [--size <width>x<height>]] [--control]\n"
		"  <mission.yfs>  fly it, a file or the name of one in assets/mission. `-flyyfs <mission.yfs>` is the same\n"
		"  -freeflight <aircraft> <scenery> <start position>\n"
		"  -endurance <aircraft> <scenery> <wingmen 0-2> <their level 1-5> <missiles 0|1>\n"
		"  -intercept <aircraft> <scenery> <stealth 0|1> <escort 0|1> <heavy bombers 0|1> <bombs 0|1> <enemies 1-5> <wingmen 0-2>\n"
		"  --headless  hidden window, no sound, draws to a picture of the given size\n"
		"  --control   obey commands from stdin, one per line, send `help` to list them\n"
		"  --realistic 0|1  aircraft fly as real ones, 1 if not given. Only for games that don't read the options of the user, because all\n"
		"              others have it in the menu: --dedicated, and --headless or --control without the environment variable OPENYSF_CONFIG_DIR\n"
	);
	fmt::print(stderr, "{}", NET_LAUNCH_USAGE);
	return 1;
}

static bool _parse_size(const char* str, glm::ivec2& out) {
	constexpr int MAX = 8192;
	char rest;
	return sscanf(str, "%5dx%5d%c", &out.x, &out.y, &rest) == 2 && out.x > 0 && out.y > 0 && out.x <= MAX && out.y <= MAX;
}

// how many values come after the ones of these that the manual has, 0 for all others
static int _mode_values(mu::StrView arg) {
	return arg == "-freeflight" ? 3 : arg == "-endurance" ? 5 : arg == "-intercept" ? 8 : 0;
}

// values that make no sense are the nearest ones that do, see mode_start()
static void _mode_parse(char* argv[], FlightSetup& setup) {
	const auto number = [argv](int i) { return atoi(argv[i]); };
	setup.player.aircraft = argv[1];
	setup.scenery = argv[2];
	if (mu::StrView(argv[0]) == "-freeflight") {
		setup.player.start = argv[3];
	} else if (mu::StrView(argv[0]) == "-endurance") {
		setup.mode = FlightMode::ENDURANCE;
		setup.num_wingmen = number(3);
		setup.wingman_level = number(4);
		setup.missiles = number(5);
	} else {
		setup.mode = FlightMode::INTERCEPT;
		setup.stealth = number(3);
		setup.escort = number(4);
		setup.heavy_bombers = number(5);
		setup.bombs = number(6);
		setup.num_enemies = number(7);
		setup.num_wingmen = number(8);
	}
}

static void _frame(World& world) {
	sys::loop_timer_update(world);
	if (!world.loop_timer.ready) {
#ifndef __EMSCRIPTEN__ // which waits for the next picture of the page
		time_delay_millis(1);
#endif
		return;
	}

	sys::events_collect(world);
	shell_update(world);
	sim_advance(world, world.loop_timer.delta_time);
	sys::network_update(world);
	render_frame(world);
	sys::sounds_update(world);
	sys::vibration_update(world);
}

int main(int argc, char* argv[]) {
#ifdef __EMSCRIPTEN__
	World& world = *new World {}; // as long as the page
#else
	World world {};
#endif
	bool size_given = false, realistic_given = false;
	mu::Str mission_path;
	char** mode_args = nullptr;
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
		} else if (arg == "--realistic" && i+1 < argc && (mu::StrView(argv[i+1]) == "0" || mu::StrView(argv[i+1]) == "1")) {
			world.settings.realistic_flight = argv[++i][0] == '1';
			realistic_given = true;
		} else if (net_launch_parse(multiplayer, argc, argv, i)) {
			continue;
		} else if (arg == "-flyyfs" && i+1 < argc) { // by the manual
			mission_path = argv[++i];
		} else if (arg.ends_with(".yfs")) {
			mission_path = arg;
		} else if (const int count = _mode_values(arg); count > 0 && i + count < argc) {
			mode_args = argv + i;
			i += count;
		} else {
			return _usage();
		}
	}
	if (size_given && !world.headless) {
		return _usage();
	}
	if (realistic_given && !config_dir(world).empty() && multiplayer.what != NetLaunch::DEDICATED) {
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

	game_init(world);
#ifndef __EMSCRIPTEN__
	mu_defer(game_free(world));
#endif
	mu::Str error;
	if (!mission_path.empty()) {
		world.shell.opened_path = mission_path_find(mission_path);
		error = hook_flight_open(world, world.shell.opened_path);
	} else if (mode_args) {
		world.shell.setup = flight_setup_default(world);
		world.shell.setup_is_flown = true;
		_mode_parse(mode_args, world.shell.setup);
		const auto& setup = world.shell.setup;
		error = setup.mode == FlightMode::FREE ? flight_setup_begin(world, setup) : hook_mode_begin(world, setup);
	}
	if (error.empty()) {
		error = net_launch(world, multiplayer);
	}
	if (!error.empty()) {
		mu::log_error("{}", error);
		return 1;
	}

	signal_listen(world.signals.quit);

#ifndef __EMSCRIPTEN__
	if (world.controlled) {
		control_loop(world);
		return 0;
	}
#endif

	if (!world.controlled) {
		shell_begin(world, !mission_path.empty() || mode_args || multiplayer.what != NetLaunch::NOTHING);
	}
#ifdef __EMSCRIPTEN__
	web_begin(world, _frame);
#else
	while (!signal_handle(world.signals.quit)) {
		_frame(world);
	}
#endif

	return 0;
}
