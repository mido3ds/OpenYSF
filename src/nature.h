#pragma once

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <mu/utils.h>

#include "collision_model.h"
#include "gpu.h"

struct Canvas;
struct World;
struct Scenery;

// Trees and villages, which no file has. They depend only on the scenery and on what stands or parks there, so they are the same on all
// computers and with all settings, and aircraft crash into them. See shaders/nature.h
struct Nature {
	// As the GPU gets it, around the corner of its chunk.
	struct Tree {
		glm::vec3 position; // of its foot
		float shape;        // see tree_size(), and a part of 1 that makes it different from others
	};

	struct House {
		glm::vec3 position; // of the middle of its ground, around the center of the village
		float shape;        // see house_size(), and a part of 1 that makes it different from others
		float heading;      // radians, its front looks there
	};

	// A square of the ground
	struct Chunk {
		mu::Vec<Tree> trees; // those with a round crown first
		size_t count_round;
		float lowest, highest; // y of the feet, +y is down. highest is also the smallest number
		GpuBuf gpu_buf;
		uint32_t used; // Nature::time when somebody needed it
	};
	mu::Map<uint64_t, Chunk> chunks; // those that somebody has asked for, see nature_chunk_key()
	uint32_t time;

	struct Village {
		glm::vec2 center; // X,Z
		float radius;     // of all houses
		mu::Vec<House> houses;
		mu::Vec<Tree> trees;      // around the center, too
		mu::Vec<glm::vec4> roads; // triangles, x and z around the center and then the place in the picture
		int count_streets;        // vertices, those of paths come after them
		GpuBuf houses_buf, roads_buf;
	};
	mu::Vec<Village> villages;

	// where trees and houses had to go, because something else came
	struct Clearing {
		glm::vec2 a, b; // X,Z, the ends of a line
		float radius;
	};
	mu::Vec<Clearing> clearings;

	mu::Vec<CollisionModel> tree_models, house_models; // of each shape
};

constexpr float NATURE_CHUNK = 256; // metres

// after land_map_make(), of which it changes what may grow
void nature_make(Scenery& scenery);

void nature_free(Nature& self);

inline uint64_t nature_chunk_key(glm::ivec2 chunk) {
	return uint64_t(uint32_t(chunk.x)) << 32 | uint32_t(chunk.y);
}

// The trees of a square, chunk: its corner / NATURE_CHUNK. It's forgotten when nobody has asked for it for a long time.
const Nature::Chunk& nature_chunk(Scenery& scenery, glm::ivec2 chunk);

// Takes away all that is nearer than the radius to the line from a to b (X,Z), until the scenery is loaded again. The network tells all
// others. False if that has been done before.
bool nature_clear(Nature& self, glm::vec2 a, glm::vec2 b, float radius);

enum class NatureKind { NONE, TREE, HOUSE };

// The first tree or house that the model touches on its way during a step.
// from, to: from its own coordinates to the world, without scale. point: where, in the world
NatureKind nature_touched(Scenery& scenery, const CollisionModel& model, const glm::mat4& from, const glm::mat4& to, glm::vec3& point);

// what the canvas needs to draw all of them
void nature_shapes_make(Canvas& canvas);

namespace sys {
	// makes room for whoever came with this step
	void nature_update(World& world);

	void nature_prepare_render(World& world);
}
