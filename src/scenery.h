#pragma once

#include "field.h"
#include "land_map.h"
#include "nature.h"
#include "stp.h"
#include "templates.h"

// What scenery_surface_at() reads: everything solid of all the fields, placed in the world.
struct SceneryGround {
	// what is around it on the map, (X,Z), because most of them are far away from most places
	struct Bounds {
		glm::vec2 min, max;
	};

	struct Terrain {
		const TerrMesh* mesh;
		glm::mat4 transformation, inverse;
		Bounds bounds;
	};
	mu::Vec<Terrain> terrains;

	// runways, taxiways and airports
	struct Region {
		FieldID id;
		glm::vec2 min, max; // (X,Z) in the coordinates of the region
		glm::mat4 inverse;
		Bounds bounds;
	};
	mu::Vec<Region> regions;

	// closed paths with an area: coasts and lakes
	struct Area {
		AreaKind kind;
		mu::Vec<glm::vec2> polygon; // (X,Z)
		glm::vec2 min, max;
	};
	mu::Vec<Area> areas;

	float top; // world height of the highest place, everything above it is in the air
};

struct Scenery {
	SceneryTemplate scenery_template;
	Field root_fld;
	mu::Vec<StartInfo> start_infos;
	SceneryGround ground;
	LandMap land_map;
	Nature nature;

	int num_ground_objs;       // of its files, those of a mission aren't counted
	uint32_t ground_objs_hash; // of their names, so computers can compare them

	bool should_be_loaded;
	int loads; // how often scenery_load() replaced everything
};

Scenery scenery_new(const SceneryTemplate& scenery_template);

void scenery_load(Scenery& self);

void scenery_unload(Scenery& self);

// what is under a point of the world
struct GroundSurface {
	float y;          // world height, +y is down, so hills are negative
	glm::vec3 normal; // unit length, points away from the ground
	AreaKind area;    // water or land, NOAREA if the scenery does not say and no water is to be seen, which is dry too
	FieldID region;   // RUNWAY, TAXIWAY, AIRPORT_AREA or NONE
	int deck = -1;    // index in World::ground_objs if it is the deck of one, see world_surface_at()
};

// Ground at world x,z. The only place that knows the shape of the ground:
// wheels, collisions, cameras and AI must ask it instead of assuming y=0.
// Costs up to 30 microseconds in a debug build, and never fails: y is 0 where there is no terrain.
// is_refined: false for mountains as in the file, without their finer shape. That is much quicker, but only good for a map
GroundSurface scenery_surface_at(const Scenery& self, float x, float z, bool is_refined = true);

// What one sees of the ground there. Only for the picture, like the color of dust
LandLook scenery_look_at(const Scenery& self, float x, float z);

// Is a mountain between them? For whatever has to see its target. Neither trees nor houses hide anything.
bool scenery_hides(const Scenery& self, const glm::vec3& from, const glm::vec3& to);

// How much lower (+y) the ground is there than in the files, or 0 if pos doesn't stand on the ground of the files. For missions, who
// know nothing of the finer mountains.
float scenery_raised_at(const Scenery& self, const glm::vec3& pos);
