#pragma once

#include <glm/glm.hpp>

#include "aircraft.h"
#include "math.h"
#include "collision_model.h"
#include "damage.h"
#include "dat.h"
#include "field.h"
#include "model.h"
#include "nav.h"
#include "templates.h"

struct GroundObj {
	ObjectId id;
	GroundObjTemplate ground_obj_template;
	Model model;
	Model coarse_model; // drawn from far away, optional
	DATMap dat;

	AABB initial_aabb;
	AABB current_aabb;
	bool render_aabb;

	glm::vec3 translation;
	LocalEulerAngles angles;
	bool visible = true;
	float speed;
	float wheel_distance; // metres that the wheels rolled so far

	NavAid nav_aid;
	GroundObjSpawn spawn; // team, tag and path that the scenery gives it, all empty if it came by other means

	CollisionModel collision_model;
	CollisionModel deck;      // where aircraft can stand on it, has no vertices if there is no such place
	CollisionModel obstacles; // what of collision_model is above the deck, for the aircraft on it
	Damage damage;
	float burning;    // seconds since it was destroyed
	bool has_shadow;  // no NOSHADOW in .dat
	mu::Vec<Turret> turrets; // and guns, cannon and launchers
	bool can_be_target = true; // GAMEOBJE of .dat, trees aren't
	glm::vec3 aim_at;        // in it, where to shoot at
	float min_damage; // MINIDAMG of .dat, hits that aren't stronger do nothing

	// when the current simulation step began, see Aircraft::step_start
	struct {
		glm::vec3 translation;
		LocalEulerAngles angles;
	} step_start;

	bool should_be_loaded;
	bool should_be_removed;
};

// transformation: translation and rotation only, see transformation_matrix()
GroundObj ground_obj_new(GroundObjTemplate ground_obj_template, const glm::mat4& transformation);

void ground_obj_load(GroundObj& self);

// what it takes to destroy it: collision model and strength. The model and the .dat must be there already.
void ground_obj_load_crash(GroundObj& self);

void ground_obj_unload(GroundObj& self);
