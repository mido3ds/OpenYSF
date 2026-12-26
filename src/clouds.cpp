#include "clouds.h"

#include <algorithm>

#include <glm/glm.hpp>

#include "shaders.gen.h"

namespace uniforms {
	using glm::vec2, glm::vec3, glm::vec4, glm::mat4;
	#include "shaders/uniforms.h"
}
static_assert(sizeof(uniforms::CloudLook) == shaders::CLOUDS_FRAG.uniform_sizes[1] && sizeof(uniforms::CloudView) == shaders::CLOUDS_SMOOTH_FRAG.uniform_sizes[1]
	&& sizeof(uniforms::CloudShadow) == shaders::CLOUDS_SHADOW_FRAG.uniform_sizes[0]
	&& std::tuple_size_v<decltype(CloudPictures::shadow_of.layers)> == uniforms::CLOUD_LAYERS_MAX, "C++ and GLSL have to read uniforms.h the same way");

static int _pixels_of_one(int detail) {
	return detail == 0 ? 3 : 2;
}

glm::ivec2 cloud_pictures_view_size(glm::ivec2 view_size, int detail) {
	return glm::max((view_size + _pixels_of_one(detail) - 1) / _pixels_of_one(detail), glm::ivec2{1, 1});
}

bool cloud_pictures_update(CloudPictures& self, const mu::Arr<glm::vec4, 4>& layers, int count, glm::vec2 slope, glm::ivec2 picture_size, int detail) {
	if (count == 0) {
		return false; // no shader looks at them
	}
	bool is_new = false;
	if (self.map.handle == nullptr) {
		constexpr int MAP = 1024, BILLOWS = 64, SHADOW = 1024; // same as in the shaders
		is_new = true;
		self.map = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_R16_FLOAT, .size = {MAP, MAP}, .is_target = true });
		gpu_pass_begin({ .color = self.map.handle, .color_format = SDL_GPU_TEXTUREFORMAT_R16_FLOAT, .clears_color = true });
		gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUD_MAP_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
		gpu_draw_nothing(3);
		gpu_pass_end();

		self.billows = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_R8_UNORM, .size = {BILLOWS, BILLOWS}, .layers = BILLOWS, .is_cube = true, .is_target = true });
		for (int i = 0; i < BILLOWS; i++) {
			gpu_pass_begin({ .color = self.billows.handle, .color_format = SDL_GPU_TEXTUREFORMAT_R8_UNORM, .color_layer = i, .clears_color = true });
			gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUD_BILLOWS_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
			gpu_uniforms_set(GpuStage::FRAGMENT, 0, uniforms::LandTexture { .layer = float(i) });
			gpu_draw_nothing(3);
			gpu_pass_end();
		}
		self.shadow = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, .size = {SHADOW, SHADOW}, .is_target = true });
	}

	if (is_new || self.shadow_of.layers != layers || self.shadow_of.slope != slope) {
		is_new = true;
		self.shadow_of = {layers, slope};
		gpu_pass_begin({ .color = self.shadow.handle, .color_format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, .clears_color = true });
		gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUDS_SHADOW_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
		uniforms::CloudShadow look { .slope = slope, .count = float(count) };
		std::copy(layers.begin(), layers.end(), look.layers);
		gpu_uniforms_set(GpuStage::FRAGMENT, 0, look);
		gpu_textures_use({self.map, self.billows});
		gpu_draw_nothing(3);
		gpu_pass_end();
	}

	if (const auto size = cloud_pictures_view_size(picture_size, detail); self.size != size) {
		self.size = size;
		for (auto* texture : {&self.light, &self.distance, &self.rough[0], &self.rough[1]}) {
			gpu_texture_free(*texture);
			*texture = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, .size = size, .repeats_x = false, .repeats_y = false, .is_target = true });
		}
	}
	return is_new;
}

void cloud_pictures_draw(const CloudPictures& self, glm::ivec2 view_size, int detail, const GpuTexture& sky, const GpuTexture& shadows,
		const GpuTexture& white) {
	const auto size = cloud_pictures_view_size(view_size, detail);
	const auto begin = [&](const GpuTexture& light, const GpuTexture& distance, glm::ivec2 size) {
		gpu_pass_begin({ .color = light.handle, .color_format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, .second_color = distance.handle, .clears_color = true });
		gpu_viewport_set({0, 0}, size);
	};
	begin(self.rough[0], self.rough[1], size);
	gpu_pipeline_use({ .vertex = &shaders::RAYS_VERT, .fragment = &shaders::CLOUDS_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
	const float quality = std::clamp(detail, 0, 2) / 2.0f;
	gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::CloudLook {
		.range = 200000, // metres, high up haze hides them only there
		.steps = glm::mix(384.0f, 1280.0f, quality),
		.light_steps = glm::mix(3.0f, 5.0f, quality),
		.step_min = glm::mix(12.0f, 4.0f, quality),
		.step_part = glm::mix(0.01f, 0.003f, quality),
	});
	gpu_textures_use({sky, shadows, white, white, white, white, self.map, self.billows});
	gpu_draw_nothing(3);
	gpu_pass_end();

	begin(self.light, self.distance, glm::min(size + 1, self.size)); // one more, who reads it mixes four pixels
	gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::CLOUDS_SMOOTH_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
	gpu_uniforms_set(GpuStage::FRAGMENT, 1, uniforms::CloudView { .size = size });
	gpu_textures_use({self.rough[0], self.rough[1]});
	gpu_draw_nothing(3);
	gpu_pass_end();
}

void cloud_pictures_free(CloudPictures& self) {
	for (auto* texture : {&self.map, &self.billows, &self.shadow, &self.light, &self.distance, &self.rough[0], &self.rough[1]}) {
		gpu_texture_free(*texture);
	}
	self = {};
}
