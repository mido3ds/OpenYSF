#include <glad/glad.h>
#include <SDL.h>

#include "world.h"

constexpr auto WND_TITLE        = "OpenYSF";
constexpr glm::ivec2 WND_INIT_SIZE {1028, 680}, WND_MIN_SIZE {320, 240};
constexpr Uint32 WND_FLAGS      = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;

constexpr auto GL_CONTEXT_PROFILE = SDL_GL_CONTEXT_PROFILE_CORE;
constexpr int  GL_CONTEXT_MAJOR = 3;
constexpr int  GL_CONTEXT_MINOR = 3;
constexpr auto GL_DOUBLE_BUFFER = SDL_TRUE;

// Not a panic, because a call stack doesn't help: this machine can't run the game.
[[noreturn]] static void _exit_no_opengl(mu::StrView reason) {
	fmt::print(stderr,
		"OpenYSF needs a display with OpenGL {}.{}, but there is none: {}\n"
		"On a Linux machine without a display try `xvfb-run open-ysf ...`\n",
		GL_CONTEXT_MAJOR, GL_CONTEXT_MINOR, reason
	);
	exit(1);
}

glm::ivec2 window_drawable_size(const World& world) {
	if (world.headless) {
		return world.headless_size;
	}
	glm::ivec2 size;
	SDL_GL_GetDrawableSize(world.sdl_window, &size.x, &size.y);
	return size;
}

// is there still a screen where the window was?
static bool _is_on_a_screen(glm::ivec2 pos, glm::ivec2 size) {
	const SDL_Rect wnd {pos.x, pos.y, size.x, size.y};
	for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
		if (SDL_Rect screen; SDL_GetDisplayUsableBounds(i, &screen) == 0 && SDL_HasIntersection(&wnd, &screen)) {
			return true;
		}
	}
	return false;
}

void window_remember(World& world) {
	auto& settings = world.settings;
	const Uint32 flags = SDL_GetWindowFlags(world.sdl_window);
	if (!settings.remember_window || world.headless || (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED))) {
		return;
	}
	settings.window_maximized = flags & SDL_WINDOW_MAXIMIZED;
	if (!settings.window_maximized) {
		SDL_GetWindowPosition(world.sdl_window, &settings.window_pos.x, &settings.window_pos.y);
		SDL_GetWindowSize(world.sdl_window, &settings.window_size.x, &settings.window_size.y);
	}
}

void window_fullscreen_update(World& world) {
	const bool is_full = SDL_GetWindowFlags(world.sdl_window) & SDL_WINDOW_FULLSCREEN;
	if (world.headless || is_full == world.settings.fullscreen) {
		return;
	}
	if (SDL_SetWindowFullscreen(world.sdl_window, world.settings.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)) {
		mu::log_error("can't change the window, err: {}", SDL_GetError());
		world.settings.fullscreen = is_full;
	}
	signal_fire(world.signals.wnd_configs_changed);
}

// Draw to a framebuffer of our own instead of the hidden window: the pixels of a hidden window are undefined,
// and its size is limited by the screen. Stays bound until the context is deleted.
static void _offscreen_framebuffer_init(glm::ivec2 size) {
	GLuint framebuffer, color, depth;
	glGenFramebuffers(1, &framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);

	glGenRenderbuffers(1, &color);
	glBindRenderbuffer(GL_RENDERBUFFER, color);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, size.x, size.y);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);

	glGenRenderbuffers(1, &depth);
	glBindRenderbuffer(GL_RENDERBUFFER, depth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size.x, size.y);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);

	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		_exit_no_opengl(mu::str_tmpf("can't create an off-screen framebuffer of {}x{}", size.x, size.y));
	}
}

namespace sys {

	void sdl_init(World& world) {
		DEF_SYSTEM

		SDL_SetMainReady();
		if (world.headless) {
			SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1"); // don't take the focus
			SDL_SetHint(SDL_HINT_AUDIODRIVER, "dummy"); // unless env SDL_AUDIODRIVER has another one
		}
		SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1"); // sizes in points there too, and all pixels of the screen
		if (SDL_Init(SDL_INIT_VIDEO) < 0) {
			_exit_no_opengl(SDL_GetError());
		}
		if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
			mu::log_warning("no sound: {}", SDL_GetError());
		}

		// before the window, some systems choose its pixels by them
		if (SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, GL_CONTEXT_PROFILE)) { mu::panic("{}", SDL_GetError()); }
		if (SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, GL_CONTEXT_MAJOR))  { mu::panic("{}", SDL_GetError()); }
		if (SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, GL_CONTEXT_MINOR))  { mu::panic("{}", SDL_GetError()); }
		if (SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, GL_DOUBLE_BUFFER))           { mu::panic("{}", SDL_GetError()); }

		const auto& settings = world.settings;
		const bool remembers = settings.remember_window && settings.window_size.x > 0 && settings.window_size.y > 0;
		const auto size = remembers ? glm::max(settings.window_size, WND_MIN_SIZE) : WND_INIT_SIZE;
		const bool has_pos = remembers && _is_on_a_screen(settings.window_pos, size);
		const Uint32 flags = WND_FLAGS | (settings.fullscreen ? Uint32(SDL_WINDOW_FULLSCREEN_DESKTOP)
			: settings.window_maximized || !settings.remember_window ? Uint32(SDL_WINDOW_MAXIMIZED) : 0);
		world.sdl_window = SDL_CreateWindow(
			WND_TITLE,
			has_pos ? settings.window_pos.x : SDL_WINDOWPOS_UNDEFINED, has_pos ? settings.window_pos.y : SDL_WINDOWPOS_UNDEFINED,
			size.x, size.y,
			SDL_WINDOW_OPENGL | (world.headless ? Uint32(SDL_WINDOW_HIDDEN) : SDL_WINDOW_SHOWN | flags)
		);
		if (!world.sdl_window) {
			_exit_no_opengl(SDL_GetError());
		}

		SDL_SetWindowBordered(world.sdl_window, SDL_TRUE);
		SDL_SetWindowMinimumSize(world.sdl_window, WND_MIN_SIZE.x, WND_MIN_SIZE.y);

		world.sdl_gl_context = SDL_GL_CreateContext(world.sdl_window);
		if (!world.sdl_gl_context) {
			_exit_no_opengl(SDL_GetError());
		}

		// glad: load all OpenGL function pointers
		if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) {
			_exit_no_opengl("failed to load the OpenGL functions");
		}

		if (world.headless) {
			SDL_GL_SetSwapInterval(0); // vsync of a hidden window can be slow
			_offscreen_framebuffer_init(world.headless_size);
		}
	}

	void sdl_free(World& world) {
		DEF_SYSTEM

		SDL_GL_DeleteContext(world.sdl_gl_context);
		SDL_DestroyWindow(world.sdl_window);
#ifndef OS_MACOS
		// macOS: SDL_Quit → SDL_AudioQuit() → AudioUnitUninitialize blocks many ms.
		// Process exit tears down CoreAudio instantly without the wait; the OS
		// reclaims all resources. Guarding SDL_CloseAudioDevice too (see audio.h).
		SDL_Quit();
#endif
	}

} // namespace sys
