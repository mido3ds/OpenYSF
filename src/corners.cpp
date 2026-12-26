#include "corners.h"

#include <glm/glm.hpp>

#include "shaders.gen.h"

namespace uniforms {
	using glm::vec2, glm::vec3, glm::vec4, glm::mat4;
	#include "shaders/uniforms.h"
}
static_assert(sizeof(uniforms::CornerLook) == shaders::CORNERS_FRAG.uniform_sizes[1], "C++ and GLSL have to read uniforms.h the same way");

constexpr auto FORMAT = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT; // same as of the clouds, although only two channels are used

void corner_pictures_update(CornerPictures& self, glm::ivec2 picture_size) {
	if (self.size == picture_size) {
		return;
	}
	corner_pictures_free(self);
	self.size = picture_size;
	const auto size = corner_pictures_view_size(picture_size) + 1; // who reads it mixes four pixels, and beyond the edge there is nothing
	const auto picture = [&](SDL_GPUTextureFormat format) {
		return gpu_texture_new({ .format = format, .size = size, .filter = GpuFilter::NEAREST, .repeats_x = false, .repeats_y = false, .is_target = true });
	};
	self.depth = picture(SDL_GPU_TEXTUREFORMAT_D32_FLOAT);
	self.rough = picture(FORMAT);
	self.smooth = picture(FORMAT);
}

glm::ivec2 corner_pictures_view_size(glm::ivec2 view_size) {
	return (view_size + 1) / 2;
}

void corner_pictures_draw(const CornerPictures& self, glm::ivec2 view_size, glm::vec2 center, glm::vec2 scale) {
	const auto size = corner_pictures_view_size(view_size);
	const auto step = glm::vec2{2, -2} / glm::vec2(size) * scale;
	const uniforms::CornerLook look { .first = (glm::vec2{-1, 1} - center) * scale + 0.5f * step, .step = step, .size = size };
	const auto draw = [&](const GpuTexture& to, const GpuShader& shader, const GpuTexture& from) {
		gpu_pass_begin({ .color = to.handle, .color_format = FORMAT, .clears_color = true });
		gpu_viewport_set({0, 0}, size);
		gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shader, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
		gpu_uniforms_set(GpuStage::FRAGMENT, 1, look);
		gpu_textures_use({from});
		gpu_draw_nothing(3);
		gpu_pass_end();
	};
	draw(self.rough, shaders::CORNERS_FRAG, self.depth);
	draw(self.smooth, shaders::CORNERS_SMOOTH_FRAG, self.rough);
}

void corner_pictures_free(CornerPictures& self) {
	for (auto* texture : {&self.depth, &self.rough, &self.smooth}) {
		gpu_texture_free(*texture);
	}
	self = {};
}
