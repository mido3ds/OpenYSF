#include <SDL.h>
#include <backends/imgui_impl_sdl.h>

#include "world.h"

namespace sys {

	// Everything comes from the event queue, never from SDL_GetKeyboardState() or SDL_GetMouseState(),
	// so that the control protocol can push the same events as a real keyboard and mouse.
	void events_collect(World& world) {
		DEF_SYSTEM

		auto& self = world.events;

		// pressed since the last call, a key that was also released since then still counts once
		bool tapped[SDL_NUM_SCANCODES] {};
		glm::ivec2 mouse_motion {};

		SDL_Event event;
		while (SDL_PollEvent(&event)) {
			ImGui_ImplSDL2_ProcessEvent(&event);

			if (event.type == SDL_MOUSEMOTION) {
				self.mouse_pos = {event.motion.x, event.motion.y};
				mouse_motion += glm::ivec2{event.motion.xrel, event.motion.yrel};
			} else if (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) {
				if (event.button.button == SDL_BUTTON_RIGHT) {
					self.camera_flying_rotate_enabled = event.type == SDL_MOUSEBUTTONDOWN;
				}
			} else if (event.type == SDL_KEYUP) {
				self.keys_down[event.key.keysym.scancode] = false;
			} else if (event.type == SDL_KEYDOWN && !event.key.repeat) {
				self.keys_down[event.key.keysym.scancode] = tapped[event.key.keysym.scancode] = true;

				switch (event.key.keysym.sym) {
				case SDLK_ESCAPE:
					signal_fire(world.signals.quit);
					break;
				case SDLK_TAB:
					self.afterburner_toggle = true;
					break;
				case 'g':
					self.landing_gear_toggle = true;
					break;
				case 'b':
					self.brake = true;
					break;
				case SDLK_F10:
					self.camera_cycle = true;
					break;
				case SDLK_F11:
					self.cockpit_toggle = true;
					break;
				case SDLK_F12:
					self.tower_cycle = true;
					break;
				case 'f':
					if (world.headless) {
						break;
					}
					world.settings.fullscreen = !world.settings.fullscreen;
					signal_fire(world.signals.wnd_configs_changed);
					if (world.settings.fullscreen) {
						if (SDL_SetWindowFullscreen(world.sdl_window, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP)) {
							mu::panic(SDL_GetError());
						}
					} else {
						if (SDL_SetWindowFullscreen(world.sdl_window, SDL_WINDOW_OPENGL)) {
							mu::panic(SDL_GetError());
						}
					}
					break;
				default:
					break;
				}
			} else if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_RESIZED) {
				signal_fire(world.signals.wnd_configs_changed);
			} else if (event.type == SDL_QUIT) {
				signal_fire(world.signals.quit);
			}
		}

		const auto is_down = [&](SDL_Scancode key) { return self.keys_down[key] || tapped[key]; };

		self.stick_right           = is_down(SDL_SCANCODE_RIGHT);
		self.stick_left            = is_down(SDL_SCANCODE_LEFT);
		self.stick_front           = is_down(SDL_SCANCODE_UP);
		self.stick_back            = is_down(SDL_SCANCODE_DOWN);
		self.rudder_right          = is_down(SDL_SCANCODE_C);
		self.rudder_left           = is_down(SDL_SCANCODE_Z);
		self.throttle_increase     = is_down(SDL_SCANCODE_Q);
		self.throttle_decrease     = is_down(SDL_SCANCODE_A);

		self.camera_tracking_up    = is_down(SDL_SCANCODE_U);
		self.camera_tracking_down  = is_down(SDL_SCANCODE_M);
		self.camera_tracking_right = is_down(SDL_SCANCODE_K);
		self.camera_tracking_left  = is_down(SDL_SCANCODE_H);

		self.camera_flying_up      = is_down(SDL_SCANCODE_W);
		self.camera_flying_down    = is_down(SDL_SCANCODE_S);
		self.camera_flying_right   = is_down(SDL_SCANCODE_D);
		self.camera_flying_left    = is_down(SDL_SCANCODE_A);

		const bool space_pressed = is_down(SDL_SCANCODE_SPACE);
		self.mouse_plane_control_enabled = !space_pressed;
		if (self.mouse_plane_control_enabled) {
			self.mouse_dx += mouse_motion.x;
			self.mouse_dy += mouse_motion.y;
		}

		if (world.headless || world.controlled) {
			// leave the mouse to the user
		} else if (space_pressed && SDL_GetRelativeMouseMode()) {
			SDL_SetRelativeMouseMode(SDL_FALSE);
		} else if (!space_pressed && !SDL_GetRelativeMouseMode()) {
			SDL_SetRelativeMouseMode(SDL_TRUE);
		}
	}

} // namespace sys
