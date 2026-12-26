#pragma once

#include <glm/vec2.hpp>

#include "gpu.h"

// How much of the light of the sky doesn't reach a corner: below wings, under who stands on the ground, between buildings, at the foot of a wall.
// It follows from the depth of what is in the picture, so what one can't see hides nothing.
struct CornerPictures {
	GpuTexture depth;  // a pixel for 2x2 of the picture, one more to the right and below
	GpuTexture rough;  // how much of the sky is open there, and 1 / distance
	GpuTexture smooth; // same without the noise, what world.glsl reads
	glm::ivec2 size;   // of the picture that they are for
};

// makes what is missing, outside of a pass
void corner_pictures_update(CornerPictures& self, glm::ivec2 picture_size);

// Pixels of them for a view of that size
glm::ivec2 corner_pictures_view_size(glm::ivec2 view_size);

// after CornerPictures::depth has all of the view that isn't flat ground, by the Frame uniforms. scale: Frame::view_scale, center: Frame::view_center
void corner_pictures_draw(const CornerPictures& self, glm::ivec2 view_size, glm::vec2 center, glm::vec2 scale);

void corner_pictures_free(CornerPictures& self);
