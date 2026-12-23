#pragma once

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <mu/utils.h>

#include "gpu.h"

struct Field;
struct StartInfo;

// The sea and the flat land of a scenery, seen from above. The files have them as polygons with long straight edges. Here coasts are bent,
// for the simulation and for the picture: what one sees at a place is what the file has some metres beside it.
struct LandMap {
	// How far coasts may go from where they are in the file, from 0 to 255: not at all near all that somebody has built. A grid over the world
	glm::vec2 corner; // X,Z
	float spacing;    // metres
	glm::ivec2 size;  // 0 if nothing is built
	mu::Vec<uint8_t> bend;
	GpuTexture bend_texture;

	// Triangles in the world, the last one is on top: land of the pictures at sea level, and what of the terrains is above the sea.
	struct Vertex {
		glm::vec2 position;
		glm::vec4 color; // of land, or all 0 for water
		float shallow;   // water: 0 for the deep sea to 1
	};
	GpuBuf triangles;
	Vertex around; // endless, without a position

	int version; // of the map, another one after each land_map_make()
};

// After all fields were placed. It tells primitives if they are in the map, see Primitive2D::is_in_map
void land_map_make(LandMap& self, const mu::Vec<Field*>& fields, const mu::Vec<StartInfo>& starts);

void land_map_free(LandMap& self);

// where in the files is what somebody sees at this place
glm::vec2 land_map_in_file(const LandMap& self, glm::vec2 at);

// The map as pictures around the camera. Each level is a square, four times as wide as the one before with as many pixels.
struct LandPictures {
	// layers are levels
	GpuTexture colors; // color of the land, also where water is near it, and how shallow the water is
	GpuTexture shore;  // how much of it is land, distance to the coast, and how open the sea is. See land_map.frag

	// what a level is made of, bigger than it because coasts are bent
	GpuTexture file_samples, file, shallow;

	int pixels; // along each side of a level
	struct Level {
		glm::vec2 center; // X,Z
		float size;       // metres
		int version;      // LandMap::version, 0 if it isn't made yet
	} levels[5];
};

// Draws what is missing around the camera, inside a frame and outside of a pass. True if there was something
bool land_pictures_update(LandPictures& self, const LandMap& map, glm::vec2 camera, int detail);

void land_pictures_free(LandPictures& self);
