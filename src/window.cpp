#include <glad/glad.h>
#include <SDL.h>

#include "world.h"

constexpr auto WND_TITLE        = "OpenYSF";
constexpr int  WND_INIT_WIDTH   = 1028;
constexpr int  WND_INIT_HEIGHT  = 680;
constexpr Uint32 WND_FLAGS      = SDL_WINDOW_RESIZABLE | SDL_WINDOW_MAXIMIZED;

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
		if (SDL_Init(SDL_INIT_VIDEO) < 0) {
			_exit_no_opengl(SDL_GetError());
		}
		if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
			mu::log_warning("no sound: {}", SDL_GetError());
		}

		world.sdl_window = SDL_CreateWindow(
			WND_TITLE,
			SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
			WND_INIT_WIDTH, WND_INIT_HEIGHT,
			SDL_WINDOW_OPENGL | (world.headless ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN | WND_FLAGS)
		);
		if (!world.sdl_window) {
			_exit_no_opengl(SDL_GetError());
		}

		SDL_SetWindowBordered(world.sdl_window, SDL_TRUE);

		if (SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, GL_CONTEXT_PROFILE)) { mu::panic(SDL_GetError()); }
		if (SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, GL_CONTEXT_MAJOR))  { mu::panic(SDL_GetError()); }
		if (SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, GL_CONTEXT_MINOR))  { mu::panic(SDL_GetError()); }
		if (SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, GL_DOUBLE_BUFFER))           { mu::panic(SDL_GetError()); }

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
