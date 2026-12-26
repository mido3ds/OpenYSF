#pragma once

#include <glm/vec2.hpp>

#include "gpu.h"

// The light that the eye sees around what shines: sun, fire, flames of afterburners, lamps, and windows by night.
//
// The alpha channel of the picture says what that is: 1 minus how much of the pixel shines. So whatever is drawn doesn't glow, unless its shader
// or GpuBlend::GLOW says so, and what is drawn above something that glows hides its glow too.
struct GlowPictures {
	GpuTexture source; // 1 pixel for 4x4 of the picture: light of what shines, and smaller versions of that
	GpuTexture around; // same size, what is added to the picture
	glm::ivec2 size;   // of both
};

// Makes both from a picture, outside of a pass. strength: of all of it
void glow_pictures_draw(GlowPictures& self, const GpuTexture& picture, glm::ivec2 picture_size, float strength);

// adds it to the picture that the pass draws to
void glow_over(const GlowPictures& self);

void glow_pictures_free(GlowPictures& self);
