#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include "gpu.h"
#include "world.h"
#ifdef __EMSCRIPTEN__
	#include "web.h"
#endif

constexpr auto WND_TITLE        = "OpenYSF";
constexpr glm::ivec2 WND_INIT_SIZE {1028, 680}, WND_MIN_SIZE {320, 240};
constexpr SDL_WindowFlags WND_FLAGS = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;

// Not a panic, because a call stack doesn't help: this machine can't run the game.
[[noreturn]] static void _exit_no_gpu(mu::StrView reason) {
#ifdef __EMSCRIPTEN__
	fmt::print(stderr, "OpenYSF can't run in this browser: {}\n", reason);
	exit(1);
#endif
	fmt::print(stderr,
		"OpenYSF needs a graphics card with Vulkan, or Metal on macOS, but there is none: {}\n"
		"Without a display try `open-ysf --headless`, on Linux Mesa can draw without a graphics card (mesa-vulkan-drivers)\n",
		reason
	);
	exit(1);
}

glm::ivec2 window_drawable_size(const World& world) {
	auto size = world.headless_size;
	if (!world.headless) {
		SDL_GetWindowSizeInPixels(world.sdl_window, &size.x, &size.y);
	}
#ifdef __EMSCRIPTEN__
	size = glm::round(glm::vec2(size) * world.settings.rendering.resolution); // gpu_show() makes it as big as the page
#endif
	return size;
}

// is there still a screen where the window was?
static bool _is_on_a_screen(glm::ivec2 pos, glm::ivec2 size) {
	const SDL_Rect wnd {pos.x, pos.y, size.x, size.y};
	int count = 0;
	const auto displays = SDL_GetDisplays(&count);
	mu_defer(SDL_free(displays));
	return std::any_of(displays, displays + count, [&](SDL_DisplayID display) {
		SDL_Rect screen;
		return SDL_GetDisplayUsableBounds(display, &screen) && SDL_HasRectIntersection(&wnd, &screen);
	});
}

void window_remember(World& world) {
	auto& settings = world.settings;
	const auto flags = SDL_GetWindowFlags(world.sdl_window);
	if (!settings.remember_window || world.headless || (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED))) {
		return;
	}
	settings.window_maximized = flags & SDL_WINDOW_MAXIMIZED;
	if (!settings.window_maximized) {
		SDL_GetWindowPosition(world.sdl_window, &settings.window_pos.x, &settings.window_pos.y);
		SDL_GetWindowSize(world.sdl_window, &settings.window_size.x, &settings.window_size.y);
	}
}

#ifdef __EMSCRIPTEN__
void window_fullscreen_update(World& world) {
	web_fullscreen(world.settings.fullscreen); // the page, because SDL would leave out all that is above the picture
}

bool window_has_fullscreen() {
	return web_has_fullscreen();
}
#else
bool window_has_fullscreen() {
	return true;
}

void window_fullscreen_update(World& world) {
	const bool is_full = SDL_GetWindowFlags(world.sdl_window) & SDL_WINDOW_FULLSCREEN;
	if (world.headless || is_full == world.settings.fullscreen) {
		return;
	}
	if (!SDL_SetWindowFullscreen(world.sdl_window, world.settings.fullscreen)) {
		mu::log_error("can't change the window, err: {}", SDL_GetError());
		world.settings.fullscreen = is_full;
	}
	signal_fire(world.signals.wnd_configs_changed);
}
#endif

static bool _video_init(bool headless) {
	if (SDL_Init(SDL_INIT_VIDEO)) {
		return true;
	}
	// this one has Vulkan too, and nothing to show
	return headless && SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen") && SDL_Init(SDL_INIT_VIDEO);
}

namespace sys {

	void sdl_init(World& world) {
		DEF_SYSTEM

		SDL_SetMainReady();
		if (world.headless) {
			SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1"); // don't take the focus
			SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"); // unless env SDL_AUDIO_DRIVER has another one
		}
		if (!_video_init(world.headless)) {
			_exit_no_gpu(SDL_GetError());
		}
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
			mu::log_warning("no sound: {}", SDL_GetError());
		}

#ifdef __EMSCRIPTEN__
		// as big as the page wants it (src/web/page.css), and it never asks for another size
		world.sdl_window = SDL_CreateWindow(WND_TITLE, WND_INIT_SIZE.x, WND_INIT_SIZE.y, world.headless ? 0 : WND_FLAGS);
		if (!world.sdl_window) {
			_exit_no_gpu(SDL_GetError());
		}
#else
		const auto& settings = world.settings;
		const bool remembers = settings.remember_window && settings.window_size.x > 0 && settings.window_size.y > 0;
		const auto size = remembers ? glm::max(settings.window_size, WND_MIN_SIZE) : WND_INIT_SIZE;
		const bool has_pos = remembers && _is_on_a_screen(settings.window_pos, size);
		const SDL_WindowFlags flags = WND_FLAGS | (settings.fullscreen ? SDL_WINDOW_FULLSCREEN
			: settings.window_maximized || !settings.remember_window ? SDL_WINDOW_MAXIMIZED : 0);
		world.sdl_window = SDL_CreateWindow(WND_TITLE, size.x, size.y, SDL_WINDOW_HIDDEN | (world.headless ? 0 : flags));
		if (!world.sdl_window) {
			_exit_no_gpu(SDL_GetError());
		}
		if (has_pos) {
			SDL_SetWindowPosition(world.sdl_window, settings.window_pos.x, settings.window_pos.y);
		}
		if (!world.headless) {
			SDL_ShowWindow(world.sdl_window);
		}

		SDL_SetWindowBordered(world.sdl_window, true);
		SDL_SetWindowMinimumSize(world.sdl_window, WND_MIN_SIZE.x, WND_MIN_SIZE.y);
#endif

		// a headless game draws only to pictures of the size that it was asked for, the window isn't seen
		if (const auto err = gpu_init(world.headless ? nullptr : world.sdl_window); !err.empty()) {
			_exit_no_gpu(err);
		}
	}

	void sdl_free(World& world) {
		DEF_SYSTEM

		gpu_free();
		SDL_DestroyWindow(world.sdl_window);
#ifndef OS_MACOS
		// macOS: this waits many ms for CoreAudio, and the end of the process does the same at once
		SDL_Quit();
#endif
	}

} // namespace sys
