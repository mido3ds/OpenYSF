#undef near
#undef far

#include <algorithm>
#include <cfloat>

#include <SDL.h>
#include <SDL_image.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include "world.h"
#include "canvas_shaders.h"
#include "stroke_font.h"

// 4 bytes for each pixel, all white if the file is malformed
static SDL_Surface* _surface_load(mu::StrView relative_path) {
	SDL_Surface* file = IMG_Load(assets_path(relative_path).c_str());
	SDL_Surface* self = file ? SDL_ConvertSurfaceFormat(file, SDL_PIXELFORMAT_RGBA32, 0) : nullptr;
	SDL_FreeSurface(file);
	if (self == nullptr) {
		mu::log_error("failed to load '{}', err: {}", relative_path, SDL_GetError());
		self = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_RGBA32);
		if (self == nullptr) {
			mu::panic("no memory for a picture: {}", SDL_GetError());
		}
		SDL_FillRect(self, nullptr, 0xFFFFFFFF);
	}
	return self;
}

///////////////////////////// what others put on the canvas /////////////////////////////

glm::mat4 canvas_around_camera(const World& world, const glm::mat4& model) {
	glm::mat4 around_camera = model;
	around_camera[3] -= glm::vec4{world.camera.position, 0};
	return around_camera;
}

glm::mat4 canvas_projection_view_model(const World& world, const glm::mat4& model) {
	return world.mats.projection_rotation * canvas_around_camera(world, model);
}

// things are visible until fog leaves less than half a step of an 8 bit color of them
constexpr float FOG_INVISIBLE = 2.5f; // sqrt(-ln(1/512)), a multiple of 1 / Atmosphere::fog_density

float canvas_size_on_screen(const World& world, const glm::mat4& projection_view_model, const AABB& box) {
	if (glm::any(glm::greaterThan(box.min, box.max))) {
		return 0; // empty
	}

	const glm::vec3 margin = (box.max - box.min) * 0.1f; // for parts that stick out when they are animated
	const glm::vec3 min = box.min - margin, max = box.max + margin;

	int outside[6] {}; // of each plane of the frustum
	bool behind = false;
	float nearest = FLT_MAX;
	glm::vec2 lowest {FLT_MAX}, highest {-FLT_MAX};
	for (int i = 0; i < 8; i++) {
		const auto p = projection_view_model * glm::vec4{i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z, 1};
		for (int axis = 0; axis < 3; axis++) {
			outside[axis*2 + 0] += p[axis] < -p.w;
			outside[axis*2 + 1] += p[axis] > +p.w;
		}
		nearest = std::min(nearest, p.w);
		if (p.w <= world.projection.near) {
			behind = true;
		} else {
			lowest = glm::min(lowest, glm::vec2(p) / p.w);
			highest = glm::max(highest, glm::vec2(p) / p.w);
		}
	}

	if (std::any_of(std::begin(outside), std::end(outside), [](int count) { return count == 8; })
		|| nearest * world.canvas.atmosphere.fog_density > FOG_INVISIBLE) {
		return 0;
	}
	if (behind) {
		return FLT_MAX;
	}
	const auto size = (highest - lowest) / 2.0f;
	return std::max(size.x * world.projection.aspect, size.y);
}

void canvas_add_mesh(World& world, const Mesh& mesh, const glm::mat4& around_camera, CanvasMeshKind kind, float brightness) {
	const auto projection_view_model = world.mats.projection_rotation * around_camera;
	const glm::mat3 model_normal {around_camera}; // models only move and turn

	auto& meshes = world.canvas.meshes;
	auto& list = kind == CanvasMeshKind::COCKPIT ? meshes.list_cockpit
		: kind == CanvasMeshKind::SCENERY ? meshes.list_scenery : meshes.list_regular;
	list.push_back(canvas::Mesh {
		.vao = mesh.gl_buf.vao,
		.buf_len = mesh.num_opaque_vertices,
		.projection_view_model = projection_view_model,
		.model_normal = model_normal,
		.brightness = brightness,
	});

	for (const auto& face : mesh.transparent_faces) {
		meshes.list_transparent.push_back(canvas::TransparentFace {
			.vao = mesh.gl_buf.vao,
			.first = face.first,
			.buf_len = face.len,
			.projection_view_model = projection_view_model,
			.model_normal = model_normal,
			.brightness = brightness,
			.distance = (projection_view_model * glm::vec4{face.center, 1}).w,
		});
	}

	if (brightness < 1) {
		return;
	}
	for (size_t zlid : mesh.zls) {
		const Face& face = mesh.faces[zlid];
		canvas_add(world.canvas, canvas::ZLPoint {
			.center = around_camera * glm::vec4{face.center, 1.0f},
			.color = face.color,
		});
	}
}

bool canvas_shadow_matrix(const World& world, const glm::vec3& point, const glm::vec3& normal, glm::mat4& out) {
	const auto& to_sun = world.canvas.atmosphere.sun_dir;
	const float slope = glm::dot(normal, to_sun);
	if (slope < 0.1f) {
		return false;
	}

	// v - to_sun * dot(normal, v - point) / slope
	for (int column = 0; column < 3; column++) {
		out[column] = glm::vec4{-to_sun * normal[column] / slope, 0};
		out[column][column] += 1;
	}
	out[3] = glm::vec4{to_sun * glm::dot(normal, point - world.camera.position) / slope, 1};
	return true;
}

canvas::Atmosphere canvas_atmosphere(const World& world) {
	const auto& settings = world.settings.rendering;
	const auto& environment = world.environment;

	// Pictures of the YSFLIGHT manual have a light gray horizon, whatever SKY is.
	constexpr glm::vec3 HAZE {0.68f, 0.70f, 0.72f};
	constexpr float FIVE_PERCENT = 1.7308f; // exp(-FIVE_PERCENT^2) = 0.05
	constexpr float HAZE_TOP = 2000; // metres, above is clear air
	const float altitude = -world.camera.position.y;

	canvas::Atmosphere self {
		.sky_color = world.scenery.root_fld.sky_color,
		.ambient = settings.ambient_color,
		.sun_dir = -glm::vec3{0, 1, 0},
		.haze_density = FIVE_PERCENT / std::max(environment.visibility, 1.0f),
		.shadow_strength = 0.65f,
	};
	self.haze_color = glm::mix(HAZE, self.sky_color, 0.1f);
	float fog_density = self.haze_density * std::min(HAZE_TOP / std::max(altitude, 1.0f), 1.0f); // only a part of the way is in the haze

	if (glm::length(settings.light_dir) > 0.0001f) {
		self.sun_dir = glm::normalize(settings.light_dir);
	}
	// level ground has the colors that files give it, unless the sun is very low
	self.sunlight = glm::max(1.0f - self.ambient, 0.0f) / std::max(-self.sun_dir.y, 0.5f);

	if (environment.night) {
		// dark blue, so the horizon and mountains are visible
		self.sky_color = self.sky_color * 0.05f + glm::vec3{0.01f, 0.02f, 0.06f};
		self.haze_color = self.haze_color * 0.08f + glm::vec3{0.01f, 0.03f, 0.08f};
		self.ambient *= 0.4f;
		self.sunlight *= 0.1f; // the moon
		self.shadow_strength = 0;
	}

	for (const auto& layer : environment.clouds) {
		const float coverage = glm::clamp(layer.coverage, 0.0f, 1.0f);
		if (altitude < layer.bottom) {
			self.sunlight *= 1 - 0.7f * coverage;
			self.shadow_strength *= 1 - coverage;
		}
	}

	constexpr float VISIBILITY_IN_CLOUDS = 80; // metres
	if (const float density = cloud_density_at(world, world.camera.position); density > 0 && world.settings.rendering.clouds) {
		// from kilometres to metres over the edge of the cloud, evenly to the eye
		self.haze_density *= std::pow(FIVE_PERCENT / VISIBILITY_IN_CLOUDS / self.haze_density, density);
		fog_density *= std::pow(FIVE_PERCENT / VISIBILITY_IN_CLOUDS / fog_density, density);
		self.fog_density = fog_density;
	} else {
		self.fog_density = settings.fog_enabled ? fog_density : 0;
	}
	return self;
}

///////////////////////////// OpenGL helpers /////////////////////////////

// use it, and set the uniforms of GLSL_WORLD_FUNCTIONS
static void _program_use(World& world, GLProgram& program) {
	const auto& atmosphere = world.canvas.atmosphere;
	gl_program_use(program);
	gl_program_uniform_set(program, "depth_scale", 1.0f / std::log2(1.0f + world.projection.far));
	gl_program_uniform_set(program, "view_scale", glm::vec2{world.mats.projection_inverse[0][0], world.mats.projection_inverse[1][1]});
	gl_program_uniform_set(program, "view_center", world.projection.center);
	gl_program_uniform_set(program, "fog_density", atmosphere.fog_density);
	gl_program_uniform_set(program, "haze_color", atmosphere.haze_color);

	const auto& sun = atmosphere.sun_dir;
	gl_program_uniform_set(program, "glint_dir", glm::mat3(world.mats.view) * glm::vec3{sun.x, -sun.y, sun.z});
	// nothing of it where clouds or the night hide the sun
	gl_program_uniform_set(program, "glint_light", world.settings.rendering.lighting ? atmosphere.sunlight * atmosphere.shadow_strength : glm::vec3{});

	const auto& spots = world.canvas.list_spots;
	const int count = std::min((int) spots.size(), SPOTS_MAX);
	glm::vec3 positions[SPOTS_MAX], directions[SPOTS_MAX];
	const glm::mat3 to_view {world.mats.view};
	for (int i = 0; i < count; i++) {
		positions[i] = to_view * spots[i].position;
		directions[i] = to_view * spots[i].direction;
	}
	gl_program_uniform_set(program, "spots_count", count);
	if (count > 0) {
		glUniform3fv(glGetUniformLocation(program.id, "spots_position"), count, glm::value_ptr(positions[0]));
		glUniform3fv(glGetUniformLocation(program.id, "spots_direction"), count, glm::value_ptr(directions[0]));
	}
}

// replace what is in a buffer and draw it
template<typename T>
static void _buf_draw(GLBuf& buf, const mu::Vec<T>& vertices, GLenum primitive_type) {
	glBindVertexArray(buf.vao);
	glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
	glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(T), vertices.data(), GL_STREAM_DRAW);
	glDrawArrays(primitive_type, 0, vertices.size());
}

// Sizes on the HUD are pixels of a picture of that shape, and grow with the real one.
constexpr float HUD_HEIGHT = 680, HUD_ASPECT = 1028 / 680.0f;

// vertex of canvas.lines
struct LineVertex {
	glm::vec4 position; // clip space
	glm::vec4 color;
};

// A line as two triangles, because lines are one pixel wide in the core profile on macOS.
// a and b are in clip space, width is in pixels.
static void _line_push(mu::Vec<LineVertex>& out, glm::vec4 a, glm::vec4 b, const glm::vec4& color, float width, glm::vec2 picture_size) {
	constexpr float NEAR = 0.001f;
	if (a.w < NEAR && b.w < NEAR) {
		return; // behind the camera
	}
	if (a.w < NEAR) {
		a = glm::mix(a, b, (NEAR - a.w) / (b.w - a.w));
	} else if (b.w < NEAR) {
		b = glm::mix(b, a, (NEAR - b.w) / (a.w - b.w));
	}

	const auto along = (glm::vec2(b) / b.w - glm::vec2(a) / a.w) * picture_size;
	const float length = glm::length(along);
	const auto across = length > 0 ? glm::vec2{-along.y, along.x} / length : glm::vec2{1, 0};
	const glm::vec4 offset {across * width / picture_size, 0, 0};

	const LineVertex corners[] {
		{a + offset * a.w, color}, {a - offset * a.w, color},
		{b + offset * b.w, color}, {b - offset * b.w, color},
	};
	for (int i : {0, 1, 2, 2, 1, 3}) {
		out.push_back(corners[i]);
	}
}

struct TextVertex {
	glm::vec4 position; // clip space
	glm::vec4 color;
	glm::vec2 uv;
};

// to_clip: from coordinates of the text (metres or pixels, +y is up) to clip space
template<typename F>
static void _text_push(mu::Vec<TextVertex>& out, const World& world, mu::StrView text, float scale, const glm::vec4& color, F to_clip) {
	const auto& glyphs = world.canvas.text.glyphs;
	float cursor = 0;
	for (const char c : text) {
		const auto& glyph = glyphs[(uint8_t) c < glyphs.size() ? c : '?'];

		const float left = cursor + glyph.bearing.x * scale, right = left + glyph.size.x * scale;
		const float top = glyph.bearing.y * scale, bottom = top - glyph.size.y * scale;

		const TextVertex corners[] {
			{to_clip(left, top),     color, glyph.uv_min},
			{to_clip(left, bottom),  color, {glyph.uv_min.x, glyph.uv_max.y}},
			{to_clip(right, top),    color, {glyph.uv_max.x, glyph.uv_min.y}},
			{to_clip(right, bottom), color, glyph.uv_max},
		};
		for (int i : {0, 1, 2, 2, 1, 3}) {
			out.push_back(corners[i]);
		}

		// now advance cursors for next glyph (note that advance is number of 1/64 pixels)
		// bitshift by 6 to get value in pixels (2^6 = 64 (divide amount of 1/64th pixels by 64 to get amount of pixels))
		cursor += (glyph.advance >> 6) * scale;
	}
}

static void _text_draw(World& world, const mu::Vec<TextVertex>& vertices) {
	auto& self = world.canvas.text;
	_program_use(world, self.program);
	glBindTexture(GL_TEXTURE_2D, self.texture);
	_buf_draw(self.gl_buf, vertices, GL_TRIANGLES);
}

// all the characters in one picture, 16 in each row
static void _glyphs_load(Canvas& canvas) {
	auto& self = canvas.text;

	FT_Library ft;
	if (FT_Init_FreeType(&ft)) {
		mu::panic("could not init FreeType Library");
	}
	mu_defer(FT_Done_FreeType(ft));

	FT_Face face;
	if (FT_New_Face(ft, OPENYSF_FONT_FILE, 0, &face)) {
		mu::panic("failed to load font");
	}
	mu_defer(FT_Done_Face(face));

	uint16_t face_height = 48;
	uint16_t face_width = 0; // auto
	if (FT_Set_Pixel_Sizes(face, face_width, face_height)) {
		mu::panic("failed to set pixel size of font face");
	}

	constexpr int COLUMNS = 16;
	mu::Vec<mu::Vec<uint8_t>> bitmaps(mu::memory::tmp());
	glm::ivec2 cell {1, 1};
	for (size_t c = 0; c < self.glyphs.size(); c++) {
		if (FT_Load_Char(face, c, FT_LOAD_RENDER)) {
			mu::panic("failed to load glyph");
		}
		const auto& bitmap = face->glyph->bitmap;
		self.glyphs[c] = canvas::Glyph {
			.size = glm::ivec2(bitmap.width, bitmap.rows),
			.bearing = glm::ivec2(face->glyph->bitmap_left, face->glyph->bitmap_top),
			.advance = uint32_t(face->glyph->advance.x)
		};

		auto& pixels = bitmaps.emplace_back();
		for (unsigned y = 0; y < bitmap.rows; y++) {
			pixels.insert(pixels.end(), bitmap.buffer + y * bitmap.pitch, bitmap.buffer + y * bitmap.pitch + bitmap.width);
		}
		cell = glm::max(cell, self.glyphs[c].size + 2); // a gap, so that they don't bleed into each other
	}

	const glm::ivec2 size = cell * glm::ivec2{COLUMNS, self.glyphs.size() / COLUMNS};
	mu::Vec<uint8_t> pixels(size.x * size.y, 0, mu::memory::tmp());
	for (size_t c = 0; c < self.glyphs.size(); c++) {
		auto& glyph = self.glyphs[c];
		const glm::ivec2 corner = cell * glm::ivec2{c % COLUMNS, c / COLUMNS} + 1;
		for (int y = 0; y < glyph.size.y; y++) {
			std::copy_n(bitmaps[c].data() + y * glyph.size.x, glyph.size.x, pixels.data() + (corner.y + y) * size.x + corner.x);
		}
		glyph.uv_min = glm::vec2(corner) / glm::vec2(size);
		glyph.uv_max = glm::vec2(corner + glyph.size) / glm::vec2(size);
	}

	glGenTextures(1, &self.texture);
	glBindTexture(GL_TEXTURE_2D, self.texture);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1); // rows aren't aligned to 4 bytes
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, size.x, size.y, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

///////////////////////////// framebuffer /////////////////////////////

static void _target_free(Canvas& canvas) {
	auto& self = canvas.target;
	glDeleteFramebuffers(1, &self.framebuffer);
	glDeleteRenderbuffers(1, &self.color);
	glDeleteRenderbuffers(1, &self.depth);
	self = {};
}

// make it as big as the picture and with as many samples as the settings want
static void _target_update(World& world) {
	auto& self = world.canvas.target;

	GLint max_samples = 0;
	glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
	const int samples = glm::clamp(world.settings.rendering.samples, 0, (int) max_samples);
	const auto size = glm::max(window_drawable_size(world), glm::ivec2{1, 1}); // a minimized window has none

	if (self.framebuffer == 0 || self.size != size || self.samples != samples) {
		_target_free(world.canvas);
		self.size = size;
		self.samples = samples;

		glGenRenderbuffers(1, &self.color);
		glBindRenderbuffer(GL_RENDERBUFFER, self.color);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, size.x, size.y);

		glGenRenderbuffers(1, &self.depth);
		glBindRenderbuffer(GL_RENDERBUFFER, self.depth);
		glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, size.x, size.y);

		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &self.output);
		glGenFramebuffers(1, &self.framebuffer);
		glBindFramebuffer(GL_FRAMEBUFFER, self.framebuffer);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, self.color);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, self.depth);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			mu::panic("can't create a framebuffer of {}x{} with {} samples", size.x, size.y, samples);
		}
		glBindFramebuffer(GL_FRAMEBUFFER, self.output);
	}

	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &self.output);
	glBindFramebuffer(GL_FRAMEBUFFER, self.framebuffer);
	self.view_size = size;
	glViewport(0, 0, size.x, size.y);
}

namespace sys {

	void canvas_init(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas;

		self.meshes.program   = gl_program_new(MESHES_VERTEX_SHADER, MESHES_FRAGMENT_SHADER);
		self.sprites.program  = gl_program_new(SPRITES_VERTEX_SHADER, SPRITES_FRAGMENT_SHADER);
		self.shadows.program  = gl_program_new(SHADOWS_VERTEX_SHADER, SHADOWS_FRAGMENT_SHADER);
		self.gnd_pics.program = gl_program_new(GND_PICS_VERTEX_SHADER, GND_PICS_FRAGMENT_SHADER);
		self.ground.program   = gl_program_new(RAYS_VERTEX_SHADER, GROUND_FRAGMENT_SHADER);
		self.clouds.program   = gl_program_new(RAYS_VERTEX_SHADER, CLOUDS_FRAGMENT_SHADER);
		self.zlpoints.program = gl_program_new(LIGHTS_VERTEX_SHADER, LIGHTS_FRAGMENT_SHADER);
		self.lines.program    = gl_program_new(LINES_VERTEX_SHADER, LINES_FRAGMENT_SHADER);
		self.text.program     = gl_program_new(TEXT_VERTEX_SHADER, TEXT_FRAGMENT_SHADER);

		// samplers of unit 1, all others are of unit 0
		gl_program_use(self.gnd_pics.program);
		gl_program_uniform_set(self.gnd_pics.program, "tile_texture", 1);

		// positions are in clip space
		self.ground.gl_buf = gl_buf_new<glm::vec2>(mu::Vec<glm::vec2> {
			glm::vec2{1, 1}, glm::vec2{-1, 1}, glm::vec2{-1, -1},
			glm::vec2{-1, -1}, glm::vec2{1, -1}, glm::vec2{1, 1}
		});
		self.zlpoints.gl_buf = gl_buf_new_dyn<glm::vec3, glm::vec3>(1);
		self.lines.gl_buf    = gl_buf_new_dyn<glm::vec4, glm::vec4>(1);
		self.text.gl_buf     = gl_buf_new_dyn<glm::vec4, glm::vec4, glm::vec2>(1);
		self.sprites.gl_buf  = gl_buf_new_dyn<glm::vec3, glm::vec4, glm::vec3, float>(1);
		self.sprites.texture = sprites_texture_new();

		// groundtile
		auto tile_surface = _surface_load("misc/groundtile.png");
		mu_defer(SDL_FreeSurface(tile_surface));
		glGenTextures(1, &self.ground.tile_texture);
		glBindTexture(GL_TEXTURE_2D, self.ground.tile_texture);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, tile_surface->w, tile_surface->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, tile_surface->pixels);
		glGenerateMipmap(GL_TEXTURE_2D);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

		const uint8_t white[] {255, 255, 255, 255};
		glGenTextures(1, &self.white_texture);
		glBindTexture(GL_TEXTURE_2D, self.white_texture);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

		_glyphs_load(self);

		glBindTexture(GL_TEXTURE_2D, 0);
		gl_process_errors(__func__);
	}

	void canvas_free(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas;

		glUseProgram(0);
		glBindVertexArray(0);
		glBindTexture(GL_TEXTURE_2D, 0);

		_target_free(self);

		for (GLuint* texture : {&self.white_texture, &self.ground.tile_texture, &self.text.texture, &self.sprites.texture}) {
			glDeleteTextures(1, texture);
		}
		for (GLProgram* program : {&self.meshes.program, &self.shadows.program, &self.gnd_pics.program, &self.ground.program,
			&self.clouds.program, &self.zlpoints.program, &self.lines.program, &self.text.program, &self.sprites.program}) {
			gl_program_free(*program);
		}
		for (GLBuf* buf : {&self.ground.gl_buf, &self.zlpoints.gl_buf, &self.lines.gl_buf, &self.text.gl_buf, &self.sprites.gl_buf}) {
			gl_buf_free(*buf);
		}
	}

	void canvas_rendering_begin(World& world) {
		DEF_SYSTEM

		_target_update(world);

		// Everything is drawn from both sides. Cockpits are seen from inside, and other models
		// (ground/vasi.dnm), runway paint and propellers would vanish from one side too.
		glDisable(GL_CULL_FACE);

		glEnable(GL_DEPTH_TEST);
		glDepthMask(GL_TRUE);
		glClearDepth(1);
		glClearColor(0, 0, 0, 1);
		glClearStencil(0);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

		glEnable(GL_PROGRAM_POINT_SIZE);
		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

		gl_process_errors(__func__);
	}

	// All that is drawn until canvas_sub_window_end() goes to the lower right corner, over what is there.
	void canvas_sub_window_begin(World& world, glm::ivec2 size) {
		DEF_SYSTEM

		constexpr int BORDER = 2; // pixels
		auto& self = world.canvas.target;
		self.view_size = size;
		const int x = self.size.x - size.x;
		glEnable(GL_SCISSOR_TEST);
		glScissor(x - BORDER, 0, size.x + BORDER, size.y + BORDER);
		glClearColor(1, 1, 1, 1);
		glClear(GL_COLOR_BUFFER_BIT);
		glScissor(x, 0, size.x, size.y);
		glViewport(x, 0, size.x, size.y);
		glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
		gl_process_errors(__func__);
	}

	void canvas_sub_window_end(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.target;
		self.view_size = self.size;
		glDisable(GL_SCISSOR_TEST);
		glViewport(0, 0, self.size.x, self.size.y);
	}

	// copy the picture to the window
	void canvas_resolve(World& world) {
		DEF_SYSTEM

		const auto& self = world.canvas.target;
		glBindFramebuffer(GL_READ_FRAMEBUFFER, self.framebuffer);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, self.output);
		glBlitFramebuffer(0, 0, self.size.x, self.size.y, 0, 0, self.size.x, self.size.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		glBindFramebuffer(GL_FRAMEBUFFER, self.output);
		gl_process_errors(__func__);
	}

	static bool _screenshot_save(const World& world) {
		const auto size = window_drawable_size(world);
		auto surface = SDL_CreateRGBSurfaceWithFormat(0, size.x, size.y, 24, SDL_PIXELFORMAT_RGB24);
		if (surface == nullptr) {
			mu::log_error("failed to create a surface for the screenshot: {}", SDL_GetError());
			return false;
		}
		mu_defer(SDL_FreeSurface(surface));

		// OpenGL has the bottom row first
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		for (int y = 0; y < size.y; y++) {
			glReadPixels(0, size.y-1-y, size.x, 1, GL_RGB, GL_UNSIGNED_BYTE, (uint8_t*) surface->pixels + y * surface->pitch);
		}

		if (IMG_SavePNG(surface, world.screenshot_path.c_str()) != 0) {
			mu::log_error("failed to save the screenshot to '{}': {}", world.screenshot_path, IMG_GetError());
			return false;
		}
		return true;
	}

	void canvas_rendering_end(World& world) {
		DEF_SYSTEM

		if (!world.screenshot_path.empty() && _screenshot_save(world)) {
			world.screenshot_path.clear();
		}

		if (world.headless) {
			glFlush(); // nobody sees the window
		} else {
			SDL_GL_SwapWindow(world.sdl_window);
		}
		gl_process_errors(__func__);

		canvas_lists_clear(world);
	}

	void canvas_lists_clear(World& world) {
		auto& self = world.canvas;
		self.text.list_world         = mu::Vec<canvas::Text>(&self.arena);
		self.text.list_hud           = mu::Vec<canvas::hud::Text>(&self.arena);
		self.axes.list               = mu::Vec<canvas::Axis>(&self.arena);
		self.zlpoints.list           = mu::Vec<canvas::ZLPoint>(&self.arena);
		self.zlpoints.list_lights    = mu::Vec<canvas::Lights>(&self.arena);
		self.lines.list              = mu::Vec<canvas::Line>(&self.arena);
		self.meshes.list_scenery     = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_regular     = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_gradient    = mu::Vec<canvas::GradientMesh>(&self.arena);
		self.meshes.list_cockpit     = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_transparent = mu::Vec<canvas::TransparentFace>(&self.arena);
		self.shadows.list            = mu::Vec<canvas::Shadow>(&self.arena);
		self.sprites.list            = mu::Vec<canvas::Sprite>(&self.arena);
		self.list_spots              = mu::Vec<canvas::Spot>(&self.arena);
		self.gnd_pics.list           = mu::Vec<canvas::GndPic>(&self.arena);
		self.hud_geoms.list_circles          = mu::Vec<canvas::hud::Circle>(&self.arena);
		self.hud_geoms.list_lines            = mu::Vec<canvas::hud::Line>(&self.arena);
		self.hud_geoms.list_line_strips      = mu::Vec<canvas::hud::LineStrip>(&self.arena);
		self.hud_geoms.list_filled_arcs      = mu::Vec<canvas::hud::FilledArc>(&self.arena);
		self.hud_geoms.list_filled_triangles = mu::Vec<canvas::hud::FilledTriangle>(&self.arena);
		self.hud_geoms.list_texts            = mu::Vec<canvas::hud::StrokeText>(&self.arena);
		self.hud_geoms.list_layers           = mu::Vec<canvas::hud::Layer>(&self.arena);
		arena_reset(self.arena); // nothing of the lists is left in it
	}

	void canvas_render_zlpoints(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.zlpoints;
		if (self.list.empty() && self.list_lights.empty()) {
			return;
		}

		// width in pixels of a light one metre away
		const float pixels = LIGHT_RADIUS * world.mats.projection[1][1] * world.canvas.target.view_size.y;

		_program_use(world, self.program);
		gl_program_uniform_set(self.program, "pixels", pixels);
		gl_program_uniform_set(self.program, "pixels_min", LIGHT_MIN_PIXELS);
		gl_program_uniform_set(self.program, "strength_min", world.environment.night ? LIGHT_MIN_STRENGTH_NIGHT : LIGHT_MIN_STRENGTH_DAY);
		glDepthMask(GL_FALSE);

		for (const auto& lights : self.list_lights) {
			gl_program_uniform_set(self.program, "projection_view_model", lights.projection_view_model);
			glBindVertexArray(lights.vao);
			glDrawArrays(GL_POINTS, 0, lights.buf_len);
		}

		if (!self.list.empty()) {
			gl_program_uniform_set(self.program, "projection_view_model", world.mats.projection_rotation);
			_buf_draw(self.gl_buf, self.list, GL_POINTS);
		}

		glDepthMask(GL_TRUE);
		gl_process_errors(__func__);
	}

	static void _meshes_program_use(World& world) {
		auto& program = world.canvas.meshes.program;
		const auto& atmosphere = world.canvas.atmosphere;

		_program_use(world, program);
		gl_program_uniform_set(program, "lighting_enabled", world.settings.rendering.lighting);
		gl_program_uniform_set(program, "sun_dir", atmosphere.sun_dir);
		gl_program_uniform_set(program, "ambient", atmosphere.ambient);
		gl_program_uniform_set(program, "sunlight", atmosphere.sunlight);
		gl_program_uniform_set(program, "gradient_enabled", false);
		gl_program_uniform_set(program, "brightness", 1.0f);
		glBindTexture(GL_TEXTURE_2D, world.canvas.white_texture);
	}

	static void _gnd_pictures_draw(World& world, bool on_terrain) {
		auto& self = world.canvas.gnd_pics;

		const auto has_some = std::any_of(self.list.begin(), self.list.end(), [&](const auto& pic) { return pic.on_terrain == on_terrain; });
		if (!has_some) {
			return;
		}

		const auto& atmosphere = world.canvas.atmosphere;
		_program_use(world, self.program);
		gl_program_uniform_set(self.program, "light",
			world.settings.rendering.lighting ? atmosphere.ambient + atmosphere.sunlight * -atmosphere.sun_dir.y : glm::vec3{1, 1, 1});
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, world.canvas.ground.tile_texture);
		glActiveTexture(GL_TEXTURE0);

		const GLint projection_view_model = glGetUniformLocation(self.program.id, "projection_view_model");
		const GLint model = glGetUniformLocation(self.program.id, "model");
		const GLint primitive_color = glGetUniformLocation(self.program.id, "primitive_color");
		const GLint gradient_enabled = glGetUniformLocation(self.program.id, "gradient_enabled");
		const GLint tex_enabled = glGetUniformLocation(self.program.id, "tex_enabled");
		const GLint specular = glGetUniformLocation(self.program.id, "specular");

		// The primitives of a picture lie on each other, the last one wins.
		glDepthMask(GL_FALSE);
		if (!on_terrain) {
			glDisable(GL_DEPTH_TEST);
		}

		for (const auto& gnd_pic : self.list) {
			if (gnd_pic.on_terrain != on_terrain) {
				continue;
			}
			glUniformMatrix4fv(projection_view_model, 1, GL_FALSE, glm::value_ptr(gnd_pic.projection_view_model));
			glUniformMatrix4fv(model, 1, GL_FALSE, glm::value_ptr(gnd_pic.model));

			for (const auto& primitive : gnd_pic.list_primitives) {
				const glm::vec3 colors[] {primitive.color, primitive.gradient_color2};
				glUniform3fv(primitive_color, 2, glm::value_ptr(colors[0]));
				glUniform1i(gradient_enabled, primitive.gradient_enabled);
				glUniform1i(tex_enabled, primitive.texture_id != 0);
				glUniform1i(specular, primitive.specular);
				glBindTexture(GL_TEXTURE_2D, primitive.texture_id != 0 ? primitive.texture_id : world.canvas.white_texture);
				glBindVertexArray(primitive.vao);
				glDrawArrays(primitive.gl_primitive_type, 0, primitive.buf_len);
			}
		}

		glEnable(GL_DEPTH_TEST);
		glDepthMask(GL_TRUE);
		gl_process_errors(__func__);
	}

	void canvas_render_gnd_pictures(World& world) {
		DEF_SYSTEM

		_gnd_pictures_draw(world, false);
	}

	static void _meshes_draw(World& world, const mu::Vec<canvas::Mesh>& list) {
		auto& self = world.canvas.meshes;

		_meshes_program_use(world);
		glPolygonMode(GL_FRONT_AND_BACK, world.settings.rendering.polygon_mode);

		const GLint projection_view_model = glGetUniformLocation(self.program.id, "projection_view_model");
		const GLint model_normal = glGetUniformLocation(self.program.id, "model_normal");
		const GLint brightness = glGetUniformLocation(self.program.id, "brightness");

		for (const auto& mesh : list) {
			if (mesh.buf_len == 0) {
				continue; // all of it is transparent
			}
			glUniformMatrix4fv(projection_view_model, 1, GL_FALSE, glm::value_ptr(mesh.projection_view_model));
			glUniformMatrix3fv(model_normal, 1, GL_FALSE, glm::value_ptr(mesh.model_normal));
			glUniform1f(brightness, mesh.brightness);
			glBindTexture(GL_TEXTURE_2D, mesh.texture_id != 0 ? mesh.texture_id : world.canvas.white_texture);
			glBindVertexArray(mesh.vao);
			glDrawArrays(world.settings.rendering.primitives_type, 0, mesh.buf_len);
		}

		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
		gl_process_errors(__func__);
	}

	// terrains, meshes and high pictures of the fields
	void canvas_render_scenery(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.meshes;
		_meshes_draw(world, self.list_scenery);

		_meshes_program_use(world);
		glPolygonMode(GL_FRONT_AND_BACK, world.settings.rendering.polygon_mode);
		gl_program_uniform_set(self.program, "gradient_enabled", true);
		for (const auto& mesh : self.list_gradient) {
			gl_program_uniform_set(self.program, "projection_view_model", mesh.projection_view_model);
			gl_program_uniform_set(self.program, "model_normal", mesh.model_normal);
			gl_program_uniform_set(self.program, "gradient_bottom_y", mesh.gradient_bottom_y);
			gl_program_uniform_set(self.program, "gradient_top_y", mesh.gradient_top_y);
			gl_program_uniform_set(self.program, "gradient_bottom_color", mesh.gradient_bottom_color);
			gl_program_uniform_set(self.program, "gradient_top_color", mesh.gradient_top_color);
			glBindVertexArray(mesh.vao);
			glDrawArrays(world.settings.rendering.primitives_type, 0, mesh.buf_len);
		}
		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

		_gnd_pictures_draw(world, true);
		gl_process_errors(__func__);
	}

	void canvas_render_meshes(World& world) {
		DEF_SYSTEM

		_meshes_draw(world, world.canvas.meshes.list_regular);
		_meshes_draw(world, world.canvas.meshes.list_cockpit);
	}

	static void _transparent_faces_draw(World& world, const canvas::TransparentFace* const* faces, size_t count) {
		_meshes_program_use(world);
		const auto id = world.canvas.meshes.program.id;
		const GLint projection_view_model = glGetUniformLocation(id, "projection_view_model");
		const GLint model_normal = glGetUniformLocation(id, "model_normal");
		const GLint brightness = glGetUniformLocation(id, "brightness");

		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		for (size_t i = 0; i < count; i++) {
			const auto& face = *faces[i];
			glUniformMatrix4fv(projection_view_model, 1, GL_FALSE, glm::value_ptr(face.projection_view_model));
			glUniformMatrix3fv(model_normal, 1, GL_FALSE, glm::value_ptr(face.model_normal));
			glUniform1f(brightness, face.brightness);
			glBindVertexArray(face.vao);
			glDrawArrays(GL_TRIANGLES, face.first, face.buf_len);
		}
	}

	static void _sprites_draw(World& world, size_t first_vertex, size_t count) {
		auto& self = world.canvas.sprites;
		const auto& atmosphere = world.canvas.atmosphere;
		_program_use(world, self.program);
		gl_program_uniform_set(self.program, "projection_view_model", world.mats.projection_rotation);
		gl_program_uniform_set(self.program, "light", atmosphere.ambient + atmosphere.sunlight * 0.7f); // from all sides

		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glBindTexture(GL_TEXTURE_2D_ARRAY, self.texture);
		glBindVertexArray(self.gl_buf.vao);
		glDrawArrays(GL_TRIANGLES, first_vertex, count);
	}

	// after all that isn't transparent, it doesn't hide what comes later
	void canvas_render_transparent(World& world) {
		DEF_SYSTEM

		const auto& faces = world.canvas.meshes.list_transparent;
		const auto& sprites = world.canvas.sprites.list;
		if (faces.empty() && sprites.empty()) {
			return;
		}

		struct Item {
			float distance;
			uint32_t index; // of a face, then of a sprite
		};
		mu::Vec<Item> items(mu::memory::tmp());
		items.reserve(faces.size() + sprites.size());
		for (const auto& face : faces) {
			items.push_back(Item { face.distance, (uint32_t) items.size() });
		}
		for (const auto& sprite : sprites) {
			items.push_back(Item { sprite.distance, (uint32_t) items.size() });
		}
		std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
			return a.distance > b.distance;
		});

		// all sprites go to the GPU at once
		mu::Vec<canvas::Sprite::Vertex> vertices(sprites.size() * 6, mu::memory::tmp());
		mu::Vec<const canvas::TransparentFace*> sorted_faces(mu::memory::tmp());
		sorted_faces.reserve(faces.size());
		auto* vertex = vertices.data();
		for (const auto& item : items) {
			if (item.index < faces.size()) {
				sorted_faces.push_back(&faces[item.index]);
			} else {
				for (int i : {0, 1, 2, 2, 1, 3}) {
					*vertex++ = sprites[item.index - faces.size()].vertices[i];
				}
			}
		}
		if (!vertices.empty()) {
			glBindBuffer(GL_ARRAY_BUFFER, world.canvas.sprites.gl_buf.vbo);
			glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(vertices[0]), vertices.data(), GL_STREAM_DRAW);
		}

		glDepthMask(GL_FALSE);
		size_t num_faces = 0, num_vertices = 0; // drawn so far
		for (size_t i = 0; i < items.size();) {
			const bool is_face = items[i].index < faces.size();
			size_t count = 0; // of the same kind, one after the other
			while (i < items.size() && (items[i].index < faces.size()) == is_face) {
				i++;
				count++;
			}
			if (is_face) {
				_transparent_faces_draw(world, &sorted_faces[num_faces], count);
				num_faces += count;
			} else {
				_sprites_draw(world, num_vertices, count * 6);
				num_vertices += count * 6;
			}
		}
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glDepthMask(GL_TRUE);
		gl_process_errors(__func__);
	}

	void canvas_render_shadows(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.shadows;
		if (self.list.empty()) {
			return;
		}

		_program_use(world, self.program);
		glDepthMask(GL_FALSE);

		// the faces of a flattened model lie on each other, only the first one may darken a pixel
		glEnable(GL_STENCIL_TEST);
		glStencilFunc(GL_EQUAL, 0, 0xFF);
		glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);

		for (const auto& shadow : self.list) {
			gl_program_uniform_set(self.program, "strength", shadow.strength);
			gl_program_uniform_set(self.program, "projection_view_model", shadow.projection_view_model);
			glBindVertexArray(shadow.vao);
			glDrawArrays(GL_TRIANGLES, 0, shadow.buf_len);
		}

		glDisable(GL_STENCIL_TEST);
		glDepthMask(GL_TRUE);
		gl_process_errors(__func__);
	}

	static void _lines_draw(World& world, const mu::Vec<LineVertex>& vertices, bool on_top) {
		if (vertices.empty()) {
			return;
		}
		if (on_top) {
			glDisable(GL_DEPTH_TEST);
		}
		_program_use(world, world.canvas.lines.program);
		_buf_draw(world.canvas.lines.gl_buf, vertices, GL_TRIANGLES);
		glEnable(GL_DEPTH_TEST);
		gl_process_errors(__func__);
	}

	void canvas_render_axes(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.axes;
		mu::Vec<LineVertex> vertices(mu::memory::tmp());
		const auto push = [&](const glm::mat4& to_clip) {
			for (int i = 0; i < 3; i++) { // X is red, Y is green and Z is blue
				glm::vec4 end {0, 0, 0, 1}, color {0, 0, 0, 1};
				end[i] = color[i] = 1;
				_line_push(vertices, to_clip[3], to_clip * end, color, self.line_width, world.canvas.target.view_size);
			}
		};

		for (const auto& axis : self.list) {
			push(canvas_projection_view_model(world, axis.transformation));
		}
		_lines_draw(world, vertices, self.on_top);

		if (world.settings.world_axis.enabled && world.settings.debug_ui) {
			float camera_z = 1 - world.settings.world_axis.scale; // invert scale because it's camera moving away
			camera_z *= -40; // arbitrary multiplier
			camera_z -= 1; // keep a fixed distance or axis will vanish
			auto new_view_mat = world.mats.view;
			new_view_mat[3] = glm::vec4{0, 0, camera_z, 1}; // scale is a camera zoom out in z

			auto translate = glm::translate(glm::identity<glm::mat4>(), glm::vec3{world.settings.world_axis.position.x, world.settings.world_axis.position.y, 0});

			vertices.clear();
			push(translate * world.mats.projection * new_view_mat);
			_lines_draw(world, vertices, true);
		}
	}

	void canvas_render_text(World& world) {
		DEF_SYSTEM

		mu::Vec<TextVertex> vertices(mu::memory::tmp());
		const glm::vec3 right = world.mats.view_inverse[0], up = world.mats.view_inverse[1];
		for (const auto& text : world.canvas.text.list_world) {
			const auto corner = text.p - world.camera.position;
			_text_push(vertices, world, text.text, text.scale, text.color, [&](float x, float y) {
				return world.mats.projection_rotation * glm::vec4{corner + right * x + up * y, 1};
			});
		}
		if (!vertices.empty()) {
			_text_draw(world, vertices);
		}
		gl_process_errors(__func__);
	}

	void canvas_render_hud_text(World& world) {
		DEF_SYSTEM

		mu::Vec<TextVertex> vertices(mu::memory::tmp());
		const glm::vec2 size = world.canvas.target.view_size;
		const glm::vec2 letter_size = std::min(size.x / size.y, HUD_ASPECT) / HUD_ASPECT * size.y / HUD_HEIGHT / size;
		for (const auto& text : world.canvas.text.list_hud) {
			_text_push(vertices, world, text.text, text.scale, text.color, [&](float x, float y) {
				return glm::vec4{(text.p + glm::vec2{x, y} * letter_size) * 2.0f - 1.0f, 0, 1};
			});
		}
		if (!vertices.empty()) {
			glDisable(GL_DEPTH_TEST);
			_text_draw(world, vertices);
			glEnable(GL_DEPTH_TEST);
		}
		gl_process_errors(__func__);
	}

	void canvas_render_hud_geoms(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.hud_geoms;
		mu::Vec<LineVertex> vertices(mu::memory::tmp());
		const glm::vec2 size = world.canvas.target.view_size;

		const auto to_clip = [](glm::vec2 p) { return glm::vec4{p * 2.0f - 1.0f, 0, 1}; };
		const float line_width = world.settings.rendering.hud_line_width * std::max(size.y / HUD_HEIGHT, 1.0f);
		const auto push_line = [&](glm::vec2 a, glm::vec2 b, const glm::vec4& color, float width) {
			_line_push(vertices, to_clip(a), to_clip(b), color, width, size);
		};
		const auto push_triangle = [&](glm::vec2 a, glm::vec2 b, glm::vec2 c, const glm::vec4& color) {
			for (const auto& p : {a, b, c}) {
				vertices.push_back(LineVertex { to_clip(p), color });
			}
		};
		// radius is a part of the width of the picture
		const auto on_circle = [&](glm::vec2 center, float radius, float angle) {
			return center + radius * glm::vec2{cosf(angle), sinf(angle) * size.x / size.y};
		};
		constexpr int SEGMENTS = 40;

		const auto draw_layer = [&](const canvas::hud::Layer& from, const canvas::hud::Layer& to) {
			for (size_t k = from.filled_arcs; k < to.filled_arcs; k++) {
				const auto& a = self.list_filled_arcs[k];
				if (a.end_angle <= a.start_angle) {
					continue;
				}
				const int segments = std::max(2, int(SEGMENTS * (a.end_angle - a.start_angle) / RADIANS_MAX));
				const float step = (a.end_angle - a.start_angle) / segments;
				for (int i = 0; i < segments; i++) {
					push_triangle(a.center, on_circle(a.center, a.radius, a.start_angle + i * step), on_circle(a.center, a.radius, a.start_angle + (i+1) * step), a.color);
				}
			}

			for (size_t k = from.filled_triangles; k < to.filled_triangles; k++) {
				const auto& t = self.list_filled_triangles[k];
				push_triangle(t.p0, t.p1, t.p2, t.color);
			}

			for (size_t k = from.circles; k < to.circles; k++) {
				const auto& c = self.list_circles[k];
				for (int i = 0; i < SEGMENTS; i++) {
					push_line(on_circle(c.center, c.radius, i * RADIANS_MAX / SEGMENTS), on_circle(c.center, c.radius, (i+1) * RADIANS_MAX / SEGMENTS), c.color, line_width);
				}
			}

			for (size_t k = from.lines; k < to.lines; k++) {
				const auto& l = self.list_lines[k];
				push_line(l.p0, l.p1, l.color, line_width);
			}

			for (size_t k = from.line_strips; k < to.line_strips; k++) {
				const auto& l = self.list_line_strips[k];
				for (size_t i = 1; i < l.points.size(); i++) {
					push_line(l.points[i-1], l.points[i], l.color, line_width);
				}
			}

			for (size_t k = from.texts; k < to.texts; k++) {
				const auto& text = self.list_texts[k];
				auto p = text.p;
				const float width = std::min(line_width, 0.17f * glm::length(text.up * size)); // small letters would become a blot
				for (const char c : text.text) {
					const auto letter = stroke_font_letter(c);
					const auto point = [&](size_t i) {
						return p + (text.right * float(letter[i] - '0') + text.up * float(letter[i+1] - '0')) / 6.0f;
					};
					for (size_t i = 0; i + 3 < letter.size(); i += 2) {
						if (letter[i+2] == ' ') {
							i++; // the next stroke begins after it
						} else {
							push_line(point(i), point(i+2), text.color, width);
						}
					}
					p += text.right * STROKE_FONT_ADVANCE;
				}
			}
		};

		canvas_hud_layer_begin(world.canvas); // where the last one ends
		canvas::hud::Layer from {};
		for (const auto& to : self.list_layers) {
			draw_layer(from, to);
			from = to;
		}

		_lines_draw(world, vertices, true);
	}

	void canvas_render_lines(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.lines;

		mu::Vec<LineVertex> vertices(mu::memory::tmp());
		vertices.reserve(self.list.size() * 6);
		const auto to_clip = [&](const glm::vec3& p) {
			return world.mats.projection_rotation * glm::vec4{p - world.camera.position, 1};
		};
		for (const auto& line : self.list) {
			_line_push(vertices, to_clip(line.p0), to_clip(line.p1), line.color, self.line_width, world.canvas.target.view_size);
		}
		_lines_draw(world, vertices, false);
	}

	static void _rays_program_use(World& world, GLProgram& program) {
		_program_use(world, program);
		gl_program_uniform_set(program, "view_inverse", glm::mat3(world.mats.view_inverse));
		gl_program_uniform_set(program, "camera_pos", world.camera.position);
		glBindVertexArray(world.canvas.ground.gl_buf.vao);
	}

	void canvas_render_ground(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.ground;
		const auto& atmosphere = world.canvas.atmosphere;

		_rays_program_use(world, self.program);
		gl_program_uniform_set(self.program, "haze_density", atmosphere.haze_density);
		gl_program_uniform_set(self.program, "sky_color", atmosphere.sky_color);
		gl_program_uniform_set(self.program, "ground_color", self.last_gnd.color);
		gl_program_uniform_set(self.program, "specular", self.last_gnd.specular);
		gl_program_uniform_set(self.program, "ground_light",
			world.settings.rendering.lighting ? atmosphere.ambient + atmosphere.sunlight * -atmosphere.sun_dir.y : glm::vec3{1, 1, 1});

		glDisable(GL_DEPTH_TEST);
		glBindTexture(GL_TEXTURE_2D, self.tile_texture);
		glDrawArrays(GL_TRIANGLES, 0, self.gl_buf.len);
		glEnable(GL_DEPTH_TEST);
		gl_process_errors(__func__);
	}

	// shortcut: a closed layer is two flat sides, and so are all without settings.solid_clouds, draw volumes when somebody looks at
	// the edge of one
	void canvas_render_clouds(World& world) {
		DEF_SYSTEM

		struct Side {
			float y, coverage;
		};
		mu::Vec<Side> sides(mu::memory::tmp());
		for (const auto& layer : world.environment.clouds) {
			if (world.settings.rendering.clouds && layer.coverage > (world.settings.rendering.solid_clouds ? CLOUDS_OVERCAST : 0)) { // see clouds_prepare_render()
				sides.push_back(Side { -layer.bottom, std::min(layer.coverage, 1.0f) });
				sides.push_back(Side { -layer.top,    std::min(layer.coverage, 1.0f) });
			}
		}
		if (sides.empty()) {
			return;
		}

		// the farthest first
		const float camera_y = world.camera.position.y;
		std::stable_sort(sides.begin(), sides.end(), [camera_y](const Side& a, const Side& b) {
			return std::abs(a.y - camera_y) > std::abs(b.y - camera_y);
		});

		auto& self = world.canvas.clouds;
		const auto& atmosphere = world.canvas.atmosphere;
		_rays_program_use(world, self.program);
		glDepthMask(GL_FALSE);
		for (const auto& side : sides) {
			// white in the sun and gray below
			const bool from_above = camera_y < side.y;
			gl_program_uniform_set(self.program, "color", glm::min(atmosphere.ambient * 1.3f + (from_above ? atmosphere.sunlight * 0.5f : glm::vec3{0}), 1.0f));
			gl_program_uniform_set(self.program, "altitude_y", side.y);
			gl_program_uniform_set(self.program, "coverage", side.coverage);
			glDrawArrays(GL_TRIANGLES, 0, world.canvas.ground.gl_buf.len);
		}
		glDepthMask(GL_TRUE);
		gl_process_errors(__func__);
	}

} // namespace sys
