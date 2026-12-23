#pragma once

#include <glm/glm.hpp>
#include <mu/utils.h>

#include "damage.h"
#include "dat.h"
#include "weapons.h"

struct GroundObj;
struct HudPen;
struct World;

// The ground object that the user controls in place of an aircraft, Camera::aircraft is null then.
// By the manual: throttle for the speed to the front, reverser to go back, brake, and the stick turns it, or aims as long as a
// weapon is selected.
struct Vehicle {
	ObjectId id; // GroundObj::id, 0 if there is none

	// what the driver wants
	float throttle;       // 0..1 of MAXSPEED, or of MAXSPDRV with reverse
	bool brake, reverse;
	float steering;       // -1..1, +ve -> to the right
	WeaponKind selected = WeaponKind::NONE;
	glm::vec2 aim;        // where the cross is, as Turret::command

	// from the .dat file
	bool drives;                 // USERCTRL DRIVE
	mu::Vec<WeaponKind> weapons; // USERCTRL GUN and SAM, of the turrets that it has
	float reverse_speed_max;     // m/s
	float accel, reverse_accel, brake_accel; // m/s^2
	glm::vec3 drift_speeds;      // m/s: turns above the first one, less and less from the second to the third
	glm::vec3 seat, gunner;      // eyes, in the ground object
};

// USERCTRL of the .dat, false for all that nobody can control
bool vehicle_is_controllable(const GroundObj& ground_obj);

// GUN or SAM in USERCTRL: a player can defend a base with it
bool vehicle_can_shoot(const DATMap& dat);
bool vehicle_can_drive(const DATMap& dat); // else the user only sits in it

// Take the controls of it, false if that's not possible. The aircraft that the user had stays in the world.
bool vehicle_enter(World& world, int ground_obj);

// Add a ground object on dry and level land near a point, where nothing else stands, and take the controls of it. False if there
// is no such place, or if nobody can drive it.
bool vehicle_place(World& world, const mu::Str& name, const glm::vec3& near);
void vehicle_leave(World& world);

// index in World::ground_objs, -1 if the user has none
int vehicle_index(const World& world);

// Drive it for one simulation step, in place of ground_obj_advance().
void vehicle_advance(World& world, GroundObj& self);

// unit, to where the selected weapon points, or to the front
glm::vec3 vehicle_aim(const World& world);

// Where the camera is and looks to. inside: from the eyes of who sits in it. False if there is no vehicle.
bool vehicle_view(const World& world, bool inside, glm::vec3& eye, glm::vec3& target);

void vehicle_hud_draw(const HudPen& pen, const World& world);
