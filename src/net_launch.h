#pragma once

#include <optional>

#include "network.h"

// What the command line says about multiplayer. The rest is the user's config/network.cfg.
struct NetLaunch {
	enum { NOTHING, HOST, JOIN, DEDICATED } what;
	std::optional<mu::Str> name, bind, host;
	std::optional<uint16_t> port;
	mu::Str scenery; // to begin with, empty -> the usual one
};

extern const char* const NET_LAUNCH_USAGE;

// Does argv[i] belong to it? Then i is at its last argument after that. False if it doesn't, or is malformed.
bool net_launch_parse(NetLaunch& self, int argc, char* argv[], int& i);

NetOptions net_launch_options(const NetLaunch& self);

// Begin what the user asked for, after game_init(). Returns what went wrong, or an empty string.
mu::Str net_launch(World& world, const NetLaunch& self);

// A server without a player, a window and sound. Runs until SIGINT or SIGTERM, returns the exit code of the program.
int net_dedicated_run(World& world, const NetLaunch& self);
