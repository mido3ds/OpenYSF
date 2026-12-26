#include "world.h"

#include <algorithm>
#include <filesystem>
#include <utility>

#include "imgui.h"

#include "config.h"
#include "shell.h"
#ifdef __EMSCRIPTEN__
#include "web.h"
#endif

static void _prepare(World& world, ShellScreen screen);

// nobody could reach a page, it only joins the game of the server that it's from
#ifdef __EMSCRIPTEN__
	constexpr bool CAN_HOST = false;
#else
	constexpr bool CAN_HOST = true;
#endif

///////////////////////////// screens /////////////////////////////

static void _error_draw(Shell& self) {
	if (!self.error.empty()) {
		ui_note(self.ui, self.error, true);
	}
}

static void _button_to(World& world, const char* label, ShellScreen screen) {
	if (ui_button(world.shell.ui, label)) {
		shell_open(world, screen);
	}
}

static void _button_for(Shell& self, const char* label, ShellRequest request, bool enabled = true, float width = 0) {
	if (ui_button(self.ui, label, enabled, width)) {
		self.request = request;
	}
}

constexpr int SAVE_REPLAY = 1; // Shell::tab of SAVE

static void _button_to_save(World& world) {
	const auto why_not = hook_flight_why_not_saved(world);
	if (ui_button(world.shell.ui, "Save flight", why_not.empty())) {
		shell_open(world, ShellScreen::SAVE);
	}
	if (!why_not.empty()) {
		ui_note(world.shell.ui, why_not);
	}
}

static void _draw_main(World& world) {
	auto& self = world.shell;
	ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5f});
	_error_draw(self);
	_button_for(self, "Fly now", ShellRequest::FLY);
	ui_default_focus();
	_button_to(world, "Lessons, step by step", ShellScreen::LESSONS);
	_button_to(world, "Create new flight", ShellScreen::MODES);
	_button_to(world, "Open flight", ShellScreen::OPEN);
	_button_to(world, "Network play", ShellScreen::NETWORK);
	_button_to(world, "Options", ShellScreen::OPTIONS);
	_button_to(world, "Keys and joysticks", ShellScreen::CONTROLS);
#ifndef __EMSCRIPTEN__ // one closes a page to exit
	_button_for(self, "Exit", ShellRequest::QUIT);
#endif
	ImGui::PopStyleVar();
}

static void _draw_lessons(World& world) {
	auto& self = world.shell;
	ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5f});
	_error_draw(self);
	const auto lesson = [&self](const char* label, LessonKind kind) {
		if (ui_button(self.ui, label)) {
			self.setup.lesson = kind;
			self.request = ShellRequest::LESSON;
		}
	};
	lesson("First flight", LessonKind::FIRST_FLIGHT);
	ui_default_focus();
	lesson("Landing", LessonKind::LANDING);
	lesson("Stall and spin", LessonKind::STALL);
	lesson("Dogfight", LessonKind::DOGFIGHT);
	ui_gap(self.ui);
	if (ui_button(self.ui, "Back")) {
		shell_back(world);
	}
	ImGui::PopStyleVar();
}

static void _draw_modes(World& world) {
	ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5f});
	_button_to(world, "Free flight", ShellScreen::NEW_FLIGHT);
	ui_default_focus();
	_button_to(world, "Air combat", ShellScreen::AIR_COMBAT);
	_button_to(world, "Endurance", ShellScreen::ENDURANCE);
	_button_to(world, "Intercept mission", ShellScreen::INTERCEPT);
	_button_to(world, "Close air support", ShellScreen::CLOSE_AIR_SUPPORT);
	_button_to(world, "Ground-to-air defense", ShellScreen::GROUND_TO_AIR);
	_button_to(world, "Air race", ShellScreen::AIR_RACE);
	_button_to(world, "Landing practice", ShellScreen::LANDING);
	ui_gap(world.shell.ui);
	if (ui_button(world.shell.ui, "Back")) {
		shell_back(world);
	}
	ImGui::PopStyleVar();
}

static void _draw_pause(World& world) {
	auto& self = world.shell;
	_error_draw(self);
	_button_for(self, "Resume", ShellRequest::RESUME);
	ui_default_focus();
	_button_for(self, "Begin again", ShellRequest::RETRY);
	if (ui_button(self.ui, "Refuel and reload", hook_supply(world).why_not.empty())) {
		shell_open(world, ShellScreen::SUPPLY);
	}
	_button_to(world, "Map", ShellScreen::MAP);
	_button_to_save(world);
	if (CAN_HOST || hook_network_state(world).plays) {
		_button_to(world, "Players", ShellScreen::PLAYERS);
	}
	_button_to(world, "Options", ShellScreen::OPTIONS);
	_button_to(world, "Keys and joysticks", ShellScreen::CONTROLS);
	_button_for(self, "End flight", ShellRequest::END_FLIGHT);
	ui_note(self.ui, "Escape once more ends the flight too");
}

static void _draw_result(World& world) {
	auto& self = world.shell;
	auto& ui = self.ui;
	const auto& result = world.flight_result;
	_error_draw(self);
	if (result.outcome != FlightOutcome::NONE) {
		ui_label(ui, "Result", mu::str_tmpf("{}{}", result.outcome == FlightOutcome::SUCCESS ? "SUCCESS" : "FAILURE", flight_medal_text(result)));
	}
	if (!result.reason.empty()) {
		ui_label(ui, "Reason", result.reason);
	}
	// who has rules counts, else only the aircraft knows
	const auto* player = world.camera.aircraft;
	const bool judged = result.outcome != FlightOutcome::NONE || result.time > 0;
	const int aircraft_kills = judged || !player ? result.kills.aircraft : player->weapons.kills.aircraft;
	const int ground_kills = judged || !player ? result.kills.ground_objs : player->weapons.kills.ground_objs;
	const int seconds = judged ? result.time : world.sim.time - self.begin_time;
	// in the same row, or it's too much for a small window
	const auto best = record_text(world, result.record);
	const bool is_race = result.record.starts_with("lap ");
	ui_label(ui, "Time", mu::str_tmpf("{}:{:02}{}{}", seconds / 60, seconds % 60, is_race && !best.empty() ? ", your best lap " : "", is_race ? best : ""));
	ui_label(ui, "Kills", mu::str_tmpf("{} in the air, {} on the ground", aircraft_kills, ground_kills));
	if (judged && !result.is_lesson) {
		ui_label(ui, "Score", is_race || best.empty() ? mu::str_tmpf("{}", result.score)
			: best == mu::str_tmpf("{}", result.score) ? mu::str_tmpf("{}, your best", best) : mu::str_tmpf("{}, your best {}", result.score, best));
	}
	const bool may_come_home = player && player->id == result.comes_home && !player->damage.destroyed && !aircraft_on_ground(*player);
	if (const auto points = flight_points_text(result); !points.empty()) {
		ui_label(ui, "Points", mu::str_tmpf("{}{}", points, may_come_home ? ", and more when you land" : ""));
	}
	if (!world.landing.text.empty()) {
		ui_label(ui, "Landing", world.landing.text);
	}
	if (player) {
		ui_label(ui, "Aircraft", player->damage.destroyed ? mu::str_tmpf("lost: {}", damage_cause_name(player->damage.cause))
			: player->damage.broken ? mu::str_tmpf("damaged: {}", damage_parts_text(player->damage)) : "in one piece");
	}
	ui_gap(ui);
	const bool practices = self.setup_is_flown && self.setup.mode == FlightMode::LANDING;
	_button_for(self, "Main menu", ShellRequest::MAIN_MENU);
	if (!practices) {
		ui_default_focus();
	}
	_button_for(self, "Fly again", ShellRequest::RETRY);
	if (practices) { // so one press is enough
		ui_default_focus();
	}
	const int vehicle = vehicle_index(world);
	const bool can_go_on = vehicle != -1 ? !world.ground_objs[vehicle].damage.destroyed : player && !player->damage.destroyed;
	_button_for(self, "Go on flying", ShellRequest::RESUME, can_go_on);
	_button_for(self, "Replay", ShellRequest::REPLAY, true, 200);
	ui_same_line(ui);
	if (ui_button(ui, "Save replay", world.replay.begin >= 0)) {
		shell_open(world, ShellScreen::SAVE);
		self.tab = SAVE_REPLAY;
	}
	_button_to_save(world);
}

constexpr mu::StrView OWN_FLIGHT = "My flights/";

static mu::Str _flights_dir(const World& world) {
	return config_path(world, "flights");
}

static void _add_files(mu::Vec<mu::Str>& names, mu::StrView dir, mu::StrView prefix) {
	std::error_code err;
	for (std::filesystem::directory_iterator it(std::filesystem::path(dir), err), end; !err && it != end; it.increment(err)) {
		auto extension = it->path().extension().string();
		std::transform(extension.begin(), extension.end(), extension.begin(), ::tolower);
		if (extension == ".yfs" || (extension == REPLAY_EXTENSION && !prefix.empty())) {
			names.push_back(mu::str_format("{}{}", prefix, it->path().filename().string()));
		}
	}
	std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return SDL_strcasecmp(a.c_str(), b.c_str()) < 0; });
}

static mu::Str _file_path(const World& world, mu::StrView name) {
	return name.starts_with(OWN_FLIGHT) ? mu::str_format("{}/{}", _flights_dir(world), name.substr(OWN_FLIGHT.size()))
		: assets_path(mu::str_tmpf("mission/{}", name));
}

static void _draw_open(World& world) {
	auto& self = world.shell;
	_error_draw(self);
	ui_list(self.ui, "Flight", self.file_name, self.files, 0, self.records);
	ui_footer(self.ui);
	if (ui_button(self.ui, "Back", true, 160)) {
		shell_back(world);
	}
	ui_same_line(self.ui);
	const bool is_chosen = std::find(self.files.begin(), self.files.end(), self.file_name) != self.files.end();
	_button_for(self, "Open", ShellRequest::OPEN, is_chosen, 160);
#ifdef __EMSCRIPTEN__ // nobody finds the files of a browser, so this is how to give one to others
	ui_same_line(self.ui);
	if (ui_button(self.ui, "Download", is_chosen && mu::StrView(self.file_name).starts_with(OWN_FLIGHT), 160)) {
		web_file_download(_file_path(world, self.file_name));
	}
	ui_same_line(self.ui);
	if (const auto dir = _flights_dir(world); ui_button(self.ui, "Upload", !dir.empty(), 160)) {
		web_file_upload(dir);
	}
#endif
}

void shell_file_arrived(World& world, mu::StrView file_name) {
	auto& self = world.shell;
	if (self.screen == ShellScreen::OPEN) {
		_prepare(world, ShellScreen::OPEN);
		self.file_name = mu::str_format("{}{}", OWN_FLIGHT, file_name);
	}
}

// only what is harmless in a file name everywhere, and nothing that leads to another directory
static mu::Str _clean_file_name(mu::StrView name) {
	mu::Str out;
	for (const unsigned char c : name) {
		out += isalnum(c) || c == '-' || c == '_' || c == ' ' ? (char) c : '_';
	}
	while (!out.empty() && out.back() == ' ') { out.pop_back(); }
	while (!out.empty() && out.front() == ' ') { out.erase(0, 1); }
	return out;
}

static void _draw_save(World& world) {
	auto& self = world.shell;
	_error_draw(self);
	ui_tabs(self.ui, {"Flight", "Replay"}, self.tab);
	const bool is_replay = self.tab == SAVE_REPLAY;
	ui_note(self.ui, is_replay ? "All that has happened until now, to look at." : "As it is now, to go on with it.");
	ui_text(self.ui, "Name", self.file_name, 60);
	const auto name = _clean_file_name(self.file_name);
	const auto dir = _flights_dir(world);
	std::error_code err;
	const auto path = mu::str_format("{}/{}{}", dir, name, is_replay ? REPLAY_EXTENSION : ".yfs");
	const auto why_not = is_replay ? mu::Str(world.replay.begin < 0 ? "There is no recording of this flight" : "") : hook_flight_why_not_saved(world);
	const bool can_be_saved = !name.empty() && !dir.empty() && why_not.empty();
	if (!why_not.empty()) {
		ui_note(self.ui, why_not, true);
	} else if (dir.empty()) {
		ui_note(self.ui, "This game has no directory for your files");
	} else if (can_be_saved && std::filesystem::exists(std::filesystem::path(mu::StrView(path)), err)) {
		ui_note(self.ui, "There is one with that name, it will be replaced");
	} else {
		ui_note(self.ui, mu::str_tmpf("In {}", dir));
	}
	ui_footer(self.ui);
	if (ui_button(self.ui, "Back", true, 160)) {
		shell_back(world);
	}
	ui_same_line(self.ui);
	if (ui_button(self.ui, "Save", can_be_saved, 160)) {
		std::filesystem::create_directories(std::filesystem::path(mu::StrView(dir)), err);
		self.error = is_replay ? hook_replay_save(world, path) : hook_flight_save(world, path);
		if (self.error.empty()) {
			shell_back(world);
		}
	}
}

constexpr int USER_NAME_MAX = NET_NAME_MAX;
constexpr const char* WHO_CAN_JOIN = "Nothing listens on the network before you host a game. Without this option only programs on this computer reach it.";

static void _draw_network(World& world) {
	auto& self = world.shell;
	auto& form = self.network;
	_error_draw(self);
	ui_text(self.ui, "Your name", form.user_name, USER_NAME_MAX);
	if (CAN_HOST) {
		ui_number(self.ui, "Port", form.port, 1, 65535, "%d");
	}
	if (ui_choice(self.ui, "Aircraft", self.setup.player.aircraft, shell_aircraft_names(world))) {
		self.setup.player.loadout = {};
	}
	ui_choice(self.ui, "Team", form.team, {"The usual one", "1", "2", "3", "4"});
	if (CAN_HOST) {
		if (ui_choice(self.ui, "Field", self.setup.scenery, shell_scenery_names(world))) {
			self.setup.player.start.clear();
		}
		shell_draw_start(world);
		ui_heading(self.ui, "Join a game");
		ui_note(self.ui, "The server chooses the field. If it's this one you begin at your start position.");
		ui_text(self.ui, "Address of the server", form.host, 200);
	} else {
		ui_gap(self.ui);
		ui_note(self.ui, "Everybody who opens this page can join, sees your name, and can write to you. "
			"To write to all: More, then Chat on a touch screen, or the key of the chat, F12 if you haven't changed it.");
	}
	_button_for(self, "Join", ShellRequest::JOIN, !self.is_joining && !form.host.empty() && !form.user_name.empty(), 160);
	if (self.is_joining) {
		ui_note(self.ui, "Waiting for the server");
	}
	if (CAN_HOST) {
		ui_heading(self.ui, "Host a game");
		ui_toggle(self.ui, "Others can join", form.others_can_join);
		ui_note(self.ui, WHO_CAN_JOIN);
		_button_for(self, "Host", ShellRequest::HOST, !self.is_joining && !form.user_name.empty(), 160);
	}
	ui_footer(self.ui);
	if (ui_button(self.ui, "Back", true, 160)) {
		shell_back(world);
	}
}

// who is there, and what the host can do about it
static void _draw_players(World& world) {
	auto& self = world.shell;
	auto& form = self.network;
	const auto& network = world.network;
	const bool is_host = net_is_server(network);
	_error_draw(self);
	if (!hook_network_state(world).plays) {
		ui_note(self.ui, "You are alone. Let others join this flight:");
		ui_text(self.ui, "Your name", form.user_name, USER_NAME_MAX);
		ui_number(self.ui, "Port", form.port, 1, 65535, "%d");
		ui_toggle(self.ui, "Others can join", form.others_can_join);
		ui_note(self.ui, WHO_CAN_JOIN);
		if (ui_button(self.ui, "Host", network.role == NetRole::NONE && !form.user_name.empty(), 160)) {
			self.error = hook_network_host(world, form);
		}
	}
	for (const auto& player : network.players) { // names are unique
		ui_label(self.ui, player.name, mu::str_tmpf("{} kills, {} deaths, {} ms", player.kills, player.deaths, player.ping));
		if (is_host && player.id != network.player && ui_button(self.ui, mu::str_tmpf("Send {} away", player.name), true, 320)) {
			net_kick(world, player.id);
		}
	}
	if (bool is_locked = network.server.is_locked; is_host && ui_toggle(self.ui, "Nobody else can join", is_locked)) {
		net_lock(world, is_locked);
	}
	ui_footer(self.ui);
	if (ui_button(self.ui, "Back", true, 160)) {
		shell_back(world);
	}
}

struct ScreenInfo {
	const char *name, *title;
	void (*draw)(World&);
	glm::vec2 from, to; // of the picture
	bool has_footer;    // draw() calls ui_footer()
};

constexpr glm::vec2 LEFT {0.64f, 1};

// in the order of ShellScreen
static const ScreenInfo SCREENS[] = {
	{"none"},
	{"main",              "OpenYSF",               _draw_main, {0, 0}, {0.32f, 1}},
	{"lessons",           "Lessons, step by step", _draw_lessons, {0, 0}, {0.32f, 1}},
	{"modes",             "Create new flight",     _draw_modes, {0, 0}, {0.32f, 1}},
	{"new-flight",        "Free flight",           shell_draw_flight_setup, {0, 0}, LEFT, true},
	{"air-combat",        "Air combat",            shell_draw_flight_setup, {0, 0}, LEFT, true},
	{"endurance",         "Endurance",             shell_draw_mode_setup, {0, 0}, LEFT, true},
	{"intercept",         "Intercept mission",     shell_draw_mode_setup, {0, 0}, LEFT, true},
	{"close-air-support", "Close air support",     shell_draw_mode_setup, {0, 0}, LEFT, true},
	{"ground-to-air",     "Ground-to-air defense", shell_draw_mode_setup, {0, 0}, LEFT, true},
	{"air-race",          "Air race",              shell_draw_mode_setup, {0, 0}, LEFT, true},
	{"landing-practice",  "Landing practice",      shell_draw_mode_setup, {0, 0}, LEFT, true},
	{"briefing",          "Mission",               shell_draw_briefing, {0, 0}, LEFT, true},
	{"open",              "Open flight",           _draw_open, {0, 0}, LEFT, true},
	{"save",              "Save flight",           _draw_save, {0, 0}, LEFT, true},
	{"map",               "Map",                   shell_draw_map, {0, 0}, {1, 1}, true},
	{"options",           "Options",               shell_draw_options, {0, 0}, LEFT, true},
	{"controls",          "Keys and joysticks",    shell_draw_controls, {0, 0}, LEFT, true},
	{"network",           "Network play",          _draw_network, {0, 0}, LEFT, true},
	{"pause",             "Pause",                 _draw_pause, {0.34f, 0.13f}, {0.66f, 0.87f}},
	{"supply",            "Refuel and reload",     shell_draw_supply, {0, 0}, LEFT, true},
	{"players",           "Players",               _draw_players, {0, 0}, LEFT, true},
	{"result",            "Flight over",           _draw_result, {0.28f, 0.01f}, {0.72f, 0.99f}},
};
static_assert(std::size(SCREENS) == (int) ShellScreen::COUNT);

ShellScreen shell_screen_find(mu::StrView name) {
	const auto found = std::find_if(std::begin(SCREENS), std::end(SCREENS), [&](const auto& info) { return name == info.name; });
	return (ShellScreen) (found - std::begin(SCREENS));
}

const char* shell_screen_name(ShellScreen screen) {
	return SCREENS[(int) screen].name;
}

///////////////////////////// from screen to screen /////////////////////////////

template<typename T>
static mu::Vec<mu::Str> _names(const mu::Map<mu::Str, T>& templates) {
	mu::Vec<mu::Str> names;
	for (const auto& [name, _] : templates) {
		names.push_back(name);
	}
	std::sort(names.begin(), names.end());
	return names;
}

mu::Vec<mu::Str> shell_aircraft_names(const World& world) { return _names(world.aircraft_templates); }
mu::Vec<mu::Str> shell_scenery_names(const World& world) { return _names(world.scenery_templates); }

// Escape in the others leads back to one of these
static bool _is_root(ShellScreen screen) {
	return screen == ShellScreen::MAIN || screen == ShellScreen::LESSONS || screen == ShellScreen::MODES || screen == ShellScreen::PAUSE || screen == ShellScreen::RESULT;
}

static void _enable(World& world) {
	auto& self = world.shell;
	if (!self.enabled) {
		self.enabled = true;
		self.in_flight = world.camera.aircraft != nullptr || world.vehicle.id != 0;
		if (!self.setup_is_flown) { // else it's of the command line
			self.setup = flight_setup_default(world);
		}
	}
}

static void _prepare(World& world, ShellScreen screen) {
	auto& self = world.shell;
	const bool was_race = self.setup.mode == FlightMode::RACE, was_lesson = self.setup.mode == FlightMode::LESSON;
	switch (screen) {
	case ShellScreen::MAIN: case ShellScreen::LESSONS: case ShellScreen::MODES: case ShellScreen::NEW_FLIGHT:
		self.setup.mode = FlightMode::FREE;
		break;
	case ShellScreen::NETWORK:
		self.setup.mode = FlightMode::FREE;
		[[fallthrough]];
	case ShellScreen::PLAYERS:
		if (self.network.user_name.empty()) {
			self.network = hook_network_form();
		}
		break;
	case ShellScreen::AIR_COMBAT:        self.setup.mode = FlightMode::COMBAT; break;
	case ShellScreen::ENDURANCE:         self.setup.mode = FlightMode::ENDURANCE; break;
	case ShellScreen::INTERCEPT:         self.setup.mode = FlightMode::INTERCEPT; break;
	case ShellScreen::CLOSE_AIR_SUPPORT: self.setup.mode = FlightMode::CLOSE_AIR_SUPPORT; break;
	case ShellScreen::GROUND_TO_AIR:     self.setup.mode = FlightMode::GROUND_TO_AIR; break;
	case ShellScreen::AIR_RACE:          self.setup.mode = FlightMode::RACE; break;
	case ShellScreen::LANDING:           self.setup.mode = FlightMode::LANDING; break;
	case ShellScreen::OPEN:
		self.files.clear();
		_add_files(self.files, assets_path("mission"), "");
		if (const auto dir = _flights_dir(world); !dir.empty()) {
			_add_files(self.files, dir, OWN_FLIGHT);
		}
		self.records.clear();
		for (const auto& file : self.files) {
			self.records.push_back(hook_flight_record(world, _file_path(world, file)));
		}
		self.file_name = self.files.empty() ? mu::Str() : self.files[0];
		break;
	case ShellScreen::SAVE:
		self.file_name = world.scenery.scenery_template.name;
		break;
	case ShellScreen::SUPPLY:
		if (self.setup_is_flown && self.setup.player.loadout.is_custom) {
			self.supply = self.setup.player.loadout; // as he took off
			self.supply.fuel = 100;
		} else if (const int player = player_index(world); player != -1) {
			self.supply = supply_usual(world, player);
		}
		break;
	case ShellScreen::CONTROLS:
		self.assignment = world.input.assignment;
		self.capture = {};
		break;
	case ShellScreen::OPTIONS:
		quick_settings_end(world);
		break;
	case ShellScreen::MAP:
		self.map.scale = 0;
		break;
	default: break;
	}
	if (was_race && self.setup.mode != FlightMode::RACE) { // its field has little for the others
		self.setup.scenery = flight_setup_default(world).scenery;
		self.setup.player.start = world.settings.default_start;
	}
	if (was_lesson && self.setup.mode != FlightMode::LESSON) { // nobody has chosen that aircraft
		self.setup = flight_setup_default(world);
	}
}

void shell_open(World& world, ShellScreen screen) {
	auto& self = world.shell;
	_enable(world);
	if (screen <= ShellScreen::OPEN || screen == ShellScreen::NETWORK) { // about the next flight
		self.in_flight = false;
	}
	if (screen == self.screen) {
		return;
	}
	if (!shell_is_open(self)) {
		self.was_paused = world.sim.paused;
		menus_close(world);
		world.network.chat.is_open = false; // it would take the keys
	}
	input_release_all(world);
	if (screen == ShellScreen::MAP) {
		self.map.opened_from = shell_is_open(self) ? self.screen : self.in_flight ? ShellScreen::PAUSE : ShellScreen::MAIN;
		self.map.came_from = self.came_from;
	}
	if (!_is_root(screen) && !_is_root(self.screen)) {
		self.came_from = self.in_flight ? ShellScreen::PAUSE : ShellScreen::MAIN;
	} else if (_is_root(self.screen)) {
		self.came_from = self.screen;
	}
	self.screen = screen;
	self.tab = 0;
	self.error.clear();
	self.ui.search.clear();
	_prepare(world, screen);
	if (self.in_flight) {
		world.sim.paused = !hook_network_state(world).plays;
	}
}

static void _close(World& world) {
	world.shell.screen = ShellScreen::NONE;
	world.shell.error.clear();
	world.sim.paused = false;
	input_release_all(world);
}

void shell_back(World& world) {
	auto& self = world.shell;
	switch (self.screen) {
	case ShellScreen::NONE: case ShellScreen::MAIN: break;
	case ShellScreen::LESSONS: case ShellScreen::MODES: shell_open(world, ShellScreen::MAIN); break;
	case ShellScreen::PAUSE:  self.request = ShellRequest::END_FLIGHT; break;
	case ShellScreen::RESULT: self.request = ShellRequest::MAIN_MENU; break;
	case ShellScreen::SUPPLY: self.request = ShellRequest::RESUME; break;
	case ShellScreen::BRIEFING: {
		const auto chosen = self.file_name;
		shell_open(world, ShellScreen::OPEN);
		self.file_name = chosen.empty() ? self.file_name : chosen;
		break;
	}
	case ShellScreen::MAP:
		shell_open(world, self.map.opened_from);
		self.came_from = self.map.came_from;
		break;
	default:
		if (self.is_joining) {
			self.is_joining = false;
			hook_flight_end(world);
		}
		const auto error = self.screen == ShellScreen::OPTIONS ? config_save(world) : mu::Str();
		shell_open(world, self.came_from);
		if (!error.empty()) {
			mu::log_error("{}", error);
			self.error = error;
		}
	}
}

///////////////////////////// between two frames /////////////////////////////

static void _flight_began(World& world) {
	auto& self = world.shell;
	self.in_flight = true;
	self.demo_is_there = false;
	self.begin_time = world.sim.time;
	self.result_seen = 0;
	self.result_was_shown = false;
	_close(world);
}

static mu::Str _fly_setup(World& world) {
	world.flight_result = {};
	const auto& setup = world.shell.setup;
	return setup.mode == FlightMode::FREE || setup.mode == FlightMode::COMBAT ? flight_setup_begin(world, setup) : hook_mode_begin(world, setup);
}

static mu::Str _retry(World& world) {
	auto& self = world.shell;
	if (!self.opened_path.empty()) {
		return hook_flight_open(world, self.opened_path);
	}
	if (self.setup_is_flown) {
		return _fly_setup(world);
	}
	const int player = player_index(world);
	if (player == -1) {
		return "There is no aircraft";
	}
	aircraft_respawn(world, player);
	return {};
}

static void _remember_as_default(World& world) {
	const auto& setup = world.shell.setup;
	auto& settings = world.settings;
	if (setup.mode != FlightMode::RACE) {
		settings.default_scenery = setup.scenery;
		settings.default_start = setup.player.start;
	}
	settings.default_aircraft = setup.player.aircraft;
	settings.default_hour = setup.conditions.hour;
	settings.default_visibility = setup.conditions.visibility;
}

static void _network_flight_began(World& world) {
	auto& self = world.shell;
	flight_view_begin(world); // who joins comes from the main menu
	self.is_joining = false;
	self.setup_is_flown = false;
	self.opened_path.clear();
	_flight_began(world);
}

// the page about a mission, false if this one has nothing to read
static bool _briefing_open(World& world, mu::StrView path) {
	auto briefing = hook_mission_briefing(world, path);
	if (!briefing.is_there) {
		return false;
	}
	shell_open(world, ShellScreen::BRIEFING);
	auto& self = world.shell.briefing;
	self = {.data = std::move(briefing), .texture = self.texture};
	return true;
}

static void _request_handle(World& world, ShellRequest request) {
	auto& self = world.shell;
	if (request == ShellRequest::NONE) {
		return; // what went wrong the last time stays there to read
	}
	self.error.clear();
	switch (request) {
	case ShellRequest::NONE: break;
	case ShellRequest::LESSON:
		self.setup = flight_setup_lesson(world, self.setup.lesson);
		[[fallthrough]];
	case ShellRequest::FLY:
		self.error = _fly_setup(world);
		if (self.error.empty()) {
			self.setup_is_flown = true;
			self.opened_path.clear();
			if (self.setup.mode != FlightMode::LESSON) {
				_remember_as_default(world);
			}
			if (const auto error = config_save(world); !error.empty()) { // nobody ends a page, and the end of the game may be a crash
				mu::log_error("{}", error);
			}
			_flight_began(world);
		} else {
			self.demo_is_there = false; // some flights end when their field is there already
			self.setup = self.setup.mode == FlightMode::LESSON ? flight_setup_default(world) : self.setup;
		}
		break;
	case ShellRequest::RETRY:
		self.error = _retry(world);
		if (self.error.empty()) {
			_flight_began(world);
		}
		break;
	case ShellRequest::OPEN: {
		const auto path = _file_path(world, self.file_name);
		if (self.screen != ShellScreen::BRIEFING && _briefing_open(world, path)) {
			break;
		}
		self.error = hook_flight_open(world, path);
		if (self.error.empty()) {
			self.opened_path = path;
			self.setup_is_flown = false;
			_flight_began(world);
		}
		break;
	}
	case ShellRequest::REPLAY: {
		const bool paused = std::exchange(world.sim.paused, self.was_paused); // so the flight goes on after it
		self.error = hook_replay_begin(world);
		if (self.error.empty()) {
			_close(world);
		} else {
			world.sim.paused = paused;
		}
		break;
	}
	case ShellRequest::HOST:
		self.setup.mode = FlightMode::FREE;
		self.setup.drives.clear(); // that screen asks for an aircraft
		self.error = _fly_setup(world);
		self.demo_is_there = false;
		self.error = self.error.empty() ? hook_network_host(world, self.network) : self.error;
		if (self.error.empty()) {
			_network_flight_began(world);
		}
		break;
	case ShellRequest::JOIN:
		self.network.start = self.setup.player.start;
		self.error = hook_network_join(world, self.network);
		self.is_joining = self.error.empty();
		break;
	case ShellRequest::RESUME:
		_close(world);
		world.sim.paused = self.was_paused;
		break;
	case ShellRequest::END_FLIGHT:
		self.result_was_shown = true;
		shell_open(world, ShellScreen::RESULT);
		break;
	case ShellRequest::MAIN_MENU:
		hook_flight_end(world);
		self.in_flight = false;
		quick_settings_end(world);
		world.flight_result = {};
		shell_open(world, ShellScreen::MAIN);
		break;
	case ShellRequest::QUIT:
		signal_fire(world.signals.quit);
		break;
	}
}

// the aircraft that the user is about to choose, or some in formation, flies next to the menu
static void _demo_update(World& world) {
	auto& self = world.shell;
	const bool chooses = self.screen != ShellScreen::MAIN && self.screen != ShellScreen::LESSONS && self.screen != ShellScreen::MODES && self.screen != ShellScreen::OPTIONS && self.screen != ShellScreen::CONTROLS;
	const bool reads = self.screen == ShellScreen::BRIEFING;
	const auto& wanted = reads ? self.briefing.data.aircraft : chooses ? self.setup.player.aircraft : world.settings.default_aircraft;
	const auto* shown = templates_default(world.aircraft_templates, wanted);
	const int wingmen = chooses ? 0 : 2;
	const auto* aircraft = world.camera.aircraft;
	if (const auto it = world.scenery_templates.find(self.setup.scenery); (self.screen == ShellScreen::MAP || self.screen == ShellScreen::LANDING)
		&& it != world.scenery_templates.end() && it->first != world.scenery.scenery_template.name) {
		world.scenery.scenery_template = it->second; // both show what is there, and what flies beside the menu does it there from now on
		world.scenery.should_be_loaded = true;
		self.demo_is_there = false;
	}
	if (world.settings.realistic_flight != world.is_realistic && !net_is_client(world.network)) {
		// the next flight has what the user wants, and the page "Loading" shows what this one carries
		world.scenery.should_be_loaded = true;
		self.demo_is_there = false;
	}
	if (shown && (!aircraft || !self.demo_is_there || self.demo_wingmen != wingmen || aircraft->damage.destroyed
			|| aircraft->aircraft_template.short_name != shown->short_name)) {
		flight_demo_begin(world, shown->short_name, wingmen);
		self.demo_is_there = true;
		self.demo_wingmen = wingmen;
		if (self.setup.player.loadout.is_custom && chooses && !reads && world.camera.aircraft) {
			flight_loadout_apply(*world.camera.aircraft, self.setup.player.loadout);
		}
	}
	flight_conditions_apply(world, self.setup.conditions);
	world.sim.paused = !world.settings.opening_demo;

	constexpr float TURN_RATE = 0.12f, ABOVE = 0.12f; // radians/s, radians
	world.camera.pitch += world.settings.opening_demo ? TURN_RATE * (float) world.loop_timer.delta_time : 0;
	world.camera.yaw = ABOVE;
	world.camera.zoom_multiplier = wingmen > 0 ? 8 : 7;
}

void shell_begin(World& world, bool in_flight) {
	_enable(world);
	if (in_flight) {
		_flight_began(world);
	} else {
		shell_open(world, ShellScreen::MAIN);
	}
}

void shell_update(World& world) {
	auto& self = world.shell;
	_request_handle(world, std::exchange(self.request, ShellRequest::NONE));

	auto& events = world.events;
	if (events.quick_menu) {
		const bool opens = !self.quick_menu_is_open && !shell_is_open(self);
		menus_close(world);
		self.quick_menu_is_open = opens;
	} else if (self.quick_menu_is_open && events.menu_digit) {
		quick_menu_choose(world, *events.menu_digit);
		events.menu_digit.reset();
	}
	if (events.supply && !shell_is_open(self)) {
		if (const auto why_not = hook_supply(world).why_not; !why_not.empty()) {
			message_show(world, why_not);
		} else {
			shell_open(world, ShellScreen::SUPPLY);
		}
	}
	events.quick_menu = events.supply = false; // the simulation doesn't run in a pause and would leave them set

	if (!self.enabled) {
		return;
	}
	if (self.is_joining) {
		if (const auto state = hook_network_state(world); state.plays) {
			_network_flight_began(world);
		} else if (!state.joins) {
			self.is_joining = false;
			self.error = state.error;
		}
	}
	if (!self.in_flight) {
		_demo_update(world);
	} else if (!shell_is_open(self) && !self.result_was_shown && world.flight_result.outcome != FlightOutcome::NONE) {
		constexpr double SECONDS = 4; // to see what happened
		self.result_seen = self.result_seen == 0 ? world.sim.time : self.result_seen;
		if (world.sim.time - self.result_seen > SECONDS) {
			_request_handle(world, ShellRequest::END_FLIGHT);
		}
	}
}

///////////////////////////// events and frames /////////////////////////////

void shell_leave_picture(World& world) {
	const bool ends_replay = world.replay.is_on, is_of_file = world.replay.is_of_file;
	replay_stop(world);
	if (is_of_file) { // there is no flight behind it
		world.shell.request = ShellRequest::MAIN_MENU;
		return;
	}
	shell_open(world, ends_replay ? ShellScreen::RESULT : ShellScreen::PAUSE);
}

bool shell_handle_event(World& world, const SDL_Event& event) {
	auto& self = world.shell;
	const bool is_escape = event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE;
	if (!shell_is_open(self)) {
		if (self.enabled && is_escape && !event.key.repeat && menu_shown(world).rows.empty()) {
			shell_leave_picture(world);
			return true;
		}
		return false;
	}
	if (is_escape && !event.key.repeat && !self.ui.takes_escape) {
		shell_back(world);
	}
	switch (event.type) {
	case SDL_EVENT_KEY_DOWN:
		return event.key.key != SDLK_F11; // full screen works everywhere
	case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_WHEEL: case SDL_EVENT_JOYSTICK_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		return true;
	default:
		return false;
	}
}

void shell_before_imgui_frame(World& world) {
	auto& self = world.shell;
	auto& io = ImGui::GetIO();
	constexpr ImGuiConfigFlags NAVIGATION = ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
	if (!shell_is_open(self)) {
		io.ConfigFlags &= ~NAVIGATION; // the keys fly, they mustn't move through the debug windows
		return;
	}
	ui_scale_update(world);
	io.ConfigFlags |= world.headless ? ImGuiConfigFlags_NavEnableKeyboard : NAVIGATION;
}

void shell_draw(World& world) {
	auto& self = world.shell;
	if (!shell_is_open(self)) {
		return;
	}
	const auto& info = SCREENS[(int) self.screen];
	ui_begin(self.ui);
	const auto& mission = self.briefing.data.title;
	const char* title = self.screen == ShellScreen::BRIEFING && !mission.empty() ? mission.c_str() : info.title;
	ui_panel_begin(self.ui, info.name, title, info.from, info.to, info.has_footer);
	info.draw(world);
	ui_panel_end(self.ui, info.has_footer);
	ui_end(self.ui);
}

void shell_frame_without_picture(World& world) {
	sys::imgui_rendering_begin(world);
	shell_draw(world);
	ImGui::EndFrame();
}

bool shell_shows_demo(const World& world) {
	return shell_is_open(world.shell) && !world.shell.in_flight;
}

bool shell_hides_picture(const World& world) {
	const auto& info = SCREENS[(int) world.shell.screen];
	return shell_is_open(world.shell) && info.from == glm::vec2{0, 0} && info.to == glm::vec2{1, 1};
}

glm::vec2 shell_picture_center(const World& world) {
	// in the middle of what the menu leaves free
	return shell_shows_demo(world) ? glm::vec2{SCREENS[(int) world.shell.screen].to.x, 0} : glm::vec2{0, 0};
}

///////////////////////////// quick configuration /////////////////////////////

struct QuickSetting {
	const char* name;
	bool* (*place)(Settings&);
};

#define PLACE(member) +[](Settings& self) { return &self.member; }

// keys 4 to 9, after the three qualities
static const QuickSetting QUICK_SETTINGS[] = {
	{"SHADOWS",          PLACE(rendering.shadows)},
	{"CLOUDS",           PLACE(rendering.clouds)},
	{"FOG",              PLACE(rendering.fog_enabled)},
	{"INSTRUMENT PANEL", PLACE(hud.panel)},
	{"SIMPLE HUD",       PLACE(hud.simple)},
	{"HUD OUTSIDE TOO",  PLACE(hud.always)},
};

Menu quick_menu(const World& world) {
	Menu menu { .title = "QUICK CONFIG" };
	menu.rows = {"1 LOW GRAPHICS", "2 MEDIUM GRAPHICS", "3 HIGH GRAPHICS"};
	for (const auto& setting : QUICK_SETTINGS) {
		const bool is_on = *setting.place(const_cast<Settings&>(world.settings));
		menu.rows.push_back(mu::str_format("{} {}: {}", menu.rows.size() + 1, setting.name, is_on ? "ON" : "OFF"));
	}
	menu.rows.push_back("0 CLOSE");
	return menu;
}

void quick_menu_choose(World& world, int digit) {
	auto& self = world.shell;
	if (digit == 0) {
		self.quick_menu_is_open = false;
		return;
	}
	if (!self.settings_before) {
		self.settings_before = world.settings;
	}
	if (digit <= 3) {
		settings_set_graphics(world.settings, (GraphicsQuality) (digit - 1));
	} else if (const int i = digit - 4; i < (int) std::size(QUICK_SETTINGS)) {
		auto& setting = *QUICK_SETTINGS[i].place(world.settings);
		setting = !setting;
	}
}

void quick_settings_end(World& world) {
	auto& before = world.shell.settings_before;
	if (before) {
		world.settings.rendering = before->rendering;
		before->hud.radar_altitude_min = world.settings.hud.radar_altitude_min; // a rule, maybe of a server
		world.settings.hud = before->hud;
		before.reset();
	}
}
