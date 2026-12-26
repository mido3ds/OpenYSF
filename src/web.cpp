#include "web.h"

#include <optional>

#include <emscripten.h>
#include <emscripten/eventloop.h>

#include "config.h"
#include "gpu.h"
#include "imgui.h"
#include "shaders.gen.h"
#include "world.h"

// what other libraries expect of the system

namespace mu {
	// the console of the browser shows the stack by itself
	size_t _callstack_capture(void**, size_t) { return 0; }
	void _callstack_print_to(void**, size_t) {}

	Str folder_config(memory::Allocator* allocator) { return Str("/config", allocator); }
}

///////////////////////////// begin /////////////////////////////

// all shaders that are used together, a test complains if one is missing
static const GpuPipeline PROGRAMS[] = {
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::SKY_SUN_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::SKY_AGAIN_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::SKY_VIEW_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LAND_TEXTURE_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LEAVES_TEXTURE_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::TERRAIN_HEIGHTS_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::TERRAIN_NORMALS_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LAND_MAP_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::LAND_MAP_FILE_VERT, .fragment = &shaders::LAND_MAP_FILE_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUD_MAP_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUD_BILLOWS_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUDS_SHADOW_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUDS_SMOOTH_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::RAYS_VERT, .fragment = &shaders::CLOUDS_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::RAYS_VERT, .fragment = &shaders::GROUND_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .clamps_depth = true },
	{ .vertex = &shaders::TERRAIN_SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .clamps_depth = true },
	{ .vertex = &shaders::TREES_SHADOWS_VERT, .fragment = &shaders::TREES_SHADOWS_FRAG, .clamps_depth = true },
	{ .vertex = &shaders::HOUSES_SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .clamps_depth = true },
	{ .vertex = &shaders::TERRAIN_VERT, .fragment = &shaders::TERRAIN_FRAG },
	{ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::LAND_FRAG },
	{ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::MESHES_FRAG },
	{ .vertex = &shaders::TREES_VERT, .fragment = &shaders::TREES_FRAG },
	{ .vertex = &shaders::HOUSES_VERT, .fragment = &shaders::HOUSES_FRAG },
	{ .vertex = &shaders::SPRITES_VERT, .fragment = &shaders::SPRITES_FRAG },
	{ .vertex = &shaders::SPRITES_VERT, .fragment = &shaders::SPRITES_GLOW_FRAG },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CORNERS_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CORNERS_SMOOTH_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::GLOW_SOURCE_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::GLOW_AROUND_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::GLOW_OVER_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::LIGHTS_VERT, .fragment = &shaders::LIGHTS_FRAG },
	// on the ground or on a terrain, on the picture or in the world. The depth makes other programs of them where it's slow
	{ .vertex = &shaders::PICTURES_VERT, .fragment = &shaders::PICTURES_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::PICTURES_VERT, .fragment = &shaders::PICTURES_FRAG },
	{ .vertex = &shaders::LINES_VERT, .fragment = &shaders::LINES_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::LINES_VERT, .fragment = &shaders::LINES_FRAG },
	{ .vertex = &shaders::TEXT_VERT, .fragment = &shaders::TEXT_FRAG, .depth = GpuDepth::NONE },
	{ .vertex = &shaders::TEXT_VERT, .fragment = &shaders::TEXT_FRAG },
};

static World* world;
static void (*frame)(World&);

static void _prepare(void*) {
	const auto ready = gpu_prepare(PROGRAMS);
	EM_ASM({ Module.game_prepares($0, $1); }, (int) ready, (int) std::size(PROGRAMS));
	if (ready < std::size(PROGRAMS)) {
		emscripten_async_call(_prepare, nullptr, 20);
		return;
	}
	if (world->controlled) {
		EM_ASM({ Module.game_has_begun(); });
		return;
	}
	emscripten_set_main_loop([] {
		frame(*world);
		static bool has_begun = false; // the first picture takes some seconds more at the first visit
		if (!has_begun) {
			has_begun = true;
			EM_ASM({ Module.game_has_begun(); });
		}
	}, 0, false);
}

void web_begin(World& self, void (*frame_of_game)(World&)) {
	world = &self;
	frame = frame_of_game;
	if (world->controlled) {
		control_begin(*world);
	}
	if (world->settings.fullscreen) {
		window_fullscreen_update(*world);
	}
	emscripten_runtime_keepalive_push(); // the game goes on when main() returns
	_prepare(nullptr);
}

static std::optional<bool> fullscreen_wanted;

bool web_wants_fullscreen(bool is_full) {
	return fullscreen_wanted.value_or(is_full);
}

void web_fullscreen(bool is_wanted) {
	fullscreen_wanted = is_wanted;
	EM_ASM({ Module.fullscreen_set?.($0 !== 0); }, is_wanted);
}

void web_file_download(mu::StrView path) {
	EM_ASM({ Module.file_download?.(UTF8ToString($0)); }, mu::Str(path).c_str());
}

void web_file_upload(mu::StrView dir) {
	EM_ASM({ Module.file_upload?.(UTF8ToString($0)); }, mu::Str(dir).c_str());
}

void web_vibrate(float strength) {
	EM_ASM({ Module.vibrate?.($0); }, strength);
}

bool web_has_fullscreen() {
	return EM_ASM_INT({ return !!globalThis.document?.fullscreenEnabled; });
}

glm::ivec2 web_phone_pixels() {
	// there is no matchMedia() in node, where the tests run
	if (!EM_ASM_INT({ return !!globalThis.matchMedia && matchMedia("(pointer: coarse)").matches; })) {
		return {};
	}
	return { EM_ASM_INT({ return innerWidth * devicePixelRatio; }), EM_ASM_INT({ return innerHeight * devicePixelRatio; }) };
}

///////////////////////////// for page.js and touch.js /////////////////////////////

extern "C" {
	// a command of --control, returns its line of JSON
	EMSCRIPTEN_KEEPALIVE const char* web_command(const char* line) {
		static mu::Str reply;
		reply = control_run(*world, line);
		return reply.c_str();
	}

	EMSCRIPTEN_KEEPALIVE void web_fullscreen_changed(bool is_full) {
		world->settings.fullscreen = is_full;
	}

	// the button on a touch screen
	EMSCRIPTEN_KEEPALIVE void web_fullscreen_toggle() {
		world->settings.fullscreen = !world->settings.fullscreen;
		window_fullscreen_update(*world);
	}

	// nobody looks at the page anymore, and it may never come back
	EMSCRIPTEN_KEEPALIVE void web_hidden() {
		if (!world->shell.settings_before) { // those of the quick configuration are only for this flight
			if (const auto error = config_save(*world); !error.empty()) {
				mu::log_error("{}", error);
			}
		}
		if (!shell_is_open(world->shell) && !world->replay.is_on) {
			shell_open(*world, ShellScreen::PAUSE);
		}
		vibration_stop(*world); // there are no more pictures to do it
	}

	// what the user has saved is gone with the page
	EMSCRIPTEN_KEEPALIVE void web_not_saved(const char* why) {
		const auto text = mu::str_format("Nothing is saved, the browser doesn't want to: {}", why);
		mu::log_error("{}", text);
		if (shell_is_open(world->shell)) {
			world->shell.error = text;
		} else {
			message_show(*world, text);
		}
	}

	// Browsers give the mouse back when somebody presses Escape, and the game never sees that key. It also loses the mouse when it doesn't want it anymore.
	EMSCRIPTEN_KEEPALIVE void web_file_refused(const char* why) {
		world->shell.error = why;
	}

	EMSCRIPTEN_KEEPALIVE void web_file_arrived(const char* name) {
		shell_file_arrived(*world, name);
	}

	EMSCRIPTEN_KEEPALIVE void web_mouse_lost() {
		const bool wants_it = world->controlled || SDL_GetWindowRelativeMouseMode(world->sdl_window); // controlled games never have it
		if (wants_it && !shell_is_open(world->shell)) {
			shell_leave_picture(*world);
		}
	}

	// the names are those of ctlassign.cfg
	EMSCRIPTEN_KEEPALIVE void web_button(const char* name, bool is_down) {
		if (const auto* function = button_function_find(name); function && (!is_down || !shell_is_open(world->shell))) {
			input_function_press(*world, *function, is_down);
		}
	}

	EMSCRIPTEN_KEEPALIVE void web_axis(const char* name, float value) {
		if (const auto* function = axis_function_find(name); function && !shell_is_open(world->shell)) {
			input_function_axis(*world, *function, value);
		}
	}

	EMSCRIPTEN_KEEPALIVE void web_afterburner(bool is_on) { // AFTERBURNER only toggles
		const auto* aircraft = world->camera.aircraft;
		world->events.afterburner_toggle = aircraft && aircraft->controls.afterburner != is_on;
	}

	EMSCRIPTEN_KEEPALIVE void web_uses_touch(bool uses_touch) {
		world->input.uses_touch = uses_touch;
	}

	// Deletes some letters in the field of a menu, and types others. ImGui spreads it over as many frames as it needs.
	EMSCRIPTEN_KEEPALIVE void web_type(int deleted, const char* text) {
		if (auto& chat = world->network.chat; chat.is_open) {
			chat.line.resize(chat.line.size() - std::min<size_t>(deleted, chat.line.size()));
			SDL_Event event {};
			event.type = SDL_EVENT_TEXT_INPUT;
			event.text.text = text;
			net_chat_event(*world, event);
			return;
		}
		auto& io = ImGui::GetIO();
		for (int i = 0; i < deleted; i++) {
			io.AddKeyEvent(ImGuiKey_Backspace, true);
			io.AddKeyEvent(ImGuiKey_Backspace, false);
		}
		io.AddInputCharactersUTF8(text);
	}

	// what the controls on the screen have to show, as JSON
	EMSCRIPTEN_KEEPALIVE const char* web_state() {
		static mu::Str out;
		const auto* aircraft = world->camera.aircraft;
		const auto mode = world->camera.mode;
		const auto& instruments = world->instruments;
		mu::Str digits; // of the rows of the menu that is open
		for (const auto& row : menu_shown(*world).rows) {
			const char digit = row[0]; // some rows only say something
			const bool turns = instruments.menu_is_open && (digit == '7' || digit == '8'); // one holds these, see `turns` below
			if (digit >= '0' && digit <= '9' && !turns) {
				digits += digit;
			}
		}
		out = mu::str_format(
			R"({{"flying":{},"typing":{},"digits":"{}","turns":{},"view":"{}","replay":{},"destroyed":{},"throttle":{},"afterburner":{},"has_afterburner":{},"plays":{}}})",
			!shell_is_open(world->shell), ImGui::GetIO().WantTextInput || world->network.chat.is_open, digits,
			instruments.menu_is_open && instruments.current != NavSource::ADF,
			mode == CameraMode::Cockpit ? "cockpit" : mode == CameraMode::Chase ? "chase" : "",
			world->replay.is_on, aircraft && aircraft->damage.destroyed && mission_may_respawn(*world),
			aircraft ? aircraft->controls.throttle : world->vehicle.throttle,
			aircraft && aircraft->controls.afterburner, aircraft && aircraft->engine.thrust_abrn > 0,
			hook_network_state(*world).plays
		);
		return out.c_str();
	}
}
