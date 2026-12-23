#undef near
#undef far

#include <algorithm>
#include <cfloat>

#include <SDL3/SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include "world.h"
#include "shaders.gen.h"
#include "stroke_font.h"

// what the shaders read, see uniforms.h
namespace uniforms {
	using glm::vec2, glm::vec3, glm::vec4, glm::mat4;
	#include "shaders/uniforms.h"
}
template<typename T>
static constexpr bool _same_size(const GpuShader& shader, int slot) {
	return shader.uniform_sizes[slot] == sizeof(T);
}
static_assert(_same_size<uniforms::Frame>(shaders::MESHES_FRAG, 0) && _same_size<uniforms::Placement>(shaders::MESHES_VERT, 1)
	&& _same_size<uniforms::MeshLook>(shaders::MESHES_FRAG, 1) && _same_size<uniforms::ShadowLook>(shaders::SHADOWS_FRAG, 1)
	&& _same_size<uniforms::PictureColors>(shaders::PICTURES_VERT, 2) && _same_size<uniforms::PictureLook>(shaders::PICTURES_FRAG, 1)
	&& _same_size<uniforms::GroundLook>(shaders::GROUND_FRAG, 1) && _same_size<uniforms::CloudLook>(shaders::CLOUDS_FRAG, 1)
	&& _same_size<uniforms::LightsLook>(shaders::LIGHTS_VERT, 2), "C++ and GLSL have to read uniforms.h the same way");

// 4 bytes for each pixel, all white if the file is malformed
static SDL_Surface* _surface_load(mu::StrView relative_path) {
	SDL_Surface* file = SDL_LoadPNG(assets_path(relative_path).c_str());
	SDL_Surface* self = file ? SDL_ConvertSurface(file, SDL_PIXELFORMAT_RGBA32) : nullptr;
	SDL_DestroySurface(file);
	if (self == nullptr) {
		mu::log_error("failed to load '{}', err: {}", relative_path, SDL_GetError());
		self = SDL_CreateSurface(1, 1, SDL_PIXELFORMAT_RGBA32);
		if (self == nullptr) {
			mu::panic("no memory for a picture: {}", SDL_GetError());
		}
		SDL_FillSurfaceRect(self, nullptr, 0xFFFFFFFF);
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
		.buf = mesh.gpu_buf.handle,
		.buf_len = mesh.num_opaque_vertices,
		.projection_view_model = projection_view_model,
		.model_normal = model_normal,
		.brightness = brightness,
	});

	for (const auto& face : mesh.transparent_faces) {
		meshes.list_transparent.push_back(canvas::TransparentFace {
			.buf = mesh.gpu_buf.handle,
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

///////////////////////////// helpers /////////////////////////////

// for all that is drawn from now on, it stays until another view begins
static void _frame_uniforms_set(World& world) {
	const auto& atmosphere = world.canvas.atmosphere;
	const auto& sun = atmosphere.sun_dir;
	const auto& mats = world.mats;
	const bool lighting = world.settings.rendering.lighting;
	uniforms::Frame frame {
		.projection_rotation = mats.projection_rotation,
		.view_inverse = glm::mat4(glm::mat3(mats.view_inverse)),
		.view_center = world.projection.center,
		.view_scale = {1 / mats.projection[0][0], 1 / mats.projection[1][1]},
		.camera_pos = world.camera.position,
		.near_plane = world.projection.near,
		.haze_color = atmosphere.haze_color,
		.fog_density = atmosphere.fog_density,
		.sky_color = atmosphere.sky_color,
		.haze_density = atmosphere.haze_density,
		.sun_dir = sun,
		.ambient = lighting ? atmosphere.ambient : glm::vec3{1, 1, 1},
		.sunlight = lighting ? atmosphere.sunlight : glm::vec3{},
		.glint_dir = glm::mat3(mats.view) * glm::vec3{sun.x, -sun.y, sun.z},
		// nothing of it where clouds or the night hide the sun
		.glint_light = lighting ? atmosphere.sunlight * atmosphere.shadow_strength : glm::vec3{},
	};
	const auto& spots = world.canvas.list_spots;
	const int count = std::min((int) spots.size(), uniforms::SPOTS_MAX);
	const glm::mat3 to_view {mats.view};
	for (int i = 0; i < count; i++) {
		frame.spots_position[i] = glm::vec4(to_view * spots[i].position, 0);
		frame.spots_direction[i] = glm::vec4(to_view * spots[i].direction, 0);
	}
	frame.spots_count = count;
	gpu_uniforms_set(GpuStage::VERTEX, 0, frame);
	gpu_uniforms_set(GpuStage::FRAGMENT, 0, frame);
}

static void _placement_set(const glm::mat4& projection_view_model, const glm::mat4& model = glm::mat4(1)) {
	gpu_uniforms_set(GpuStage::VERTEX, 1, uniforms::Placement { projection_view_model, model });
}

// Sizes on the HUD are pixels of a picture of that shape, and grow with the real one.
constexpr float HUD_HEIGHT = 680, HUD_ASPECT = 1028 / 680.0f;

// vertex of canvas.lines
struct LineVertex {
	glm::vec4 position; // clip space
	glm::vec4 color;
};

// A line as two triangles, because lines of the GPU are one pixel wide.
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

static void _text_draw(World& world, const mu::Vec<TextVertex>& vertices, bool on_top) {
	if (vertices.empty()) {
		return;
	}
	gpu_pipeline_use({ .vertex = &shaders::TEXT_VERT, .fragment = &shaders::TEXT_FRAG,
		.depth = on_top ? GpuDepth::NONE : GpuDepth::TEST_AND_WRITE });
	gpu_textures_use({world.canvas.text.texture});
	gpu_draw_stream(vertices);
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

	self.texture = gpu_texture_new({
		.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM, .size = size, .repeats_x = false, .repeats_y = false,
	}, pixels.data());
}

///////////////////////////// target /////////////////////////////

static void _target_free(Canvas& canvas) {
	auto& self = canvas.target;
	gpu_texture_free(self.color);
	gpu_texture_free(self.depth);
	gpu_texture_free(self.picture);
	self = {};
}

// make it as big as the picture and with as many samples as the settings want
static void _target_update(World& world) {
	auto& self = world.canvas.target;
	const int samples = gpu_samples_supported(world.settings.rendering.samples);
	const auto size = glm::max(window_drawable_size(world), glm::ivec2{1, 1}); // a minimized window has none

	if (self.picture.handle == nullptr || self.size != size || self.samples != samples) {
		_target_free(world.canvas);
		self.size = size;
		self.samples = samples;
		if (samples > 1) {
			self.color = gpu_texture_new({ .size = size, .samples = samples, .is_target = true });
		}
		self.depth = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT, .size = size, .samples = samples, .is_target = true });
		self.picture = gpu_texture_new({ .size = size, .repeats_x = false, .repeats_y = false, .is_target = true });
	}
	self.view_size = size;
}

// is_last: nothing else is drawn to it after this pass
static void _target_pass_begin(World& world, bool is_first, bool is_last) {
	const auto& self = world.canvas.target;
	const bool has_samples = self.samples > 1;
	gpu_pass_begin({
		.color = has_samples ? self.color.handle : self.picture.handle,
		.resolve = has_samples && is_last ? self.picture.handle : nullptr,
		.depth = self.depth.handle,
		.samples = self.samples,
		.clears_color = is_first,
		.clears_depth = true,
	});
}

namespace sys {

	void canvas_init(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas;
		self.sprites.texture = sprites_texture_new();

		auto tile_surface = _surface_load("misc/groundtile.png");
		mu_defer(SDL_DestroySurface(tile_surface));
		self.ground.tile_texture = gpu_texture_from_surface(*tile_surface, GpuFilter::MIPMAPS);

		const uint8_t white[] {255, 255, 255, 255};
		self.white_texture = gpu_texture_new({ .filter = GpuFilter::NEAREST }, white);

		_glyphs_load(self);
	}

	void canvas_free(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas;
		_target_free(self);
		for (auto* texture : {&self.white_texture, &self.ground.tile_texture, &self.text.texture, &self.sprites.texture}) {
			gpu_texture_free(*texture);
		}
	}

	void canvas_rendering_begin(World& world) {
		DEF_SYSTEM

		_target_update(world);
		gpu_frame_begin();
		_target_pass_begin(world, true, !sub_window_is_shown(world));
		_frame_uniforms_set(world);
	}

	static void _lines_draw(const mu::Vec<LineVertex>& vertices, bool on_top) {
		if (vertices.empty()) {
			return;
		}
		gpu_pipeline_use({ .vertex = &shaders::LINES_VERT, .fragment = &shaders::LINES_FRAG,
			.depth = on_top ? GpuDepth::NONE : GpuDepth::TEST_AND_WRITE });
		gpu_draw_stream(vertices);
	}

	// All that is drawn until canvas_sub_window_end() goes to the lower right corner, over what is there.
	void canvas_sub_window_begin(World& world, glm::ivec2 size) {
		DEF_SYSTEM

		constexpr int BORDER = 2; // pixels
		auto& self = world.canvas.target;
		gpu_pass_end();
		_target_pass_begin(world, false, true); // forgets the depth of the big picture

		const auto corner = self.size - size;
		gpu_viewport_set(corner - BORDER, size + BORDER);
		mu::Vec<LineVertex> border(mu::memory::tmp());
		for (const auto& p : {glm::vec2{-1, -1}, {3, -1}, {-1, 3}}) {
			border.push_back(LineVertex { glm::vec4{p, 0, 1}, glm::vec4{1, 1, 1, 1} });
		}
		_lines_draw(border, true);

		self.view_size = size;
		gpu_viewport_set(corner, size);
		_frame_uniforms_set(world);
	}

	void canvas_sub_window_end(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.target;
		self.view_size = self.size;
		gpu_viewport_set({0, 0}, self.size);
	}

	// Nothing but windows of ImGui comes after it, they are drawn to target.picture
	void canvas_resolve(World& world) {
		DEF_SYSTEM

		gpu_pass_end();
	}

	static bool _screenshot_save(const World& world, mu::Vec<uint8_t>& rgba) {
		const auto size = world.canvas.target.size;
		auto surface = SDL_CreateSurfaceFrom(size.x, size.y, SDL_PIXELFORMAT_RGBX32, rgba.data(), size.x * 4);
		mu_defer(SDL_DestroySurface(surface));
		auto rgb = surface ? SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGB24) : nullptr;
		mu_defer(SDL_DestroySurface(rgb));
		if (rgb == nullptr || !SDL_SavePNG(rgb, world.screenshot_path.c_str())) {
			mu::log_error("failed to save the screenshot to '{}': {}", world.screenshot_path, SDL_GetError());
			return false;
		}
		return true;
	}

	void canvas_rendering_end(World& world) {
		DEF_SYSTEM

		const auto& target = world.canvas.target;
		if (world.screenshot_path.empty()) {
			gpu_frame_end(target.picture.handle, target.size);
		} else {
			mu::Vec<uint8_t> rgba;
			if (!gpu_frame_end_and_read(target.picture.handle, target.size, rgba)) {
				mu::log_error("failed to read the picture: {}", SDL_GetError());
			} else if (_screenshot_save(world, rgba)) {
				world.screenshot_path.clear();
			}
		}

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

		const glm::vec2 size = world.canvas.target.view_size;
		gpu_pipeline_use({ .vertex = &shaders::LIGHTS_VERT, .fragment = &shaders::LIGHTS_FRAG, .depth = GpuDepth::TEST });
		gpu_uniforms_set(GpuStage::VERTEX, 2, uniforms::LightsLook {
			.picture_size = size,
			.pixels = LIGHT_RADIUS * world.mats.projection[1][1] * size.y, // width of a light one metre away
			.pixels_min = LIGHT_MIN_PIXELS,
			.strength_min = world.environment.night ? LIGHT_MIN_STRENGTH_NIGHT : LIGHT_MIN_STRENGTH_DAY,
		});

		for (const auto& lights : self.list_lights) {
			_placement_set(lights.projection_view_model);
			gpu_draw_instances({ lights.buf, 0 }, 6, lights.buf_len);
		}
		if (!self.list.empty()) {
			_placement_set(world.mats.projection_rotation);
			gpu_draw_instances(gpu_stream(self.list.data(), self.list.size() * sizeof(self.list[0])), 6, self.list.size());
		}
	}

	static void _gnd_pictures_draw(World& world, bool on_terrain) {
		for (const auto& gnd_pic : world.canvas.gnd_pics.list) {
			if (gnd_pic.on_terrain != on_terrain) {
				continue;
			}
			_placement_set(gnd_pic.projection_view_model, gnd_pic.model);

			// The primitives of a picture lie on each other, the last one wins.
			for (const auto& primitive : gnd_pic.list_primitives) {
				gpu_pipeline_use({ .vertex = &shaders::PICTURES_VERT, .fragment = &shaders::PICTURES_FRAG, .primitive = primitive.type,
					.depth = on_terrain ? GpuDepth::TEST : GpuDepth::NONE });
				gpu_uniforms_set(GpuStage::VERTEX, 2, uniforms::PictureColors { {
					glm::vec4(primitive.color, 1), glm::vec4(primitive.gradient_enabled ? primitive.gradient_color2 : primitive.color, 1),
				} });
				const bool has_texture = primitive.texture.handle != nullptr;
				gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::PictureLook { .has_texture = float(has_texture), .specular = float(primitive.specular) });
				gpu_textures_use({has_texture ? primitive.texture : world.canvas.white_texture, world.canvas.ground.tile_texture});
				gpu_draw(primitive.buf, 0, primitive.buf_len);
			}
		}
	}

	void canvas_render_gnd_pictures(World& world) {
		DEF_SYSTEM

		_gnd_pictures_draw(world, false);
	}

	static void _mesh_look_set(const canvas::Mesh& mesh) {
		gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::MeshLook {
			.gradient_bottom_color = mesh.gradient_bottom_color,
			.gradient_bottom_y = mesh.gradient_bottom_y,
			.gradient_top_color = mesh.gradient_top_color,
			.gradient_top_y = mesh.gradient_top_y,
			.brightness = mesh.brightness,
		});
	}

	static void _meshes_draw(World& world, const mu::Vec<canvas::Mesh>& list) {
		if (list.empty()) {
			return;
		}
		gpu_pipeline_use({ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::MESHES_FRAG, .wireframe = world.settings.rendering.wireframe });
		for (const auto& mesh : list) {
			if (mesh.buf_len == 0) {
				continue; // all of it is transparent
			}
			_placement_set(mesh.projection_view_model, glm::mat4(mesh.model_normal));
			_mesh_look_set(mesh);
			gpu_textures_use({mesh.texture.handle ? mesh.texture : world.canvas.white_texture});
			gpu_draw(mesh.buf, 0, mesh.buf_len);
		}
	}

	// terrains, meshes and high pictures of the fields
	void canvas_render_scenery(World& world) {
		DEF_SYSTEM

		_meshes_draw(world, world.canvas.meshes.list_scenery);
		_gnd_pictures_draw(world, true);
	}

	void canvas_render_meshes(World& world) {
		DEF_SYSTEM

		_meshes_draw(world, world.canvas.meshes.list_regular);
		_meshes_draw(world, world.canvas.meshes.list_cockpit);
	}

	static void _transparent_faces_draw(World& world, const canvas::TransparentFace* const* faces, size_t count) {
		gpu_pipeline_use({ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::MESHES_FRAG, .depth = GpuDepth::TEST });
		gpu_textures_use({world.canvas.white_texture});
		for (size_t i = 0; i < count; i++) {
			const auto& face = *faces[i];
			_placement_set(face.projection_view_model, glm::mat4(face.model_normal));
			_mesh_look_set({ .brightness = face.brightness });
			gpu_draw(face.buf, face.first, face.buf_len);
		}
	}

	static void _sprites_draw(World& world, const GpuSlice& vertices, size_t first, size_t count) {
		gpu_pipeline_use({ .vertex = &shaders::SPRITES_VERT, .fragment = &shaders::SPRITES_FRAG,
			.blend = GpuBlend::PREMULTIPLIED, .depth = GpuDepth::TEST });
		gpu_textures_use({world.canvas.sprites.texture});
		gpu_draw(vertices, first, count);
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
		const auto on_gpu = vertices.empty() ? GpuSlice {} : gpu_stream(vertices.data(), vertices.size() * sizeof(vertices[0]));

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
				_sprites_draw(world, on_gpu, num_vertices, count * 6);
				num_vertices += count * 6;
			}
		}
	}

	void canvas_render_shadows(World& world) {
		DEF_SYSTEM

		// the faces of a flattened model lie on each other, only the first one may darken a pixel
		const auto& list = world.canvas.shadows.list;
		if (!list.empty()) {
			gpu_pipeline_use({ .vertex = &shaders::SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .depth = GpuDepth::TEST_ONCE });
		}
		for (const auto& shadow : list) {
			if (shadow.buf_len > 0) {
				_placement_set(shadow.projection_view_model);
				gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::ShadowLook { .strength = shadow.strength });
				gpu_draw(shadow.buf, 0, shadow.buf_len);
			}
		}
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
		_lines_draw(vertices, self.on_top);

		if (world.settings.world_axis.enabled && world.settings.debug_ui) {
			float camera_z = 1 - world.settings.world_axis.scale; // invert scale because it's camera moving away
			camera_z *= -40; // arbitrary multiplier
			camera_z -= 1; // keep a fixed distance or axis will vanish
			auto new_view_mat = world.mats.view;
			new_view_mat[3] = glm::vec4{0, 0, camera_z, 1}; // scale is a camera zoom out in z

			auto translate = glm::translate(glm::identity<glm::mat4>(), glm::vec3{world.settings.world_axis.position.x, world.settings.world_axis.position.y, 0});

			vertices.clear();
			push(translate * world.mats.projection * new_view_mat);
			_lines_draw(vertices, true);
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
		_text_draw(world, vertices, false);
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
		_text_draw(world, vertices, true);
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

		_lines_draw(vertices, true);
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
		_lines_draw(vertices, false);
	}

	void canvas_render_ground(World& world) {
		DEF_SYSTEM

		const auto& self = world.canvas.ground;
		gpu_pipeline_use({ .vertex = &shaders::RAYS_VERT, .fragment = &shaders::GROUND_FRAG, .depth = GpuDepth::NONE });
		gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::GroundLook { .color = self.last_gnd.color, .specular = float(self.last_gnd.specular) });
		gpu_textures_use({self.tile_texture});
		gpu_draw_nothing(3);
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

		const auto& atmosphere = world.canvas.atmosphere;
		gpu_pipeline_use({ .vertex = &shaders::RAYS_VERT, .fragment = &shaders::CLOUDS_FRAG, .depth = GpuDepth::TEST });
		for (const auto& side : sides) {
			// white in the sun and gray below
			const bool from_above = camera_y < side.y;
			gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::CloudLook {
				.color = glm::min(atmosphere.ambient * 1.3f + (from_above ? atmosphere.sunlight * 0.5f : glm::vec3{0}), 1.0f),
				.altitude_y = side.y,
				.coverage = side.coverage,
			});
			gpu_draw_nothing(3);
		}
	}

} // namespace sys
