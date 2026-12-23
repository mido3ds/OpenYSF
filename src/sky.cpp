#include "sky.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include <glm/glm.hpp>

#include "math.h"
#include "shaders.gen.h"

namespace uniforms {
	using namespace glm;
	#include "shaders/uniforms.h"
}
namespace atmosphere {
	using namespace glm;
	#include "shaders/atmosphere.h"

	// The CPU only needs light at a few altitudes, so it does without the tables of the GPU.
	constexpr float ALTITUDES[] {0, 1, 3, 8, 20}; // km
	static vec3 _sky_left[std::size(ALTITUDES)];

	// of what is given for each of ALTITUDES
	static vec3 _between(const vec3* values, float altitude) {
		int i = 1;
		while (i + 1 < (int) std::size(ALTITUDES) && altitude > ALTITUDES[i]) {
			i++;
		}
		return mix(values[i-1], values[i], glm::clamp((altitude - ALTITUDES[i-1]) / (ALTITUDES[i] - ALTITUDES[i-1]), 0.0f, 1.0f));
	}

	vec3 sun_left(float radius, float up, float haze) {
		const float horizon = -std::sqrt(std::max(1 - GROUND_RADIUS * GROUND_RADIUS / (radius * radius), 0.0f));
		const float risen = smoothstep(-0.005f, 0.005f, up - horizon); // same as sun_risen() in sky.glsl
		return risen > 0 ? left_from_space(radius, up, haze, 10) * risen : vec3(0);
	}

	vec3 sky_left(float radius, float, float) {
		return _between(_sky_left, radius - GROUND_RADIUS);
	}
}

float sky_haze(float visibility) {
	return std::clamp(1200 / std::max(visibility, 1.0f), 0.004f, 1.0f);
}

glm::vec3 sky_sun_dir(float hour, const glm::vec3& at_noon) {
	const float angle = (hour - 12) / 24 * RADIANS_MAX;
	const auto noon = glm::length(at_noon) > 0.0001f ? glm::normalize(at_noon) : glm::vec3{0, -1, 0};
	auto east = glm::vec3{1, 0, 0} - noon * noon.x;
	east = glm::length(east) > 0.0001f ? glm::normalize(east) : glm::vec3{0, 0, 1};
	return glm::normalize(noon * std::cos(angle) - east * std::sin(angle));
}

SkyLight sky_light(float up, float haze, float altitude) {
	using namespace atmosphere;

	static struct {
		float up = NAN, haze = NAN;
		vec3 sun[std::size(ALTITUDES)], blue[std::size(ALTITUDES)];
	} known; // it takes some milliseconds and hardly ever changes

	if (known.up != up || known.haze != haze) {
		known.up = up;
		known.haze = haze;
		for (size_t i = 0; i < std::size(ALTITUDES); i++) {
			_sky_left[i] = scattered_often(GROUND_RADIUS + ALTITUDES[i] + 0.01f, up, haze);
		}
		for (size_t i = 0; i < std::size(ALTITUDES); i++) {
			const float radius = GROUND_RADIUS + ALTITUDES[i] + 0.01f;
			known.sun[i] = sun_left(radius, up, haze);

			constexpr int RINGS = 5, SECTORS = 10;
			known.blue[i] = vec3(0);
			for (int ring = 0; ring < RINGS; ring++) {
				// each direction stands for as much of a level surface
				const float y = std::sqrt((ring + 0.5f) / RINGS), flat_part = std::sqrt(1 - y * y);
				for (int sector = 0; sector < SECTORS; sector++) {
					const float angle = 2 * PI * (sector + 0.5f) / SECTORS;
					const auto dir = vec3(flat_part * std::cos(angle), y, flat_part * std::sin(angle));
					const auto sun = vec3(std::sqrt(std::max(1 - up * up, 0.0f)), up, 0);
					known.blue[i] += scattered_along(vec3(0, radius, 0), dir, sun, haze, 16, false).light * PI / float(RINGS * SECTORS);
				}
			}
		}
	}
	return SkyLight { .sun = _between(known.sun, altitude / 1000), .blue = _between(known.blue, altitude / 1000) };
}

///////////////////////////// tables /////////////////////////////

constexpr auto TABLE_FORMAT = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

static void _table_draw(GpuTexture& table, glm::ivec2 size, const GpuShader& shader, std::initializer_list<GpuTexture> others, const uniforms::SkyTables& about) {
	if (table.handle == nullptr) {
		table = gpu_texture_new({ .format = TABLE_FORMAT, .size = size, .repeats_x = false, .repeats_y = false, .is_target = true });
	}
	gpu_pass_begin({ .color = table.handle, .color_format = TABLE_FORMAT, .clears_color = true });
	gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shader, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
	gpu_uniforms_set(GpuStage::FRAGMENT, 0, about);
	if (others.size() > 0) {
		gpu_textures_use(others);
	}
	gpu_draw_nothing(3);
	gpu_pass_end();
}

bool sky_tables_update(SkyTables& self, float up, float haze, float altitude) {
	// In steps, because nobody sees what some metres change, and everything else is fast. What the table is for only depends on the altitude
	// now, not on the one before, so that pictures of the same place are the same.
	altitude = std::exp2(std::round(std::log2(std::max(altitude, 0.0f) + 2500) * 400) / 400) - 2500;
	const uniforms::SkyTables about { .haze = haze, .sun_up = up, .altitude = std::clamp(altitude / 1000, 0.002f, 90.0f) };
	const bool same_air = self.haze == haze;
	if (!same_air) {
		_table_draw(self.sun, {256, 64}, shaders::SKY_SUN_FRAG, {}, about);
		_table_draw(self.again, {32, 32}, shaders::SKY_AGAIN_FRAG, {self.sun}, about);
	}
	if (!same_air || self.up != up || self.altitude != altitude) {
		_table_draw(self.view, {192, 108}, shaders::SKY_VIEW_FRAG, {self.sun, self.again}, about);
		self.haze = haze;
		self.up = up;
		self.altitude = altitude;
		return true;
	}
	return false;
}

void sky_tables_free(SkyTables& self) {
	for (auto* table : {&self.sun, &self.again, &self.view}) {
		gpu_texture_free(*table);
	}
	self = {};
}
