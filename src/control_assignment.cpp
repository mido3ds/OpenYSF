#include "world.h"

#include <filesystem>

///////////////////////////// functions /////////////////////////////

// All the names of ctlassign.cfg. To give one a job point it to a member of Events, and read that in the simulation or camera.
static const ButtonFunction BUTTON_FUNCTIONS[] = {
	{"ELEVATORUP",        &Events::stick_back,            ButtonFunction::LEVEL},
	{"ELEVATORNEUTRAL",   &Events::elevator_center,       ButtonFunction::ONCE},
	{"ELEVATORDOWN",      &Events::stick_front,           ButtonFunction::LEVEL},
	{"AILERONLEFT",       &Events::stick_left,            ButtonFunction::LEVEL},
	{"AILERONNEUTRAL",    &Events::aileron_center,        ButtonFunction::ONCE},
	{"AILERONRIGHT",      &Events::stick_right,           ButtonFunction::LEVEL},
	{"RUDDERLEFT",        &Events::rudder_left,           ButtonFunction::LEVEL},
	{"RUDDERCENTER",      &Events::rudder_center,         ButtonFunction::ONCE},
	{"RUDDERRIGHT",       &Events::rudder_right,          ButtonFunction::LEVEL},
	{"TRIMUP",            &Events::trim_up,               ButtonFunction::LEVEL},
	{"TRIMDOWN",          &Events::trim_down,             ButtonFunction::LEVEL},
	{"AUTOTRIM",          &Events::trim_by_stick,         ButtonFunction::ONCE},
	{"SENSITIVITYUP",     &Events::sensitivity_up,        ButtonFunction::ONCE},
	{"SENSITIVITYDOWN",   &Events::sensitivity_down,      ButtonFunction::ONCE},
	{"CYCLESENSITIVITY",  &Events::sensitivity_cycle,     ButtonFunction::ONCE},

	{"THROTTLEUP",        &Events::throttle_increase,     ButtonFunction::LEVEL},
	{"THROTTLEDOWN",      &Events::throttle_decrease,     ButtonFunction::LEVEL},
	{"THROTTLEUPHALF",    &Events::throttle_half_step_up, ButtonFunction::ONCE},
	{"THROTTLEDOWNHALF",  &Events::throttle_half_step_down, ButtonFunction::ONCE},
	{"THROTTLEMAX",       &Events::throttle_to_max,       ButtonFunction::ONCE},
	{"THROTTLEIDLE",      &Events::throttle_to_idle,      ButtonFunction::ONCE},
	{"AFTERBURNER",       &Events::afterburner_toggle,    ButtonFunction::ONCE},
	{"REVERSETHRUST",     &Events::reverser_toggle,       ButtonFunction::ONCE},
	{"NOZZLEUP",          &Events::nozzle_to_cruise,      ButtonFunction::ONCE},
	{"NOZZLEDOWN",        &Events::nozzle_to_vertical,    ButtonFunction::ONCE},
	{"PROPFORWARD"},
	{"PROPBACKWARD"},

	{"VGWEXTEND",         &Events::variable_wing_extend,  ButtonFunction::ONCE},
	{"VGWRETRACT",        &Events::variable_wing_retract, ButtonFunction::ONCE},
	{"LANDINGGEAR",       &Events::landing_gear_toggle,   ButtonFunction::ONCE},
	{"FLAP",              &Events::flap_toggle,           ButtonFunction::ONCE},
	{"FLAPUP",            &Events::flap_step_up,          ButtonFunction::ONCE},
	{"FLAPDOWN",          &Events::flap_step_down,        ButtonFunction::ONCE},
	{"FLAPFULLUP",        &Events::flap_to_up,            ButtonFunction::ONCE},
	{"FLAPFULLDOWN",      &Events::flap_to_down,          ButtonFunction::ONCE},
	{"SPOILERBRAKE",      &Events::brake,                 ButtonFunction::ONCE},
	{"SPOILER",           &Events::spoiler_toggle,        ButtonFunction::ONCE},
	{"SPOILEREXTEND",     &Events::spoiler_extend,        ButtonFunction::ONCE},
	{"SPOILERRETRACT",    &Events::spoiler_retract,       ButtonFunction::ONCE},
	{"SPOILERHOLD",       &Events::spoiler_extend,        ButtonFunction::ONCE, &Events::spoiler_retract},
	{"BRAKEONOFF",        &Events::wheel_brake_toggle,    ButtonFunction::ONCE},
	{"BRAKEHOLD",         &Events::wheel_brake_on,        ButtonFunction::ONCE, &Events::wheel_brake_off},
	{"BOMBBAYDOOR",       &Events::bomb_bay_toggle,       ButtonFunction::ONCE},
	{"TOGGLEALLDOOR",     &Events::doors_toggle,          ButtonFunction::ONCE},
	{"TOGGLELEFTDOOR",    &Events::left_door_toggle,      ButtonFunction::ONCE},
	{"TOGGLERIGHTDOOR",   &Events::right_door_toggle,     ButtonFunction::ONCE},
	{"TOGGLEREARDOOR",    &Events::rear_door_toggle,      ButtonFunction::ONCE},
	{"TOGGLELIGHT",       &Events::lights_toggle,         ButtonFunction::ONCE},
	{"TOGGLENAVLIGHT",    &Events::nav_lights_toggle,     ButtonFunction::ONCE},
	{"TOGGLEBEACON",      &Events::beacon_toggle,         ButtonFunction::ONCE},
	{"TOGGLESTROBE",      &Events::strobe_toggle,         ButtonFunction::ONCE},
	{"TOGGLELANDINGLIGHT", &Events::landing_lights_toggle, ButtonFunction::ONCE},

	{"TURRETLEFT",        &Events::turret_left,           ButtonFunction::LEVEL},
	{"TURRETRIGHT",       &Events::turret_right,          ButtonFunction::LEVEL},
	{"TURRETUP",          &Events::turret_up,             ButtonFunction::LEVEL},
	{"TURRETDOWN",        &Events::turret_down,           ButtonFunction::LEVEL},
	{"TURRETNEUTRAL",     &Events::turret_center,         ButtonFunction::ONCE},
	{"FIREWEAPON",        &Events::fire_weapon,           ButtonFunction::LEVEL},
	{"FIREGUN",           &Events::fire_gun,              ButtonFunction::LEVEL},
	{"FIREAAM",           &Events::fire_aam,              ButtonFunction::ONCE},
	{"FIREAGM",           &Events::fire_agm,              ButtonFunction::ONCE},
	{"FIREROCKET",        &Events::fire_rocket,           ButtonFunction::ONCE},
	{"DROPBOMB",          &Events::drop_bomb,             ButtonFunction::ONCE},
	{"DISPENSEFLARE",     &Events::dispense_flare,        ButtonFunction::ONCE},
	{"SMOKE",             &Events::smoke,                 ButtonFunction::LEVEL},
	{"CYCLESMOKESELECTOR", &Events::smoke_selector_cycle, ButtonFunction::ONCE},
	{"SELECTWEAPON",      &Events::select_weapon,         ButtonFunction::ONCE},
	{"RADAR",             &Events::radar_range_cycle,     ButtonFunction::ONCE},
	{"RADARRANGEUP",      &Events::radar_range_up,        ButtonFunction::ONCE},
	{"RADARRANGEDOWN",    &Events::radar_range_down,      ButtonFunction::ONCE},

	{"COCKPITVIEW",       &Events::cockpit_cycle,         ButtonFunction::ONCE_CAMERA},
	{"OUTSIDEPLAYERVIEW", &Events::outside_cycle,         ButtonFunction::ONCE_CAMERA},
	{"OUTSIDEPLAYERVIEW2", &Events::outside_angle_toggle, ButtonFunction::ONCE_CAMERA},
	{"OUTSIDEPLAYERVIEW3", &Events::outside_relative,     ButtonFunction::ONCE_CAMERA},
	{"CONTROLTOWERVIEW",  &Events::tower_cycle,           ButtonFunction::ONCE_CAMERA},
	{"VIEWZOOM",          &Events::zoom_in,               ButtonFunction::ONCE_CAMERA},
	{"VIEWMOOZ",          &Events::zoom_out,              ButtonFunction::ONCE_CAMERA},
	{"LOOKFORWARD",       &Events::look_forward,          ButtonFunction::LEVEL},
	{"LOOKRIGHT",         &Events::look_right,            ButtonFunction::LEVEL},
	{"LOOKLEFT",          &Events::look_left,             ButtonFunction::LEVEL},
	{"LOOKBACK",          &Events::look_back,             ButtonFunction::LEVEL},
	{"LOOKUP",            &Events::look_up,               ButtonFunction::LEVEL},
	{"LOOKDOWN",          &Events::look_down,             ButtonFunction::LEVEL},
	{"COMPUTERAIRPLANEVIEW", &Events::computer_cycle,     ButtonFunction::ONCE_CAMERA},
	{"WEAPONVIEW",        &Events::weapon_view,           ButtonFunction::ONCE_CAMERA},
	{"ILSVIEW",           &Events::ils_cycle,             ButtonFunction::ONCE_CAMERA},
	{"GHOSTVIEW",         &Events::observer_view,         ButtonFunction::ONCE_CAMERA},
	{"CHANGEAIRPLANE",    &Events::view_target_cycle,     ButtonFunction::ONCE_CAMERA},

	{"PAUSESIMULATION",   &Events::pause_toggle,          ButtonFunction::ONCE},
	{"ILS",               &Events::nav_switch,            ButtonFunction::ONCE},
	{"VELOCITYINDICATOR", &Events::velocity_vector_toggle, ButtonFunction::ONCE},
	{"CHANGEHUDCOLOR",    &Events::hud_color_cycle,       ButtonFunction::ONCE},
	{"ROTATEVORLEFT",     &Events::obs_left,              ButtonFunction::LEVEL},
	{"ROTATEVORRIGHT",    &Events::obs_right,             ButtonFunction::LEVEL},
	{"OPENVORMENU",       &Events::nav_menu,              ButtonFunction::ONCE},
	{"OPENADFMENU",       &Events::adf_menu,              ButtonFunction::ONCE},
	{"OPENAUTOPILOTMENU", &Events::autopilot_menu,        ButtonFunction::ONCE},
	{"OPENRADIOCOMMMENU", &Events::radio_menu,            ButtonFunction::ONCE},
	{"OPENSUBWINDOWMENU", &Events::sub_window_menu,       ButtonFunction::ONCE_CAMERA},
	{"OPENSUPPLYDLG",     &Events::supply,                ButtonFunction::ONCE},
	{"INFLIGHTCFG",       &Events::quick_menu,            ButtonFunction::ONCE},
	{"INFLTMESSAGE",      &Events::chat,                  ButtonFunction::ONCE},
};

// shortcut: nobody documents which end of a lever is which, a lever that is pulled back brakes and extends here.
// Compare to YSFLIGHT with a throttle quadrant, until then REV in ctlassign.cfg turns one around.
static const AxisFunction AXIS_FUNCTIONS[] = {
	{"AILERON",      &Events::aileron_axis,        AxisFunction::STICK},
	{"ELEVATOR",     &Events::elevator_axis,       AxisFunction::STICK},
	{"RUDDER",       &Events::rudder_axis,         AxisFunction::STICK},
	{"TURRETHDG",    &Events::turret_heading_axis, AxisFunction::STICK},
	{"TURRETPCH",    &Events::turret_pitch_axis,   AxisFunction::STICK},
	{"POVX",         &Events::look_x_axis,         AxisFunction::STICK},
	{"POVX180",      &Events::look_x_180_axis,     AxisFunction::STICK},
	{"POVY",         &Events::look_y_axis,         AxisFunction::STICK},
	{"THROTTLE",     &Events::throttle_lever,      AxisFunction::LEVER_FRONT},
	{"FLAP",         &Events::flap_lever,          AxisFunction::LEVER},
	{"LANDINGGEAR",  &Events::gear_lever,          AxisFunction::LEVER},
	{"NOZZLE",       &Events::nozzle_lever,        AxisFunction::LEVER},
	{"VGW",          &Events::variable_wing_lever, AxisFunction::LEVER},
	{"SPOILERBRAKE", &Events::spoiler_brake_lever, AxisFunction::LEVER},
	{"SPOILER",      &Events::spoiler_lever,       AxisFunction::LEVER},
	{"BRAKE",        &Events::brake_lever,         AxisFunction::LEVER},
	{"TRIM",         &Events::trim_lever,          AxisFunction::LEVER_CENTER},
	{"PROPELLER"},
};

const ButtonFunction* button_function_find(mu::StrView name) {
	for (const auto& function : BUTTON_FUNCTIONS) {
		if (name == function.name) {
			return &function;
		}
	}
	return nullptr;
}

const AxisFunction* axis_function_find(mu::StrView name) {
	for (const auto& function : AXIS_FUNCTIONS) {
		if (name == function.name) {
			return &function;
		}
	}
	return nullptr;
}

void events_clear_once(Events& self) {
	for (const auto& function : BUTTON_FUNCTIONS) {
		if (function.event && function.kind == ButtonFunction::ONCE) {
			self.*function.event = false;
		}
		if (function.released) {
			self.*function.released = false;
		}
	}
	for (const auto& function : AXIS_FUNCTIONS) {
		if (function.event && function.kind != AxisFunction::STICK) {
			(self.*function.event).reset();
		}
	}
	self.mouse_dx = self.mouse_dy = self.turret_mouse_dx = self.turret_mouse_dy = 0;
	self.respawn = false;
	self.menu_digit.reset();
}

void events_clear_once_camera(Events& self) {
	for (const auto& function : BUTTON_FUNCTIONS) {
		if (function.event && function.kind == ButtonFunction::ONCE_CAMERA) {
			self.*function.event = false;
		}
	}
	self.observer_mouse_dx = self.observer_mouse_dy = 0;
}

///////////////////////////// file /////////////////////////////

struct KeyName {
	const char* name;
	SDL_Keycode keys[2]; // the second is 0 if there is only one
};

// "List of KeyCodes" of ctlassign.cfg. Digits and letters are their own names.
static const KeyName KEY_NAMES[] = {
	{"SPACE",       {SDLK_SPACE}},
	{"ESC",         {SDLK_ESCAPE}},
	{"F1",  {SDLK_F1}},  {"F2",  {SDLK_F2}},  {"F3",  {SDLK_F3}},  {"F4",  {SDLK_F4}},
	{"F5",  {SDLK_F5}},  {"F6",  {SDLK_F6}},  {"F7",  {SDLK_F7}},  {"F8",  {SDLK_F8}},
	{"F9",  {SDLK_F9}},  {"F10", {SDLK_F10}}, {"F11", {SDLK_F11}}, {"F12", {SDLK_F12}},
	{"CAPSLOCK",    {SDLK_CAPSLOCK}},
	{"SCROLLLOCK",  {SDLK_SCROLLLOCK}},
	{"NUMLOCK",     {SDLK_NUMLOCKCLEAR}},
	{"PAUSEBREAK",  {SDLK_PAUSE}},
	{"BS",          {SDLK_BACKSPACE}},
	{"TAB",         {SDLK_TAB}},
	{"ENTER",       {SDLK_RETURN}},
	{"SHIFT",       {SDLK_LSHIFT, SDLK_RSHIFT}},
	{"CTRL",        {SDLK_LCTRL, SDLK_RCTRL}},
	{"INS",         {SDLK_INSERT}},
	{"DEL",         {SDLK_DELETE}},
	{"HOME",        {SDLK_HOME}},
	{"END",         {SDLK_END}},
	{"PAGEUP",      {SDLK_PAGEUP}},
	{"PAGEDOWN",    {SDLK_PAGEDOWN}},
	{"UP",          {SDLK_UP}},
	{"DOWN",        {SDLK_DOWN}},
	{"LEFT",        {SDLK_LEFT}},
	{"RIGHT",       {SDLK_RIGHT}},
	{"TILDA",       {SDLK_BACKQUOTE}},
	{"MINUS",       {SDLK_MINUS}},
	{"PLUS",        {SDLK_EQUALS, SDLK_PLUS}}, // on the same key of US keyboards, but not of others
	{"LBRACKET",    {SDLK_LEFTBRACKET}},
	{"RBRACKET",    {SDLK_RIGHTBRACKET}},
	{"BACKSLASH",   {SDLK_BACKSLASH}},
	{"SEMICOLON",   {SDLK_SEMICOLON}},
	{"SINGLEQUOTE", {SDLK_QUOTE}},
	{"COMMA",       {SDLK_COMMA}},
	{"DOT",         {SDLK_PERIOD}},
	{"SLASH",       {SDLK_SLASH}},
	{"TEN0", {SDLK_KP_0}}, {"TEN1", {SDLK_KP_1}}, {"TEN2", {SDLK_KP_2}}, {"TEN3", {SDLK_KP_3}}, {"TEN4", {SDLK_KP_4}},
	{"TEN5", {SDLK_KP_5}}, {"TEN6", {SDLK_KP_6}}, {"TEN7", {SDLK_KP_7}}, {"TEN8", {SDLK_KP_8}}, {"TEN9", {SDLK_KP_9}},
	{"TENDOT",      {SDLK_KP_PERIOD}},
	{"TENSLASH",    {SDLK_KP_DIVIDE}},
	{"TENSTAR",     {SDLK_KP_MULTIPLY}},
	{"TENMINUS",    {SDLK_KP_MINUS}},
	{"TENPLUS",     {SDLK_KP_PLUS}},
	{"TENENTER",    {SDLK_KP_ENTER}},
};

// What assets/document/control.html describes, but C: there it's the sensitivity as well as the rudder. And flares, that it
// forgets, are on the key of the ctlassign.cfg that comes with YSFLIGHT.
// Those that BUTTON_FUNCTIONS has no event for do nothing yet.
constexpr mu::StrView DEFAULT_ASSIGNMENT = R"(
AXS 0 0 AILERON
AXS 0 1 ELEVATOR
AXS 0 2 THROTTLE
AXS 0 3 RUDDER
AXS M 0 TURRETHDG
AXS M 1 TURRETPCH
TRG 0 0 FIREWEAPON
TRG 0 1 SELECTWEAPON
TRG 0 2 RADAR
TRG M 0 FIREWEAPON
TRG M 1 SELECTWEAPON
KEY SPACE FIREWEAPON
KEY 2 SELECTWEAPON
KEY 3 RADAR
KEY 4 DISPENSEFLARE
KEY INS TRIMDOWN
KEY DEL TRIMUP
KEY T AUTOTRIM
KEY E SENSITIVITYUP
KEY COMMA CYCLESENSITIVITY
KEY Q THROTTLEUP
KEY A THROTTLEDOWN
KEY TAB AFTERBURNER
KEY PAGEUP NOZZLEUP
KEY PAGEDOWN NOZZLEDOWN
KEY DOT REVERSETHRUST
KEY G LANDINGGEAR
KEY F FLAP
KEY W FLAPUP
KEY S FLAPDOWN
KEY B SPOILERBRAKE
KEY SEMICOLON TOGGLEALLDOOR
KEY I TOGGLELIGHT
KEY Z RUDDERLEFT
KEY X RUDDERCENTER
KEY C RUDDERRIGHT
KEY 1 BOMBBAYDOOR
KEY F1 COCKPITVIEW
KEY F2 OUTSIDEPLAYERVIEW
KEY F7 OUTSIDEPLAYERVIEW2
KEY F8 CONTROLTOWERVIEW
KEY F3 COMPUTERAIRPLANEVIEW
KEY F4 WEAPONVIEW
KEY F9 CHANGEAIRPLANE
KEY F10 GHOSTVIEW
KEY U LOOKFORWARD
KEY K LOOKRIGHT
KEY H LOOKLEFT
KEY M LOOKBACK
KEY J LOOKUP
KEY N LOOKDOWN
KEY WHEELUP VIEWZOOM
KEY WHEELDOWN VIEWMOOZ
KEY PAUSEBREAK PAUSESIMULATION
KEY V VELOCITYINDICATOR
KEY 9 CHANGEHUDCOLOR
KEY L OPENVORMENU
KEY 7 ROTATEVORLEFT
KEY 8 ROTATEVORRIGHT
KEY HOME OPENSUPPLYDLG
KEY CTRL INFLIGHTCFG
KEY BS OPENAUTOPILOTMENU
KEY ENTER OPENRADIOCOMMMENU
KEY F12 INFLTMESSAGE
KEY O OPENSUBWINDOWMENU
DZAIL2 0.03
DZELV2 0.03
DZRUD2 0.03
HATSW TRUE
)";

// how the file calls a key, empty if it has no name for it
static mu::Str _key_word(int code) {
	if (code < 128 && isalnum(code)) {
		return mu::Str(1, (char) toupper(code));
	}
	for (const auto& name : KEY_NAMES) {
		if (code != 0 && (name.keys[0] == code || name.keys[1] == code)) {
			return name.name;
		}
	}
	return {};
}

// -1 if it isn't one
static int _parse_device(mu::StrView str) {
	if (str == "M") {
		return INPUT_MOUSE;
	}
	return str.size() == 1 && str[0] >= '0' && str[0] <= '7' ? str[0] - '0' : -1;
}

// -1 if it isn't a number from 0 to max
static int _parse_number(const mu::Str& str, int max) {
	char* end;
	const long number = strtol(str.c_str(), &end, 10);
	return !str.empty() && *end == '\0' && number >= 0 && number <= max ? number : -1;
}

static void _assign_key(ControlAssignment& self, mu::StrView key, const ButtonFunction* function, bool& ok) {
	if (key.size() == 1 && isalnum((unsigned char) key[0])) {
		self.buttons.push_back({.device = INPUT_KEYBOARD, .code = tolower((unsigned char) key[0]), .function = function});
	} else if (key == "WHEELUP" || key == "WHEELDOWN") {
		self.buttons.push_back({.device = INPUT_WHEEL, .code = key == "WHEELUP" ? 1 : -1, .function = function});
	} else {
		ok = false;
		for (const auto& name : KEY_NAMES) {
			if (key != name.name) {
				continue;
			}
			ok = true;
			for (const auto code : name.keys) {
				if (code != 0) {
					self.buttons.push_back({.device = INPUT_KEYBOARD, .code = code, .function = function});
				}
			}
		}
	}
}

// what is wrong with the line is up to the user, false if something is
static bool _assign_line(ControlAssignment& self, const mu::Vec<mu::Str>& words) {
	const auto& keyword = words[0];
	const size_t count = words.size();

	if (keyword == "VER") {
		return true;
	}

	if (keyword == "KEY" && count == 3) {
		if (words[2] == "NULL") {
			return true;
		}
		const auto* function = button_function_find(words[2]);
		bool ok = function != nullptr;
		if (ok) {
			_assign_key(self, words[1], function, ok);
		}
		return ok;
	}

	if (keyword == "TRG" && count == 4) {
		const int device = _parse_device(words[1]), button = _parse_number(words[2], 31);
		const auto* function = button_function_find(words[3]);
		if (device == -1 || button == -1 || (function == nullptr && words[3] != "NULL")) {
			return false;
		}
		if (function) {
			self.buttons.push_back({.device = device, .code = button, .function = function});
		}
		return true;
	}

	if (keyword == "AXS" && (count == 4 || (count == 5 && words[4] == "REV"))) {
		const int device = _parse_device(words[1]), axis = _parse_number(words[2], 5);
		const auto* function = axis_function_find(words[3]);
		if (device == -1 || axis == -1 || (function == nullptr && words[3] != "NULL")) {
			return false;
		}
		if (function) {
			self.axes.push_back({.device = device, .axis = axis, .function = function, .reversed = count == 5});
		}
		return true;
	}

	if (keyword == "HATSW" && count == 2 && (words[1] == "TRUE" || words[1] == "FALSE")) {
		self.hat_looks_around = words[1] == "TRUE";
		return true;
	}

	for (const auto& [name, dead_zone] : {std::pair{"DZAIL2", &self.dead_zone_aileron}, {"DZELV2", &self.dead_zone_elevator}, {"DZRUD2", &self.dead_zone_rudder}}) {
		if (keyword == name && count == 2) {
			char* end;
			const float value = strtof(words[1].c_str(), &end);
			if (*end != '\0' || !(value >= 0 && value < 1)) {
				return false;
			}
			*dead_zone = value;
			return true;
		}
	}
	return false;
}

ControlAssignment control_assignment_from_str(mu::StrView str, mu::StrView file_path) {
	ControlAssignment self {};

	int line_number = 0;
	while (!str.empty()) {
		const size_t end = std::min(str.find('\n'), str.size());
		const auto line = str.substr(0, end);
		str.remove_prefix(std::min(end + 1, str.size()));
		line_number++;

		mu::Vec<mu::Str> words;
		bool in_word = false;
		for (const char c : line) {
			if (isspace((unsigned char) c)) {
				in_word = false;
			} else {
				if (!in_word) {
					words.emplace_back();
				}
				words.back() += c;
				in_word = true;
			}
		}

		if (words.empty() || words[0] == "REM") {
			continue;
		}
		if (words[0] == "END") {
			break;
		}
		if (!_assign_line(self, words)) {
			mu::log_warning("{}:{}: can't understand '{}', ignore it", file_path, line_number, line.substr(0, 80));
		}
	}

	for (const auto& [key, name] : {std::pair{SDLK_LEFT, "AILERONLEFT"}, {SDLK_RIGHT, "AILERONRIGHT"}, {SDLK_UP, "ELEVATORDOWN"}, {SDLK_DOWN, "ELEVATORUP"}}) {
		bool assigned = false;
		for (const auto& button : self.buttons) {
			assigned = assigned || (button.device == INPUT_KEYBOARD && button.code == key);
		}
		if (!assigned) {
			self.buttons.push_back({.device = INPUT_KEYBOARD, .code = key, .function = button_function_find(name)});
		}
	}
	return self;
}

mu::Str input_button_name(int device, int code) {
	if (device == INPUT_WHEEL) {
		return code > 0 ? "Wheel up" : "Wheel down";
	} else if (device == INPUT_MOUSE) {
		return code == 0 ? mu::Str("Mouse left") : code == 1 ? mu::Str("Mouse right") : code == 2 ? mu::Str("Mouse middle")
			: mu::str_format("Mouse {}", code + 1);
	} else if (device != INPUT_KEYBOARD) {
		return mu::str_format("Joy {} button {}", device + 1, code + 1);
	}
	const auto word = _key_word(code);
	if (word.empty() || word.size() == 1) {
		return word;
	}
	const mu::Str name = SDL_GetKeyName(code); // Left Shift
	return word == "SHIFT" ? "Shift" : word == "CTRL" ? "Ctrl" : name;
}

mu::Str input_axis_name(int device, int axis) {
	return device == INPUT_MOUSE ? mu::str_format("Mouse {}", axis == 0 ? "left and right" : "up and down")
		: mu::str_format("Joy {} axis {}", device + 1, axis + 1);
}

mu::Str control_assignment_to_str(const ControlAssignment& self) {
	mu::Str out;
	const auto device_name = [](int device) { return device == INPUT_MOUSE ? mu::Str("M") : mu::str_format("{}", device); };
	for (const auto& axis : self.axes) {
		mu::str_push(out, "AXS {} {} {}{}\n", device_name(axis.device), axis.axis, axis.function->name, axis.reversed ? " REV" : "");
	}
	mu::Vec<mu::Str> done; // Shift is two keys but one line
	for (const auto& button : self.buttons) {
		auto line = button.device == INPUT_KEYBOARD ? mu::str_format("KEY {} {}\n", _key_word(button.code), button.function->name)
			: button.device == INPUT_WHEEL ? mu::str_format("KEY {} {}\n", button.code > 0 ? "WHEELUP" : "WHEELDOWN", button.function->name)
			: mu::str_format("TRG {} {} {}\n", device_name(button.device), button.code, button.function->name);
		if (std::find(done.begin(), done.end(), line) == done.end()) {
			out += line;
			done.push_back(std::move(line));
		}
	}
	mu::str_push(out, "DZAIL2 {}\nDZELV2 {}\nDZRUD2 {}\nHATSW {}\n",
		self.dead_zone_aileron, self.dead_zone_elevator, self.dead_zone_rudder, self.hat_looks_around ? "TRUE" : "FALSE");
	return out;
}

ControlAssignment control_assignment_default(int joystick) {
	auto self = control_assignment_from_str(DEFAULT_ASSIGNMENT, "default keys");
	const auto move = [joystick](auto& items) {
		for (auto& item : items) {
			item.device = item.device == 0 ? joystick : item.device;
		}
	};
	move(self.axes);
	move(self.buttons);
	return self;
}

std::span<const ButtonFunction> button_functions() { return BUTTON_FUNCTIONS; }
std::span<const AxisFunction> axis_functions() { return AXIS_FUNCTIONS; }

ControlAssignment control_assignment_load(mu::StrView own_path) {
	const auto ysflight_path = assets_path("config/ctlassign.cfg");
	std::error_code err;
	for (const mu::Str path : {mu::Str(own_path), ysflight_path}) {
		if (path.empty() || !std::filesystem::is_regular_file(path.c_str(), err)) {
			continue;
		}
		auto self = control_assignment_from_str(mu::file_content_str(path.c_str()), path);
		if (self.buttons.size() > 4) { // more than the arrow keys
			mu::log_info("keys and joystick as in '{}'", path);
			return self;
		}
		mu::log_warning("'{}' gives no key a function, use the default ones", path);
	}
	return control_assignment_default();
}
