#pragma once

#include <cmath>
#include <optional>

#include <SDL.h>

#include <mu/utils.h>

struct Events;

// Devices of an assignment. 0 to 6 are joysticks, in the order that they were connected.
constexpr int INPUT_JOYSTICKS = 7;
constexpr int INPUT_MOUSE     = 7; // the file has M or 7 for it
constexpr int INPUT_KEYBOARD  = 8;
constexpr int INPUT_WHEEL     = 9; // of the mouse, code: +1 up, -1 down

// one "ButtonFunction" of config/ctlassign.cfg, that a key or a button can have
struct ButtonFunction {
	const char* name;
	bool Events::* event;    // null if the game doesn't have it yet
	enum { LEVEL, ONCE, ONCE_CAMERA } kind; // as long as it's pressed, or until the simulation or the camera handled it
	bool Events::* released; // set once when it's released, null for most of them
};

// one "AxisFunction" of config/ctlassign.cfg
struct AxisFunction {
	const char* name;
	std::optional<float> Events::* event; // null if the game doesn't have it yet
	enum {
		STICK,        // always, -1 -> left or front, 1 -> right or back
		LEVER,        // only when it moves, 0 -> front, 1 -> back
		LEVER_FRONT,  // only when it moves, 0 -> back, 1 -> front
		LEVER_CENTER, // only when it moves, like STICK
	} kind;
};

struct ButtonAssignment {
	int device, code; // SDL_Keycode, or button number from 0
	const ButtonFunction* function;
	bool is_down;
	bool was_pressed; // since the last frame, even if it was also released
};

struct AxisAssignment {
	int device, axis;
	const AxisFunction* function;
	bool reversed;
	float last = NAN; // that a LEVER reported
};

// what keys, buttons and axes do
struct ControlAssignment {
	mu::Vec<ButtonAssignment> buttons;
	mu::Vec<AxisAssignment> axes;
	float dead_zone_aileron, dead_zone_elevator, dead_zone_rudder; // 0..1 of the travel to one side
	bool hat_looks_around;
};

struct Joystick {
	SDL_Joystick* handle; // null if there is none
	SDL_GameController* controller; // null if SDL doesn't know where the sticks and buttons of the joystick are
	SDL_JoystickID id;
};

// what the user holds in the hands
struct Input {
	ControlAssignment assignment;
	Joystick joysticks[INPUT_JOYSTICKS];
	float stick_sensitivity = 1; // how far the aircraft's stick goes when the user's goes to its end
	bool elevator_by_mouse, aileron_by_mouse; // the mouse moved it last, so it stays where it is
	bool quit_armed; // Escape was the last key, once more quits
};

// Lines of config/ctlassign.cfg. What it doesn't understand is skipped with a warning.
// Arrow keys that have no function become the stick.
ControlAssignment control_assignment_from_str(mu::StrView str, mu::StrView file_path);

// of the user's YSFLIGHT files, or the default one if there is no such file, or nothing in it
ControlAssignment control_assignment_load();

// what has the function in ctlassign.cfg, null if nothing does
const ButtonFunction* button_function_find(mu::StrView name);
const AxisFunction* axis_function_find(mu::StrView name);

// value: -1..1, the travel outside of the dead zone still goes from 0 to 1
float input_axis_with_dead_zone(float value, float dead_zone);

// the simulation (ONCE) or the camera (ONCE_CAMERA) has handled what happened once
void events_clear_once(Events& self);
void events_clear_once_camera(Events& self);
