#include "web.h"

#include <bit>

#include <emscripten.h>
#include <emscripten/eventloop.h>

#include "gpu.h"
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
	emscripten_runtime_keepalive_push(); // the game goes on when main() returns
	_prepare(nullptr);
}

int web_audio_frames() {
	// The page mixes the sound between two pictures, and it cracks when one takes longer than what was mixed before
	constexpr float SECONDS = 0.08f;
	const int rate = EM_ASM_INT({
		if (!globalThis.AudioContext) {
			return 48000;
		}
		const context = new AudioContext();
		context.close();
		return context.sampleRate;
	});
	return std::bit_ceil((unsigned) (SECONDS * rate)) / 2; // SDL takes twice as many
}

glm::ivec2 web_phone_pixels() {
	// there is no matchMedia() in node, where the tests run
	if (!EM_ASM_INT({ return !!globalThis.matchMedia && matchMedia("(pointer: coarse)").matches; })) {
		return {};
	}
	return { EM_ASM_INT({ return innerWidth * devicePixelRatio; }), EM_ASM_INT({ return innerHeight * devicePixelRatio; }) };
}

///////////////////////////// for page.js /////////////////////////////

extern "C" {
	// a command of --control, returns its line of JSON
	EMSCRIPTEN_KEEPALIVE const char* web_command(const char* line) {
		static mu::Str reply;
		reply = control_run(*world, line);
		return reply.c_str();
	}
}
