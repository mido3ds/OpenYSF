#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdl3.h>

#include "world.h"
#include "config.h"
#include "hud.h"
#include "hud_pen.h"

///////////////////////////// buttons /////////////////////////////

// "In Observer View mode, you can rotate view angle by joystick, fire weapon button to move forward, and select weapon
// button to move backward." So they don't do that to the aircraft then.
static bool _is_observing(const World& world) {
	return world.camera.aircraft && world.camera.mode == CameraMode::Observer;
}

static bool _moves_observer(const ButtonFunction& function) {
	return function.name == mu::StrView("FIREWEAPON") || function.name == mu::StrView("SELECTWEAPON");
}

static void _button_set(World& world, ButtonAssignment& button, bool is_down) {
	if (button.is_down == is_down) {
		return;
	}
	const auto& function = *button.function;
	button.is_down = is_down;
	button.was_pressed = button.was_pressed || is_down;
	if (_is_observing(world) && _moves_observer(function)) {
		return;
	}
	if (is_down && function.event && function.kind != ButtonFunction::LEVEL) {
		world.events.*function.event = true;
	}
	if (!is_down && function.released) {
		world.events.*function.released = true;
	}
}

static void _button_changed(World& world, int device, int code, bool is_down) {
	for (auto& button : world.input.assignment.buttons) {
		if (button.device == device && button.code == code) {
			_button_set(world, button, is_down);
		}
	}
}

// what a lever sets when it moves to `value`
static float _lever_place(const AxisFunction& function, float value) {
	return function.kind == AxisFunction::LEVER ? (1 + value) / 2 : function.kind == AxisFunction::LEVER_FRONT ? (1 - value) / 2 : value;
}

// the one with this function, a new one if there is none
template<typename Assignment, typename Function>
static Assignment& _touched(mu::Vec<Assignment>& all, const Function& function) {
	for (auto& one : all) {
		if (one.function == &function) {
			return one;
		}
	}
	all.push_back(Assignment { .function = &function });
	return all.back();
}

void input_function_press(World& world, const ButtonFunction& function, bool is_down) {
	_button_set(world, _touched(world.input.touched_buttons, function), is_down);
}

void input_function_axis(World& world, const AxisFunction& function, float value) {
	_touched(world.input.touched_axes, function).last = value;
	if (function.event && function.kind != AxisFunction::STICK) {
		world.events.*function.event = _lever_place(function, value);
	}
}

void input_release_all(World& world) {
	for (auto* buttons : {&world.input.assignment.buttons, &world.input.touched_buttons}) {
		for (auto& button : *buttons) {
			_button_set(world, button, false);
			button.was_pressed = false;
		}
	}
	world.input.touched_axes.clear();
	for (const auto& function : axis_functions()) {
		if (function.event) {
			(world.events.*function.event).reset();
		}
	}
	std::fill(std::begin(world.events.keys_down), std::end(world.events.keys_down), false);
	world.events.camera_flying_rotate_enabled = false;
}

// what isn't in ctlassign.cfg is ours to use
static bool _key_is_assigned(const Input& self, SDL_Keycode key) {
	for (const auto& button : self.assignment.buttons) {
		if (button.device == INPUT_KEYBOARD && button.code == (int) key) {
			return true;
		}
	}
	return false;
}

// a level is set as long as any of its buttons is pressed
static void _levels_update(World& world) {
	auto& events = world.events;
	events.look_forward = events.look_back = events.look_left = events.look_right = false; // hats set them without any button
	events.observer_forward = events.observer_back = false;
	mu::Vec<ButtonAssignment>* const lists[] = {&world.input.assignment.buttons, &world.input.touched_buttons};
	for (const auto* buttons : lists) {
		for (const auto& button : *buttons) {
			if (button.function->event && button.function->kind == ButtonFunction::LEVEL) {
				world.events.*button.function->event = false;
			}
		}
	}
	for (auto* buttons : lists) {
		for (auto& button : *buttons) {
			const bool is_down = button.is_down || button.was_pressed;
			if (_is_observing(world) && _moves_observer(*button.function)) {
				auto& direction = button.function->name == mu::StrView("FIREWEAPON") ? events.observer_forward : events.observer_back;
				direction = direction || is_down;
			} else if (button.function->event && button.function->kind == ButtonFunction::LEVEL && is_down) {
				world.events.*button.function->event = true;
			}
			button.was_pressed = false;
		}
	}
}

///////////////////////////// joysticks /////////////////////////////

// Game controllers get the axes of a joystick, so that the same ctlassign.cfg works for both:
// left stick, right trigger as the throttle (idle when nobody holds it), right stick, left trigger.
constexpr SDL_GamepadAxis CONTROLLER_AXES[] = {
	SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
	SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
};

float input_axis_value(const Joystick& self, int axis) {
	const auto normalize = [](Sint16 value) { return std::max(value / 32767.0f, -1.0f); };
	if (self.controller == nullptr) {
		return normalize(SDL_GetJoystickAxis(self.handle, axis));
	}
	const float value = normalize(SDL_GetGamepadAxis(self.controller, CONTROLLER_AXES[axis]));
	const bool is_trigger = CONTROLLER_AXES[axis] == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || CONTROLLER_AXES[axis] == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
	return is_trigger ? 1 - 2 * value : value; // triggers go from 0 to 1
}

int input_axis_count(const Joystick& self) {
	return self.controller ? (int) std::size(CONTROLLER_AXES) : SDL_GetNumJoystickAxes(self.handle);
}

static Uint8 _joystick_hat(const Joystick& self) {
	if (self.controller == nullptr) {
		return SDL_GetNumJoystickHats(self.handle) > 0 ? SDL_GetJoystickHat(self.handle, 0) : SDL_HAT_CENTERED;
	}
	const auto dpad = [&self](SDL_GamepadButton button, Uint8 direction) {
		return SDL_GetGamepadButton(self.controller, button) ? direction : 0;
	};
	return dpad(SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_HAT_UP) | dpad(SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_HAT_DOWN)
		| dpad(SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_HAT_LEFT) | dpad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_HAT_RIGHT);
}

static void _joystick_connect(World& world, SDL_JoystickID id) {
	// scripts and tests must not depend on what is plugged in, they connect their own by the command `joystick`
	if ((world.headless || world.controlled) && !SDL_IsJoystickVirtual(id)) {
		return;
	}
	Joystick* free_slot = nullptr;
	for (auto& joystick : world.input.joysticks) {
		if (joystick.handle && joystick.id == id) {
			return; // SDL also tells about the ones that were there before the game
		}
		if (joystick.handle == nullptr && free_slot == nullptr) {
			free_slot = &joystick;
		}
	}
	if (free_slot == nullptr) {
		mu::log_warning("more than {} joysticks, ignore '{}'", INPUT_JOYSTICKS, SDL_GetJoystickNameForID(id));
		return;
	}

	Joystick self { .id = id };
	if (SDL_IsGamepad(id)) {
		self.controller = SDL_OpenGamepad(id);
		self.handle = self.controller ? SDL_GetGamepadJoystick(self.controller) : nullptr;
	} else {
		self.handle = SDL_OpenJoystick(id);
	}
	if (self.handle == nullptr) {
		mu::log_warning("can't open a joystick, err: {}", SDL_GetError());
		return;
	}
	*free_slot = self;
	const char* name = SDL_GetJoystickName(self.handle);
	mu::log_info("joystick {} is '{}'", free_slot - world.input.joysticks, name ? name : "?");
}

static void _joystick_disconnect(World& world, int slot) {
	auto& self = world.input.joysticks[slot];
	for (int i = 0; i < 32; i++) {
		_button_changed(world, slot, i, false);
	}
	for (auto& axis : world.input.assignment.axes) {
		if (axis.device == slot) {
			axis.last = NAN;
		}
	}
	if (self.controller) {
		SDL_CloseGamepad(self.controller);
	} else {
		SDL_CloseJoystick(self.handle);
	}
	self = {};
}

// -1 if it isn't one of ours. is_controller: the event comes from the game controller and not from the joystick in it,
// SDL sends both
static int _joystick_slot(const Input& self, SDL_JoystickID id, bool is_controller) {
	for (int i = 0; i < INPUT_JOYSTICKS; i++) {
		if (self.joysticks[i].handle && self.joysticks[i].id == id && (self.joysticks[i].controller != nullptr) == is_controller) {
			return i;
		}
	}
	return -1;
}

bool input_event_button(const Input& self, const SDL_Event& event, int& device, int& code) {
	switch (event.type) {
	case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
		device = INPUT_KEYBOARD;
		code = event.key.key;
		return true;
	case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
		device = INPUT_MOUSE;
		code = event.button.button == SDL_BUTTON_RIGHT ? 1 : event.button.button == SDL_BUTTON_MIDDLE ? 2 : event.button.button - 1;
		return true;
	case SDL_EVENT_MOUSE_WHEEL:
		device = INPUT_WHEEL;
		code = event.wheel.y > 0 ? 1 : -1;
		return event.wheel.y != 0;
	case SDL_EVENT_JOYSTICK_BUTTON_DOWN: case SDL_EVENT_JOYSTICK_BUTTON_UP:
		device = _joystick_slot(self, event.jbutton.which, false);
		code = event.jbutton.button;
		return device != -1;
	case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP:
		device = _joystick_slot(self, event.gbutton.which, true);
		code = event.gbutton.button;
		return device != -1;
	default:
		return false;
	}
}

float input_axis_with_dead_zone(float value, float dead_zone) {
	if (std::abs(value) <= dead_zone) {
		return 0;
	}
	return (value - std::copysign(dead_zone, value)) / (1 - dead_zone);
}

static void _axes_update(World& world) {
	auto& events = world.events;
	auto& self = world.input;

	for (const auto* axes : {&self.assignment.axes, &self.touched_axes}) {
		for (const auto& axis : *axes) {
			if (axis.function->event && axis.function->kind == AxisFunction::STICK) {
				(events.*axis.function->event).reset();
			}
		}
	}

	for (auto& axis : self.assignment.axes) {
		if (axis.device >= INPUT_JOYSTICKS || self.joysticks[axis.device].handle == nullptr || axis.function->event == nullptr) {
			continue;
		}
		const auto& joystick = self.joysticks[axis.device];
		if (axis.axis >= input_axis_count(joystick)) {
			continue;
		}
		const float value = input_axis_value(joystick, axis.axis) * (axis.reversed ? -1 : 1);
		auto& event = events.*axis.function->event;

		if (axis.function->kind == AxisFunction::STICK) {
			const float dead_zone = axis.function->event == &Events::aileron_axis ? self.assignment.dead_zone_aileron
				: axis.function->event == &Events::elevator_axis ? self.assignment.dead_zone_elevator
				: axis.function->event == &Events::rudder_axis ? self.assignment.dead_zone_rudder : 0;
			event = input_axis_with_dead_zone(value, dead_zone);
			continue;
		}

		// where a lever was when it was connected doesn't matter, and old ones tremble
		constexpr float LEVER_STEP = 0.01f;
		if (std::isnan(axis.last)) {
			axis.last = value;
		}
		if (std::abs(value - axis.last) > LEVER_STEP || (value != axis.last && std::abs(value) == 1)) {
			axis.last = value;
			event = _lever_place(*axis.function, value);
		}
	}

	for (const auto& axis : self.touched_axes) {
		if (axis.function->event && axis.function->kind == AxisFunction::STICK && axis.last != 0) {
			events.*axis.function->event = axis.last;
		}
	}

	if (self.assignment.hat_looks_around) {
		for (const auto& joystick : self.joysticks) {
			const auto hat = joystick.handle ? _joystick_hat(joystick) : SDL_HAT_CENTERED;
			events.look_forward = events.look_forward || (hat & SDL_HAT_UP);
			events.look_back    = events.look_back    || (hat & SDL_HAT_DOWN);
			events.look_left    = events.look_left    || (hat & SDL_HAT_LEFT);
			events.look_right   = events.look_right   || (hat & SDL_HAT_RIGHT);
		}
	}
}

// the mouse is the stick, unless a joystick is, then it's what the file gives it
static void _mouse_moved(World& world, glm::ivec2 motion) {
	auto& events = world.events;
	if (_is_observing(world)) {
		events.observer_mouse_dx += motion.x;
		events.observer_mouse_dy += motion.y;
		return;
	}
	if (!events.aileron_axis && !events.elevator_axis) {
		events.mouse_dx += motion.x;
		events.mouse_dy += motion.y;
		return;
	}
	for (const auto& axis : world.input.assignment.axes) {
		if (axis.device != INPUT_MOUSE || axis.axis > 1) {
			continue;
		}
		const int pixels = motion[axis.axis] * (axis.reversed ? -1 : 1);
		if (axis.function->event == &Events::turret_heading_axis) {
			events.turret_mouse_dx += pixels;
		} else if (axis.function->event == &Events::turret_pitch_axis) {
			events.turret_mouse_dy += pixels;
		}
	}
}

// 0..9 of both number rows, -1 for other keys
static int _digit_of(SDL_Keycode key) {
	return key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0
		: key == SDLK_KP_0 ? 0 : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1 : -1;
}

namespace sys {

	void input_init(World& world) {
		DEF_SYSTEM

		world.input.assignment = control_assignment_load(config_path(world, "ctlassign.cfg"));

		// scripts connect their own joysticks
		if (!world.headless && !world.controlled && !SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
			mu::log_warning("no joysticks, err: {}", SDL_GetError());
		}
	}

	void input_free(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < INPUT_JOYSTICKS; i++) {
			if (world.input.joysticks[i].handle) {
				_joystick_disconnect(world, i);
			}
		}
	}

	// World::input.assignment says what the keys do. Only Escape, F11 for full screen, with Shift for the debug windows, Shift and
	// the key left of 1, which gives the mouse to the debug windows as long as it's held, are fixed. The last two and F11 only
	// if they have no function.
	// Enter starts again after a crash, whatever it does before.
	// Everything comes from the event queue, never from SDL_GetKeyboardState() or SDL_GetMouseState(),
	// so that the control protocol can push the same events as a real keyboard and mouse.
	void events_collect(World& world) {
		DEF_SYSTEM

		auto& self = world.events;
		auto& input = world.input;

		// pressed since the last call, a key that was also released since then still counts once
		bool tapped[SDL_SCANCODE_COUNT] {}, tapped_for_imgui[SDL_SCANCODE_COUNT] {};
		glm::vec2 mouse_motion {};

		// ImGui only looks at keys once in a frame, so one that was also released in the last one was released later for it
		for (const auto& key_up : input.late_key_ups) {
			ImGui_ImplSDL3_ProcessEvent(&key_up);
		}
		input.late_key_ups.clear();

		SDL_Event event;
		while (SDL_PollEvent(&event)) {
			if (shell_capture_event(world, event) || net_chat_event(world, event)) {
				continue;
			}
			if (event.type == SDL_EVENT_KEY_UP && tapped_for_imgui[event.key.scancode]) {
				input.late_key_ups.push_back(event);
			} else {
				ImGui_ImplSDL3_ProcessEvent(&event);
			}
			if (event.type == SDL_EVENT_KEY_DOWN) {
				tapped_for_imgui[event.key.scancode] = true;
			}
			if (shell_handle_event(world, event)) {
				continue;
			}
			if (input.uses_touch && ((event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which == SDL_TOUCH_MOUSEID)
					|| (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.which == SDL_TOUCH_MOUSEID))) {
				continue; // the page has a stick for fingers, input_function_press() and input_function_axis() are for them
			}

			if (event.type == SDL_EVENT_MOUSE_MOTION) {
				self.mouse_pos = {event.motion.x, event.motion.y};
				mouse_motion += glm::vec2{event.motion.xrel, event.motion.yrel};
			} else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
				const bool is_down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
				if (event.button.button == SDL_BUTTON_RIGHT) {
					self.camera_flying_rotate_enabled = is_down;
				}
				if (int device, code; input_event_button(input, event, device, code)) {
					_button_changed(world, device, code, is_down);
				}
			} else if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.y != 0) {
				_button_changed(world, INPUT_WHEEL, event.wheel.y > 0 ? 1 : -1, true);
				_button_changed(world, INPUT_WHEEL, event.wheel.y > 0 ? 1 : -1, false);
			} else if (event.type == SDL_EVENT_KEY_UP) {
				self.keys_down[event.key.scancode] = false;
				_button_changed(world, INPUT_KEYBOARD, event.key.key, false);
			} else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && !ImGui::GetIO().WantTextInput) {
				const auto key = event.key.key;
				self.keys_down[event.key.scancode] = tapped[event.key.scancode] = true;
				if (key == SDLK_ESCAPE && !menu_shown(world).rows.empty()) {
					menus_close(world);
					continue;
				}
				if (replay_takes_key(world, key)) {
					input.quit_armed = false;
					continue;
				}
				if (const int digit = _digit_of(key); digit != -1 && menu_takes_digit(world, digit)) {
					self.menu_digit = digit;
					sub_window_menu_choose(world);
				} else {
					_button_changed(world, INPUT_KEYBOARD, key, true);
				}

				if (key == SDLK_ESCAPE && input.quit_armed && world.replay.is_on) {
					replay_stop(world);
					input.quit_armed = false;
					continue;
				}
				if (key == SDLK_ESCAPE && input.quit_armed) {
					signal_fire(world.signals.quit);
				}
				input.quit_armed = key == SDLK_ESCAPE;
				self.respawn = self.respawn || key == SDLK_RETURN || key == SDLK_KP_ENTER;
				if (key == SDLK_F11 && !_key_is_assigned(input, key)) {
					auto& option = event.key.mod & SDL_KMOD_SHIFT ? world.settings.debug_ui : world.settings.fullscreen;
					option = !option;
					window_fullscreen_update(world);
				}
			} else if (event.type == SDL_EVENT_JOYSTICK_ADDED) {
				_joystick_connect(world, event.jdevice.which);
			} else if (event.type == SDL_EVENT_JOYSTICK_REMOVED) {
				for (const bool is_controller : {false, true}) {
					if (const int slot = _joystick_slot(input, event.jdevice.which, is_controller); slot != -1) {
						_joystick_disconnect(world, slot);
					}
				}
			} else if (event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN || event.type == SDL_EVENT_JOYSTICK_BUTTON_UP
					|| event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
				if (int device, code; input_event_button(input, event, device, code)) {
					_button_changed(world, device, code, event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
				}
			} else if (event.type == SDL_EVENT_WINDOW_RESIZED) {
				signal_fire(world.signals.wnd_configs_changed);
			} else if (event.type == SDL_EVENT_QUIT) {
				signal_fire(world.signals.quit);
			}
		}

		_levels_update(world);
		if (shell_is_open(world.shell)) { // the mouse and joysticks move through the menu
			if (!world.headless && !world.controlled && SDL_GetWindowRelativeMouseMode(world.sdl_window)) {
				SDL_SetWindowRelativeMouseMode(world.sdl_window, false);
			}
			return;
		}
		_axes_update(world);

		const auto is_down = [&](SDL_Scancode key) { return self.keys_down[key] || tapped[key]; };

		self.cycle_backward        = is_down(SDL_SCANCODE_LSHIFT) || is_down(SDL_SCANCODE_RSHIFT);

		self.camera_tracking_up    = self.look_forward || self.look_up;
		self.camera_tracking_down  = self.look_back || self.look_down;
		self.camera_tracking_right = self.look_right;
		self.camera_tracking_left  = self.look_left;

		self.camera_flying_up      = is_down(SDL_SCANCODE_W);
		self.camera_flying_down    = is_down(SDL_SCANCODE_S);
		self.camera_flying_right   = is_down(SDL_SCANCODE_D);
		self.camera_flying_left    = is_down(SDL_SCANCODE_A);

		const bool mouse_is_free = is_down(SDL_SCANCODE_GRAVE) && !_key_is_assigned(input, SDLK_GRAVE);
		if (!mouse_is_free) {
			_mouse_moved(world, mouse_motion);
		}

		if (self.chat) {
			self.chat = false;
			net_chat_open(world);
		}

		if (self.pause_toggle) {
			self.pause_toggle = false;
			world.sim.paused = !world.sim.paused;
		}

		if (!world.headless && !world.controlled) { // leave the mouse to the user
			const bool relative = !mouse_is_free && !input.uses_touch;
			if (SDL_GetWindowRelativeMouseMode(world.sdl_window) != relative) {
				SDL_SetWindowRelativeMouseMode(world.sdl_window, relative);
			}
		}
	}

	void input_prepare_render(World& world) {
		DEF_SYSTEM

		// one below the other, and below the warnings and the menu of the HUD
		const auto pen = hud_pen_on_picture(world, {1, 1, 0, 1}, hud_layout_scale(world));
		float y = hud_menu_bottom(world) - 0.08f;
		const auto add_message = [&](mu::StrView message) {
			constexpr float TEXT = 0.05f;
			pen_label(pen, message, {0, y}, TEXT, PenAlign::CENTER);
			y -= 2 * TEXT;
		};
		if (world.sim.paused) {
			add_message("PAUSED");
		}
		if (world.camera.aircraft && world.camera.aircraft->damage.destroyed) {
			add_message(mu::str_tmpf("DESTROYED: {}", damage_cause_name(world.camera.aircraft->damage.cause)));
			if (!world.replay.is_on && mission_may_respawn(world)) {
				const auto& mission = world.mission;
				add_message(mission.is_running && mission.data.can_continue ? "Press Enter for another aircraft" : "Press Enter to start again");
			}
		}
		if (world.input.quit_armed) {
			add_message(world.replay.is_on ? "Press Escape again to end the replay" : "Press Escape again to quit");
		}
		if (const auto& replay = world.replay; replay.is_on) {
			const int at = replay.time - replay.begin, all = replay.end - replay.begin;
			const auto speed = replay.speed == 0 ? mu::Str("PAUSE") : mu::str_format("x{}", replay.speed);
			pen_label(pen, mu::str_tmpf("REPLAY {}:{:02d} / {}:{:02d}  {}", at / 60, at % 60, all / 60, all % 60, speed), {0, -0.97f}, 0.04f, PenAlign::CENTER);
		}
	}

} // namespace sys
