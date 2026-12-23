#include "tests/fixtures.h"
#include "tests/test.h"

// functions that the key or button has
static mu::Vec<mu::Str> _functions_of(const ControlAssignment& self, int device, int code) {
	mu::Vec<mu::Str> names;
	for (const auto& button : self.buttons) {
		if (button.device == device && button.code == code) {
			names.push_back(button.function->name);
		}
	}
	return names;
}

static mu::Str _function_of(const ControlAssignment& self, int device, int code) {
	const auto names = _functions_of(self, device, code);
	return names.size() == 1 ? names[0] : mu::str_format("{} functions", names.size());
}

TEST_SUITE(test_control_assignment_file) {
	const auto self = control_assignment_from_str(mu::file_content_str(fixture_path("systems/config/ctlassign.cfg").c_str()), "ctlassign.cfg");

	mu_test(_function_of(self, 0, 0) == "LANDINGGEAR");
	mu_test(_function_of(self, 0, 2) == "FIREGUN"); // known, although nothing can fire yet
	mu_test(_function_of(self, INPUT_MOUSE, 0) == "BOMBBAYDOOR");
	mu_test(_function_of(self, INPUT_KEYBOARD, SDLK_p) == "PAUSESIMULATION");
	mu_test(_function_of(self, INPUT_KEYBOARD, SDLK_LSHIFT) == "AFTERBURNER");
	mu_test(_function_of(self, INPUT_KEYBOARD, SDLK_RSHIFT) == "AFTERBURNER");
	mu_test(_function_of(self, INPUT_WHEEL, 1) == "THROTTLEMAX");
	mu_test(_function_of(self, INPUT_WHEEL, -1) == "THROTTLEIDLE");
	mu_test(_function_of(self, INPUT_KEYBOARD, SDLK_LEFT) == "TURRETLEFT"); // so it isn't the stick

	// malformed lines, and what is after END
	mu_test(_functions_of(self, INPUT_KEYBOARD, SDLK_z).empty());
	mu_test(_functions_of(self, INPUT_KEYBOARD, SDLK_g).empty());

	mu_test(self.axes.size() == 8);
	mu_test(self.axes[0].function == axis_function_find("AILERON"));
	mu_test(self.axes[0].reversed == false);
	mu_test(self.axes[3].function == axis_function_find("RUDDER"));
	mu_test(self.axes[3].reversed);
	mu_test(self.axes[6].device == INPUT_MOUSE);

	mu_test(self.dead_zone_aileron == 0.2f);
	mu_test(self.dead_zone_elevator == 0.03f);
	mu_test(self.hat_looks_around == false);
}

TEST_SUITE(test_control_assignment_malformed) {
	// every one of them is skipped, and only the arrow keys remain
	for (const mu::StrView line : {
		"", "\n\n", "END", "REM KEY G LANDINGGEAR", "KEY", "KEY G", "KEY G LANDINGGEAR more", "KEY GG LANDINGGEAR", "KEY G GEAR",
		"KEY \xff LANDINGGEAR", "TRG", "TRG 0 0", "TRG 0 32 FLAP", "TRG 0 -1 FLAP", "TRG 8 0 FLAP", "TRG 00 0 FLAP", "TRG 0 0x FLAP",
		"TRG X 0 FLAP", "TRG 0 99999999999999999999 FLAP", "AXS", "AXS 0 0", "AXS 0 6 FLAP", "AXS 0 0 LOOKUP", "AXS 0 0 FLAP REVERSED",
		"AXS -1 0 FLAP", "DZAIL2", "DZAIL2 x", "DZAIL2 1", "DZAIL2 -0.1", "DZAIL2 nan", "HATSW", "HATSW 1", "KEY A NULL", "AXS 0 0 NULL", "\0\0\0",
	}) {
		const auto self = control_assignment_from_str(line, "test");
		mu_test(self.buttons.size() == 4);
		mu_test(self.axes.empty());
		mu_test(self.dead_zone_aileron == 0);
		mu_test(self.hat_looks_around == false);
	}

	// Windows line ends, and more than one function of a key and key of a function
	const auto self = control_assignment_from_str("KEY G LANDINGGEAR\r\nKEY G FLAP\r\nKEY H FLAP", "test");
	mu_test(_functions_of(self, INPUT_KEYBOARD, SDLK_g).size() == 2);
	mu_test(_function_of(self, INPUT_KEYBOARD, SDLK_h) == "FLAP");
}

// all the keys that the manual describes and the game has
TEST_SUITE(test_control_assignment_default) {
	const auto original_dir = assets_path("");
	assets_dir_set(OPENYSF_FIXTURES_DIR); // has no ctlassign.cfg
	const auto self = control_assignment_load();
	assets_dir_set(original_dir);
	for (const auto& [key, name] : {
		std::pair{SDLK_g, "LANDINGGEAR"}, {SDLK_f, "FLAP"}, {SDLK_w, "FLAPUP"}, {SDLK_s, "FLAPDOWN"}, {SDLK_b, "SPOILERBRAKE"},
		{SDLK_q, "THROTTLEUP"}, {SDLK_a, "THROTTLEDOWN"}, {SDLK_TAB, "AFTERBURNER"}, {SDLK_z, "RUDDERLEFT"}, {SDLK_x, "RUDDERCENTER"},
		{SDLK_c, "RUDDERRIGHT"}, {SDLK_INSERT, "TRIMDOWN"}, {SDLK_DELETE, "TRIMUP"}, {SDLK_t, "AUTOTRIM"}, {SDLK_1, "BOMBBAYDOOR"},
		{SDLK_PERIOD, "REVERSETHRUST"}, {SDLK_PAGEUP, "NOZZLEUP"}, {SDLK_PAGEDOWN, "NOZZLEDOWN"}, {SDLK_PAUSE, "PAUSESIMULATION"},
		{SDLK_F1, "COCKPITVIEW"}, {SDLK_F2, "OUTSIDEPLAYERVIEW"}, {SDLK_LEFT, "AILERONLEFT"}, {SDLK_DOWN, "ELEVATORUP"},
	}) {
		mu_test(_function_of(self, INPUT_KEYBOARD, key) == name);
	}
	mu_test(self.axes.size() == 6);
	mu_test(self.hat_looks_around);

	// a file with nothing in it doesn't take the keys away
	const auto self_empty = control_assignment_from_str("END", "test");
	mu_test(self_empty.buttons.size() == 4);
}

// every line of the user's own file means something, and what the file documents exists
TEST_SUITE(test_control_assignment_original) {
	TEST_NEEDS_ASSETS();
	const auto path = assets_path("config/ctlassign.cfg");
	const auto str = mu::file_content_str(path.c_str());
	const auto self = control_assignment_from_str(str, path);

	int buttons = 0, axes = 0;
	for (size_t pos = 0; pos < str.size() && !mu::StrView(str).substr(pos).starts_with("END");) {
		const auto line = mu::StrView(str).substr(pos);
		buttons += line.starts_with("KEY ") || line.starts_with("TRG ");
		axes += line.starts_with("AXS ");
		pos = std::min(str.find('\n', pos), str.size() - 1) + 1;
	}
	int understood = 0;
	for (const auto& button : self.buttons) {
		understood += button.device != INPUT_KEYBOARD || (button.code != SDLK_RSHIFT && button.code != SDLK_RCTRL && button.code != SDLK_PLUS);
	}
	mu_test(buttons > 20);
	mu_test(axes > 0);
	mu_test(understood >= buttons);
	mu_test((int) self.axes.size() == axes);
}

TEST_SUITE(test_input_dead_zone) {
	mu_test(input_axis_with_dead_zone(0, 0) == 0);
	mu_test(input_axis_with_dead_zone(0.02f, 0.03f) == 0);
	mu_test(input_axis_with_dead_zone(-0.03f, 0.03f) == 0);
	mu_test(almost_equal(input_axis_with_dead_zone(0.515f, 0.03f), 0.5f));
	mu_test(input_axis_with_dead_zone(1, 0.03f) == 1);
	mu_test(input_axis_with_dead_zone(-1, 0.5f) == -1);
}

TEST_SUITE(test_control_assignment_to_str) {
	const auto original = control_assignment_from_str(
		"KEY SHIFT FLAP\nKEY 4 LANDINGGEAR\nKEY F1 COCKPITVIEW\nKEY WHEELUP VIEWZOOM\nTRG 2 3 FIREWEAPON\nTRG M 1 RADAR\n"
		"AXS 1 0 AILERON\nAXS M 1 ELEVATOR REV\nAXS 1 2 THROTTLE\nDZAIL2 0.25\nDZELV2 0.1\nDZRUD2 0\nHATSW FALSE\n", "test");
	const auto str = control_assignment_to_str(original);
	const auto read = control_assignment_from_str(str, "written");
	mu_test(control_assignment_to_str(read) == str);
	mu_test(read.buttons.size() == original.buttons.size());
	mu_test(read.axes.size() == 3 && read.axes[1].reversed && !read.axes[0].reversed && read.axes[1].device == INPUT_MOUSE);
	mu_test(read.dead_zone_aileron == 0.25f && read.dead_zone_rudder == 0 && !read.hat_looks_around);

	const auto defaults = control_assignment_to_str(control_assignment_default());
	mu_test(control_assignment_to_str(control_assignment_from_str(defaults, "written")) == defaults);

	const auto other_joystick = control_assignment_default(2);
	for (const auto& axis : other_joystick.axes) {
		mu_test(axis.device == 2 || axis.device == INPUT_MOUSE);
	}
}

TEST_SUITE(test_input_names) {
	mu_test(input_button_name(INPUT_KEYBOARD, SDLK_g) == "G");
	mu_test(input_button_name(INPUT_KEYBOARD, SDLK_F1) == "F1");
	mu_test(input_button_name(INPUT_KEYBOARD, SDLK_RSHIFT) == "Shift");
	mu_test(input_button_name(INPUT_KEYBOARD, SDLK_BACKSPACE) == "Backspace");
	mu_test(input_button_name(INPUT_KEYBOARD, SDLK_VOLUMEUP).empty()); // the file has no word for it
	mu_test(input_button_name(INPUT_MOUSE, 0) == "Mouse left");
	mu_test(input_button_name(INPUT_WHEEL, -1) == "Wheel down");
	mu_test(input_button_name(1, 0) == "Joystick 2 button 1");
	mu_test(input_axis_name(0, 2) == "Joystick 1 axis 3");
}
