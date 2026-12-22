#include <SDL.h>
#include <backends/imgui_impl_sdl.h>

#include "world.h"

static void _fullscreen_toggle(World& world) {
	if (world.headless) {
		return;
	}
	const Uint32 flags = world.settings.fullscreen ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP;
	if (SDL_SetWindowFullscreen(world.sdl_window, flags)) {
		mu::log_error("can't change the window, err: {}", SDL_GetError());
		return;
	}
	world.settings.fullscreen = !world.settings.fullscreen;
	signal_fire(world.signals.wnd_configs_changed);
}

namespace sys {

	// The keys are the default ones of the manual of YSFLIGHT (assets/document/control.html). Only F11 for full screen
	// and left Ctrl, which gives the mouse to the debug windows as long as it's held, are ours.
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
			} else if (event.type == SDL_KEYDOWN && !event.key.repeat && !ImGui::GetIO().WantTextInput) {
				self.keys_down[event.key.keysym.scancode] = tapped[event.key.keysym.scancode] = true;

				switch (event.key.keysym.sym) {
				case SDLK_ESCAPE:
					signal_fire(world.signals.quit);
					break;
				case SDLK_TAB:       self.afterburner_toggle  = true; break;
				case SDLK_g:         self.landing_gear_toggle = true; break;
				case SDLK_b:         self.brake               = true; break;
				case SDLK_f:         self.flap_toggle         = true; break;
				case SDLK_w:         self.flap_step_up        = true; break;
				case SDLK_s:         self.flap_step_down      = true; break;
				case SDLK_1:         self.bomb_bay_toggle     = true; break;
				case SDLK_PERIOD:    self.reverser_toggle     = true; break;
				case SDLK_PAGEUP:    self.nozzle_to_cruise    = true; break;
				case SDLK_PAGEDOWN:  self.nozzle_to_vertical  = true; break;
				case SDLK_x:         self.rudder_center       = true; break;
				case SDLK_t:         self.trim_by_stick       = true; break;
				case SDLK_F1:        self.cockpit_cycle       = true; break;
				case SDLK_F2:
				case SDLK_F7:        self.outside_cycle       = true; break;
				case SDLK_F8:        self.tower_cycle         = true; break;
				case SDLK_F11:       _fullscreen_toggle(world);       break;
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
		self.trim_down             = is_down(SDL_SCANCODE_INSERT);
		self.trim_up               = is_down(SDL_SCANCODE_DELETE);

		self.camera_tracking_up    = is_down(SDL_SCANCODE_U);
		self.camera_tracking_down  = is_down(SDL_SCANCODE_M);
		self.camera_tracking_right = is_down(SDL_SCANCODE_K);
		self.camera_tracking_left  = is_down(SDL_SCANCODE_H);

		self.camera_flying_up      = is_down(SDL_SCANCODE_W);
		self.camera_flying_down    = is_down(SDL_SCANCODE_S);
		self.camera_flying_right   = is_down(SDL_SCANCODE_D);
		self.camera_flying_left    = is_down(SDL_SCANCODE_A);

		const bool mouse_is_free = is_down(SDL_SCANCODE_LCTRL);
		if (!mouse_is_free) {
			self.mouse_dx += mouse_motion.x;
			self.mouse_dy += mouse_motion.y;
		}

		if (!world.headless && !world.controlled) { // leave the mouse to the user
			const auto relative = mouse_is_free ? SDL_FALSE : SDL_TRUE;
			if (SDL_GetRelativeMouseMode() != relative) {
				SDL_SetRelativeMouseMode(relative);
			}
		}
	}

} // namespace sys
