#pragma once

// A thin layer over SDL_GPU: Metal on macOS, Vulkan elsewhere. There is one device, as there was one OpenGL context.
//
// Everything that is made here works without a device too, and does nothing then: the simulation runs without a window in tests.

#include <initializer_list>
#include <span>

#include <SDL3/SDL_gpu.h>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <mu/utils.h>

struct SDL_Window;
struct SDL_Surface;

///////////////////////////// device /////////////////////////////

// Returns what is wrong, or nothing. window: null to draw only to pictures
mu::Str gpu_init(SDL_Window* window);
void gpu_free();
bool gpu_exists();
SDL_GPUDevice* gpu_device();

#ifdef __EMSCRIPTEN__
// Begins to compile what these pipelines need, and returns without waiting how many are ready. Call it again until all are. A browser needs
// seconds for that when it sees them for the first time. Those that aren't among them are compiled at their first use, and the page stands still.
struct GpuPipeline;
size_t gpu_prepare(std::span<const GpuPipeline> pipelines);

// What was drawn until now goes to the GPU, and the picture to the page, below what others draw there by themselves until the frame ends.
void gpu_show(SDL_GPUTexture* picture, glm::ivec2 size);
#endif

// all that was drawn is finished after it
void gpu_wait();

///////////////////////////// buffers and textures /////////////////////////////

constexpr int TEXTURE_SIDE_MAX = 4096; // pixels, browsers on phones allow no more, whatever the GPU could do

// vertices in the memory of the GPU
struct GpuBuf {
	SDL_GPUBuffer* handle;
	size_t len; // vertices
};

GpuBuf gpu_buf_new(const void* data, size_t len, size_t size_of_one);
void gpu_buf_free(GpuBuf& self);

// which vertices make triangles, in place of one after the other
GpuBuf gpu_index_buf_new(const mu::Vec<uint16_t>& indices);

template<typename T>
GpuBuf gpu_buf_new(const mu::Vec<T>& vertices) {
	return gpu_buf_new(vertices.data(), vertices.size(), sizeof(T));
}

struct GpuTexture {
	SDL_GPUTexture* handle;
	SDL_GPUSampler* sampler; // how it's usually read
};

enum class GpuFilter {
	NEAREST, LINEAR, MIPMAPS,
	COMPARE, // of a depth texture: how much of it isn't in front of what the shader asks about
};

struct GpuTextureInfo {
	SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	glm::ivec2 size {1, 1};
	int layers = 1;    // more than one makes an array
	bool is_cube = false; // its layers are one above the other in a space that repeats, for sampler3D
	GpuFilter filter = GpuFilter::LINEAR;
	bool repeats_x = true, repeats_y = true; // outside of 0..1, else its edge goes on
	int samples = 1;
	bool is_target = false; // something is drawn to it, else it needs its pixels
};

// pixels: of all layers, or null
GpuTexture gpu_texture_new(const GpuTextureInfo& info, const void* pixels = nullptr);
// smaller if it's too big for the GPU
GpuTexture gpu_texture_from_surface(SDL_Surface& rgba, GpuFilter filter = GpuFilter::LINEAR);
void gpu_texture_free(GpuTexture& self);

// smaller versions of what was drawn to a texture with GpuFilter::MIPMAPS, outside of a pass
void gpu_mipmaps_make(const GpuTexture& self);

// the greatest one that the device has up to `wanted`
int gpu_samples_supported(int wanted);

///////////////////////////// shaders /////////////////////////////

enum class GpuStage { VERTEX, FRAGMENT };

// made by tools/shaders
struct GpuShader {
	const char* name;
	GpuStage stage;
	const uint8_t* spirv;
	size_t spirv_size;
	const uint8_t* msl;
	size_t msl_size;
	const char* essl; // for browsers, which get neither of the others
	uint32_t samplers, uniforms;
	uint32_t uniform_sizes[4]; // bytes
	struct {
		int components;   // floats
		bool is_instance; // one for each instance and not for each vertex
	} attributes[16];
};

enum class GpuBlend {
	NONE,
	ALPHA,
	PREMULTIPLIED, // the color was multiplied by its alpha already
	COVERAGE,      // alpha is how many samples of the pixel it covers, for leaves with holes
	GLOW,          // leaves the color, alpha is how much it shines, see glow.h
};

// The greater depth is in front, see shaders/world.glsl.
enum class GpuDepth {
	NONE,
	TEST,
	TEST_AND_WRITE,
	BEHIND, // only where nothing has left a depth. Needs a viewport that is far away
};

struct GpuPipeline {
	const GpuShader *vertex, *fragment;
	SDL_GPUPrimitiveType primitive = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	GpuBlend blend = GpuBlend::ALPHA;
	GpuDepth depth = GpuDepth::TEST_AND_WRITE;
	bool wireframe = false;
	bool clamps_depth = false; // what is outside of the depths 0..1 is drawn too
	bool culls_back = false;   // leaves out triangles whose corners go clockwise in the picture. Only for what nobody sees from behind

	bool operator==(const GpuPipeline&) const = default;
};

///////////////////////////// frame /////////////////////////////

// Waits until the GPU has finished the frame before the last one.
void gpu_frame_begin();

// What was drawn until now goes to the GPU before all that comes later. For textures that stay when the frame is over: SDL may move
// one whenever something is submitted, and would copy it as it was before. Outside of a pass, and before the first gpu_stream().
// Until then gpu_texture_new() and gpu_buf_new() do that by themselves.
void gpu_frame_split();

// Hands everything to the GPU. picture: copied to the window if there is one, may be null
void gpu_frame_end(SDL_GPUTexture* picture, glm::ivec2 size);

// Same, and waits for the pixels. False if it failed.
bool gpu_frame_end_and_read(SDL_GPUTexture* picture, glm::ivec2 size, mu::Vec<uint8_t>& out_rgba, int bytes_of_pixel = 4);

SDL_GPUCommandBuffer* gpu_commands(); // for ImGui, outside of a pass
SDL_GPURenderPass* gpu_pass();        // same, inside of one

struct GpuPass {
	SDL_GPUTexture* color; // may be null
	SDL_GPUTextureFormat color_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	int color_layer = 0; // of an array
	SDL_GPUTexture* second_color; // gets what the shader writes to location 1, of the same format and size. May be null
	SDL_GPUTexture* resolve; // gets the picture without its samples, and what has them is gone unless keeps_samples. Null keeps them
	bool keeps_samples = false; // for another pass that goes on
	SDL_GPUTexture* depth;
	bool keeps_depth = false; // for a shader that reads it later
	int samples = 1;
	bool clears_color = false, clears_depth = false; // else what is there stays
	glm::vec4 clear_color {0, 0, 0, 1};
};

// All that is drawn goes to the pass that has begun last.
void gpu_pass_begin(const GpuPass& pass);
void gpu_pass_end();

// from the upper left corner, in pixels. Nothing outside of it changes. is_far: all that is drawn is infinitely far away, for GpuDepth::BEHIND
void gpu_viewport_set(glm::ivec2 corner, glm::ivec2 size, bool is_far = false);

///////////////////////////// drawing /////////////////////////////

void gpu_pipeline_use(const GpuPipeline& pipeline);

// The structs of shaders/uniforms.h. They stay until the end of the frame or until others take their place.
void gpu_uniforms_set(GpuStage stage, uint32_t slot, const void* data, size_t size);

template<typename T>
void gpu_uniforms_set(GpuStage stage, uint32_t slot, const T& data) {
	static_assert(sizeof(T) % 16 == 0, "it wouldn't have the same size in the shader");
	gpu_uniforms_set(stage, slot, &data, sizeof(T));
}

// of the fragment shader, from binding 0 on
void gpu_textures_use(std::initializer_list<GpuTexture> textures);
// same, of the vertex shader
void gpu_vertex_textures_use(std::initializer_list<GpuTexture> textures);

// vertices that only live until the end of the frame
struct GpuSlice {
	SDL_GPUBuffer* handle;
	uint32_t offset; // bytes
};
GpuSlice gpu_stream(const void* data, size_t size);

void gpu_draw(SDL_GPUBuffer* vertices, size_t first, size_t count);
void gpu_draw(const GpuSlice& vertices, size_t first, size_t count);
void gpu_draw_instances(const GpuSlice& instances, size_t vertices_of_one, size_t count);
void gpu_draw_instances(const GpuSlice& instances, const GpuBuf& indices_of_one, size_t first, size_t count);
void gpu_draw_instances(SDL_GPUBuffer* vertices, size_t first, size_t count, SDL_GPUBuffer* instances, size_t first_instance, size_t instances_count);
void gpu_draw_nothing(size_t vertices); // the shader makes them up

template<typename T>
void gpu_draw_stream(const mu::Vec<T>& vertices) {
	if (!vertices.empty()) {
		gpu_draw(gpu_stream(vertices.data(), vertices.size() * sizeof(T)), 0, vertices.size());
	}
}
