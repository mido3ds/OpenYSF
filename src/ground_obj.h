#pragma once

#include <glm/glm.hpp>

#include "math.h"
#include "dat.h"
#include "field.h"
#include "model.h"
#include "templates.h"

struct GroundObj {
	GroundObjTemplate ground_obj_template;
	Model model;
	Model coarse_model; // drawn from far away, optional
	DATMap dat;

	AABB initial_aabb;
	AABB current_aabb;
	bool render_aabb;

	glm::vec3 translation;
	glm::vec3 previous_translation; // before the last simulation step
	LocalEulerAngles angles;
	bool visible = true;
	float speed;
	float wheel_distance; // metres that the wheels rolled so far

	GroundObjSpawn spawn; // team, tag and path that the scenery gives it, all empty if it came by other means

	bool should_be_loaded;
	bool should_be_removed;
};

// transformation: translation and rotation only, see transformation_matrix()
GroundObj ground_obj_new(GroundObjTemplate ground_obj_template, const glm::mat4& transformation);

void ground_obj_load(GroundObj& self);

void ground_obj_unload(GroundObj& self);
