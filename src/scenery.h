#pragma once

#include "field.h"
#include "stp.h"
#include "templates.h"

struct Scenery {
	SceneryTemplate scenery_template;
	Field root_fld;
	mu::Vec<StartInfo> start_infos;

	bool should_be_loaded;
};

Scenery scenery_new(const SceneryTemplate& scenery_template);

void scenery_load(Scenery& self);

void scenery_unload(Scenery& self);

// what is under a point of the world
struct GroundSurface {
	float y;          // world height, +y is down, so hills are negative
	glm::vec3 normal; // unit length, points away from the ground
	AreaKind area;    // water or land
};

// Ground at world x,z. The only place that knows the shape of the ground:
// wheels, collisions, cameras and AI must ask it instead of assuming y=0.
GroundSurface scenery_surface_at(const Scenery& self, float x, float z);
