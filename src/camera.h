#pragma once

#include <glm/vec3.hpp>
#include <glm/vec2.hpp>
#include <glm/mat4x4.hpp>
#include <glm/gtc/matrix_transform.hpp> // glm::perspective, glm::lookAt
#include <glm/gtx/transform.hpp> // glm::translate, glm::scale of a vector

#include "damage.h"
#include "math.h"

// forward declarations to avoid circular dependencies
struct Aircraft;
struct Events;
struct World;

// Keys are the ones of the YSFLIGHT manual. control.cpp has the names of all of them in the same order.
enum class CameraMode {
	Orbit,         // F7: around the aircraft, turns with it
	Chase,         // F2: behind the tail, turns with the aircraft a moment later, until the user moves it
	Tower,         // F8: towers of the scenery
	EXCAMERA,      // F1: EXCAMERA of the .dat file
	Cockpit,       // F1
	FixedAngle,    // F7 again: around the aircraft, always from the same direction
	FixedPoint,    // Shift+F2: the aircraft flies by
	VariablePoint, // Shift+F2 again: the same, but the camera goes to another point ahead whenever the aircraft has passed
	Computer,      // F3: from another aircraft to the player
	Weapon,        // F4: behind what the player fired last, or behind the player until there is something
	ILS,           // F8 after the towers, F6 in old ctlassign.cfg
	BombingAim,    // F1 after EXCAMERA, as long as there are bombs: down to where one would fall
	Observer,      // F10: stands where the last view was, and flies by stick and trigger
	COUNT
};

struct PerspectiveProjection {
	float near         = 0.01f;
	float fovy         = 45.0f / DEGREES_MAX * RADIANS_MAX;
	float aspect       = (float) 1028 / 680;
	glm::vec2 center   = {0, 0}; // where the camera looks to in the picture, 1 is the right and the upper edge
	float magnification = 1;     // of what is there, as a telephoto lens does
};

// To clip space, where z is always `near`: depth is near / distance, see shaders/world.glsl. There is no far plane.
inline glm::mat4 projection_calc_mat(const PerspectiveProjection& self) {
	const float scale = 1 / std::tan(self.fovy / 2);
	glm::mat4 lens {0};
	lens[0][0] = scale / self.aspect;
	lens[1][1] = scale;
	lens[2][3] = -1; // the camera looks along -z
	lens[3][2] = self.near;
	return glm::translate(glm::vec3{self.center, 0}) * glm::scale(glm::vec3{self.magnification, self.magnification, 1})
		* lens;
}

constexpr float CAMERA_ABOVE_TAIL = 15.0f / DEGREES_MAX * RADIANS_MAX; // where views from outside begin

struct Camera {
	Aircraft* aircraft;            // the player
	int view_target = -1;          // F9: the aircraft that Orbit, FixedAngle, Tower, ILS and Computer are about. Index in
	                               // World::aircrafts, or -1 for the player
	CameraMode mode = CameraMode::Orbit;
	int camera_index = -1;         // of EXCAMERA, Tower and ILS
	float zoom_multiplier = 5;     // Orbit, Chase and FixedAngle: distance to the aircraft, in heights of it
	int zoom_steps[(int) CameraMode::COUNT]; // of each mode, the others can't move so they zoom by the lens
	mu::Vec<glm::vec3> tower_viewpoints;

	float movement_speed    = 1000.0f;
	float mouse_sensitivity = 1.4;

	glm::vec3 position = glm::vec3{0.0f, 0.0f, 3.0f};
	glm::vec3 front    = glm::vec3{0.0f, 0.0f, -1.0f};
	glm::vec3 world_up = glm::vec3{0.0f, -1.0f, 0.0f};
	glm::vec3 right    = glm::vec3{1.0f, 0.0f, 0.0f};
	glm::vec3 up       = world_up;
	glm::vec3 target_pos;
	glm::vec3 velocity; // m/s, of what the camera is on or follows, 0 if it stands still. For sounds

	float yaw   = CAMERA_ABOVE_TAIL;
	float pitch = 0.0f / DEGREES_MAX * RADIANS_MAX;
	float fixed_heading; // FixedAngle: radians clockwise from north, of the aircraft when it began

	glm::ivec2 last_mouse_pos;

	bool enable_rotating_around;

	bool sees_crash;               // the player has crashed, and this camera went outside for that
	CameraMode mode_before_crash;
	int index_before_crash;        // camera_index

	ObjectId weapon; // Weapon: the projectile that it follows, or followed until it hit something. 0 if there was none yet
	float weapon_explosion; // m, how far away from it the explosion of that is in the picture and not around the camera

	CameraMode _placed_mode = CameraMode::Orbit; // of the last frame
	glm::vec3 _fixed_point;  // FixedPoint and VariablePoint: where it stands
	float _observer_speed;   // m/s
	glm::quat _tail_orientation; // Chase: of the aircraft, a moment ago
};

// the one that the picture is about, null if there is no player
const Aircraft* camera_viewed_aircraft(const World& world, const Camera& self);

// the eye if it's in the cockpit of the player, in the coordinates of the aircraft, else null
const glm::vec3* camera_eye_in_cockpit(const Camera& self);

// may it have a HUD: from the cockpit, or from the outside at the player. See hud_shown()
bool camera_shows_hud(const Camera& self);

// how much bigger things are than without zoom
float camera_magnification(const Camera& self);

// where ILS views are, 0 to ils_count()-1
int camera_ils_count(const World& world);

// for World::aircrafts.erase(), before the aircraft is gone
void camera_aircraft_removed(World& world, int index);

inline glm::mat4 camera_calc_view(const Camera& self) {
	return glm::lookAt(self.position, self.target_pos, self.up);
}

// precalculated matrices
struct CachedMatrices {
	glm::mat4 view;
	glm::mat4 view_inverse;

	glm::mat4 projection;
	glm::mat4 projection_inverse;

	glm::mat4 projection_view;
	glm::mat4 projection_rotation; // projection_view without the position of the camera
};
