#pragma once

#include <glm/glm.hpp>

#include "math.h"
#include "dat.h"
#include "model.h"
#include "templates.h"

struct GroundObj {
	GroundObjTemplate ground_obj_template;
	Model model;
	DATMap dat;

	AABB initial_aabb;
	AABB current_aabb;
	bool render_aabb;

	glm::vec3 translation;
	LocalEulerAngles angles;
	bool visible = true;
	float speed;

	bool should_be_loaded;
	bool should_be_removed;
};

GroundObj ground_obj_new(GroundObjTemplate ground_obj_template, glm::vec3 pos, glm::vec3 attitude);

void ground_obj_load(GroundObj& self);

void ground_obj_unload(GroundObj& self);
