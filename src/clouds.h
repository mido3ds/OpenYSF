#pragma once

// Pictures of clouds, all made by shaders. Where clouds are is in shaders/clouds.h, and cloud_density_at() of world.h tells it to the simulation.

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include "gpu.h"

struct CloudPictures {
	GpuTexture map, billows;    // of the whole sky, they never change
	GpuTexture shadow;          // on the ground, made again when the sun or a layer moves
	GpuTexture light, distance; // what the camera sees, a pixel for some of the picture
	GpuTexture rough[2];        // the same before it's smooth
	glm::ivec2 size;            // of these four
	struct {
		mu::Arr<glm::vec4, 4> layers;
		glm::vec2 slope;
	} shadow_of;
};

// Makes what is missing or not up to date, outside of a pass. layers, slope: see Frame::clouds. True if something is new that stays, see
// gpu_frame_split()
bool cloud_pictures_update(CloudPictures& self, const mu::Arr<glm::vec4, 4>& layers, int count, glm::vec2 slope, glm::ivec2 picture_size, int detail);

// Pixels of CloudPictures::light for a view of that size
glm::ivec2 cloud_pictures_view_size(glm::ivec2 view_size, int detail);

// Draws clouds as the camera of the Frame uniforms sees them. sky, shadows, white: what world.glsl needs
void cloud_pictures_draw(const CloudPictures& self, glm::ivec2 view_size, int detail, float range, const GpuTexture& sky, const GpuTexture& shadows,
	const GpuTexture& white);

void cloud_pictures_free(CloudPictures& self);
