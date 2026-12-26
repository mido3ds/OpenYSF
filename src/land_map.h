#pragma once

#include <functional>

#include <glm/common.hpp>
#include <glm/gtc/type_precision.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <mu/utils.h>

#include "gpu.h"

enum class AreaKind;
struct Field;
struct StartInfo;

// X,Z in the world, may be a line or a point
struct LandTriangle {
	glm::vec2 a, b, c;

	glm::vec2 min() const { return glm::min(glm::min(a, b), c); }
	glm::vec2 max() const { return glm::max(glm::max(a, b), c); }
};

// do they cover more than some centimetres of each other?
bool land_triangles_overlap(const LandTriangle& one, const LandTriangle& other);

// 0 inside
float land_triangle_distance(const LandTriangle& self, glm::vec2 at);

// The sea and the flat land of a scenery, seen from above. The files have them as polygons with long straight edges. Here coasts are bent,
// for the simulation and for the picture: what one sees at a place is what the file has some metres beside it.
struct LandMap {
	// A grid over all that is built and the land around it. What is outside of it is like the cell at its edge.
	struct Cell {
		uint8_t bend;    // how far coasts may go from where they are in the file, 0 to 255: not at all near all that somebody has built
		uint8_t allowed; // if something may grow there, 0 to 255. See growth_at() of nature.h
		uint8_t farms;   // 255 around villages, there are only fields
		uint8_t _unused;
	};
	glm::vec2 corner; // X,Z
	float spacing;    // metres
	glm::ivec2 size;
	mu::Vec<Cell> cells;
	GpuTexture cells_texture;

	// what the pictures at sea level have, the last one is on top
	struct Shape {
		LandTriangle triangle;
		bool is_land;   // or water, also a strip whose color changes from one to the other
		glm::vec3 land; // how much of it is land at a, b and c, what is less than half between them is water
		glm::u8vec4 color; // of the file, see LandLook
	};
	mu::Vec<Shape> shapes;
	mu::Vec<LandTriangle> paved; // of all other pictures: runways, roads, and grass between them
	mu::Vec<glm::u8vec4> paved_colors; // of each of them, a is 255 for what somebody has built

	// Which of them may have a place in the files: those of its cell in a coarse grid over all of them, by their index and in their order.
	// What is outside of the grid is like the cell at its edge.
	struct Near {
		mu::Vec<uint32_t> shapes, paved;
	};
	mu::Vec<Near> near;
	int near_size; // cells along each side
	glm::vec2 near_corner, near_spacing;

	// Triangles in the world, the last one is on top: land of the pictures at sea level, and what of the terrains is above the sea.
	struct Vertex {
		glm::vec2 position;
		glm::vec4 color; // of land, or all 0 for water
		float shallow;   // water: 0 for the deep sea to 1
	};
	GpuBuf triangles;
	struct Run {
		size_t first, count; // vertices
		glm::vec2 min, max;
	};
	mu::Vec<Run> runs; // of a few triangles each, all of them in their order
	Vertex around; // endless, without a position

	int version; // of the map, another one after each land_map_make()
};

// After all fields were placed. It tells primitives if they are in the map, see Primitive2D::is_in_map
// area_at: what the scenery says about a place in the files, for the simulation
void land_map_make(LandMap& self, const mu::Vec<Field*>& fields, const mu::Vec<StartInfo>& starts, const std::function<AreaKind(glm::vec2)>& area_at);

void land_map_free(LandMap& self);

// where in the files is what somebody sees at this place
glm::vec2 land_map_in_file(const LandMap& self, glm::vec2 at);

// if one sees water at a place in the files. Not all of them say it by an area
bool land_map_shows_water(const LandMap& self, glm::vec2 in_file);

// The color that the pictures of the file have there, and if it's asphalt, concrete or paint and nothing that grows
struct LandLook {
	glm::vec3 color;
	bool is_built;
	bool is_known; // false: the file has no color of land there
};
LandLook land_map_look(const LandMap& self, glm::vec2 in_file);

// LandMap::Cell::allowed at a place in the files, 0 to 1
float land_map_allowed(const LandMap& self, glm::vec2 in_file);

// same, LandMap::Cell::farms
float land_map_farms(const LandMap& self, glm::vec2 in_file);

// Leaves only fields within the radius, for a village. Before the texture is made
void land_map_farm(LandMap& self, glm::vec2 center, float radius);

// Which of the triangles may be in a square, in their order. Runs that follow each other are one.
mu::Vec<LandMap::Run> land_map_runs(const LandMap& self, glm::vec2 center, float size);

// After land_map_make() and before anything is drawn
void land_map_cells_to_gpu(LandMap& self);

// The map as pictures around the camera. Each level is a square, four times as wide as the one before with as many pixels.
struct LandPictures {
	// each level has a layer, and the last one is for the next picture of any of them
	GpuTexture colors; // color of the land, also where water is near it, and how shallow the water is
	GpuTexture shore;  // how much of it is land, distance to the coast, and how open the sea is. See land_map.frag

	// what a level is made of, bigger than it because coasts are bent
	GpuTexture file_samples, file, shallow;

	int pixels; // along each side of a level
	struct Level {
		glm::vec2 center; // X,Z
		float size;       // metres
		int version;      // LandMap::version, 0 if it isn't made yet
		int layer;
	} levels[5];

	// A level that the camera has left only a little is drawn again bit by bit, else that frame would take much longer than the others.
	// Until then nobody sees it, and the level stays as it is.
	Level next;
	int next_level;
	int next_step; // what to do for it in the next frame, 0 if there is none
};

// Draws what is missing around the camera, inside a frame and outside of a pass. True if there was something.
// Once in each frame, before anything reads the levels. at_once: also what could wait for the next frames
bool land_pictures_update(LandPictures& self, const LandMap& map, glm::vec2 camera, int detail, bool at_once = false);

void land_pictures_free(LandPictures& self);
