#pragma once

#include <glm/glm.hpp>

#include "aircraft.h"
#include "math.h"
#include "airport.h"
#include "carrier.h"
#include "collision_model.h"
#include "damage.h"
#include "dat.h"
#include "field.h"
#include "model.h"
#include "nav.h"
#include "templates.h"

struct Scenery;

// where a ground object drives to, from MAXSPEED, MAXROTAT and MAXACCEL of the .dat file and MPN of the scenery
struct GroundMotion {
	float speed_max, turn_rate_max, accel; // m/s, radians/s, m/s^2
	bool hugs_ground;  // HUGROUND, it's as steep as the hill that it's on. Ships and others stay level
	float height;      // metres of the origin above the ground, as the scenery put it

	mu::Vec<glm::vec3> path; // of the world, empty -> it stays
	bool path_is_loop;
	int path_next;     // index of the point that it goes to, path.size() -> arrived
	float turn_rate;   // radians/s, now, +ve -> to the right
};

constexpr int GROUND_OBJ_NEW = 1 << 20;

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
	// Which one of the scenery it is, below Scenery::num_ground_objs and the same on all computers. If it came by other means it's
	// -1, until the server of a network game gives it a number from GROUND_OBJ_NEW on.
	int scenery_index = -1;

	CollisionModel collision_model;
	CollisionModel deck;      // where aircraft can stand on it, has no vertices if there is no such place
	CollisionModel obstacles; // what of collision_model is above the deck, for the aircraft on it
	float first_heading;      // radians clockwise from north, where it looked to when the scenery was loaded
	Damage damage;
	float burning;    // seconds since it was destroyed
	bool has_shadow;  // no NOSHADOW in .dat
	bool has_clearing; // sys::nature_update() has taken away the trees around it
	mu::Vec<Turret> turrets; // and guns, cannon and launchers
	bool can_be_target = true; // GAMEOBJE of .dat, trees aren't
	bool is_painted;   // it can move by its .dat, also if it doesn't. Else it's a building, or a gun with `turrets`
	bool is_hill;      // it looks like the land around it
	bool is_combatant; // tank or warship. Guns on the ground shoot at no others, but for GROUND_OBJ_TARGETS_ANY
	glm::vec3 aim_at;        // in it, where to shoot at
	struct {
		bool fuel, ammo;     // SPLYFUEL and SPLYAMMO of .dat, for who stands next to it or on its deck
	} supplies;
	float race_gate_radius; // HTRADIUS of those with RACECHKP, 0 for all others. Everybody flies through it.
	float min_damage; // MINIDAMG of .dat, hits that aren't stronger do nothing

	// when the current simulation step began, see Aircraft::step_start
	struct {
		glm::vec3 translation;
		LocalEulerAngles angles;
	} step_start;

	CarrierGear carrier;    // catapult and wires
	GlideSlope glide_slope; // where aircraft can land on it, or next to it
	GroundMotion motion;

	bool should_be_loaded;
	bool should_be_removed;
};

// transformation: translation and rotation only, see transformation_matrix()
GroundObj ground_obj_new(GroundObjTemplate ground_obj_template, const glm::mat4& transformation);

void ground_obj_load(GroundObj& self);

// what it takes to destroy it: collision model and strength. The model and the .dat must be there already.
void ground_obj_load_crash(GroundObj& self);

void ground_obj_unload(GroundObj& self);

// Go along GroundMotion::path for one simulation step.
void ground_obj_advance(GroundObj& self, const Scenery& scenery);

// m/s of the point pos (in the world) of the ground object, because it moves and turns
glm::vec3 ground_obj_velocity_at(const GroundObj& self, const glm::vec3& pos);
