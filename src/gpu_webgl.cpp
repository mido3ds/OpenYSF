// gpu.h by WebGL 2, for browsers.
//
// The first row of a picture is the upper one, as with SDL_GPU: shaders turn y around (tools/shaders), so that viewports, gl_FragCoord and
// dFdy() mean the same. Only the page has its first row below, gpu_show() turns the picture back.
//
// Drawing is only recorded. _replay() hands over all uniforms and vertices at once and draws then, because a driver has to wait or to
// copy when a buffer changes between two draw calls.

#include "gpu.h"

#include <algorithm>
#include <cstring>
#include <variant>

#define GL_GLEXT_PROTOTYPES // glClipControlEXT()
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <SDL3/SDL.h>
#include <emscripten/html5_webgl.h>
#include <glm/common.hpp>
#include <glm/gtc/type_ptr.hpp>

constexpr int UNIFORM_SLOTS = std::extent_v<decltype(GpuShader::uniform_sizes)>;
constexpr int STAGE_TEXTURES = 16; // a fragment shader has the first ones, then come those of the vertex shader
constexpr int UNIT_TO_CHANGE = 2 * STAGE_TEXTURES - 1; // that no shader reads

// where the attributes of one vertex shader are in one buffer
struct VertexArray {
	const GpuShader* shader;
	GLuint id;
};

// SDL declares these three, and only its own code knows what is in them.
struct SDL_GPUBuffer {
	GLuint id;
	GLenum target;
	mu::Vec<VertexArray> arrays; // only if it stays for longer than a frame
};

struct SDL_GPUTexture {
	GLuint id;     // of a renderbuffer if it has samples
	GLenum target;
	GLenum format, type; // of its pixels in our memory
	glm::ivec2 size;
};

struct SDL_GPUSampler {
	GLuint id;
	GpuFilter filter;
	bool repeats_x, repeats_y, repeats_z;
};

struct Framebuffer {
	const SDL_GPUTexture *color, *second_color, *depth;
	int layer;
	GLuint id;
};

struct Program {
	const GpuShader *vertex, *fragment;
	bool has_slow_depth;
	GLuint id;
	GLuint shaders[2]; // until it's ready
	GLuint array; // for vertices that are elsewhere in each frame
	bool is_ready;
};

struct Pipeline {
	GpuPipeline info;
	size_t program;
};

///////////////////////////// recording /////////////////////////////

struct Range {
	uint32_t offset, size; // bytes
};

struct Textures {
	size_t first, count; // in Recording::textures
};

struct PassBegin { GpuPass pass; };
struct PassEnd   { GpuPass pass; };
struct Viewport  { glm::ivec2 corner, size; bool is_far; };
struct Mipmaps   { const SDL_GPUTexture* texture; };

struct Draw {
	size_t pipeline;
	Range uniforms[2][UNIFORM_SLOTS]; // by stage
	Textures textures[2];
	GpuSlice buffers[2];              // of vertices and of instances
	const SDL_GPUBuffer* indices;     // may be null
	size_t first, count, instances;   // instances: 0 if it isn't about them
};

using Command = std::variant<PassBegin, PassEnd, Viewport, Mipmaps, Draw>;

struct Recording {
	mu::Vec<Command> commands;
	mu::Vec<GpuTexture> textures;
	mu::Vec<uint8_t> uniforms, stream;

	// what may still be in the commands
	mu::Vec<SDL_GPUBuffer*> freed_buffers;
	mu::Vec<SDL_GPUTexture*> freed_textures;
};

// what WebGL was told last, so that it isn't told again
struct State {
	const Pipeline* pipeline;
	GLuint program, array;
	Range uniforms[2][UNIFORM_SLOTS];
	const SDL_GPUTexture* textures[2 * STAGE_TEXTURES];
	const SDL_GPUSampler* samplers[2 * STAGE_TEXTURES];
};

static struct {
	EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context;
	bool has_window;
	SDL_GPUTexture* shown = nullptr; // by gpu_show() since the last gpu_wait()
	bool has_clip_control, has_depth_clamp, compiles_in_background;
	bool is_prepared; // by gpu_prepare()
	float anisotropy;
	int samples_max, uniforms_alignment, texture_side_max;

	Recording recording;
	Draw next;    // what the next draw call uses
	GpuPass pass; // that was begun last
	State state;

	GLuint uniforms;
	SDL_GPUBuffer stream;
	mu::Vec<Program> programs;
	mu::Vec<Pipeline> pipelines;
	mu::Vec<Framebuffer> framebuffers;
	mu::Vec<SDL_GPUSampler*> samplers;
} g;

///////////////////////////// device /////////////////////////////

mu::Str gpu_init(SDL_Window* window) {
	EmscriptenWebGLContextAttributes attributes;
	emscripten_webgl_init_context_attributes(&attributes);
	attributes.majorVersion = 2;
	attributes.alpha = attributes.depth = attributes.stencil = attributes.antialias = false; // the page only gets a finished picture
	attributes.powerPreference = EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
	const auto context = emscripten_webgl_create_context("#canvas", &attributes);
	if (context <= 0 || emscripten_webgl_make_context_current(context) != EMSCRIPTEN_RESULT_SUCCESS) {
		return "this browser has no WebGL 2";
	}
	if (!emscripten_webgl_enable_extension(context, "EXT_color_buffer_float")) {
		emscripten_webgl_destroy_context(context);
		return "this browser can't draw to pictures of floats (EXT_color_buffer_float)";
	}
	g.context = context;
	g.has_window = window != nullptr;
	// All corners of a triangle have the same `flat` values, so take them from the first one, as Direct3D and Metal do. Pretending that it's the
	// last one is slow there.
	EM_ASM({
		const extension = GLctx.getExtension("WEBGL_provoking_vertex");
		extension?.provokingVertexWEBGL(extension.FIRST_VERTEX_CONVENTION_WEBGL);
	});
	const char* depth_env = getenv("OPENYSF_DEPTH"); // `slow` draws as browsers without them, to test that way with any other
	const bool slow_depth = depth_env && mu::StrView(depth_env) == "slow";
	g.has_clip_control = !slow_depth && emscripten_webgl_enable_EXT_clip_control(context);
	g.has_depth_clamp = !slow_depth && emscripten_webgl_enable_extension(context, "EXT_depth_clamp");
	g.compiles_in_background = emscripten_webgl_enable_extension(context, "KHR_parallel_shader_compile");
	if (emscripten_webgl_enable_extension(context, "EXT_texture_filter_anisotropic")) {
		glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &g.anisotropy);
	}
	glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &g.uniforms_alignment);
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &g.texture_side_max);
	GLint color = 0, depth = 0; // the first number of each list is the greatest
	glGetInternalformativ(GL_RENDERBUFFER, GL_RGBA8, GL_SAMPLES, 1, &color);
	glGetInternalformativ(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, GL_SAMPLES, 1, &depth);
	g.samples_max = std::max(std::min(color, depth), 1);
	mu::log_debug("WebGL 2, depth: {}, samples: {}, anisotropy: {}", g.has_clip_control ? "fast" : "slow", g.samples_max, g.anisotropy);

	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glDisable(GL_DITHER);
	glFrontFace(GL_CW); // because y is turned around
	if (g.has_clip_control) {
		glClipControlEXT(GL_LOWER_LEFT_EXT, GL_ZERO_TO_ONE_EXT);
	}
	glGenBuffers(1, &g.uniforms);
	g.stream.target = GL_ARRAY_BUFFER;
	glGenBuffers(1, &g.stream.id);
	return {};
}

void gpu_free() {
	if (gpu_exists()) {
		emscripten_webgl_destroy_context(g.context); // with all that was made
		g = {};
	}
}

bool gpu_exists() {
	return g.context > 0;
}

SDL_GPUDevice* gpu_device() {
	return nullptr;
}

///////////////////////////// buffers and textures /////////////////////////////

static GpuBuf _buf_new(const void* data, size_t len, size_t size_of_one, GLenum target) {
	GpuBuf self { .len = len };
	const size_t size = len * size_of_one;
	if (!gpu_exists() || size == 0) {
		return self;
	}
	self.handle = new SDL_GPUBuffer { .target = target };
	glGenBuffers(1, &self.handle->id);
	glBindVertexArray(0); // it remembers which indices it has
	g.state.array = 0;
	glBindBuffer(target, self.handle->id);
	glBufferData(target, size, data, GL_STATIC_DRAW);
	return self;
}

GpuBuf gpu_buf_new(const void* data, size_t len, size_t size_of_one) {
	return _buf_new(data, len, size_of_one, GL_ARRAY_BUFFER);
}

GpuBuf gpu_index_buf_new(const mu::Vec<uint16_t>& indices) {
	return _buf_new(indices.data(), indices.size(), sizeof(uint16_t), GL_ELEMENT_ARRAY_BUFFER);
}

static void _freed_delete() {
	for (auto* buffer : g.recording.freed_buffers) {
		for (const auto& array : buffer->arrays) {
			glDeleteVertexArrays(1, &array.id);
		}
		glDeleteBuffers(1, &buffer->id);
		delete buffer;
	}
	for (auto* texture : g.recording.freed_textures) {
		std::erase_if(g.framebuffers, [&](const Framebuffer& f) {
			const bool uses_it = f.color == texture || f.second_color == texture || f.depth == texture;
			if (uses_it) {
				glDeleteFramebuffers(1, &f.id);
			}
			return uses_it;
		});
		if (texture->target == GL_RENDERBUFFER) {
			glDeleteRenderbuffers(1, &texture->id);
		} else {
			glDeleteTextures(1, &texture->id);
		}
		delete texture;
	}
	g.recording.freed_buffers.clear();
	g.recording.freed_textures.clear();
}

void gpu_buf_free(GpuBuf& self) {
	if (self.handle && gpu_exists()) {
		g.recording.freed_buffers.push_back(self.handle);
		if (g.recording.commands.empty()) {
			_freed_delete();
		}
	}
	self = {};
}

static SDL_GPUSampler* _sampler(GpuFilter filter, bool repeats_x, bool repeats_y, bool repeats_z) {
	for (auto* sampler : g.samplers) {
		if (sampler->filter == filter && sampler->repeats_x == repeats_x && sampler->repeats_y == repeats_y && sampler->repeats_z == repeats_z) {
			return sampler;
		}
	}
	auto self = new SDL_GPUSampler { .filter = filter, .repeats_x = repeats_x, .repeats_y = repeats_y, .repeats_z = repeats_z };
	glGenSamplers(1, &self->id);
	const auto set = [&](GLenum name, GLint value) { glSamplerParameteri(self->id, name, value); };
	set(GL_TEXTURE_MAG_FILTER, filter == GpuFilter::NEAREST ? GL_NEAREST : GL_LINEAR);
	set(GL_TEXTURE_MIN_FILTER, filter == GpuFilter::NEAREST ? GL_NEAREST : filter == GpuFilter::MIPMAPS ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
	set(GL_TEXTURE_WRAP_S, repeats_x ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	set(GL_TEXTURE_WRAP_T, repeats_y ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	set(GL_TEXTURE_WRAP_R, repeats_z ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	if (filter == GpuFilter::COMPARE) {
		set(GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
		set(GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
	}
	if (filter == GpuFilter::MIPMAPS && g.anisotropy > 1) {
		glSamplerParameterf(self->id, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(g.anisotropy, 8.0f)); // the ground is seen at a flat angle
	}
	g.samplers.push_back(self);
	return self;
}

struct Format {
	SDL_GPUTextureFormat sdl;
	GLenum internal, format, type;
};

static const Format& _format(SDL_GPUTextureFormat wanted) {
	static constexpr Format FORMATS[] {
		{SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,     GL_RGBA8,              GL_RGBA,            GL_UNSIGNED_BYTE},
		{SDL_GPU_TEXTUREFORMAT_R8_UNORM,           GL_R8,                 GL_RED,             GL_UNSIGNED_BYTE},
		{SDL_GPU_TEXTUREFORMAT_R16_FLOAT,          GL_R16F,               GL_RED,             GL_HALF_FLOAT},
		{SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, GL_RGBA16F,            GL_RGBA,            GL_HALF_FLOAT},
		{SDL_GPU_TEXTUREFORMAT_R32_FLOAT,          GL_R32F,               GL_RED,             GL_FLOAT},
		{SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, GL_RGBA32F,            GL_RGBA,            GL_FLOAT},
		{SDL_GPU_TEXTUREFORMAT_D32_FLOAT,          GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT},
	};
	for (const auto& format : FORMATS) {
		if (format.sdl == wanted) {
			return format;
		}
	}
	mu::panic("add the format {} to gpu_webgl.cpp", (int) wanted);
}

static void _texture_bind_to_change(const SDL_GPUTexture& self) {
	glActiveTexture(GL_TEXTURE0 + UNIT_TO_CHANGE);
	glBindTexture(self.target, self.id);
}

GpuTexture gpu_texture_new(const GpuTextureInfo& info, const void* pixels) {
	if (!gpu_exists()) {
		return {};
	}
	const auto size = glm::max(info.size, glm::ivec2{1, 1});
	if (std::max(size.x, size.y) > g.texture_side_max) { // else it stays empty and nobody hears of it
		mu::panic("the browser can't make a picture of {}x{} pixels, {} is the most", size.x, size.y, g.texture_side_max);
	}
	const auto& format = _format(info.format);
	auto self = new SDL_GPUTexture { .format = format.format, .type = format.type, .size = size };
	const GpuTexture out { .handle = self, .sampler = _sampler(info.filter, info.repeats_x, info.repeats_y, info.is_cube) };

	if (info.samples > 1) {
		self->target = GL_RENDERBUFFER;
		glGenRenderbuffers(1, &self->id);
		glBindRenderbuffer(GL_RENDERBUFFER, self->id);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, info.samples, format.internal, size.x, size.y);
		return out;
	}

	const bool has_mipmaps = info.filter == GpuFilter::MIPMAPS;
	int levels = 1;
	for (int side = std::max(size.x, size.y); has_mipmaps && side > 1; side /= 2) {
		levels++;
	}
	self->target = info.is_cube ? GL_TEXTURE_3D : info.layers > 1 ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
	glGenTextures(1, &self->id);
	_texture_bind_to_change(*self);
	if (self->target == GL_TEXTURE_2D) {
		glTexStorage2D(self->target, levels, format.internal, size.x, size.y);
	} else {
		glTexStorage3D(self->target, levels, format.internal, size.x, size.y, info.layers);
	}
	if (pixels != nullptr) {
		if (self->target == GL_TEXTURE_2D) {
			glTexSubImage2D(self->target, 0, 0, 0, size.x, size.y, format.format, format.type, pixels);
		} else {
			glTexSubImage3D(self->target, 0, 0, 0, 0, size.x, size.y, info.layers, format.format, format.type, pixels);
		}
		if (levels > 1) {
			glGenerateMipmap(self->target);
		}
	}
	return out;
}

GpuTexture gpu_texture_from_surface(SDL_Surface& rgba, GpuFilter filter) {
	if (!gpu_exists()) {
		return {};
	}
	if (const int size = std::max(rgba.w, rgba.h); size > g.texture_side_max) {
		mu::log_warning("a picture of {}x{} pixels is too big, make it smaller", rgba.w, rgba.h);
		const auto scaled = [&](int side) { return std::max(int((int64_t) side * g.texture_side_max / size), 1); };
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
		g.recording.freed_textures.push_back(self.handle);
		if (g.recording.commands.empty()) {
			_freed_delete();
		}
	}
	self = {};
}

void gpu_mipmaps_make(const GpuTexture& self) {
	g.recording.commands.push_back(Mipmaps { self.handle });
}

int gpu_samples_supported(int wanted) {
	for (const int samples : {8, 4, 2}) {
		if (samples <= std::min(wanted, g.samples_max)) {
			return samples;
		}
	}
	return 1;
}

///////////////////////////// pipelines /////////////////////////////

// Without EXT_clip_control WebGL would throw the exactness of our depth away, see shaders/world.glsl. So the vertex shader hands it over, and
// the fragment shader writes it. That is slower, because nothing hidden can be left out before. All samples of a pixel get the same depth, the
// one of a place that the triangle covers (centroid), or what is behind a ridge would be seen on it. What is BEHIND has the depth of its viewport.
static GLuint _shader_new(const GpuShader& info, bool has_slow_depth) {
	mu::Str source = info.essl;
	if (has_slow_depth) {
		constexpr mu::StrView MAIN = "void main()";
		source.replace(source.find(MAIN), MAIN.size(), "void main_()");
		source += info.stage == GpuStage::VERTEX
			? "\ncentroid out highp vec2 depth_zw;\nvoid main() { main_(); depth_zw = gl_Position.zw; gl_Position.z = 0.0; }\n"
			: "\ncentroid in highp vec2 depth_zw;\nvoid main() { main_(); gl_FragDepth = depth_zw.x / depth_zw.y; }\n";
	}
	const auto id = glCreateShader(info.stage == GpuStage::VERTEX ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
	const char* text = source.c_str();
	glShaderSource(id, 1, &text, nullptr);
	glCompileShader(id);
	return id;
}

// begins to compile it if it's new
static size_t _program_begin(const GpuPipeline& info) {
	const bool has_slow_depth = info.depth != GpuDepth::NONE && info.depth != GpuDepth::BEHIND && (!g.has_clip_control || (info.clamps_depth && !g.has_depth_clamp));
	for (size_t i = 0; i < g.programs.size(); i++) {
		const auto& program = g.programs[i];
		if (program.vertex == info.vertex && program.fragment == info.fragment && program.has_slow_depth == has_slow_depth) {
			return i;
		}
	}
	if (g.is_prepared) {
		mu::log_warning("{} and {} are compiled in the middle of the game, add them to PROGRAMS in web.cpp", info.vertex->name, info.fragment->name);
	}
	Program self { .vertex = info.vertex, .fragment = info.fragment, .has_slow_depth = has_slow_depth, .id = glCreateProgram(),
		.shaders = {_shader_new(*info.vertex, has_slow_depth), _shader_new(*info.fragment, has_slow_depth)} };
	for (const auto shader : self.shaders) {
		glAttachShader(self.id, shader);
	}
	glLinkProgram(self.id);
	g.programs.push_back(self);
	return g.programs.size() - 1;
}

// waits until it's compiled
static void _program_finish(Program& self) {
	const auto &vertex = *self.vertex, &fragment = *self.fragment;
	GLint is_linked = 0;
	glGetProgramiv(self.id, GL_LINK_STATUS, &is_linked);
	if (!is_linked && !emscripten_is_webgl_context_lost(g.context)) {
		char log[2000] {};
		mu::Str all;
		for (const auto shader : self.shaders) {
			glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
			all += log;
		}
		glGetProgramInfoLog(self.id, sizeof(log), nullptr, log);
		mu::panic("the browser can't make {} and {}: {}{}", vertex.name, fragment.name, all, log);
	}
	for (const auto shader : self.shaders) {
		glDeleteShader(shader);
	}

	glUseProgram(self.id);
	g.state.program = self.id;
	for (const bool is_fragment : {false, true}) {
		const auto& shader = is_fragment ? fragment : vertex;
		const auto prefix = is_fragment ? "fragment" : "vertex";
		for (uint32_t i = 0; i < shader.uniforms; i++) {
			const auto index = glGetUniformBlockIndex(self.id, mu::str_tmpf("{}_uniforms_{}", prefix, i).c_str());
			if (index != GL_INVALID_INDEX) {
				glUniformBlockBinding(self.id, index, i + is_fragment * UNIFORM_SLOTS);
			}
		}
		for (uint32_t i = 0; i < shader.samplers; i++) {
			glUniform1i(glGetUniformLocation(self.id, mu::str_tmpf("{}_texture_{}", prefix, i).c_str()), i + !is_fragment * STAGE_TEXTURES);
		}
	}
	glGenVertexArrays(1, &self.array);
	self.is_ready = true;
}

size_t gpu_prepare(std::span<const GpuPipeline> pipelines) {
	if (!gpu_exists()) {
		return pipelines.size();
	}
	size_t ready = 0;
	bool has_waited = false;
	for (const auto& info : pipelines) {
		auto& program = g.programs[_program_begin(info)];
		if (!program.is_ready && !has_waited) {
			GLint is_compiled = true;
			if (g.compiles_in_background) {
				glGetProgramiv(program.id, GL_COMPLETION_STATUS_KHR, &is_compiled);
			}
			has_waited = !g.compiles_in_background; // for one in each call, so that the page can show how far it is
			if (is_compiled) {
				_program_finish(program);
			}
		}
		ready += program.is_ready;
	}
	g.is_prepared = ready == pipelines.size();
	return ready;
}

void gpu_pipeline_use(const GpuPipeline& info) {
	const auto found = std::find_if(g.pipelines.begin(), g.pipelines.end(), [&](const Pipeline& p) { return p.info == info; });
	g.next.pipeline = found - g.pipelines.begin();
	if (found == g.pipelines.end()) {
		const auto program = _program_begin(info);
		if (!g.programs[program].is_ready) {
			_program_finish(g.programs[program]);
		}
		g.pipelines.push_back(Pipeline { info, program });
	}
}

///////////////////////////// drawing what was recorded /////////////////////////////

static void _enable(GLenum what, bool on) {
	on ? glEnable(what) : glDisable(what);
}

static void _attach(GLenum where, const SDL_GPUTexture* texture, int layer) {
	if (texture == nullptr) {
		return;
	}
	if (texture->target == GL_RENDERBUFFER) {
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, where, GL_RENDERBUFFER, texture->id);
	} else if (texture->target == GL_TEXTURE_2D) {
		glFramebufferTexture2D(GL_FRAMEBUFFER, where, GL_TEXTURE_2D, texture->id, 0);
	} else {
		glFramebufferTextureLayer(GL_FRAMEBUFFER, where, texture->id, 0, layer);
	}
}

static GLuint _framebuffer(const SDL_GPUTexture* color, int layer = 0, const SDL_GPUTexture* second_color = nullptr, const SDL_GPUTexture* depth = nullptr) {
	for (const auto& f : g.framebuffers) {
		if (f.color == color && f.layer == layer && f.second_color == second_color && f.depth == depth) {
			return f.id;
		}
	}
	Framebuffer self { .color = color, .second_color = second_color, .depth = depth, .layer = layer };
	glGenFramebuffers(1, &self.id);
	glBindFramebuffer(GL_FRAMEBUFFER, self.id);
	_attach(GL_COLOR_ATTACHMENT0, color, layer);
	_attach(GL_COLOR_ATTACHMENT1, second_color, 0);
	_attach(GL_DEPTH_ATTACHMENT, depth, 0);
	const GLenum buffers[] {color ? GL_COLOR_ATTACHMENT0 : (GLenum) GL_NONE, GL_COLOR_ATTACHMENT1};
	glDrawBuffers(second_color ? 2 : 1, buffers);
	if (const auto status = glCheckFramebufferStatus(GL_FRAMEBUFFER); status != GL_FRAMEBUFFER_COMPLETE) {
		mu::log_error("the browser can't draw to a picture, status {:#x}", status);
	}
	g.framebuffers.push_back(self);
	return self.id;
}

static GLuint _framebuffer_of(const GpuPass& pass) {
	return _framebuffer(pass.color, pass.color_layer, pass.second_color, pass.depth);
}

static void _run(const Viewport& self) {
	glViewport(self.corner.x, self.corner.y, self.size.x, self.size.y);
	glScissor(self.corner.x, self.corner.y, self.size.x, self.size.y);
	glDepthRangef(0, self.is_far ? 0 : 1);
}

static void _run(const PassBegin& self) {
	const auto& pass = self.pass;
	glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer_of(pass));
	_run(Viewport { {0, 0}, (pass.color ? pass.color : pass.depth)->size });
	glColorMask(true, true, true, true); // both hold for clearing too
	glDepthMask(true);
	g.state.pipeline = nullptr;
	if (pass.clears_color && pass.color) {
		glClearBufferfv(GL_COLOR, 0, glm::value_ptr(pass.clear_color));
		if (pass.second_color) {
			glClearBufferfv(GL_COLOR, 1, glm::value_ptr(pass.clear_color));
		}
	}
	if (pass.clears_depth && pass.depth) {
		const float infinity = 0;
		glClearBufferfv(GL_DEPTH, 0, &infinity);
	}
}

static void _run(const PassEnd& self) {
	const auto& pass = self.pass;
	const auto framebuffer = _framebuffer_of(pass);
	if (pass.resolve) {
		const auto size = pass.color->size;
		const auto to = _framebuffer(pass.resolve);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
		glDisable(GL_SCISSOR_TEST);
		glBlitFramebuffer(0, 0, size.x, size.y, 0, 0, size.x, size.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		glEnable(GL_SCISSOR_TEST);
	}
	// phones needn't write to their memory what nobody reads
	GLenum unneeded[2];
	int count = 0;
	if (pass.resolve && !pass.keeps_samples) {
		unneeded[count++] = GL_COLOR_ATTACHMENT0;
	}
	if (pass.depth && !pass.keeps_depth) {
		unneeded[count++] = GL_DEPTH_ATTACHMENT;
	}
	if (count > 0) {
		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
		glInvalidateFramebuffer(GL_FRAMEBUFFER, count, unneeded);
	}
}

static void _run(const Mipmaps& self) {
	_texture_bind_to_change(*self.texture);
	glGenerateMipmap(self.texture->target);
}

static void _pipeline_bind(const Pipeline& self) {
	if (g.state.pipeline == &self) {
		return;
	}
	g.state.pipeline = &self;
	const auto& program = g.programs[self.program];
	if (g.state.program != program.id) {
		g.state.program = program.id;
		glUseProgram(program.id);
	}
	const auto& info = self.info;
	_enable(GL_BLEND, info.blend != GpuBlend::NONE && info.blend != GpuBlend::COVERAGE);
	const bool is_glow = info.blend == GpuBlend::GLOW;
	glBlendFuncSeparate(info.blend == GpuBlend::PREMULTIPLIED ? GL_ONE : GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, is_glow ? GL_ZERO : GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glColorMask(!is_glow, !is_glow, !is_glow, info.blend != GpuBlend::COVERAGE);
	_enable(GL_SAMPLE_ALPHA_TO_COVERAGE, info.blend == GpuBlend::COVERAGE);
	_enable(GL_DEPTH_TEST, info.depth != GpuDepth::NONE);
	glDepthFunc(info.depth == GpuDepth::BEHIND ? GL_EQUAL : GL_GREATER);
	glDepthMask(info.depth == GpuDepth::TEST_AND_WRITE);
	_enable(GL_CULL_FACE, info.culls_back);
	if (g.has_depth_clamp) {
		_enable(GL_DEPTH_CLAMP_EXT, info.clamps_depth);
	}
}

static void _uniforms_bind(const Draw& draw, const Pipeline& pipeline) {
	for (const bool is_fragment : {false, true}) {
		const auto& shader = is_fragment ? *pipeline.info.fragment : *pipeline.info.vertex;
		for (uint32_t slot = 0; slot < shader.uniforms; slot++) {
			const auto& wanted = draw.uniforms[is_fragment][slot];
			auto& bound = g.state.uniforms[is_fragment][slot];
			if (wanted.size > 0 && (wanted.offset != bound.offset || wanted.size != bound.size)) {
				bound = wanted;
				glBindBufferRange(GL_UNIFORM_BUFFER, slot + is_fragment * UNIFORM_SLOTS, g.uniforms, wanted.offset, wanted.size);
			}
		}
	}
}

static void _textures_bind(const Draw& draw, const Pipeline& pipeline) {
	for (const bool is_fragment : {false, true}) {
		const auto& shader = is_fragment ? *pipeline.info.fragment : *pipeline.info.vertex;
		const auto& wanted = draw.textures[is_fragment];
		for (size_t i = 0; i < std::min<size_t>(shader.samplers, wanted.count); i++) {
			const auto& texture = g.recording.textures[wanted.first + i];
			const size_t unit = i + !is_fragment * STAGE_TEXTURES;
			if (texture.handle && g.state.textures[unit] != texture.handle) {
				g.state.textures[unit] = texture.handle;
				glActiveTexture(GL_TEXTURE0 + unit);
				glBindTexture(texture.handle->target, texture.handle->id);
			}
			if (texture.sampler && g.state.samplers[unit] != texture.sampler) {
				g.state.samplers[unit] = texture.sampler;
				glBindSampler(unit, texture.sampler->id);
			}
		}
	}
}

// of the vertex array that is bound
static void _attributes_set(const GpuShader& shader, const GpuSlice (&buffers)[2]) {
	uint32_t strides[2] {}, offsets[2] {buffers[0].offset, buffers[1].offset};
	for (const auto& attribute : shader.attributes) {
		strides[attribute.is_instance] += attribute.components * sizeof(float);
	}
	for (GLuint i = 0; i < std::size(shader.attributes) && shader.attributes[i].components > 0; i++) {
		const auto& [components, is_instance] = shader.attributes[i];
		glBindBuffer(GL_ARRAY_BUFFER, buffers[is_instance].handle->id);
		glEnableVertexAttribArray(i);
		glVertexAttribPointer(i, components, GL_FLOAT, false, strides[is_instance], (const void*) (uintptr_t) offsets[is_instance]);
		glVertexAttribDivisor(i, is_instance);
		offsets[is_instance] += components * sizeof(float);
	}
}

static void _array_bind(GLuint id) {
	if (g.state.array != id) {
		g.state.array = id;
		glBindVertexArray(id);
	}
}

static void _vertices_bind(const Draw& draw, const Pipeline& pipeline) {
	const auto& program = g.programs[pipeline.program];
	const auto* buffer = draw.buffers[0].handle;
	const bool stays = buffer != nullptr && buffer != &g.stream && buffer == draw.buffers[1].handle && draw.buffers[0].offset == 0 && !draw.indices;
	if (!stays) {
		_array_bind(program.array);
		if (buffer != nullptr) {
			_attributes_set(*program.vertex, draw.buffers);
		}
		if (draw.indices) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, draw.indices->id);
		}
		return;
	}
	auto& arrays = draw.buffers[0].handle->arrays;
	for (const auto& array : arrays) {
		if (array.shader == program.vertex) {
			_array_bind(array.id);
			return;
		}
	}
	VertexArray array { .shader = program.vertex };
	glGenVertexArrays(1, &array.id);
	arrays.push_back(array);
	_array_bind(array.id);
	_attributes_set(*program.vertex, draw.buffers);
}

static GLenum _primitive(SDL_GPUPrimitiveType type) {
	switch (type) {
	case SDL_GPU_PRIMITIVETYPE_TRIANGLELIST:  return GL_TRIANGLES;
	case SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP: return GL_TRIANGLE_STRIP;
	case SDL_GPU_PRIMITIVETYPE_LINELIST:      return GL_LINES;
	case SDL_GPU_PRIMITIVETYPE_LINESTRIP:     return GL_LINE_STRIP;
	case SDL_GPU_PRIMITIVETYPE_POINTLIST:     return GL_POINTS;
	}
	return GL_TRIANGLES;
}

static void _run(const Draw& self) {
	const auto& pipeline = g.pipelines[self.pipeline];
	_pipeline_bind(pipeline);
	_uniforms_bind(self, pipeline);
	_textures_bind(self, pipeline);
	_vertices_bind(self, pipeline);
	const auto primitive = _primitive(pipeline.info.primitive);
	if (self.indices) {
		glDrawElementsInstanced(primitive, self.count, GL_UNSIGNED_SHORT, nullptr, self.instances);
	} else if (self.instances > 0) {
		glDrawArraysInstanced(primitive, self.first, self.count, self.instances);
	} else {
		glDrawArrays(primitive, self.first, self.count);
	}
}

static void _replay() {
	auto& recording = g.recording;
	if (!recording.commands.empty()) {
		glBindVertexArray(0);
		if (!recording.uniforms.empty()) {
			glBindBuffer(GL_UNIFORM_BUFFER, g.uniforms);
			glBufferData(GL_UNIFORM_BUFFER, recording.uniforms.size(), recording.uniforms.data(), GL_STREAM_DRAW);
		}
		if (!recording.stream.empty()) {
			glBindBuffer(GL_ARRAY_BUFFER, g.stream.id);
			glBufferData(GL_ARRAY_BUFFER, recording.stream.size(), recording.stream.data(), GL_STREAM_DRAW);
		}
		g.state = {}; // ImGui has changed it
		glUseProgram(0);
		glEnable(GL_SCISSOR_TEST);
		glDisable(GL_STENCIL_TEST);
		glBlendEquation(GL_FUNC_ADD);
		for (const auto& command : recording.commands) {
			std::visit([](const auto& what) { _run(what); }, command);
		}
		glBindVertexArray(0);
		g.state.array = 0;
	}
	recording.commands.clear();
	recording.textures.clear();
	recording.uniforms.clear();
	recording.stream.clear();
	_freed_delete();
	g.next = {};
}

///////////////////////////// frame /////////////////////////////

void gpu_frame_begin() {
	g.next = {};
}

void gpu_frame_split() {
	_replay();
}

void gpu_frame_end(SDL_GPUTexture*, glm::ivec2) {
	_replay(); // the page has the picture by gpu_show() already
}

void gpu_show(SDL_GPUTexture* picture, glm::ivec2 size) {
	_replay();
	g.shown = picture;
	if (!g.has_window) {
		return;
	}
	glm::ivec2 page;
	emscripten_webgl_get_drawing_buffer_size(g.context, &page.x, &page.y);
	const auto from = _framebuffer(picture);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
	glDisable(GL_SCISSOR_TEST);
	glColorMask(true, true, true, true);
	glBlitFramebuffer(0, 0, size.x, size.y, 0, page.y, page.x, 0, GL_COLOR_BUFFER_BIT, size == page ? GL_NEAREST : GL_LINEAR);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void gpu_wait() {
	// glFinish() doesn't wait in a browser, but who asks for a pixel of the finished picture has to
	if (const auto picture = std::exchange(g.shown, nullptr)) {
		uint8_t pixel[16];
		glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer(picture));
		glReadPixels(0, 0, 1, 1, picture->format, picture->type, pixel);
	}
}

bool gpu_frame_end_and_read(SDL_GPUTexture* picture, glm::ivec2 size, mu::Vec<uint8_t>& out_rgba, int bytes_of_pixel) {
	_replay();
	out_rgba.resize((size_t) size.x * size.y * bytes_of_pixel);
	glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer(picture));
	glReadPixels(0, 0, size.x, size.y, picture->format, picture->type, out_rgba.data());
	return glGetError() == GL_NO_ERROR;
}

SDL_GPUCommandBuffer* gpu_commands() {
	return nullptr;
}

SDL_GPURenderPass* gpu_pass() {
	return nullptr;
}

void gpu_pass_begin(const GpuPass& info) {
	g.pass = info;
	g.recording.commands.push_back(PassBegin { info });
}

void gpu_pass_end() {
	g.recording.commands.push_back(PassEnd { g.pass });
}

void gpu_viewport_set(glm::ivec2 corner, glm::ivec2 size, bool is_far) {
	g.recording.commands.push_back(Viewport { corner, size, is_far });
}

///////////////////////////// drawing /////////////////////////////

// offset of the copy of `data`
static uint32_t _push(mu::Vec<uint8_t>& self, const void* data, size_t size, size_t alignment) {
	const size_t offset = self.size();
	self.resize(offset + (size + alignment - 1) / alignment * alignment);
	memcpy(self.data() + offset, data, size);
	return offset;
}

void gpu_uniforms_set(GpuStage stage, uint32_t slot, const void* data, size_t size) {
	g.next.uniforms[stage == GpuStage::FRAGMENT][slot] = { _push(g.recording.uniforms, data, size, g.uniforms_alignment), (uint32_t) size };
}

static void _textures_use(GpuStage stage, std::initializer_list<GpuTexture> textures) {
	auto& all = g.recording.textures;
	g.next.textures[stage == GpuStage::FRAGMENT] = { all.size(), textures.size() };
	all.insert(all.end(), textures.begin(), textures.end());
}

void gpu_textures_use(std::initializer_list<GpuTexture> textures) {
	_textures_use(GpuStage::FRAGMENT, textures);
}

void gpu_vertex_textures_use(std::initializer_list<GpuTexture> textures) {
	_textures_use(GpuStage::VERTEX, textures);
}

static void _draw(const GpuSlice& vertices, const GpuSlice& instances, const SDL_GPUBuffer* indices, size_t first, size_t count, size_t instances_count) {
	auto draw = g.next;
	draw.buffers[0] = vertices;
	draw.buffers[1] = instances;
	draw.indices = indices;
	draw.first = first;
	draw.count = count;
	draw.instances = instances_count;
	g.recording.commands.push_back(draw);
}

void gpu_draw(const GpuSlice& vertices, size_t first, size_t count) {
	_draw(vertices, vertices, nullptr, first, count, 0);
}

void gpu_draw(SDL_GPUBuffer* vertices, size_t first, size_t count) {
	gpu_draw(GpuSlice { vertices, 0 }, first, count);
}

void gpu_draw_instances(const GpuSlice& instances, size_t vertices_of_one, size_t count) {
	_draw(instances, instances, nullptr, 0, vertices_of_one, count);
}

// WebGL can't begin with an instance that isn't the first one, but anywhere in a buffer
static GpuSlice _from_instance(const GpuSlice& instances, size_t first) {
	uint32_t stride = 0;
	for (const auto& attribute : g.pipelines[g.next.pipeline].info.vertex->attributes) {
		stride += attribute.is_instance ? attribute.components * sizeof(float) : 0;
	}
	return { instances.handle, uint32_t(instances.offset + first * stride) };
}

void gpu_draw_instances(const GpuSlice& instances, const GpuBuf& indices_of_one, size_t first, size_t count) {
	const auto from = _from_instance(instances, first);
	_draw(from, from, indices_of_one.handle, 0, indices_of_one.len, count);
}

void gpu_draw_instances(SDL_GPUBuffer* vertices, size_t first, size_t count, SDL_GPUBuffer* instances, size_t first_instance, size_t instances_count) {
	_draw({ vertices, 0 }, _from_instance({ instances, 0 }, first_instance), nullptr, first, count, instances_count);
}

void gpu_draw_nothing(size_t vertices) {
	_draw({}, {}, nullptr, 0, vertices, 0);
}

GpuSlice gpu_stream(const void* data, size_t size) {
	return { &g.stream, _push(g.recording.stream, data, size, 16) };
}
