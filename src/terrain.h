#pragma once

#include <functional>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <mu/utils.h>

#include "gpu.h"

struct World;
struct TerrMesh;
struct Field;

// The finer shape of the mountains of a TerrMesh, see shaders/terrain.h. The heights of the file stay where they are. Cells that are
// flat, small or have a hole aren't refined, and neither are those that something of the scenery stands on. Where a mountain stands in the
// sea its foot is some metres below it, so that the coast isn't the edge of a cell. What of a refined cell is below 0 isn't there.
struct TerrainShape {
	int quads;                      // along each side of a refined cell, 0 if there is none
	float wave;                     // see TerrainCell
	mu::Vec<glm::vec4> nodes;       // [z*(blocks+1)+x], see TerrainCell
	mu::Vec<glm::vec4> edges;       // same, of the edge along x from there, of the one along z, and of the cell. See TerrainCell
	mu::Vec<uint8_t> is_refined;    // [z*blocks+x]
	mu::Vec<glm::vec2> cell_heights; // lowest and highest place of each cell, metres up
	mu::Vec<glm::vec2> block_heights; // same, of all refined cells of each square of BLOCK cells
	static constexpr size_t BLOCK = 16;

	// made when it's drawn for the first time, see terrain_textures_make()
	GpuTexture heights, normals, colors;
};

// Smaller cells are something that somebody has built.
constexpr float TERRAIN_CELL_MIN = 150; // metres

// keep: places in the coordinates of the mesh whose cells stay as they are in the file
// is_sea: if there is only water at a place, in the same coordinates. Empty if the terrain isn't at sea level, then it has no foot in the sea.
void terrain_shape_make(TerrMesh& self, const mu::Vec<glm::vec2>& keep, const std::function<bool(glm::vec2)>& is_sea = {});

bool terrain_is_refined(const TerrMesh& self, size_t x, size_t z);

// Height (up) and normal (+y is down) of a refined cell. in_cell: 0 to 1
void terrain_surface_at(const TerrMesh& self, size_t x, size_t z, glm::vec2 in_cell, float& height, glm::vec3& normal);

// only the height
float terrain_height_at(const TerrMesh& self, size_t x, size_t z, glm::vec2 in_cell);

// see coast_bend() of shaders/terrain.h
glm::vec2 terrain_coast_bend(glm::vec2 at);

// if a color of a file means water, 0 to 1
float terrain_is_water(const glm::vec3& color);

// if anything green grows on land with this color of a file
bool terrain_is_fertile(const glm::vec3& color);

// fertile, and not black, which most things that somebody has built have somewhere
bool terrain_is_green(const glm::vec3& color);

// average color of the faces around each node of the file
mu::Vec<glm::vec4> terrain_node_colors(const TerrMesh& self);

// draws them, inside a frame and outside of a pass
void terrain_textures_make(TerrMesh& self);
void terrain_textures_free(TerrMesh& self);

// adds the refined cells to the canvas. around_camera: see canvas_around_camera()
void terrain_prepare_render(World& world, const Field& field, TerrMesh& self, const glm::mat4& around_camera);
