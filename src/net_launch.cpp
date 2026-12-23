#include "net_launch.h"

#include <csignal>

#include "assets_dir.h"
#include "memory.h"
#include "world.h"

const char* const NET_LAUNCH_USAGE =
	"multiplayer, off without one of these:\n"
	"  --host                begin a game that others can join\n"
	"  --join <host[:port]>  join a server\n"
	"  --dedicated           be a server without a player, window and sound, until Ctrl+C\n"
	"with\n"
	"  --bind <ip>           address to host at. 127.0.0.1 if not given, where only this computer can join. 0.0.0.0 is for all\n"
	"  --port <n>            of the server, PORTNUMBER of config/network.cfg if not given\n"
	"  --name <name>         of the player, DEFAULTUSR of config/network.cfg if not given\n"
	"  --scenery <name>      to host\n"
	"  -server <name> [<scenery>], -client <name> <host> and -netport <n> are the same as these\n";

bool net_launch_parse(NetLaunch& self, int argc, char* argv[], int& i) {
	const mu::StrView arg = argv[i];
	const auto begin = [&self](auto what) {
		const bool is_first = self.what == NetLaunch::NOTHING;
		self.what = what;
		return is_first;
	};
	if (arg == "--host") {
		return begin(NetLaunch::HOST);
	}
	if (arg == "--dedicated") {
		return begin(NetLaunch::DEDICATED);
	}
	if (i + 1 >= argc) {
		return false;
	}
	const mu::Str value = argv[i + 1];
	// the next three are those of the manual
	if (arg == "-server") {
		self.name = value;
		if (i + 2 < argc && argv[i + 2][0] != '-') {
			self.scenery = argv[i + 2];
			i++;
		}
		i++;
		return begin(NetLaunch::HOST);
	}
	if (arg == "-client") {
		self.name = value;
		mu::Str host;
		uint16_t port;
		if (i + 2 >= argc || !net_host_parse(argv[i + 2], host, port)) {
			return false;
		}
		self.host = argv[i + 2];
		i += 2;
		return begin(NetLaunch::JOIN);
	}
	if (arg == "--join") {
		mu::Str host;
		uint16_t port;
		if (!net_host_parse(value, host, port) || !begin(NetLaunch::JOIN)) {
			return false;
		}
		self.host = value;
	} else if (arg == "--bind") {
		uint32_t ip;
		if (!net_ip_parse(value, ip)) {
			return false;
		}
		self.bind = value;
	} else if (arg == "--port" || arg == "-netport") {
		unsigned port;
		char rest;
		if (sscanf(value.c_str(), "%5u%c", &port, &rest) != 1 || port > 65535) {
			return false;
		}
		self.port = port;
	} else if (arg == "--name") {
		self.name = value;
	} else if (arg == "--scenery") {
		self.scenery = value;
	} else {
		return false;
	}
	i++;
	return true;
}

NetOptions net_launch_options(const NetLaunch& self) {
	auto options = net_options_from_cfg(assets_path("config/network.cfg"));
	options.name = self.name.value_or(options.name);
	options.bind = self.bind.value_or(options.bind);
	options.host = self.host.value_or(options.host);
	options.port = self.port.value_or(options.port);
	return options;
}

static mu::Str _scenery_choose(World& world, const mu::Str& name) {
	const auto it = world.scenery_templates.find(name);
	if (it == world.scenery_templates.end()) {
		return mu::str_format("no scenery '{}'", name);
	}
	world.scenery.scenery_template = it->second;
	world.scenery.should_be_loaded = true;
	return {};
}

mu::Str net_launch(World& world, const NetLaunch& self) {
	if (!self.scenery.empty()) {
		if (auto error = _scenery_choose(world, self.scenery); !error.empty()) {
			return error;
		}
		sim_load(world);
	}
	switch (self.what) {
	case NetLaunch::HOST: return net_host(world, net_launch_options(self));
	case NetLaunch::JOIN: return net_join(world, net_launch_options(self));
	default: return {};
	}
}

static volatile std::sig_atomic_t _should_stop = 0;

int net_dedicated_run(World& world, const NetLaunch& self) {
	std::signal(SIGINT,  [](int) { _should_stop = 1; });
	std::signal(SIGTERM, [](int) { _should_stop = 1; });

	world.headless = true;
	sys::scenery_init(world);
	sys::aircrafts_init(world);
	sys::ground_objs_init(world);
	world.aircrafts.clear(); // of the player, nothing is loaded yet
	world.camera.aircraft = nullptr;

	auto error = self.scenery.empty() ? mu::Str() : _scenery_choose(world, self.scenery);
	if (error.empty()) {
		sim_advance(world, SIM_DT); // loads the scenery, whoever joins gets it
		auto options = net_launch_options(self);
		options.dedicated = true;
		options.name = "Server"; // in the chat
		error = net_host(world, options);
	}
	if (!error.empty()) {
		mu::log_error("{}", error);
		return 1;
	}

	world.loop_timer._last_time_millis = time_now_millis();
	while (!_should_stop) {
		sys::loop_timer_update(world);
		if (!world.loop_timer.ready) {
			time_delay_millis(1);
			continue;
		}
		sim_advance(world, world.loop_timer.delta_time);
		sys::network_update(world);
		world.imgui_window_logger.logs.clear(); // nobody opens that window
		memory_reset_tmp();
	}
	net_leave(world);
	mu::log_info("the server ended");
	return 0;
}
