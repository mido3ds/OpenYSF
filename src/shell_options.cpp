#include "world.h"

#include <algorithm>

#include "config.h"
#include "shell.h"

///////////////////////////// options /////////////////////////////

static void _draw_screen(World& world) {
	auto& ui = world.shell.ui;
	auto& settings = world.settings;
	if (window_has_fullscreen() && ui_toggle(ui, "Full screen", settings.fullscreen)) {
		window_fullscreen_update(world);
	}
#ifndef __EMSCRIPTEN__
	ui_toggle(ui, "Remember the window", settings.remember_window);
#endif
	float percent = std::round(100 * settings.ui_scale);
	if (ui_number(ui, "Size of the menus", percent, 50, 200, "%.0f%%")) {
		settings.ui_scale = percent / 100;
	}
#ifndef __EMSCRIPTEN__ // the page says when there is a new picture
	ui_toggle(ui, "Limit the frame rate", settings.should_limit_fps);
	ui_number(ui, "Frames in a second", settings.fps_limit, 10, 240, "%d", settings.should_limit_fps);
#endif
	ui_toggle(ui, "Opening demo", settings.opening_demo);
	ui_heading(ui, "For developers (Shift+F11)");
	ui_toggle(ui, "Debug windows", settings.debug_ui);
}

static void _draw_sound(World& world) {
	auto& ui = world.shell.ui;
	auto& settings = world.settings;
	ui_toggle(ui, "Play sounds", settings.sound);
	float percent = std::round(100 * settings.volume);
	if (ui_number(ui, "Volume", percent, 0, 100, "%.0f%%", settings.sound)) {
		settings.volume = percent / 100;
	}
}

static void _draw_game(World& world) {
	auto& ui = world.shell.ui;
	auto& settings = world.settings;
	const bool decides = !net_is_client(world.network); // else the server does
	if (!decides) {
		ui_note(ui, "The server decides about the rules");
	}
	bool of_server = world.is_realistic;
	ui_toggle(ui, "Realistic flight", decides ? settings.realistic_flight : of_server, decides);
	if (decides && settings.realistic_flight != world.is_realistic) {
		ui_note(ui, "Realistic flight changes with the next flight");
	}
	ui_toggle(ui, "Crashes", settings.handle_collision, decides);
	ui_toggle(ui, "Mid-air collisions", settings.mid_air_collision, settings.handle_collision && decides);
	ui_toggle(ui, "No tail strike", settings.no_tail_strike, settings.handle_collision && decides);
	ui_toggle(ui, "Land anywhere", settings.can_land_anywhere, settings.handle_collision && decides);
	ui_toggle(ui, "Break by too many g", settings.overstress, decides);
	ui_toggle(ui, "Black-out by high g", settings.hud.blackout);
	ui_toggle(ui, "Shaking near a stall", settings.buffet_shake);
	ui_toggle(ui, "Vibration", settings.vibration);
	ui_toggle(ui, "Traffic of the scenery", settings.traffic, decides);
	ui_number(ui, "Radar minimum height", settings.hud.radar_altitude_min, 0, 1000, "%.0f m", decides);
}

static void _draw_hud_options(World& world) {
	auto& ui = world.shell.ui;
	auto& hud = world.settings.hud;
	ui_toggle(ui, "HUD from outside too", hud.always);
	ui_toggle(ui, "Simple HUD", hud.simple);
	ui_toggle(ui, "Instrument panels", hud.panel);
	ui_toggle(ui, "Indicated airspeed", hud.indicated_airspeed);
	ui_toggle(ui, "Gunsight", hud.gunsight);
}

static void _draw_graphics(World& world) {
	auto& ui = world.shell.ui;
	auto& settings = world.settings;
	auto& rendering = settings.rendering;
	constexpr struct { const char* name; GraphicsQuality quality; } QUALITIES[] {
		{"Low", GraphicsQuality::LOW}, {"Medium", GraphicsQuality::MEDIUM}, {"High", GraphicsQuality::HIGH},
	};
	for (const auto& [name, quality] : QUALITIES) {
		if (ui_button(ui, name, true, 120)) {
			settings_set_graphics(settings, quality);
		}
		ui_same_line(ui);
	}
	ui_gap(ui);
	ui_choice(ui, "Detail", rendering.detail, {"Low", "Medium", "High"});
	constexpr int SAMPLES[] {0, 2, 4, 8};
	int samples = std::min<int>(std::lower_bound(std::begin(SAMPLES), std::end(SAMPLES), rendering.samples) - SAMPLES, std::size(SAMPLES) - 1);
	if (ui_choice(ui, "Anti-aliasing", samples, {"Off", "2x", "4x", "8x"})) {
		rendering.samples = SAMPLES[samples];
	}
#ifdef __EMSCRIPTEN__
	float percent = std::round(100 * rendering.resolution);
	if (ui_number(ui, "Resolution", percent, 50, 100, "%.0f%%")) {
		rendering.resolution = percent / 100;
	}
#endif
	ui_toggle(ui, "Shadows", rendering.shadows);
	ui_toggle(ui, "Fog", rendering.fog_enabled);
	ui_toggle(ui, "Clouds", rendering.clouds);
	ui_choice(ui, "Models", rendering.models, {"Coarse far away", "Always detailed", "Always coarse"});
	ui_number(ui, "Smoke stays", rendering.smoke_secs, 5, 120, "%.0f seconds");
}

void shell_draw_options(World& world) {
	auto& self = world.shell;
	constexpr void (*TABS[])(World&) {_draw_screen, _draw_sound, _draw_game, _draw_hud_options, _draw_graphics};
	ui_tabs(self.ui, {"Screen", "Sound", "Game", "HUD", "Graphics"}, self.tab);
	TABS[self.tab](world);
	ui_footer(self.ui);
	if (ui_button(self.ui, "Back", true, 160)) {
		shell_back(world);
	}
}

///////////////////////////// labels /////////////////////////////

enum ControlGroup { STEERING, ENGINE, DEVICES, WEAPONS, VIEWS, MENUS, AXES };

struct ControlLabel {
	ControlGroup group;
	mu::StrView name; // in ctlassign.cfg
	const char* label;
};

// a unit test complains about a function that isn't here
static const ControlLabel BUTTON_LABELS[] = {
	{STEERING, "ELEVATORUP", "Stick back"},
	{STEERING, "ELEVATORDOWN", "Stick to the front"},
	{STEERING, "ELEVATORNEUTRAL", "Center the elevator"},
	{STEERING, "AILERONLEFT", "Stick left"},
	{STEERING, "AILERONRIGHT", "Stick right"},
	{STEERING, "AILERONNEUTRAL", "Center the ailerons"},
	{STEERING, "RUDDERLEFT", "Rudder left"},
	{STEERING, "RUDDERRIGHT", "Rudder right"},
	{STEERING, "RUDDERCENTER", "Center the rudder"},
	{STEERING, "TRIMUP", "Trim nose up"},
	{STEERING, "TRIMDOWN", "Trim nose down"},
	{STEERING, "AUTOTRIM", "Trim by the stick"},
	{STEERING, "SENSITIVITYUP", "Stick more sensitive"},
	{STEERING, "SENSITIVITYDOWN", "Stick less sensitive"},
	{STEERING, "CYCLESENSITIVITY", "Next sensitivity"},

	{ENGINE, "THROTTLEUP", "More throttle"},
	{ENGINE, "THROTTLEDOWN", "Less throttle"},
	{ENGINE, "THROTTLEUPHALF", "Half a step more"},
	{ENGINE, "THROTTLEDOWNHALF", "Half a step less"},
	{ENGINE, "THROTTLEMAX", "Full throttle"},
	{ENGINE, "THROTTLEIDLE", "Idle"},
	{ENGINE, "AFTERBURNER", "Afterburner"},
	{ENGINE, "REVERSETHRUST", "Thrust reverser"},
	{ENGINE, "NOZZLEUP", "Nozzle for cruising"},
	{ENGINE, "NOZZLEDOWN", "Nozzle for hovering"},
	{ENGINE, "PROPFORWARD", "Propeller forward"},
	{ENGINE, "PROPBACKWARD", "Propeller back"},

	{DEVICES, "LANDINGGEAR", "Landing gear"},
	{DEVICES, "FLAP", "Flaps"},
	{DEVICES, "FLAPUP", "Flaps one step up"},
	{DEVICES, "FLAPDOWN", "Flaps one step down"},
	{DEVICES, "FLAPFULLUP", "Flaps all up"},
	{DEVICES, "FLAPFULLDOWN", "Flaps all down"},
	{DEVICES, "SPOILERBRAKE", "All brakes"},
	{DEVICES, "SPOILER", "Air brake"},
	{DEVICES, "SPOILEREXTEND", "Air brake out"},
	{DEVICES, "SPOILERRETRACT", "Air brake in"},
	{DEVICES, "SPOILERHOLD", "Air brake while held"},
	{DEVICES, "BRAKEONOFF", "Wheel brakes"},
	{DEVICES, "BRAKEHOLD", "Wheel brakes while held"},
	{DEVICES, "VGWEXTEND", "Spread the wings"},
	{DEVICES, "VGWRETRACT", "Sweep the wings"},
	{DEVICES, "BOMBBAYDOOR", "Bomb bay"},
	{DEVICES, "TOGGLEALLDOOR", "All doors"},
	{DEVICES, "TOGGLELEFTDOOR", "Left door"},
	{DEVICES, "TOGGLERIGHTDOOR", "Right door"},
	{DEVICES, "TOGGLEREARDOOR", "Rear door"},
	{DEVICES, "TOGGLELIGHT", "All lights"},
	{DEVICES, "TOGGLENAVLIGHT", "Navigation lights"},
	{DEVICES, "TOGGLEBEACON", "Beacon"},
	{DEVICES, "TOGGLESTROBE", "Strobe lights"},
	{DEVICES, "TOGGLELANDINGLIGHT", "Landing lights"},

	{WEAPONS, "FIREWEAPON", "Fire selected weapon"},
	{WEAPONS, "SELECTWEAPON", "Next weapon"},
	{WEAPONS, "FIREGUN", "Fire the gun"},
	{WEAPONS, "FIREAAM", "Air-to-air missile"},
	{WEAPONS, "FIREAGM", "Air-to-ground missile"},
	{WEAPONS, "FIREROCKET", "Rocket"},
	{WEAPONS, "DROPBOMB", "Bomb"},
	{WEAPONS, "DISPENSEFLARE", "Flare"},
	{WEAPONS, "SMOKE", "Smoke"},
	{WEAPONS, "CYCLESMOKESELECTOR", "Next smoke generator"},
	{WEAPONS, "RADAR", "Next radar range"},
	{WEAPONS, "RADARRANGEUP", "Larger radar range"},
	{WEAPONS, "RADARRANGEDOWN", "Smaller radar range"},
	{WEAPONS, "TURRETLEFT", "Turret left"},
	{WEAPONS, "TURRETRIGHT", "Turret right"},
	{WEAPONS, "TURRETUP", "Turret up"},
	{WEAPONS, "TURRETDOWN", "Turret down"},
	{WEAPONS, "TURRETNEUTRAL", "Turret to the front"},

	{VIEWS, "COCKPITVIEW", "Cockpit"},
	{VIEWS, "OUTSIDEPLAYERVIEW", "From outside"},
	{VIEWS, "OUTSIDEPLAYERVIEW2", "Around the aircraft"},
	{VIEWS, "OUTSIDEPLAYERVIEW3", "Around, turning along"},
	{VIEWS, "CONTROLTOWERVIEW", "From the tower"},
	{VIEWS, "COMPUTERAIRPLANEVIEW", "From another aircraft"},
	{VIEWS, "WEAPONVIEW", "Behind the weapon"},
	{VIEWS, "ILSVIEW", "From the ILS"},
	{VIEWS, "GHOSTVIEW", "Fly the camera"},
	{VIEWS, "CHANGEAIRPLANE", "Look at next aircraft"},
	{VIEWS, "VIEWZOOM", "Zoom in"},
	{VIEWS, "VIEWMOOZ", "Zoom out"},
	{VIEWS, "LOOKFORWARD", "Look to the front"},
	{VIEWS, "LOOKBACK", "Look back"},
	{VIEWS, "LOOKLEFT", "Look left"},
	{VIEWS, "LOOKRIGHT", "Look right"},
	{VIEWS, "LOOKUP", "Look up"},
	{VIEWS, "LOOKDOWN", "Look down"},

	{MENUS, "PAUSESIMULATION", "Pause"},
	{MENUS, "OPENAUTOPILOTMENU", "Autopilot"},
	{MENUS, "OPENRADIOCOMMMENU", "Radio"},
	{MENUS, "OPENVORMENU", "Radio stations"},
	{MENUS, "OPENADFMENU", "Radio beacons"},
	{MENUS, "ILS", "NAV1 or NAV2"},
	{MENUS, "ROTATEVORLEFT", "OBS left"},
	{MENUS, "ROTATEVORRIGHT", "OBS right"},
	{MENUS, "OPENSUBWINDOWMENU", "Second picture"},
	{MENUS, "OPENSUPPLYDLG", "Refuel and reload"},
	{MENUS, "INFLIGHTCFG", "Quick configuration"},
	{MENUS, "INFLTMESSAGE", "Chat"},
	{MENUS, "VELOCITYINDICATOR", "Velocity vector"},
	{MENUS, "CHANGEHUDCOLOR", "Color of the HUD"},
};

static const ControlLabel AXIS_LABELS[] = {
	{AXES, "AILERON", "Aileron"},
	{AXES, "ELEVATOR", "Elevator"},
	{AXES, "RUDDER", "Rudder"},
	{AXES, "THROTTLE", "Throttle"},
	{AXES, "PROPELLER", "Propeller"},
	{AXES, "TRIM", "Trim"},
	{AXES, "BRAKE", "Wheel brakes"},
	{AXES, "SPOILERBRAKE", "All brakes"},
	{AXES, "SPOILER", "Air brake"},
	{AXES, "FLAP", "Flaps"},
	{AXES, "LANDINGGEAR", "Landing gear"},
	{AXES, "VGW", "Variable wing"},
	{AXES, "NOZZLE", "Nozzle"},
	{AXES, "TURRETHDG", "Turret left and right"},
	{AXES, "TURRETPCH", "Turret up and down"},
	{AXES, "POVX", "Look left and right"},
	{AXES, "POVX180", "Look sideways, half turn"},
	{AXES, "POVY", "Look up and down"},
};

const char* control_function_label(mu::StrView name, bool is_axis) {
	const auto labels = is_axis ? std::span<const ControlLabel>(AXIS_LABELS) : std::span<const ControlLabel>(BUTTON_LABELS);
	const auto found = std::find_if(labels.begin(), labels.end(), [&](const auto& label) { return label.name == name; });
	return found == labels.end() ? nullptr : found->label;
}

///////////////////////////// key assignment /////////////////////////////

static mu::Str _joined(const mu::Vec<mu::Str>& names) {
	mu::Str out;
	for (const auto& name : names) {
		if (!name.empty() && out.find(name) == mu::Str::npos) { // Shift are two keys
			mu::str_push(out, "{}{}", out.empty() ? "" : ", ", name);
		}
	}
	return out.empty() ? mu::Str("-") : out;
}

static mu::Str _keys_of(const ControlAssignment& self, const ButtonFunction& function) {
	mu::Vec<mu::Str> names;
	for (const auto& button : self.buttons) {
		if (button.function == &function) {
			names.push_back(input_button_name(button.device, button.code));
		}
	}
	return _joined(names);
}

static mu::Str _axes_of(const ControlAssignment& self, const AxisFunction& function) {
	mu::Vec<mu::Str> names;
	for (const auto& axis : self.axes) {
		if (axis.function == &function) {
			names.push_back(mu::str_format("{}{}", input_axis_name(axis.device, axis.axis), axis.reversed ? " reversed" : ""));
		}
	}
	return _joined(names);
}

static bool _is_capturing(const ShellCapture& self) {
	return self.button || self.axis || self.primary_joystick;
}

static void _capture_begin(World& world, const ShellCapture& what) {
	auto& self = world.shell.capture;
	self = what;
	for (int i = 0; i < INPUT_JOYSTICKS; i++) {
		const auto& joystick = world.input.joysticks[i];
		for (int axis = 0; joystick.handle && axis < std::min<int>(input_axis_count(joystick), std::size(self.axes_before[i])); axis++) {
			self.axes_before[i][axis] = input_axis_value(joystick, axis);
		}
	}
}

// which one was moved far since the capture began
static bool _moved_axis(const World& world, int& joystick, int& axis) {
	constexpr float FAR = 0.6f; // of -1..1, nobody does that by accident
	for (joystick = 0; joystick < INPUT_JOYSTICKS; joystick++) {
		const auto& other = world.input.joysticks[joystick];
		const auto& before = world.shell.capture.axes_before[joystick];
		for (axis = 0; other.handle && axis < std::min<int>(input_axis_count(other), std::size(before)); axis++) {
			if (std::abs(input_axis_value(other, axis) - before[axis]) > FAR) {
				return true;
			}
		}
	}
	return false;
}

static void _assign_button(ControlAssignment& self, const ButtonFunction& function, int device, int code) {
	// a key does one thing, but some keys may do the same
	std::erase_if(self.buttons, [&](const auto& button) { return button.device == device && button.code == code; });
	self.buttons.push_back(ButtonAssignment { .device = device, .code = code, .function = &function });
}

static void _assign_axis(ControlAssignment& self, const AxisFunction& function, int device, int axis) {
	bool reversed = false;
	std::erase_if(self.axes, [&](const auto& other) {
		reversed = reversed || (other.function == &function && other.device == device && other.axis == axis && other.reversed);
		return (other.device == device && other.axis == axis) || other.function == &function;
	});
	self.axes.push_back(AxisAssignment { .device = device, .axis = axis, .function = &function, .reversed = reversed });
}

bool shell_capture_event(World& world, const SDL_Event& event) {
	auto& self = world.shell;
	if (self.screen != ShellScreen::CONTROLS || !_is_capturing(self.capture)) {
		return false;
	}
	const bool is_press = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_WHEEL
		|| event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
	if (!is_press || (event.type == SDL_EVENT_KEY_DOWN && event.key.repeat)) {
		return false;
	}
	if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) {
		self.capture = {};
		return true;
	}
	if (!self.capture.button) {
		return true;
	}

	int device, code;
	if (!input_event_button(world.input, event, device, code)) {
		return true;
	}
	if (input_button_name(device, code).empty()) {
		self.error = "ctlassign.cfg has no name for this key, take another one";
		return true;
	}
	self.error.clear();
	_assign_button(self.assignment, *self.capture.button, device, code);
	if (device == INPUT_KEYBOARD && (code == SDLK_LSHIFT || code == SDLK_LCTRL || code == SDLK_RSHIFT || code == SDLK_RCTRL)) {
		// the file knows only one Shift and one Ctrl
		const bool is_shift = code == SDLK_LSHIFT || code == SDLK_RSHIFT;
		_assign_button(self.assignment, *self.capture.button, device, is_shift ? SDLK_LSHIFT : SDLK_LCTRL);
		_assign_button(self.assignment, *self.capture.button, device, is_shift ? SDLK_RSHIFT : SDLK_RCTRL);
	}
	self.capture = {};
	return true;
}

static void _draw_buttons(World& world, ControlGroup group) {
	auto& self = world.shell;
	auto& assignment = self.assignment;
	for (const auto& label : BUTTON_LABELS) {
		if (label.group != group) {
			continue;
		}
		const auto& function = *button_function_find(label.name);
		const bool waits = self.capture.button == &function;
		if (ui_binding(self.ui, label.label, waits ? "press a key or button..." : _keys_of(assignment, function).c_str(), function.event != nullptr)) {
			_capture_begin(world, {.button = &function});
		}
		if (ui_binding_clear(self.ui, label.label)) {
			std::erase_if(assignment.buttons, [&](const auto& button) { return button.function == &function; });
			self.capture = {};
		}
	}
}

static void _draw_axes(World& world) {
	auto& self = world.shell;
	auto& assignment = self.assignment;
	if (int joystick, axis; self.capture.axis && _moved_axis(world, joystick, axis)) {
		_assign_axis(assignment, *self.capture.axis, joystick, axis);
		self.capture = {};
	}
	for (const auto& label : AXIS_LABELS) {
		const auto& function = *axis_function_find(label.name);
		const bool waits = self.capture.axis == &function;
		if (ui_binding(self.ui, label.label, waits ? "move an axis..." : _axes_of(assignment, function).c_str(), function.event != nullptr)) {
			_capture_begin(world, {.axis = &function});
		}
		if (ui_binding_clear(self.ui, label.label)) {
			std::erase_if(assignment.axes, [&](const auto& axis) { return axis.function == &function; });
			self.capture = {};
		}
	}
	ui_heading(self.ui, "Turn around");
	for (auto& axis : assignment.axes) {
		if (const char* label = control_function_label(axis.function->name, true); label && axis.function->event) {
			ui_toggle(self.ui, mu::str_tmpf("{} reversed", label), axis.reversed);
		}
	}
}

static void _draw_joystick(World& world) {
	auto& self = world.shell;
	auto& assignment = self.assignment;
	auto& ui = self.ui;
	if (int joystick, axis; self.capture.primary_joystick && _moved_axis(world, joystick, axis)) {
		assignment = control_assignment_default(joystick);
		self.capture = {};
	}
	ui_heading(ui, "Connected");
	bool any = false;
	for (int i = 0; i < INPUT_JOYSTICKS; i++) {
		if (const auto& joystick = world.input.joysticks[i]; joystick.handle) {
			const char* name = SDL_GetJoystickName(joystick.handle);
			ui_label(ui, mu::str_tmpf("Joy {}", i + 1), name ? name : "?");
			any = true;
		}
	}
	if (!any) {
		ui_note(ui, "No joystick is connected. The mouse and the arrow keys are the stick.");
	}
	ui_heading(ui, "Dead zones");
	const auto dead_zone = [&ui](const char* label, float& value) {
		float percent = std::round(100 * value);
		if (ui_number(ui, label, percent, 0, 50, "%.0f%%")) {
			value = percent / 100;
		}
	};
	dead_zone("Aileron dead zone", assignment.dead_zone_aileron);
	dead_zone("Elevator dead zone", assignment.dead_zone_elevator);
	dead_zone("Rudder dead zone", assignment.dead_zone_rudder);
	ui_toggle(ui, "Look around by the hat", assignment.hat_looks_around);
	ui_heading(ui, "Default");
	if (ui_button(ui, "Default keys and buttons", true, 420)) {
		assignment = control_assignment_default();
	}
	if (ui_button(ui, self.capture.primary_joystick ? "Move the stick that flies..." : "Default, but another joystick flies", any, 500)) {
		_capture_begin(world, {.primary_joystick = true});
	}
}

static mu::Str _save(World& world) {
	const auto path = config_path(world, "ctlassign.cfg");
	const auto str = control_assignment_to_str(world.shell.assignment);
	input_release_all(world);
	world.input.assignment = control_assignment_from_str(str, "keys"); // as the next start reads it
	return path.empty() ? mu::Str() : config_write_file(path, str);
}

void shell_draw_controls(World& world) {
	auto& self = world.shell;
	const int before = self.tab;
	if (ui_tabs(self.ui, {"Steering", "Engine", "Devices", "Weapons", "Views", "Menus", "Axes", "Joysticks"}, self.tab)) {
		self.capture = {};
	}
	if (!self.error.empty()) {
		ui_note(self.ui, self.error, true);
	}
	if (before < AXES) {
		_draw_buttons(world, (ControlGroup) before);
	} else if (before == AXES) {
		_draw_axes(world);
	} else {
		_draw_joystick(world);
	}

	ui_footer(self.ui);
	if (ui_button(self.ui, "Cancel", true, 160)) {
		shell_back(world);
	}
	ui_same_line(self.ui);
	if (ui_button(self.ui, "Save", true, 160)) {
		if (const auto error = _save(world); error.empty()) {
			shell_back(world);
		} else {
			self.error = error;
		}
	}
}
