#include "glow.h"

#include <glm/glm.hpp>

#include "shaders.gen.h"

namespace uniforms {
	using glm::vec2, glm::vec3, glm::vec4, glm::mat4;
	#include "shaders/uniforms.h"
}
static_assert(sizeof(uniforms::GlowLook) == shaders::GLOW_SOURCE_FRAG.uniform_sizes[1], "C++ and GLSL have to read uniforms.h the same way");

static void _pass(const GpuTexture& to, const GpuShader& shader, const GpuTexture& from, const uniforms::GlowLook& look) {
	gpu_pass_begin({ .color = to.handle, .color_format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, .clears_color = true });
	gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shader, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
	gpu_uniforms_set(GpuStage::FRAGMENT, 1, look);
	gpu_textures_use({from});
	gpu_draw_nothing(3);
	gpu_pass_end();
}

void glow_pictures_draw(GlowPictures& self, const GpuTexture& picture, glm::ivec2 picture_size, float strength) {
	constexpr int SMALLEST = 1 << uniforms::GLOW_LEVELS; // so that each pixel of the smaller versions is four of the one before
	const auto size = ((picture_size + 3) / 4 + SMALLEST - 1) / SMALLEST * SMALLEST;
	if (self.size != size) {
		glow_pictures_free(self);
		self.size = size;
		const GpuTextureInfo info { .format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, .size = size, .repeats_x = false, .repeats_y = false, .is_target = true };
		self.around = gpu_texture_new(info);
		auto with_mipmaps = info;
		with_mipmaps.filter = GpuFilter::MIPMAPS;
		self.source = gpu_texture_new(with_mipmaps);
	}
	const uniforms::GlowLook look { .picture_size = picture_size, .strength = strength };
	_pass(self.source, shaders::GLOW_SOURCE_FRAG, picture, look);
	gpu_mipmaps_make(self.source);
	_pass(self.around, shaders::GLOW_AROUND_FRAG, self.source, look);
}

void glow_over(const GlowPictures& self) {
	gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::GLOW_OVER_FRAG, .blend = GpuBlend::PREMULTIPLIED, .depth = GpuDepth::NONE });
	gpu_textures_use({self.around});
	gpu_draw_nothing(3);
}

void glow_pictures_free(GlowPictures& self) {
	gpu_texture_free(self.source);
	gpu_texture_free(self.around);
	self = {};
}
