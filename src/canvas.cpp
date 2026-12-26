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
	&& _same_size<uniforms::MeshLook>(shaders::MESHES_FRAG, 1) && _same_size<uniforms::Placement>(shaders::SHADOWS_VERT, 0)
	&& _same_size<uniforms::Paint>(shaders::MESHES_FRAG, 2)
	&& _same_size<uniforms::PictureColors>(shaders::PICTURES_VERT, 2) && _same_size<uniforms::PictureLook>(shaders::PICTURES_FRAG, 1)
	&& _same_size<uniforms::LandMapLook>(shaders::LAND_MAP_FRAG, 0)
	&& _same_size<uniforms::LightsLook>(shaders::LIGHTS_VERT, 2)
	&& _same_size<uniforms::TerrainLook>(shaders::TERRAIN_VERT, 2) && _same_size<uniforms::TerrainFaces>(shaders::TERRAIN_FRAG, 1)
	&& _same_size<uniforms::NatureLook>(shaders::TREES_VERT, 1) && _same_size<uniforms::NatureLook>(shaders::HOUSES_VERT, 1)
	&& _same_size<uniforms::LandTexture>(shaders::LAND_TEXTURE_FRAG, 0), "C++ and GLSL have to read uniforms.h the same way");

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
constexpr float FOG_INVISIBLE = 2.5f; // sqrt(-ln(1/512))

// Atmosphere::haze_density on the way from one altitude to another, same as in air_left() of world.glsl
static float _haze_mean(float from, float to) {
	constexpr float HAZE_HEIGHT = 1500; // metres, where it's a third
	const float change = (to - from) / HAZE_HEIGHT;
	return std::abs(change) < 0.001f ? std::exp(-from / HAZE_HEIGHT) : (std::exp(-from / HAZE_HEIGHT) - std::exp(-to / HAZE_HEIGHT)) / change;
}

float canvas_size_on_screen(const World& world, const glm::mat4& around_camera, const AABB& box) {
	if (glm::any(glm::greaterThan(box.min, box.max))) {
		return 0; // empty
	}

	const glm::vec3 margin = (box.max - box.min) * 0.1f; // for parts that stick out when they are animated
	const glm::vec3 min = box.min - margin, max = box.max + margin;
	const auto projection_view_model = world.mats.projection_rotation * around_camera;

	int outside[6] {}; // of each plane of the frustum
	bool behind = false;
	float nearest = FLT_MAX, highest_y = FLT_MAX;
	glm::vec2 lowest {FLT_MAX}, highest {-FLT_MAX};
	for (int i = 0; i < 8; i++) {
		const glm::vec4 corner {i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z, 1};
		const auto p = projection_view_model * corner;
		highest_y = std::min(highest_y, (around_camera * corner).y);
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

	const auto& atmosphere = world.canvas.atmosphere;
	const float altitude = -world.camera.position.y;
	const float haze = atmosphere.haze_density * _haze_mean(altitude, altitude - highest_y);
	if (std::any_of(std::begin(outside), std::end(outside), [](int count) { return count == 8; })
		|| nearest * haze > FOG_INVISIBLE) {
		return 0;
	}
	if (behind) {
		return FLT_MAX;
	}
	const auto size = (highest - lowest) / 2.0f;
	return std::max(size.x * world.projection.aspect, size.y);
}

void canvas_add_mesh(World& world, const Mesh& mesh, const glm::mat4& around_camera, CanvasMeshKind kind, float brightness, float ground_y, float water_y,
	int paint, bool is_round) {
	auto& meshes = world.canvas.meshes;
	const bool is_inside = kind == CanvasMeshKind::COCKPIT || kind == CanvasMeshKind::PANEL;
	auto& list = water_y < 1e6f ? meshes.list_in_water : is_inside ? meshes.list_cockpit
		: kind == CanvasMeshKind::HILL ? meshes.list_land : kind == CanvasMeshKind::SCENERY ? meshes.list_scenery : meshes.list_regular;
	const auto opaque = mesh_opaque(mesh, is_round);
	list.push_back(canvas::Mesh {
		.buf = opaque.handle,
		.buf_len = opaque.len,
		.model = around_camera,
		.brightness = brightness,
		.gloss = brightness < 1 ? 0.0f : kind == CanvasMeshKind::AIRCRAFT ? 1.0f : kind == CanvasMeshKind::VEHICLE ? 0.6f : 0.0f,
		.ground_y = ground_y,
		.water_y = water_y,
		.is_on_picture = kind == CanvasMeshKind::PANEL,
		.is_land = kind == CanvasMeshKind::HILL,
		.is_flame = mesh.animation_type == AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT,
		.paint = paint,
	});
	if (mesh.facade.len > 0 && world.settings.rendering.detail > 0) {
		list.back().buf = mesh.facade.handle;
		list.back().buf_len = mesh.facade.len;
	}

	for (const auto& face : mesh.transparent_faces) {
		meshes.list_transparent.push_back(canvas::TransparentFace {
			.buf = mesh.gpu_buf.handle,
			.first = face.first,
			.buf_len = face.len,
			.model = around_camera,
			.brightness = brightness,
			.distance = (world.mats.projection_rotation * around_camera * glm::vec4{face.center, 1}).w,
			.is_inside = is_inside,
			.water_y = water_y,
			.is_flame = mesh.animation_type == AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT,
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

// Does the shadow of the box fall into the picture? margin: metres that the picture reads the shadow beside a place
static bool _shadow_in_picture(const World& world, const glm::mat4& around_camera, const AABB& box, float margin) {
	constexpr float BELOW = 50, LONGEST = 1e6f; // metres. What is seen below the sea, like a wreck, isn't deeper
	const auto& to_light = world.canvas.atmosphere.light_dir;
	const glm::vec3 sticks_out = (box.max - box.min) * 0.1f; // see canvas_size_on_screen()
	const glm::vec3 min = box.min - sticks_out, max = box.max + sticks_out;
	const auto rows = glm::transpose(world.mats.projection_rotation);
	for (const auto& side : {rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1]}) {
		const auto inside = glm::normalize(glm::vec3(side));
		float farthest = -FLT_MAX;
		for (int i = 0; i < 8; i++) {
			const auto corner = glm::vec3(around_camera * glm::vec4{i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z, 1});
			const float height = std::max(BELOW - world.camera.position.y - corner.y, 0.0f);
			const float way = std::min(height / std::max(-to_light.y, 1e-6f), LONGEST);
			farthest = std::max({farthest, glm::dot(inside, corner), glm::dot(inside, corner - to_light * way)});
		}
		if (farthest < -margin) {
			return false;
		}
	}
	return true;
}

int canvas_shadow_cascades(const World& world, const glm::mat4& around_camera, const AABB& box) {
	const auto& shadows = world.canvas.shadows;
	if (shadows.count == 0 || glm::any(glm::greaterThan(box.min, box.max))) {
		return 0;
	}
	const float radius = glm::length(box.max - box.min) / 2;
	const auto center = around_camera * glm::vec4{(box.min + box.max) / 2.0f, 1};
	int cascades = 0;
	float margin = 0;
	for (int i = 0; i < shadows.count; i++) {
		const auto& cascade = shadows.cascades[i];
		const auto at = glm::abs(glm::vec2(cascade.from_place * center));
		if (std::max(at.x, at.y) < 1 + radius / cascade.radius && radius > cascade.texel) {
			cascades |= 1 << i;
			margin = 6 * cascade.texel; // sunlit() of world.glsl goes 2.2 along the normal, and its filter 2 along each axis: 5.03 at the diagonal
		}
	}
	return cascades != 0 && _shadow_in_picture(world, around_camera, box, margin) ? cascades : 0;
}

bool canvas_model_is_coarse(const World& world, float size, int cascades) {
	const bool is_near = size == 0 && (cascades & 0b11) != 0;
	return (is_near ? 1 : size) < coarse_model_size(world.settings);
}

// how far the sun sees, more is behind it and in front of it than any of these
constexpr float SHADOW_DEPTH = 40000; // metres

void canvas_shadows_place(World& world) {
	auto& self = world.canvas.shadows;
	const auto& atmosphere = world.canvas.atmosphere;
	self.count = 0;
	if (!world.settings.rendering.shadows || glm::length(atmosphere.sunlight) < 0.002f) {
		return;
	}
	self.count = std::size(self.cascades);
	self.size = world.settings.rendering.detail == 0 ? 2048 : 4096;

	const auto& to_sun = atmosphere.light_dir;
	const auto right = glm::normalize(glm::cross(to_sun, std::abs(to_sun.y) < 0.99f ? glm::vec3{0, 1, 0} : glm::vec3{1, 0, 0}));
	const auto up = glm::cross(right, to_sun);
	const glm::vec3 forward = -glm::vec3(world.mats.view_inverse[2]);
	// From there more is in the picture. In steps, or the texels would never stay where they are.
	const float higher = std::exp2(std::ceil(std::log2(std::max(-world.camera.position.y / 3000, 1.0f))));

	constexpr float RADIUS[] {35, 220, 1400, 9000}; // metres
	static_assert(std::size(RADIUS) == std::extent_v<decltype(self.cascades)> && std::size(RADIUS) <= uniforms::SHADOWS_MAX);
	for (int i = 0; i < self.count; i++) {
		float radius = i == 0 ? RADIUS[i] : RADIUS[i] * higher;
		auto center = forward * radius * 0.6f;
		if (const auto* aircraft = camera_viewed_aircraft(world, world.camera); i == 0 && aircraft && !camera_eye_in_cockpit(world.camera)) {
			// The finest one is for what the picture is about, and for its shadow on the ground wherever that is.
			const auto size = aircraft->initial_aabb.max - aircraft->initial_aabb.min;
			radius = std::clamp(glm::length(size) * 0.7f, radius / 2, radius * 3);
			center = aircraft_pose_shown(world, *aircraft).translation - world.camera.position;
		}
		auto& cascade = self.cascades[i];
		cascade.radius = radius;
		cascade.texel = 2 * radius / (self.size / 2);

		// The texels stay where they are in the world, or edges of shadows would crawl.
		const auto snapped = [&](const glm::vec3& axis) {
			const double camera = glm::dot(glm::dvec3(world.camera.position), glm::dvec3(axis));
			return float(std::round((camera + glm::dot(center, axis)) / cascade.texel) * cascade.texel - camera);
		};
		const glm::vec3 scaled[] {right / radius, up / radius, to_sun / (2 * SHADOW_DEPTH)};
		auto& out = cascade.from_place;
		out = glm::mat4(1);
		for (int row = 0; row < 3; row++) {
			for (int column = 0; column < 3; column++) {
				out[column][row] = scaled[row][column];
			}
		}
		out[3] = glm::vec4{-snapped(right) / radius, -snapped(up) / radius, 0.5f, 1};
	}
}

static float _luminance(const glm::vec3& light) {
	return glm::dot(light, glm::vec3{0.2126f, 0.7152f, 0.0722f});
}

canvas::Atmosphere canvas_atmosphere(const World& world) {
	const auto& settings = world.settings.rendering;
	const auto& environment = world.environment;
	constexpr float FIVE_PERCENT = 1.7308f; // exp(-FIVE_PERCENT^2) = 0.05
	const float altitude = -world.camera.position.y;

	canvas::Atmosphere self {
		.sun_dir = sky_sun_dir(environment.hour, settings.light_dir),
		.haze = sky_haze(environment.visibility),
		.haze_density = settings.fog_enabled ? FIVE_PERCENT / std::max(environment.visibility, 1.0f) : 0,
	};
	const float sun_up = -self.sun_dir.y;
	// Grass and roads of the files are about twice as bright as real ones, so the sky has to be too.
	constexpr float SKY_BRIGHTER = 2;
	struct Light {
		glm::vec3 sun, blue;
	};
	const auto light_at = [&](float altitude) {
		const auto light = sky_light(sun_up, self.haze, altitude);
		return Light { light.sun, light.blue * SKY_BRIGHTER };
	};
	const auto here = light_at(altitude), on_ground = light_at(0);

	// The eye gets used to less light, but not to all of it: evenings are darker than noon, or nobody would notice them.
	// Late in the evening there is still much of it high up, on what faces the sun.
	constexpr float NOON = 0.92f; // on a level surface, of the sun outside of the air
	const auto level_of = [&](const Light& light) { return _luminance(light.sun * std::max(sun_up, 0.2f) + light.blue); };
	const float level = std::max({level_of(here), level_of(on_ground), 1e-7f}) / NOON;
	const float exposure = std::pow(std::min(level, 1.0f), 0.2f) * glm::smoothstep(-0.22f, 0.02f, sun_up) / (level * NOON);
	self.sky_scale = glm::vec3(exposure * SKY_BRIGHTER * glm::pi<float>()); // a white surface spreads what it gets over a half sphere
	self.sky_night = glm::vec3{0.0035f, 0.0070f, 0.0160f} * glm::smoothstep(0.0f, 0.2f, -sun_up);
	self.stars = glm::smoothstep(0.1f, 0.25f, -sun_up);

	// shortcut: always a full moon, which is where the sun was twelve hours before
	const bool is_moon = sun_up < -0.08f; // from 20 km high one doesn't see the sun anymore. The same for all altitudes, both views share shadows
	self.light_dir = is_moon ? -self.sun_dir : self.sun_dir;
	const auto light = [&](const Light& of, glm::vec3& sunlight, glm::vec3& ambient) {
		sunlight = is_moon ? glm::vec3{0.028f, 0.037f, 0.056f} * glm::smoothstep(0.08f, 0.2f, -sun_up) : of.sun * exposure;
		ambient = of.blue * exposure + glm::vec3{0.018f, 0.028f, 0.050f} * glm::smoothstep(0.0f, 0.2f, -sun_up);
	};
	light(on_ground, self.sunlight_ground, self.ambient_ground);
	light(here, self.sunlight, self.ambient);

	float sun_left = 1, sky_left = 1; // on the ground, on average, and at the camera
	for (const auto& layer : environment.clouds) {
		if (!settings.clouds || !(layer.coverage > 0) || !(layer.top > layer.bottom) || self.clouds_count == (int) self.clouds.size()) {
			continue; // shortcut: only the first ones are drawn, all original missions have one
		}
		const float coverage = std::min(layer.coverage, 1.0f), hides = coverage > CLOUDS_OVERCAST ? coverage : 0.5f * coverage;
		self.clouds[self.clouds_count++] = {layer.bottom, std::max(layer.top, layer.bottom + 10), coverage, hides};
		sun_left *= 1 - hides;
		sky_left *= 1 - hides * (1 - glm::smoothstep(layer.bottom, layer.top, altitude)); // same as clouds_above() in world.glsl
	}
	self.clouds_hide = 1 - sky_left;
	std::sort(self.clouds.begin(), self.clouds.begin() + self.clouds_count, [](const auto& a, const auto& b) { return a.x < b.x; });
	const auto in_clouds = glm::dvec2(world.camera.position.x, world.camera.position.z) - glm::dvec2(world.wind.x, world.wind.z) * world.sim.time;
	self.clouds_origin = glm::mod(in_clouds, double(uniforms::CLOUDS_PERIOD));
	self.clouds_slope = glm::vec2{self.light_dir.x, self.light_dir.z} / std::max(-self.light_dir.y, 0.1f);
	const float sun_on_top = _luminance(self.sunlight_ground) * std::abs(self.light_dir.y);
	self.clouds_ambient = glm::vec3(0.4f * sun_on_top + 0.7f * _luminance(self.ambient_ground));

	constexpr glm::vec3 GROUND_REFLECTS {0.20f, 0.21f, 0.17f};
	self.ambient_below = (self.sunlight_ground * std::abs(self.light_dir.y) * sun_left + glm::mix(self.clouds_ambient, self.ambient_ground, sun_left)) * GROUND_REFLECTS;
	return self;
}

///////////////////////////// helpers /////////////////////////////

// what one sees least of all that takes time, so only at Detail High
static bool _has_corners(const World& world) {
	return world.settings.rendering.detail > 1 && world.settings.rendering.lighting;
}

// for all that is drawn from now on, it stays until another view begins
static void _frame_uniforms_set(World& world) {
	const auto& atmosphere = world.canvas.atmosphere;
	const auto& shadows = world.canvas.shadows;
	const auto& mats = world.mats;
	const bool lighting = world.settings.rendering.lighting;
	uniforms::Frame frame {
		.projection_rotation = mats.projection_rotation,
		.view_inverse = glm::mat4(glm::mat3(mats.view_inverse)),
		.view_center = world.projection.center,
		.view_scale = {1 / mats.projection[0][0], 1 / mats.projection[1][1]},
		.camera_pos = world.camera.position,
		.near_plane = world.projection.near,
		.light_dir = atmosphere.light_dir,
		.sunlight = lighting ? atmosphere.sunlight : glm::vec3{},
		.haze_density = atmosphere.haze_density,
		.ambient = lighting ? atmosphere.ambient : glm::vec3{1, 1, 1},
		.clouds_count = float(atmosphere.clouds_count),
		.ambient_below = lighting ? atmosphere.ambient_below : glm::vec3{1, 1, 1},
		.altitude = std::clamp(-world.camera.position.y / 1000, 0.002f, 90.0f), // the table of the sky ends there
		.sun_dir = atmosphere.sun_dir,
		.shadows_count = float(shadows.count),
		.sky_scale = atmosphere.sky_scale / uniforms::SKY_TABLE_SCALE,
		.stars = atmosphere.stars,
		.sky_night = atmosphere.sky_night,
		.detail = float(world.settings.rendering.detail),
		.sunlight_ground = lighting ? atmosphere.sunlight_ground : glm::vec3{},
		.time = float(world.sim.time),
		.ambient_ground = lighting ? atmosphere.ambient_ground : glm::vec3{1, 1, 1},
		.trees_end = std::max(world.canvas.nature.trees_end, 1.0f),
		.tile_origin = glm::mod(world.camera.position, 16384.0f),
		.clouds_ambient = lighting ? atmosphere.clouds_ambient : glm::vec3{1, 1, 1},
		.clouds_hide = atmosphere.clouds_hide,
		.clouds_origin = atmosphere.clouds_origin,
		.clouds_slope = atmosphere.clouds_slope,
	};
	std::copy(atmosphere.clouds.begin(), atmosphere.clouds.end(), frame.clouds);
	if (atmosphere.clouds_count > 0) {
		const auto& target = world.canvas.target;
		const auto part = glm::vec2(cloud_pictures_view_size(target.view_size, world.settings.rendering.detail)) / glm::vec2(world.canvas.clouds.size);
		frame.clouds_view = {target.view_corner, part / glm::vec2(target.view_size)};
	}
	if (_has_corners(world)) {
		const auto& target = world.canvas.target;
		frame.corners_view = {target.view_corner, 1, 2 * frame.view_scale.y / corner_pictures_view_size(target.view_size).y};
	}
	for (int i = 0; i < shadows.count; i++) {
		frame.shadows[i] = shadows.cascades[i].from_place;
		frame.shadows_texel[i] = shadows.cascades[i].texel;
	}
	for (int i = 0; i < uniforms::LAND_MAP_LEVELS; i++) {
		const auto& level = world.canvas.land.map.levels[i];
		frame.land_map[i] = {world.camera.position.x - level.center.x, world.camera.position.z - level.center.y, level.size, (float) level.layer};
	}
	frame.cockpit_shadow = world.canvas.cockpit_shadow.from_place;
	const auto& spots = world.canvas.list_spots;
	const int count = std::min((int) spots.size(), uniforms::SPOTS_MAX);
	for (int i = 0; i < count; i++) {
		frame.spots_position[i] = glm::vec4(spots[i].position, 0);
		frame.spots_direction[i] = glm::vec4(spots[i].direction, 0);
	}
	frame.spots_count = lighting ? count : 0;
	gpu_uniforms_set(GpuStage::VERTEX, 0, frame);
	gpu_uniforms_set(GpuStage::FRAGMENT, 0, frame);
}

static void _placement_set(const glm::mat4& around_camera) {
	gpu_uniforms_set(GpuStage::VERTEX, 1, uniforms::Placement { around_camera });
}

static GpuTexture _or_white(const World& world, const GpuTexture& texture) {
	return texture.handle ? texture : world.canvas.white_texture;
}

// for shaders with world.glsl, which has six textures itself. The last one is for meshes, which need one of depths there even if they don't read it
static void _textures_use(World& world, GpuTexture a = {}) {
	const auto& canvas = world.canvas;
	const auto& clouds = canvas.clouds;
	gpu_textures_use({canvas.sky.view, canvas.shadows.texture, _or_white(world, clouds.light), _or_white(world, clouds.distance), _or_white(world, clouds.shadow), _or_white(world, canvas.corners.smooth),
		_or_white(world, a), canvas.cockpit_shadow.is_on ? canvas.cockpit_shadow.texture : canvas.shadows.texture});
}

// for shaders with land.glsl, which has four more
static void _land_textures_use(World& world, GpuTexture a = {}, GpuTexture b = {}, GpuTexture c = {}, GpuTexture d = {}) {
	const auto& canvas = world.canvas;
	const auto& clouds = canvas.clouds;
	gpu_textures_use({canvas.sky.view, canvas.shadows.texture, _or_white(world, clouds.light), _or_white(world, clouds.distance), _or_white(world, clouds.shadow), _or_white(world, canvas.corners.smooth),
		canvas.land.colors, canvas.land.bumps, canvas.land.map.colors, canvas.land.map.shore,
		_or_white(world, a), _or_white(world, b), _or_white(world, c), _or_white(world, d)});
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
		self.depth = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT, .size = size, .samples = samples, .is_target = true });
		self.picture = gpu_texture_new({ .size = size, .repeats_x = false, .repeats_y = false, .is_target = true });
	}
	self.view_corner = {0, 0};
	self.view_size = size;
}

///////////////////////////// land /////////////////////////////

static void _land_textures_make(Canvas& canvas) {
	constexpr int SIZE = 512; // same as in land_texture.frag
	auto& self = canvas.land;
	for (auto* texture : {&self.colors, &self.bumps}) {
		*texture = gpu_texture_new({ .size = {SIZE, SIZE}, .layers = uniforms::LAND_LAYERS, .filter = GpuFilter::MIPMAPS, .is_target = true });
		for (int layer = 0; layer < uniforms::LAND_LAYERS; layer++) {
			gpu_pass_begin({ .color = texture->handle, .color_layer = layer, .clears_color = true });
			gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LAND_TEXTURE_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
			gpu_uniforms_set(GpuStage::FRAGMENT, 0, uniforms::LandTexture { .layer = float(layer), .is_bumps = float(texture == &self.bumps) });
			gpu_draw_nothing(3);
			gpu_pass_end();
		}
		gpu_mipmaps_make(*texture);
	}
}

static void _leaves_texture_make(Canvas& canvas) {
	constexpr int SIZE = 512, LAYERS = 2; // same as in leaves_texture.frag
	auto& texture = canvas.nature.leaves;
	texture = gpu_texture_new({ .size = {SIZE, SIZE}, .layers = LAYERS, .filter = GpuFilter::MIPMAPS, .repeats_y = false, .is_target = true });
	for (int layer = 0; layer < LAYERS; layer++) {
		gpu_pass_begin({ .color = texture.handle, .color_layer = layer, .clears_color = true });
		gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LEAVES_TEXTURE_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
		gpu_uniforms_set(GpuStage::FRAGMENT, 0, uniforms::LandTexture { .layer = float(layer) });
		gpu_draw_nothing(3);
		gpu_pass_end();
	}
	gpu_mipmaps_make(texture);
}

// Trees and houses of a square after the other. use_look(place) sets their uniforms
template<typename F>
static void _trees_draw(World& world, int cascade, F use_look) {
	const auto& self = world.canvas.nature;
	for (const auto& trees : self.list_trees) {
		if (cascade < 0 ? !trees.is_visible : !(trees.cascades & (1 << cascade))) {
			continue;
		}
		use_look(trees.place);
		const int level = cascade < 0 ? trees.level : std::max(trees.level, std::min(cascade + 1, NATURE_LEVELS - 1)); // shadows have no small leaves
		const auto draw = [&](int kind, size_t first, size_t count) {
			const auto& vertices = self.tree_vertices[kind][level];
			if (count > 0) {
				gpu_draw_instances(self.trees.handle, vertices.first, vertices.count, trees.buf, first, count);
			}
		};
		draw(0, 0, trees.count_round);
		draw(1, trees.count_round, trees.count - trees.count_round);
	}
}

template<typename F>
static void _houses_draw(World& world, int cascade, F use_look) {
	const auto& self = world.canvas.nature;
	for (const auto& houses : self.list_houses) {
		if (cascade < 0 ? houses.is_visible : bool(houses.cascades & (1 << cascade))) {
			use_look(houses.place);
			gpu_draw_instances(self.houses.handle, 0, self.houses.len, houses.buf, 0, houses.count);
		}
	}
}

// Triangles of a piece of a terrain, terrain_vertex.glsl knows where each vertex is: first a square of quads, then its four edges again,
// which hang down as a skirt.
static mu::Vec<uint16_t> _grid_indices(int quads) {
	const int side = quads + 1;
	mu::Vec<uint16_t> out;
	for (int z = 0; z < quads; z++) {
		for (int x = 0; x < quads; x++) {
			const int a = z * side + x, b = a + 1, c = a + side, d = c + 1;
			for (int i : {a, d, c, a, b, d}) { // see terrain_surface_at()
				out.push_back(i);
			}
		}
	}
	for (int edge = 0; edge < 4; edge++) {
		for (int i = 0; i < quads; i++) {
			const int below = side * side + edge * side + i;
			const auto above = [&](int i) { return edge == 0 ? i : edge == 1 ? quads * side + i : edge == 2 ? i * side : i * side + quads; };
			const bool turns = edge == 0 || edge == 3; // all are counterclockwise from outside
			const int left = turns ? i + 1 : i, right = turns ? i : i + 1, first = below - i;
			for (int j : {above(left), above(right), first + left, first + left, above(right), first + right}) {
				out.push_back(j);
			}
		}
	}
	return out;
}

// cascade: which one it's for, or -1 for the picture. Uniforms and textures are the same for all cells of a terrain
template<typename F>
static void _terrains_draw(World& world, int cascade, F use_look) { // use_look(terrain, is_near)
	struct Instance {
		glm::vec2 cell;
		float quads, skirt, texels;
	};
	auto& grids = world.canvas.land.grids;
	for (const auto& terrain : world.canvas.list_terrains) {
		const auto& shape = terrain.mesh->shape;
		mu::Vec<Instance> instances(mu::memory::tmp());
		int ready = -1; // for which of both kinds
		for (size_t i = grids.size() * 2; i-- > 0;) { // the finest is the nearest
			const size_t level = i / 2;
			const bool is_near = i % 2;
			instances.clear();
			for (const auto& chunk : terrain.chunks) {
				if (chunk.quads == float(1 << level) && chunk.is_near == is_near && (cascade < 0 ? chunk.is_visible : bool(chunk.cascades & (1 << cascade)))) {
					instances.push_back(Instance { chunk.cell, chunk.quads, chunk.skirt, chunk.cells * (is_near ? shape.quads : shape.quads_far) / chunk.quads });
				}
			}
			if (instances.empty()) {
				continue;
			}
			if (ready != is_near) {
				use_look(terrain, is_near);
				gpu_vertex_textures_use({is_near ? shape.window.heights : shape.heights});
				ready = is_near;
			}
			gpu_draw_instances(gpu_stream(instances.data(), instances.size() * sizeof(Instance)), grids[level], 0, instances.size());
		}
	}
}

///////////////////////////// before a view /////////////////////////////

// draws the depth of all that the sun sees
static void _shadows_draw(World& world) {
	auto& self = world.canvas.shadows;
	static_assert(uniforms::SHADOWS_MAX == 4, "sunlit() in world.glsl finds four cells in the texture");
	const int size = std::max(self.count > 0 ? self.size : 1, 1); // the shaders always need one
	if (self.texture.handle == nullptr || (self.texture_size != size && self.count > 0)) {
		gpu_texture_free(self.texture);
		self.texture_size = size;
		self.texture = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT, .size = {size, size}, .filter = GpuFilter::COMPARE,
			.repeats_x = false, .repeats_y = false, .is_target = true });
	}

	gpu_pass_begin({ .depth = self.texture.handle, .keeps_depth = true, .clears_depth = true });
	if (self.count > 0 && !self.list.empty()) {
		gpu_pipeline_use({ .vertex = &shaders::SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .clamps_depth = true });
	}
	const int cell = size / 2;
	for (int i = 0; i < self.count; i++) {
		gpu_viewport_set(glm::ivec2{i & 1, i >> 1} * cell, {cell, cell});
		for (const auto& shadow : self.list) {
			if (shadow.cascades & (1 << i)) {
				gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::Placement { self.cascades[i].from_place * shadow.model });
				gpu_draw(shadow.buf, 0, shadow.buf_len);
			}
		}
	}
	if (self.count > 0 && !world.canvas.list_terrains.empty()) {
		gpu_pipeline_use({ .vertex = &shaders::TERRAIN_SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .clamps_depth = true });
		for (int i = 0; i < self.count; i++) {
			gpu_viewport_set(glm::ivec2{i & 1, i >> 1} * cell, {cell, cell});
			_terrains_draw(world, i, [&](const canvas::Terrain& terrain, bool is_near) {
				gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::Placement { self.cascades[i].from_place * terrain.model });
				gpu_uniforms_set(GpuStage::VERTEX, 1, terrain_look(*terrain.mesh, is_near));
			});
		}
	}
	for (const bool is_trees : {true, false}) {
		const auto& nature = world.canvas.nature;
		if (self.count == 0 || (is_trees ? nature.list_trees.empty() : nature.list_houses.empty())) {
			continue;
		}
		gpu_pipeline_use({ .vertex = is_trees ? &shaders::TREES_SHADOWS_VERT : &shaders::HOUSES_SHADOWS_VERT,
			.fragment = is_trees ? &shaders::TREES_SHADOWS_FRAG : &shaders::SHADOWS_FRAG, .clamps_depth = true });
		if (is_trees) {
			gpu_textures_use({nature.leaves});
		}
		for (int i = 0; i < self.count; i++) {
			gpu_viewport_set(glm::ivec2{i & 1, i >> 1} * cell, {cell, cell});
			const auto to_sun = glm::transpose(glm::mat3(self.cascades[i].from_place)); // rows are the axes of the picture
			const auto use_look = [&](const glm::vec3& place) {
				gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::NatureLook {
					.place = place, .right = glm::normalize(to_sun[0]), .end = nature.trees_end, .up = glm::normalize(to_sun[1]), .to_clip = self.cascades[i].from_place,
				});
			};
			is_trees ? _trees_draw(world, i, use_look) : _houses_draw(world, i, use_look);
		}
	}
	gpu_pass_end();
}

// Same for the inside of the cockpit, by a small picture around the eye of the pilot. It turns with the aircraft, so edges of shadows
// don't crawl over the board.
static void _cockpit_shadow_draw(World& world) {
	auto& self = world.canvas.cockpit_shadow;
	const auto& list = world.canvas.meshes.list_cockpit;
	self.is_on = !list.empty() && world.settings.rendering.detail > 0 && world.canvas.shadows.count > 0 && camera_eye_in_cockpit(world.camera);
	if (!self.is_on) {
		return;
	}
	const int size = uniforms::COCKPIT_SHADOW_SIZE;
	if (self.texture.handle == nullptr) {
		self.texture = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT, .size = {size, size}, .filter = GpuFilter::COMPARE,
			.repeats_x = false, .repeats_y = false, .is_target = true });
	}
	const auto axes = glm::mat3_cast(aircraft_pose_shown(world, *world.camera.aircraft).orientation);
	const auto& to_sun = world.canvas.atmosphere.light_dir;
	const auto right = glm::normalize(glm::cross(to_sun, std::abs(glm::dot(to_sun, axes[1])) < 0.99f ? axes[1] : axes[0]));
	const float radius = uniforms::COCKPIT_SHADOW_RADIUS;
	self.from_place = glm::transpose(glm::mat4 { {right / radius, 0}, {glm::cross(right, to_sun) / radius, 0}, {to_sun / (4 * radius), 0.5f}, {0, 0, 0, 1} });

	gpu_pass_begin({ .depth = self.texture.handle, .keeps_depth = true, .clears_depth = true });
	gpu_pipeline_use({ .vertex = &shaders::SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG, .clamps_depth = true });
	for (const auto& mesh : list) {
		if (!mesh.is_on_picture && mesh.buf_len > 0) {
			gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::Placement { self.from_place * mesh.model });
			gpu_draw(mesh.buf, 0, mesh.buf_len);
		}
	}
	gpu_pass_end();
}

// Draws the depth of all that isn't transparent to a small picture, see corners.h. Flat ground has none, and the cockpit would only hide what is behind it
static void _corners_depth_draw(World& world) {
	const auto& canvas = world.canvas;
	const auto& to_clip = world.mats.projection_rotation;
	gpu_pass_begin({ .depth = canvas.corners.depth.handle, .keeps_depth = true, .clears_depth = true });
	gpu_viewport_set({0, 0}, corner_pictures_view_size(canvas.target.view_size));
	gpu_pipeline_use({ .vertex = &shaders::SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG });
	for (const auto* list : {&canvas.meshes.list_land, &canvas.meshes.list_scenery, &canvas.meshes.list_regular}) {
		for (const auto& mesh : *list) {
			if (mesh.buf_len > 0) {
				gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::Placement { to_clip * mesh.model });
				gpu_draw(mesh.buf, 0, mesh.buf_len);
			}
		}
	}
	gpu_pipeline_use({ .vertex = &shaders::TERRAIN_SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG });
	_terrains_draw(world, -1, [&](const canvas::Terrain& terrain, bool is_near) {
		gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::Placement { to_clip * terrain.model });
		gpu_uniforms_set(GpuStage::VERTEX, 1, terrain_look(*terrain.mesh, is_near));
	});
	const auto use_look = [&](const glm::vec3& place) {
		gpu_uniforms_set(GpuStage::VERTEX, 0, uniforms::NatureLook {
			.place = place, .right = glm::vec3(world.mats.view_inverse[0]), .end = canvas.nature.trees_end, .up = glm::vec3(world.mats.view_inverse[1]), .to_clip = to_clip,
		});
	};
	if (!canvas.nature.list_houses.empty()) {
		gpu_pipeline_use({ .vertex = &shaders::HOUSES_SHADOWS_VERT, .fragment = &shaders::SHADOWS_FRAG });
		_houses_draw(world, -1, use_look);
	}
	if (!canvas.nature.list_trees.empty()) {
		gpu_pipeline_use({ .vertex = &shaders::TREES_SHADOWS_VERT, .fragment = &shaders::TREES_SHADOWS_FRAG });
		gpu_textures_use({canvas.nature.leaves});
		_trees_draw(world, -1, use_look);
	}
	gpu_pass_end();
}

static bool _has_glow(const World& world) {
	return world.settings.rendering.detail > 0;
}

// what a view needs before anything of it is drawn, outside of a pass
static void _view_begin(World& world, bool is_first) {
	auto& canvas = world.canvas;
	const auto& atmosphere = canvas.atmosphere;
	bool is_new = sky_tables_update(canvas.sky, -atmosphere.sun_dir.y, atmosphere.haze, -world.camera.position.y);
	if (canvas.land.colors.handle == nullptr) {
		_land_textures_make(canvas);
		_leaves_texture_make(canvas);
		is_new = true;
	}
	// shortcut: the sub window has only the map around the big picture, so coasts are less exact far away from there. Give it its own levels
	// when somebody sees that
	if (is_first) {
		// a screenshot shows the same after any way there
		is_new |= land_pictures_update(canvas.land.map, world.scenery.land_map, {world.camera.position.x, world.camera.position.z}, world.settings.rendering.detail, !world.screenshot_path.empty());
	}
	is_new |= cloud_pictures_update(canvas.clouds, atmosphere.clouds, atmosphere.clouds_count, atmosphere.clouds_slope, canvas.target.size, world.settings.rendering.detail);
	for (auto& terrain : canvas.list_terrains) {
		is_new |= terrain_textures_make(*terrain.mesh);
	}
	if (is_new && is_first) {
		gpu_frame_split();
	} else if (is_new) {
		// shortcut: terrains that only the sub window sees for the first time stay in this frame, see gpu_frame_split()
		canvas.sky.altitude = NAN; // make it again for the next one
	}
	_shadows_draw(world);
	_cockpit_shadow_draw(world);
	if (_has_corners(world)) {
		corner_pictures_update(canvas.corners, canvas.target.size);
		_corners_depth_draw(world);
	}
	_frame_uniforms_set(world);
	if (_has_corners(world)) {
		corner_pictures_draw(canvas.corners, canvas.target.view_size, world.projection.center, {1 / world.mats.projection[0][0], 1 / world.mats.projection[1][1]});
	}
	if (atmosphere.clouds_count > 0) {
		cloud_pictures_draw(canvas.clouds, canvas.target.view_size, world.settings.rendering.detail, canvas.sky.view, canvas.shadows.texture, canvas.white_texture);
	}
}

// is_last: nothing else is drawn to it after this pass, or only what is above the glow
static void _target_pass_begin(World& world, bool is_first, bool is_last, bool glows_after) {
	const auto& self = world.canvas.target;
	const bool has_samples = self.samples > 1;
	gpu_pass_begin({
		.color = has_samples ? self.color.handle : self.picture.handle,
		.resolve = has_samples && is_last ? self.picture.handle : nullptr,
		.keeps_samples = glows_after,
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

		for (int quads = 1; quads <= 128; quads *= 2) {
			self.land.grids.push_back(gpu_index_buf_new(_grid_indices(quads)));
		}

		const uint8_t white[] {255, 255, 255, 255};
		self.white_texture = gpu_texture_new({ .filter = GpuFilter::NEAREST }, white);

		nature_shapes_make(self);
		_glyphs_load(self);
	}

	void canvas_free(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas;
		_target_free(self);
		sky_tables_free(self.sky);
		land_pictures_free(self.land.map);
		cloud_pictures_free(self.clouds);
		glow_pictures_free(self.glow);
		corner_pictures_free(self.corners);
		for (auto* texture : {&self.white_texture, &self.shadows.texture, &self.cockpit_shadow.texture, &self.land.colors, &self.land.bumps, &self.nature.leaves, &self.text.texture, &self.sprites.texture}) {
			gpu_texture_free(*texture);
		}
		for (auto& grid : self.land.grids) {
			gpu_buf_free(grid);
		}
		self.land.grids.clear();
		gpu_buf_free(self.nature.trees);
		gpu_buf_free(self.nature.houses);
	}

	void canvas_rendering_begin(World& world, bool is_empty) {
		DEF_SYSTEM

		_target_update(world);
		gpu_frame_begin();
		if (!is_empty) {
			_view_begin(world, true);
		}
		_target_pass_begin(world, true, is_empty || !sub_window_is_shown(world), !is_empty && _has_glow(world));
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
		const auto corner = self.size - size;
		self.view_corner = corner;
		self.view_size = size;
		gpu_pass_end();
		_view_begin(world, false);
		_target_pass_begin(world, false, true, _has_glow(world)); // forgets the depth of the big picture

		gpu_viewport_set(corner - BORDER, size + BORDER);
		mu::Vec<LineVertex> border(mu::memory::tmp());
		for (const auto& p : {glm::vec2{-1, -1}, {3, -1}, {-1, 3}}) {
			border.push_back(LineVertex { glm::vec4{p, 0, 1}, glm::vec4{1, 1, 1, 1} });
		}
		_lines_draw(border, true);

		gpu_viewport_set(corner, size);
	}

	void canvas_sub_window_end(World& world) {
		DEF_SYSTEM

		auto& self = world.canvas.target;
		self.view_corner = {0, 0};
		self.view_size = self.size;
		gpu_viewport_set({0, 0}, self.size);
	}

	void canvas_render_glow(World& world) {
		DEF_SYSTEM

		if (!_has_glow(world)) {
			return;
		}
		constexpr float STRENGTH_DAY = 0.4f, STRENGTH_NIGHT = 1; // the eye gets used to light
		const float night = glm::smoothstep(-0.06f, 0.06f, world.canvas.atmosphere.sun_dir.y); // as in facade.glsl
		gpu_pass_end();
		glow_pictures_draw(world.canvas.glow, world.canvas.target.picture, world.canvas.target.size, glm::mix(STRENGTH_DAY, STRENGTH_NIGHT, night));
		_target_pass_begin(world, false, true, false);
		glow_over(world.canvas.glow);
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
		self.meshes.list_land        = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_scenery     = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_regular     = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_cockpit     = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_in_water    = mu::Vec<canvas::Mesh>(&self.arena);
		self.meshes.list_paints      = mu::Vec<canvas::Paint>(&self.arena);
		self.meshes.list_transparent = mu::Vec<canvas::TransparentFace>(&self.arena);
		self.shadows.list            = mu::Vec<canvas::Shadow>(&self.arena);
		self.sprites.list            = mu::Vec<canvas::Sprite>(&self.arena);
		self.list_terrains           = mu::Vec<canvas::Terrain>(&self.arena);
		self.nature.list_trees       = mu::Vec<canvas::Trees>(&self.arena);
		self.nature.list_houses      = mu::Vec<canvas::Houses>(&self.arena);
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
		_textures_use(world);
		gpu_uniforms_set(GpuStage::VERTEX, 2, uniforms::LightsLook {
			.picture_size = size,
			.pixels = LIGHT_RADIUS * world.mats.projection[1][1] * size.y, // width of a light one metre away
			.pixels_min = LIGHT_MIN_PIXELS,
			.strength_min = environment_is_night(world.environment) ? LIGHT_MIN_STRENGTH_NIGHT : LIGHT_MIN_STRENGTH_DAY,
		});

		const auto on_gpu = self.list.empty() ? GpuSlice {} : gpu_stream(self.list.data(), self.list.size() * sizeof(self.list[0]));
		for (const auto blend : {GpuBlend::ALPHA, GpuBlend::GLOW}) {
			if (blend == GpuBlend::GLOW) {
				if (!_has_glow(world)) {
					break;
				}
				gpu_pipeline_use({ .vertex = &shaders::LIGHTS_VERT, .fragment = &shaders::LIGHTS_FRAG, .blend = blend, .depth = GpuDepth::TEST });
			}
			for (const auto& lights : self.list_lights) {
				_placement_set(lights.model);
				gpu_draw_instances({ lights.buf, 0 }, 6, lights.buf_len);
			}
			if (!self.list.empty()) {
				_placement_set(glm::mat4(1));
				gpu_draw_instances(on_gpu, 6, self.list.size());
			}
		}
	}

	static void _gnd_pictures_draw(World& world, bool on_terrain, GpuDepth depth) {
		for (const auto& gnd_pic : world.canvas.gnd_pics.list) {
			if (gnd_pic.on_terrain != on_terrain) {
				continue;
			}
			_placement_set(gnd_pic.model);

			// The primitives of a picture lie on each other, the last one wins.
			for (const auto& primitive : gnd_pic.list_primitives) {
				gpu_pipeline_use({ .vertex = &shaders::PICTURES_VERT, .fragment = &shaders::PICTURES_FRAG, .primitive = primitive.type,
					.depth = depth });
				gpu_uniforms_set(GpuStage::VERTEX, 2, uniforms::PictureColors { {
					glm::vec4(primitive.color, 1), glm::vec4(primitive.gradient_enabled ? primitive.gradient_color2 : primitive.color, 1),
				} });
				const bool has_texture = primitive.texture.handle != nullptr;
				gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::PictureLook {
					.has_texture = float(has_texture), .is_land = float(primitive.is_land),
				});
				_land_textures_use(world, primitive.texture);
				gpu_draw(primitive.buf, primitive.first, primitive.buf_len);
			}
		}
	}

	void canvas_render_gnd_pictures(World& world) {
		DEF_SYSTEM

		const auto& target = world.canvas.target;
		gpu_viewport_set(target.view_corner, target.view_size, true);
		_gnd_pictures_draw(world, false, GpuDepth::BEHIND);
		_gnd_pictures_draw(world, true, GpuDepth::BEHIND); // what of them has no terrain below it, the ground has covered that
		gpu_viewport_set(target.view_corner, target.view_size);
	}

	// is_inside: of the cockpit
	static void _mesh_look_set(const World& world, const canvas::Mesh& mesh, bool is_inside) {
		const auto down = normalize_or_zero(glm::vec3(mesh.model[1]));
		gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::MeshLook {
			.gradient_bottom_color = mesh.gradient_bottom_color,
			.gradient_bottom_y = mesh.gradient_bottom_y,
			.gradient_top_color = mesh.gradient_top_color,
			.gradient_top_y = mesh.gradient_top_y,
			.brightness = mesh.brightness,
			.is_inside = !is_inside ? 0.0f : world.canvas.cockpit_shadow.is_on && !mesh.is_on_picture ? 2.0f : 1.0f,
			.gloss = mesh.gloss,
			.ground_y = mesh.ground_y,
			.water_y = mesh.water_y,
			.down_x = down.x, .down_y = down.y, .down_z = down.z,
			.is_flame = float(mesh.is_flame),
		});
	}

	static void _paint_set(const World& world, int index) {
		const auto paint = index == -1 ? canvas::Paint {} : world.canvas.meshes.list_paints[index];
		uniforms::Paint look { .soot_count = float(paint.soot_count), .panel = paint.panel, .dirt = paint.dirt, .holes_count = float(paint.holes_count), .eye = paint.eye };
		static_assert(sizeof(look.soot) == sizeof(paint.soot) && sizeof(look.holes) == sizeof(paint.holes));
		std::copy(paint.soot.begin(), paint.soot.end(), look.soot);
		std::copy(paint.holes.begin(), paint.holes.end(), look.holes);
		gpu_uniforms_set(GpuStage::FRAGMENT, 2, look);
	}

	static void _meshes_draw(World& world, const mu::Vec<canvas::Mesh>& list, bool is_inside = false, GpuBlend blend = GpuBlend::NONE) {
		if (list.empty()) {
			return;
		}
		gpu_pipeline_use({ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::MESHES_FRAG, .blend = blend, .wireframe = world.settings.rendering.wireframe });
		int paint = -2; // of the mesh before, they come one after the other
		for (const auto& mesh : list) {
			if (mesh.buf_len == 0) {
				continue; // all of it is transparent
			}
			if (mesh.paint != paint) {
				_paint_set(world, paint = mesh.paint);
			}
			_placement_set(mesh.model);
			_mesh_look_set(world, mesh, is_inside);
			_textures_use(world, mesh.texture);
			gpu_draw(mesh.buf, 0, mesh.buf_len);
		}
	}

	static void _land_draw(World& world) {
		const auto faces = [](const glm::mat4& model, const auto& gradient, bool has_picture, bool is_land) {
			return uniforms::TerrainFaces {
				.turn = glm::mat4(glm::mat3(model)),
				.gradient_bottom_color = gradient.bottom_color,
				.gradient_bottom_y = gradient.bottom_y,
				.gradient_top_color = gradient.top_color,
				.gradient_top_y = gradient.enabled ? gradient.top_y : gradient.bottom_y, // see TerrMesh::gradient
				.has_picture = float(has_picture),
				.is_land = float(is_land),
			};
		};
		const bool wireframe = world.settings.rendering.wireframe;
		if (!world.canvas.list_terrains.empty()) {
			// Behind each ridge is its other side, and without EXT_clip_control that would take as long as all that one sees, see gpu_webgl.cpp
			gpu_pipeline_use({ .vertex = &shaders::TERRAIN_VERT, .fragment = &shaders::TERRAIN_FRAG, .blend = GpuBlend::NONE, .wireframe = wireframe, .culls_back = true });
			_terrains_draw(world, -1, [&](const canvas::Terrain& terrain, bool is_near) {
				const auto& mesh = *terrain.mesh;
				_placement_set(terrain.model);
				gpu_uniforms_set(GpuStage::VERTEX, 2, terrain_look(mesh, is_near));
				auto look = faces(terrain.model, mesh.gradient, terrain.picture.handle, true);
				if (is_near) {
					look.near_quads = mesh.shape.quads;
					look.near_end = terrain_window_end(mesh);
				}
				gpu_uniforms_set(GpuStage::FRAGMENT, 1, look);
				_land_textures_use(world, mesh.shape.normals, mesh.shape.colors, terrain.picture, mesh.shape.window.normals);
			});
		}
		if (world.canvas.meshes.list_land.empty()) {
			return;
		}
		gpu_pipeline_use({ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::LAND_FRAG, .blend = GpuBlend::NONE, .wireframe = wireframe });
		for (const auto& mesh : world.canvas.meshes.list_land) {
			if (mesh.buf_len == 0) {
				continue; // all of it is refined
			}
			_placement_set(mesh.model);
			const decltype(TerrMesh::gradient) gradient { true, mesh.gradient_bottom_y, mesh.gradient_top_y, mesh.gradient_bottom_color, mesh.gradient_top_color };
			gpu_uniforms_set(GpuStage::FRAGMENT, 1, faces(mesh.model, gradient, mesh.texture.handle, mesh.is_land));
			_land_textures_use(world, mesh.texture);
			gpu_draw(mesh.buf, 0, mesh.buf_len);
		}
	}

	// terrains, meshes and high pictures of the fields
	void canvas_render_scenery(World& world) {
		DEF_SYSTEM

		_land_draw(world);
		_meshes_draw(world, world.canvas.meshes.list_scenery);
		_gnd_pictures_draw(world, true, GpuDepth::TEST);
	}

	void canvas_render_nature(World& world) {
		DEF_SYSTEM

		const auto& self = world.canvas.nature;
		const auto use_look = [&](const glm::vec3& place) {
			const uniforms::NatureLook look {
				.place = place, .right = glm::vec3(world.mats.view_inverse[0]), .end = self.trees_end, .up = glm::vec3(world.mats.view_inverse[1]), .to_clip = world.mats.projection_rotation,
			};
			gpu_uniforms_set(GpuStage::VERTEX, 1, look);
			gpu_uniforms_set(GpuStage::FRAGMENT, 1, look);
		};
		const bool wireframe = world.settings.rendering.wireframe;
		if (!self.list_houses.empty()) {
			gpu_pipeline_use({ .vertex = &shaders::HOUSES_VERT, .fragment = &shaders::HOUSES_FRAG, .blend = GpuBlend::NONE, .wireframe = wireframe });
			_textures_use(world);
			_houses_draw(world, -1, use_look);
		}
		if (!self.list_trees.empty()) {
			gpu_pipeline_use({ .vertex = &shaders::TREES_VERT, .fragment = &shaders::TREES_FRAG, .blend = GpuBlend::COVERAGE, .wireframe = wireframe });
			_textures_use(world, self.leaves);
			_trees_draw(world, -1, use_look);
		}
	}

	void canvas_render_meshes(World& world) {
		DEF_SYSTEM

		_meshes_draw(world, world.canvas.meshes.list_regular);
	}

	void canvas_render_cockpit(World& world) {
		DEF_SYSTEM

		_meshes_draw(world, world.canvas.meshes.list_cockpit, true);
	}

	void canvas_render_in_water(World& world) {
		DEF_SYSTEM

		_meshes_draw(world, world.canvas.meshes.list_in_water, false, GpuBlend::ALPHA);
	}

	static void _transparent_faces_draw(World& world, const canvas::TransparentFace* const* faces, size_t count) {
		gpu_pipeline_use({ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::MESHES_FRAG, .depth = GpuDepth::TEST });
		_paint_set(world, -1);
		_textures_use(world);
		for (size_t i = 0; i < count; i++) {
			const auto& face = *faces[i];
			_placement_set(face.model);
			_mesh_look_set(world, { .model = face.model, .brightness = face.brightness, .water_y = face.water_y }, face.is_inside);
			gpu_draw(face.buf, face.first, face.buf_len);
		}
	}

	static void _sprites_draw(World& world, const GpuSlice& vertices, size_t first, size_t count) {
		gpu_pipeline_use({ .vertex = &shaders::SPRITES_VERT, .fragment = &shaders::SPRITES_FRAG,
			.blend = GpuBlend::PREMULTIPLIED, .depth = GpuDepth::TEST });
		_textures_use(world, world.canvas.sprites.texture);
		gpu_draw(vertices, first, count);
	}

	// Again, but only how much they shine.
	// shortcut: smoke in front of fire doesn't hide its glow, sort them again when one sees that
	static void _transparent_glow_draw(World& world, const GpuSlice& sprites, size_t sprites_count) {
		if (sprites_count > 0) {
			gpu_pipeline_use({ .vertex = &shaders::SPRITES_VERT, .fragment = &shaders::SPRITES_GLOW_FRAG, .blend = GpuBlend::GLOW, .depth = GpuDepth::TEST });
			_textures_use(world, world.canvas.sprites.texture);
			gpu_draw(sprites, 0, sprites_count);
		}
		for (const auto& face : world.canvas.meshes.list_transparent) {
			if (face.is_flame) {
				gpu_pipeline_use({ .vertex = &shaders::MESHES_VERT, .fragment = &shaders::MESHES_FRAG, .blend = GpuBlend::GLOW, .depth = GpuDepth::TEST });
				_paint_set(world, -1);
				_textures_use(world);
				_placement_set(face.model);
				_mesh_look_set(world, { .model = face.model, .water_y = face.water_y }, false);
				gpu_draw(face.buf, face.first, face.buf_len);
			}
		}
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
		if (_has_glow(world)) {
			_transparent_glow_draw(world, on_gpu, num_vertices);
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

		const auto& target = world.canvas.target;
		gpu_viewport_set(target.view_corner, target.view_size, true);
		gpu_pipeline_use({ .vertex = &shaders::RAYS_VERT, .fragment = &shaders::GROUND_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::BEHIND });
		_land_textures_use(world);
		gpu_draw_nothing(3);
		gpu_viewport_set(target.view_corner, target.view_size);
	}

} // namespace sys
