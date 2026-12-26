#include "gpu.h"

#include <algorithm>
#include <cstring>

#include <SDL3/SDL.h>
#include <glm/common.hpp>

constexpr int FRAMES = 2; // that the CPU prepares and the GPU draws at the same time
constexpr uint32_t STAGING_SIZE = 8 << 20, STREAM_SIZE = 2 << 20; // bytes, more if one thing needs it

// memory that both can see, on its way to the GPU
struct Staging {
	SDL_GPUTransferBuffer* handle;
	uint8_t* mapped;
	uint32_t size, used;
};

struct Upload {
	SDL_GPUBuffer* buffer;
	SDL_GPUTexture* texture;
	uint32_t offset, size;
	glm::ivec2 texture_size;
	uint32_t layer;
	bool makes_mipmaps;
};

struct StreamChunk {
	Staging staging;
	SDL_GPUBuffer* buffer;
};

struct Frame {
	SDL_GPUFence* fence;
	mu::Vec<StreamChunk> chunks;
	size_t chunk; // that is filled now
};

struct Pipeline {
	GpuPipeline info;
	SDL_GPUTextureFormat color; // or invalid if there is none
	bool has_second_color, has_depth;
	int samples;
	SDL_GPUGraphicsPipeline* handle;
};

struct Shader {
	const GpuShader* info;
	SDL_GPUShader* handle;
};

struct Sampler {
	GpuFilter filter;
	bool repeats_x, repeats_y, repeats_z;
	SDL_GPUSampler* handle;
};

static struct {
	SDL_GPUDevice* device;
	SDL_Window* window;

	Staging staging;
	mu::Vec<Upload> uploads;

	Frame frames[FRAMES];
	int frame;

	SDL_GPUCommandBuffer* commands;
	SDL_GPURenderPass* pass;
	GpuPass pass_info;
	bool has_recorded, has_streamed; // since the last gpu_frame_split(), and in this frame

	mu::Vec<Pipeline> pipelines;
	mu::Vec<Shader> shaders;
	mu::Vec<Sampler> samplers;
} g;

// what only fails if the program is wrong or the GPU is gone
template<typename T>
static T* _made(T* handle, mu::StrView what) {
	if (handle == nullptr) {
		mu::panic("the GPU can't make a {}: {}", what, SDL_GetError());
	}
	return handle;
}

static void _check(bool success, mu::StrView what) {
	if (!success) {
		mu::panic("the GPU can't {}: {}", what, SDL_GetError());
	}
}

///////////////////////////// device /////////////////////////////

mu::Str gpu_init(SDL_Window* window) {
#ifdef DEBUG
	constexpr bool CHECKS = true;
#else
	constexpr bool CHECKS = false;
#endif
	if (CHECKS) {
		// SDL would open a dialog, which nobody sees in a test
		SDL_SetAssertionHandler([](const SDL_AssertData* data, void*) {
			mu::panic("SDL: {} at {}:{}", data->condition, data->filename, data->linenum);
			return SDL_ASSERTION_ABORT;
		}, nullptr);
	}
	g.device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, CHECKS, nullptr);
	if (g.device == nullptr) {
		return SDL_GetError();
	}
	if (window != nullptr) {
		if (!SDL_ClaimWindowForGPUDevice(g.device, window)) {
			mu::Str err = SDL_GetError();
			SDL_DestroyGPUDevice(g.device);
			g.device = nullptr;
			return err;
		}
		// the game has a limit of its own, see LoopTimer
		if (SDL_WindowSupportsGPUPresentMode(g.device, window, SDL_GPU_PRESENTMODE_MAILBOX)) {
			SDL_SetGPUSwapchainParameters(g.device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_MAILBOX);
		}
	}
	g.window = window;
	return {};
}

void gpu_free() {
	if (!gpu_exists()) {
		return;
	}
	gpu_wait();
	for (auto& frame : g.frames) {
		if (frame.fence) {
			SDL_ReleaseGPUFence(g.device, frame.fence);
		}
		for (auto& chunk : frame.chunks) {
			SDL_ReleaseGPUTransferBuffer(g.device, chunk.staging.handle);
			SDL_ReleaseGPUBuffer(g.device, chunk.buffer);
		}
	}
	for (auto& pipeline : g.pipelines) {
		SDL_ReleaseGPUGraphicsPipeline(g.device, pipeline.handle);
	}
	for (auto& shader : g.shaders) {
		SDL_ReleaseGPUShader(g.device, shader.handle);
	}
	for (auto& sampler : g.samplers) {
		SDL_ReleaseGPUSampler(g.device, sampler.handle);
	}
	if (g.window) {
		SDL_ReleaseWindowFromGPUDevice(g.device, g.window);
	}
	SDL_DestroyGPUDevice(g.device);
	g = {};
}

bool gpu_exists() {
	return g.device != nullptr;
}

SDL_GPUDevice* gpu_device() {
	return g.device;
}

///////////////////////////// buffers and textures /////////////////////////////

static Staging _staging_new(uint32_t size) {
	const SDL_GPUTransferBufferCreateInfo info { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size };
	return Staging { .handle = _made(SDL_CreateGPUTransferBuffer(g.device, &info), "transfer buffer"), .size = size };
}

// offset of the copy of `data`, which has to fit
static uint32_t _staging_push(Staging& self, const void* data, uint32_t size) {
	if (self.mapped == nullptr) {
		self.mapped = (uint8_t*) _made(SDL_MapGPUTransferBuffer(g.device, self.handle, false), "mapped transfer buffer");
	}
	const uint32_t offset = self.used;
	memcpy(self.mapped + offset, data, size);
	self.used += (size + 15) & ~15u;
	return offset;
}

static void _staging_unmap(Staging& self) {
	if (self.mapped != nullptr) {
		SDL_UnmapGPUTransferBuffer(g.device, self.handle);
		self.mapped = nullptr;
	}
}

static void _uploads_record(SDL_GPUCommandBuffer* commands) {
	if (g.uploads.empty()) {
		return;
	}
	_staging_unmap(g.staging);

	auto pass = SDL_BeginGPUCopyPass(commands);
	for (const auto& upload : g.uploads) {
		if (upload.buffer) {
			const SDL_GPUTransferBufferLocation from { .transfer_buffer = g.staging.handle, .offset = upload.offset };
			const SDL_GPUBufferRegion to { .buffer = upload.buffer, .size = upload.size };
			SDL_UploadToGPUBuffer(pass, &from, &to, false);
		} else {
			const SDL_GPUTextureTransferInfo from { .transfer_buffer = g.staging.handle, .offset = upload.offset };
			const SDL_GPUTextureRegion to { .texture = upload.texture, .layer = upload.layer,
				.w = (uint32_t) upload.texture_size.x, .h = (uint32_t) upload.texture_size.y, .d = 1 };
			SDL_UploadToGPUTexture(pass, &from, &to, false);
		}
	}
	SDL_EndGPUCopyPass(pass);
	for (const auto& upload : g.uploads) {
		if (upload.makes_mipmaps) {
			SDL_GenerateMipmapsForGPUTexture(commands, upload.texture);
		}
	}

	SDL_ReleaseGPUTransferBuffer(g.device, g.staging.handle); // when the GPU has read it
	g.staging = {};
	g.uploads.clear();
}

// hand all that was made since the last time to the GPU
static void _uploads_flush() {
	if (!g.uploads.empty()) {
		auto commands = _made(SDL_AcquireGPUCommandBuffer(g.device), "command buffer");
		_uploads_record(commands);
		_check(SDL_SubmitGPUCommandBuffer(commands), "get data");
	}
}

// Making a texture may submit something, and then SDL may move others. See gpu_frame_split()
static void _recorded_submit() {
	if (g.has_recorded && !g.has_streamed && g.pass == nullptr) {
		gpu_frame_split();
	}
}

static uint32_t _upload_push(const void* data, uint32_t size) {
	if (g.staging.handle && g.staging.used + size > g.staging.size) {
		_uploads_flush();
	}
	if (g.staging.handle == nullptr) {
		g.staging = _staging_new(std::max(size, STAGING_SIZE));
	}
	return _staging_push(g.staging, data, size);
}

void gpu_wait() {
	if (gpu_exists()) {
		_uploads_flush();
		SDL_WaitForGPUIdle(g.device);
	}
}

static GpuBuf _buf_new(const void* data, size_t len, size_t size_of_one, SDL_GPUBufferUsageFlags usage) {
	GpuBuf self { .len = len };
	if (len * size_of_one > UINT32_MAX) {
		mu::log_error("{} vertices don't fit in the GPU, they aren't drawn", len);
		return {};
	}
	const uint32_t size = len * size_of_one;
	if (!gpu_exists() || size == 0) {
		return self;
	}
	const SDL_GPUBufferCreateInfo info { .usage = usage, .size = size };
	_recorded_submit();
	self.handle = _made(SDL_CreateGPUBuffer(g.device, &info), "buffer");
	const uint32_t offset = _upload_push(data, size);
	g.uploads.push_back(Upload { .buffer = self.handle, .offset = offset, .size = size });
	return self;
}

GpuBuf gpu_buf_new(const void* data, size_t len, size_t size_of_one) {
	return _buf_new(data, len, size_of_one, SDL_GPU_BUFFERUSAGE_VERTEX);
}

GpuBuf gpu_index_buf_new(const mu::Vec<uint16_t>& indices) {
	return _buf_new(indices.data(), indices.size(), sizeof(uint16_t), SDL_GPU_BUFFERUSAGE_INDEX);
}

void gpu_buf_free(GpuBuf& self) {
	if (self.handle && gpu_exists()) {
		_uploads_flush(); // may be one of them
		SDL_ReleaseGPUBuffer(g.device, self.handle);
	}
	self = {};
}

static SDL_GPUSampler* _sampler(GpuFilter filter, bool repeats_x, bool repeats_y, bool repeats_z) {
	for (const auto& sampler : g.samplers) {
		if (sampler.filter == filter && sampler.repeats_x == repeats_x && sampler.repeats_y == repeats_y && sampler.repeats_z == repeats_z) {
			return sampler.handle;
		}
	}
	const auto wanted = filter == GpuFilter::NEAREST ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
	const auto outside = [](bool repeats) { return repeats ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE; };
	const SDL_GPUSamplerCreateInfo info {
		.min_filter = wanted,
		.mag_filter = wanted,
		.mipmap_mode = filter == GpuFilter::MIPMAPS ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
		.address_mode_u = outside(repeats_x),
		.address_mode_v = outside(repeats_y),
		.address_mode_w = outside(repeats_z),
		.max_anisotropy = 8, // the ground is seen at a flat angle
		.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL,
		.max_lod = filter == GpuFilter::MIPMAPS ? 1000.0f : 0.0f,
		.enable_anisotropy = filter == GpuFilter::MIPMAPS,
		.enable_compare = filter == GpuFilter::COMPARE,
	};
	auto handle = _made(SDL_CreateGPUSampler(g.device, &info), "sampler");
	g.samplers.push_back(Sampler { filter, repeats_x, repeats_y, repeats_z, handle });
	return handle;
}

constexpr auto DEPTH_FORMAT = SDL_GPU_TEXTUREFORMAT_D32_FLOAT; // the only one that is exact enough

GpuTexture gpu_texture_new(const GpuTextureInfo& info, const void* pixels) {
	if (!gpu_exists()) {
		return {};
	}

	const bool has_mipmaps = info.filter == GpuFilter::MIPMAPS;
	const auto size = glm::max(info.size, glm::ivec2{1, 1});
	SDL_GPUTextureUsageFlags usage = info.samples > 1 ? 0 : SDL_GPU_TEXTUREUSAGE_SAMPLER;
	if (info.is_target && info.format == DEPTH_FORMAT) {
		usage |= SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
	} else if (info.is_target || has_mipmaps) {
		usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
	}
	SDL_GPUTextureCreateInfo create {
		.type = info.is_cube ? SDL_GPU_TEXTURETYPE_3D : info.layers > 1 ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D,
		.format = info.format,
		.usage = usage,
		.width = (uint32_t) size.x,
		.height = (uint32_t) size.y,
		.layer_count_or_depth = (uint32_t) info.layers,
		.num_levels = 1,
		.sample_count = info.samples == 8 ? SDL_GPU_SAMPLECOUNT_8 : info.samples == 4 ? SDL_GPU_SAMPLECOUNT_4
			: info.samples == 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1,
	};
	for (int side = std::max(size.x, size.y); has_mipmaps && side > 1; side /= 2) {
		create.num_levels++;
	}

	_recorded_submit();
	GpuTexture self {
		.handle = _made(SDL_CreateGPUTexture(g.device, &create), "texture"),
		.sampler = _sampler(info.filter, info.repeats_x, info.repeats_y, info.is_cube),
	};
	if (pixels != nullptr) {
		const uint32_t layer_size = SDL_CalculateGPUTextureFormatSize(info.format, size.x, size.y, 1);
		for (int layer = 0; layer < info.layers; layer++) {
			const uint32_t offset = _upload_push((const uint8_t*) pixels + (size_t) layer * layer_size, layer_size);
			g.uploads.push_back(Upload { .texture = self.handle, .offset = offset, .texture_size = size, .layer = (uint32_t) layer,
				.makes_mipmaps = create.num_levels > 1 && layer == info.layers-1 });
		}
	}
	return self;
}

GpuTexture gpu_texture_from_surface(SDL_Surface& rgba, GpuFilter filter) {
	constexpr int SIZE_MAX_EVERYWHERE = 8192;
	if (const int size = std::max(rgba.w, rgba.h); size > SIZE_MAX_EVERYWHERE) {
		mu::log_warning("a picture of {}x{} pixels is too big, make it smaller", rgba.w, rgba.h);
		const auto scaled = [&](int side) { return std::max(int((int64_t) side * SIZE_MAX_EVERYWHERE / size), 1); };
		auto smaller = SDL_ScaleSurface(&rgba, scaled(rgba.w), scaled(rgba.h), SDL_SCALEMODE_LINEAR);
		mu_defer(SDL_DestroySurface(smaller));
		return smaller ? gpu_texture_from_surface(*smaller, filter) : GpuTexture {};
	}
	mu::Vec<uint8_t> pixels(mu::memory::tmp());
	pixels.reserve((size_t) rgba.w * rgba.h * 4);
	for (int y = 0; y < rgba.h; y++) {
		const auto row = (const uint8_t*) rgba.pixels + (size_t) y * rgba.pitch;
		pixels.insert(pixels.end(), row, row + rgba.w * 4);
	}
	return gpu_texture_new({ .size = {rgba.w, rgba.h}, .filter = filter }, pixels.data());
}

void gpu_texture_free(GpuTexture& self) {
	if (self.handle && gpu_exists()) {
		_uploads_flush();
		SDL_ReleaseGPUTexture(g.device, self.handle);
	}
	self = {};
}

void gpu_mipmaps_make(const GpuTexture& self) {
	SDL_GenerateMipmapsForGPUTexture(g.commands, self.handle);
}

int gpu_samples_supported(int wanted) {
	for (const auto& [samples, count] : {std::pair{8, SDL_GPU_SAMPLECOUNT_8}, {4, SDL_GPU_SAMPLECOUNT_4}, {2, SDL_GPU_SAMPLECOUNT_2}}) {
		if (samples <= wanted && SDL_GPUTextureSupportsSampleCount(g.device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, count)
			&& SDL_GPUTextureSupportsSampleCount(g.device, DEPTH_FORMAT, count)) {
			return samples;
		}
	}
	return 1;
}

///////////////////////////// pipelines /////////////////////////////

static SDL_GPUShader* _shader(const GpuShader& info) {
	for (const auto& shader : g.shaders) {
		if (shader.info == &info) {
			return shader.handle;
		}
	}
	const bool is_metal = SDL_GetGPUShaderFormats(g.device) & SDL_GPU_SHADERFORMAT_MSL;
	const SDL_GPUShaderCreateInfo create {
		.code_size = is_metal ? info.msl_size : info.spirv_size,
		.code = is_metal ? info.msl : info.spirv,
		.entrypoint = is_metal ? "main0" : "main",
		.format = (SDL_GPUShaderFormat) (is_metal ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV),
		.stage = info.stage == GpuStage::VERTEX ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
		.num_samplers = info.samplers,
		.num_uniform_buffers = info.uniforms,
	};
	auto handle = _made(SDL_CreateGPUShader(g.device, &create), info.name);
	g.shaders.push_back(Shader { &info, handle });
	return handle;
}

static SDL_GPUGraphicsPipeline* _pipeline_new(const GpuPipeline& info) {
	SDL_GPUVertexAttribute attributes[std::extent_v<decltype(GpuShader::attributes)>] {};
	uint32_t strides[2] {}; // of vertices, of instances
	uint32_t attributes_count = 0;
	const bool has_vertices = info.vertex->attributes[0].components > 0 && !info.vertex->attributes[0].is_instance;
	for (const auto& attribute : info.vertex->attributes) {
		if (attribute.components == 0) {
			break;
		}
		auto& stride = strides[attribute.is_instance];
		constexpr SDL_GPUVertexElementFormat FORMATS[] {
			SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
		};
		attributes[attributes_count] = {
			.location = attributes_count,
			.buffer_slot = uint32_t(attribute.is_instance && has_vertices),
			.format = FORMATS[attribute.components-1],
			.offset = stride,
		};
		stride += attribute.components * sizeof(float);
		attributes_count++;
	}
	SDL_GPUVertexBufferDescription buffers[2] {};
	uint32_t buffers_count = 0;
	for (bool is_instance : {false, true}) {
		if (strides[is_instance] > 0) {
			buffers[buffers_count] = {
				.slot = buffers_count,
				.pitch = strides[is_instance],
				.input_rate = is_instance ? SDL_GPU_VERTEXINPUTRATE_INSTANCE : SDL_GPU_VERTEXINPUTRATE_VERTEX,
			};
			buffers_count++;
		}
	}

	const bool is_glow = info.blend == GpuBlend::GLOW;
	SDL_GPUColorTargetDescription colors[2] {{
		.format = g.pass_info.color_format,
		.blend_state = {
			.src_color_blendfactor = info.blend == GpuBlend::PREMULTIPLIED ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_SRC_ALPHA,
			.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
			.color_blend_op = SDL_GPU_BLENDOP_ADD,
			.src_alpha_blendfactor = is_glow ? SDL_GPU_BLENDFACTOR_ZERO : SDL_GPU_BLENDFACTOR_ONE,
			.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
			.alpha_blend_op = SDL_GPU_BLENDOP_ADD,
			.color_write_mask = SDL_GPUColorComponentFlags(is_glow ? SDL_GPU_COLORCOMPONENT_A : SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B),
			.enable_blend = info.blend != GpuBlend::NONE && info.blend != GpuBlend::COVERAGE,
			.enable_color_write_mask = info.blend == GpuBlend::COVERAGE || is_glow,
		},
	}};
	colors[1] = colors[0];

	const SDL_GPUGraphicsPipelineCreateInfo create {
		.vertex_shader = _shader(*info.vertex),
		.fragment_shader = _shader(*info.fragment),
		.vertex_input_state = {
			.vertex_buffer_descriptions = buffers,
			.num_vertex_buffers = buffers_count,
			.vertex_attributes = attributes,
			.num_vertex_attributes = attributes_count,
		},
		.primitive_type = info.primitive,
		.rasterizer_state = {
			.fill_mode = info.wireframe ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL,
			// Nearly everything is drawn from both sides. Cockpits are seen from inside, and other models
			// (ground/vasi.dnm), runway paint and propellers would vanish from one side too.
			.cull_mode = info.culls_back ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE,
			.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
			.enable_depth_clip = !info.clamps_depth,
		},
		.multisample_state = {
			.sample_count = g.pass_info.samples == 8 ? SDL_GPU_SAMPLECOUNT_8 : g.pass_info.samples == 4 ? SDL_GPU_SAMPLECOUNT_4
				: g.pass_info.samples == 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1,
			.enable_alpha_to_coverage = info.blend == GpuBlend::COVERAGE && g.pass_info.samples > 1,
		},
		.depth_stencil_state = {
			.compare_op = info.depth == GpuDepth::BEHIND ? SDL_GPU_COMPAREOP_EQUAL : SDL_GPU_COMPAREOP_GREATER,
			.enable_depth_test = info.depth != GpuDepth::NONE,
			.enable_depth_write = info.depth == GpuDepth::TEST_AND_WRITE,
		},
		.target_info = {
			.color_target_descriptions = colors,
			.num_color_targets = uint32_t(g.pass_info.color != nullptr) + (g.pass_info.second_color != nullptr),
			.depth_stencil_format = DEPTH_FORMAT,
			.has_depth_stencil_target = g.pass_info.depth != nullptr,
		},
	};
	return _made(SDL_CreateGPUGraphicsPipeline(g.device, &create), info.vertex->name);
}

void gpu_pipeline_use(const GpuPipeline& info) {
	const auto color = g.pass_info.color ? g.pass_info.color_format : SDL_GPU_TEXTUREFORMAT_INVALID;
	const bool has_second_color = g.pass_info.second_color != nullptr, has_depth = g.pass_info.depth != nullptr;
	const auto found = std::find_if(g.pipelines.begin(), g.pipelines.end(), [&](const Pipeline& p) {
		return p.info == info && p.color == color && p.has_second_color == has_second_color && p.has_depth == has_depth && p.samples == g.pass_info.samples;
	});
	if (found != g.pipelines.end()) {
		SDL_BindGPUGraphicsPipeline(g.pass, found->handle);
		return;
	}
	auto handle = _pipeline_new(info);
	g.pipelines.push_back(Pipeline { info, color, has_second_color, has_depth, g.pass_info.samples, handle });
	SDL_BindGPUGraphicsPipeline(g.pass, handle);
}

///////////////////////////// frame /////////////////////////////

void gpu_frame_begin() {
	g.frame = (g.frame + 1) % FRAMES;
	auto& frame = g.frames[g.frame];
	if (frame.fence) {
		_check(SDL_WaitForGPUFences(g.device, true, &frame.fence, 1), "finish a frame");
		SDL_ReleaseGPUFence(g.device, frame.fence);
		frame.fence = nullptr;
	}
	for (auto& chunk : frame.chunks) {
		chunk.staging.used = 0;
	}
	frame.chunk = 0;
	// SDL may move buffers whenever something is submitted, but what was recorded before goes on to use the old places.
	_uploads_flush();
	g.commands = _made(SDL_AcquireGPUCommandBuffer(g.device), "command buffer");
	g.has_recorded = g.has_streamed = false;
}

void gpu_frame_split() {
	_uploads_flush();
	_check(SDL_SubmitGPUCommandBuffer(g.commands), "draw");
	g.commands = _made(SDL_AcquireGPUCommandBuffer(g.device), "command buffer");
	g.has_recorded = false;
}

// All data has to be there before the first drawing command that needs it.
static void _streams_flush() {
	auto commands = _made(SDL_AcquireGPUCommandBuffer(g.device), "command buffer");
	_uploads_record(commands);
	auto pass = SDL_BeginGPUCopyPass(commands);
	for (auto& chunk : g.frames[g.frame].chunks) {
		_staging_unmap(chunk.staging);
		if (chunk.staging.used > 0) {
			const SDL_GPUTransferBufferLocation from { .transfer_buffer = chunk.staging.handle };
			const SDL_GPUBufferRegion to { .buffer = chunk.buffer, .size = std::min(chunk.staging.used, chunk.staging.size) };
			SDL_UploadToGPUBuffer(pass, &from, &to, false);
		}
	}
	SDL_EndGPUCopyPass(pass);
	_check(SDL_SubmitGPUCommandBuffer(commands), "get vertices");
}

static void _window_show(SDL_GPUTexture* picture, glm::ivec2 size) {
	SDL_GPUTexture* output = nullptr;
	uint32_t width = 0, height = 0;
	if (!SDL_WaitAndAcquireGPUSwapchainTexture(g.commands, g.window, &output, &width, &height)) {
		mu::log_error("can't draw to the window: {}", SDL_GetError());
	}
	if (output == nullptr) {
		return; // it's minimized
	}
	const SDL_GPUBlitInfo blit {
		.source = { .texture = picture, .w = (uint32_t) size.x, .h = (uint32_t) size.y },
		.destination = { .texture = output, .w = width, .h = height },
		.load_op = SDL_GPU_LOADOP_DONT_CARE,
		.filter = SDL_GPU_FILTER_LINEAR, // it has another size for a moment when somebody pulls at its edge
	};
	SDL_BlitGPUTexture(g.commands, &blit);
}

void gpu_frame_end(SDL_GPUTexture* picture, glm::ivec2 size) {
	if (g.window && picture) {
		_window_show(picture, size);
	}
	_streams_flush();
	g.frames[g.frame].fence = _made(SDL_SubmitGPUCommandBufferAndAcquireFence(g.commands), "frame");
	g.commands = nullptr;
	g.has_recorded = false;
}

bool gpu_frame_end_and_read(SDL_GPUTexture* picture, glm::ivec2 size, mu::Vec<uint8_t>& out_rgba, int bytes_of_pixel) {
	const uint32_t bytes = (uint32_t) size.x * size.y * bytes_of_pixel;
	const SDL_GPUTransferBufferCreateInfo info { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = bytes };
	auto memory = _made(SDL_CreateGPUTransferBuffer(g.device, &info), "transfer buffer");
	mu_defer(SDL_ReleaseGPUTransferBuffer(g.device, memory));

	auto pass = SDL_BeginGPUCopyPass(g.commands);
	const SDL_GPUTextureRegion from { .texture = picture, .w = (uint32_t) size.x, .h = (uint32_t) size.y, .d = 1 };
	const SDL_GPUTextureTransferInfo to { .transfer_buffer = memory };
	SDL_DownloadFromGPUTexture(pass, &from, &to);
	SDL_EndGPUCopyPass(pass);

	gpu_frame_end(picture, size);
	const auto pixels = SDL_WaitForGPUFences(g.device, true, &g.frames[g.frame].fence, 1)
		? (const uint8_t*) SDL_MapGPUTransferBuffer(g.device, memory, false) : nullptr;
	if (pixels == nullptr) {
		return false;
	}
	out_rgba.assign(pixels, pixels + bytes);
	SDL_UnmapGPUTransferBuffer(g.device, memory);
	return true;
}

SDL_GPUCommandBuffer* gpu_commands() {
	return g.commands;
}

SDL_GPURenderPass* gpu_pass() {
	return g.pass;
}

void gpu_pass_begin(const GpuPass& info) {
	if (!g.has_recorded) {
		_uploads_flush(); // else it would come after something was recorded
	}
	g.has_recorded = true;
	SDL_GPUColorTargetInfo colors[2] {{
		.texture = info.color,
		.layer_or_depth_plane = (uint32_t) info.color_layer,
		.clear_color = {info.clear_color.r, info.clear_color.g, info.clear_color.b, info.clear_color.a},
		.load_op = info.clears_color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
		.store_op = !info.resolve ? SDL_GPU_STOREOP_STORE : info.keeps_samples ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_RESOLVE,
		.resolve_texture = info.resolve,
	}};
	colors[1] = colors[0];
	colors[1].texture = info.second_color;
	const SDL_GPUDepthStencilTargetInfo depth {
		.texture = info.depth,
		.clear_depth = 0, // infinitely far away
		.load_op = info.clears_depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
		.store_op = info.keeps_depth ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,
		.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
		.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
	};
	g.pass_info = info;
	g.pass = _made(SDL_BeginGPURenderPass(g.commands, colors, uint32_t(info.color != nullptr) + (info.second_color != nullptr), info.depth ? &depth : nullptr), "render pass");
}

void gpu_pass_end() {
	SDL_EndGPURenderPass(g.pass);
	g.pass = nullptr;
}

void gpu_viewport_set(glm::ivec2 corner, glm::ivec2 size, bool is_far) {
	const SDL_GPUViewport viewport { .x = (float) corner.x, .y = (float) corner.y, .w = (float) size.x, .h = (float) size.y, .max_depth = is_far ? 0.0f : 1.0f };
	const SDL_Rect scissor {corner.x, corner.y, size.x, size.y};
	SDL_SetGPUViewport(g.pass, &viewport);
	SDL_SetGPUScissor(g.pass, &scissor);
}

///////////////////////////// drawing /////////////////////////////

void gpu_uniforms_set(GpuStage stage, uint32_t slot, const void* data, size_t size) {
	if (stage == GpuStage::VERTEX) {
		SDL_PushGPUVertexUniformData(g.commands, slot, data, size);
	} else {
		SDL_PushGPUFragmentUniformData(g.commands, slot, data, size);
	}
}

template<typename F>
static void _textures_bind(F bind, std::initializer_list<GpuTexture> textures) {
	SDL_GPUTextureSamplerBinding bindings[16];
	uint32_t count = 0;
	for (const auto& texture : textures) {
		bindings[count++] = { .texture = texture.handle, .sampler = texture.sampler };
	}
	bind(g.pass, 0, bindings, count);
}

void gpu_textures_use(std::initializer_list<GpuTexture> textures) {
	_textures_bind(SDL_BindGPUFragmentSamplers, textures);
}

void gpu_vertex_textures_use(std::initializer_list<GpuTexture> textures) {
	_textures_bind(SDL_BindGPUVertexSamplers, textures);
}

void gpu_draw(const GpuSlice& vertices, size_t first, size_t count) {
	const SDL_GPUBufferBinding binding { .buffer = vertices.handle, .offset = vertices.offset };
	SDL_BindGPUVertexBuffers(g.pass, 0, &binding, 1);
	SDL_DrawGPUPrimitives(g.pass, count, 1, first, 0);
}

void gpu_draw(SDL_GPUBuffer* vertices, size_t first, size_t count) {
	gpu_draw(GpuSlice { vertices, 0 }, first, count);
}

void gpu_draw_instances(const GpuSlice& instances, size_t vertices_of_one, size_t count) {
	const SDL_GPUBufferBinding binding { .buffer = instances.handle, .offset = instances.offset };
	SDL_BindGPUVertexBuffers(g.pass, 0, &binding, 1);
	SDL_DrawGPUPrimitives(g.pass, vertices_of_one, count, 0, 0);
}

void gpu_draw_instances(const GpuSlice& instances, const GpuBuf& indices_of_one, size_t first, size_t count) {
	const SDL_GPUBufferBinding binding { .buffer = instances.handle, .offset = instances.offset };
	const SDL_GPUBufferBinding indices { .buffer = indices_of_one.handle };
	SDL_BindGPUVertexBuffers(g.pass, 0, &binding, 1);
	SDL_BindGPUIndexBuffer(g.pass, &indices, SDL_GPU_INDEXELEMENTSIZE_16BIT);
	SDL_DrawGPUIndexedPrimitives(g.pass, indices_of_one.len, count, 0, 0, first);
}

void gpu_draw_instances(SDL_GPUBuffer* vertices, size_t first, size_t count, SDL_GPUBuffer* instances, size_t first_instance, size_t instances_count) {
	const SDL_GPUBufferBinding bindings[] {{ .buffer = vertices }, { .buffer = instances }};
	SDL_BindGPUVertexBuffers(g.pass, 0, bindings, 2);
	SDL_DrawGPUPrimitives(g.pass, count, instances_count, first, first_instance);
}

void gpu_draw_nothing(size_t vertices) {
	SDL_DrawGPUPrimitives(g.pass, vertices, 1, 0, 0);
}

GpuSlice gpu_stream(const void* data, size_t size) {
	g.has_streamed = true;
	auto& frame = g.frames[g.frame];
	while (frame.chunk < frame.chunks.size() && frame.chunks[frame.chunk].staging.used + size > frame.chunks[frame.chunk].staging.size) {
		frame.chunk++;
	}
	if (frame.chunk == frame.chunks.size()) {
		const uint32_t chunk_size = std::max((uint32_t) size, STREAM_SIZE);
		const SDL_GPUBufferCreateInfo info { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = chunk_size };
		frame.chunks.push_back(StreamChunk { _staging_new(chunk_size), _made(SDL_CreateGPUBuffer(g.device, &info), "buffer") });
	}
	auto& chunk = frame.chunks[frame.chunk];
	return GpuSlice { chunk.buffer, _staging_push(chunk.staging, data, size) };
}
