#pragma once

#include <cstdint>

#include <glm/vec3.hpp>

#include <mu/utils.h>

#include "math.h"
#include "audio.h"
#include "collision_model.h"
#include "damage.h"
#include "dat.h"
#include "model.h"
#include "stp.h"
#include "templates.h"

constexpr double ANTI_COLL_LIGHT_PERIOD = 1;

// a part that takes time to follow its command, both are 0..1
struct ControlDevice {
	float command; // where the pilot wants it
	float actual;  // where it is now, what physics, animation and HUD read
};

// All that a pilot (keyboard, AI, replay, test) can do to an aircraft.
// Pilots write everything but `actual`, only aircraft_controls_advance() writes that.
struct AircraftControls {
	float throttle; // 0..1, the engine follows it by engine.speed_percent
	bool afterburner;
	float elevator; // [-1,1], +ve -> stick to the front, nose down
	float aileron;  // [-1,1], +ve -> right aileron is right-side, left one is the opposite direction
	float rudder;   // [-1,1], +ve -> rudder is right-side
	float trim;     // [-1,1], added to elevator, +ve -> nose down
	bool wheel_brake = true;

	ControlDevice gear {1, 1};   // 1 -> down
	ControlDevice flap;          // 1 -> fully extended
	ControlDevice spoiler;       // 1 -> fully open, a.k.a. air brake
	ControlDevice variable_wing; // same scale as CTLINVGW in .dat
	ControlDevice nozzle;        // 0 -> cruise, 1 -> vertical take off
	ControlDevice reverser;      // 1 -> reverse thrust
	ControlDevice bomb_bay;      // 1 -> open
};

// move every device towards its command for dt seconds
void aircraft_controls_advance(AircraftControls& self, float dt);

struct Aircraft {
	AircraftTemplate aircraft_template;
	Model model;
	Model cockpit_model;
	DATMap dat;
	AudioBuffer* engine_sound;
	uint64_t audio_playback_id = 0;

	AABB initial_aabb;
	AABB current_aabb;
	bool render_aabb;

	glm::vec3 translation;
	glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 angular_velocity{0.0f}; // radians/s around right, down and front, +ve -> nose up, nose right, right wing down
	float wheelbase = 5.0f;                       // nose→main gear Z-distance, computed from DAT
	bool visible = true;

	glm::vec3 acceleration, velocity;
	float max_velocity;

	float wing_area; // m^2
	float friction_coeff = 0.032f;
	bool auto_variable_wing;         // wings go from extended to swept between these speeds (m/s)
	glm::vec2 variable_wing_speeds;

	AircraftControls controls;

	// See aircraft_calc_lift_coeff() and aircraft_calc_drag_coeff(). by_*: how much of the whole such a part adds.
	struct {
		float zero;                       // at no angle of attack
		float slope;                      // for each degree
		float aoa_crit_neg, aoa_crit_pos; // degrees, the wing stalls outside
		float by_flap, by_variable_wing;
	} cl_consts;
	struct {
		float zero;    // at no angle of attack
		float induced; // for each squared degree
		float by_flap, by_gear, by_spoiler, by_variable_wing;
	} cd_consts;

	// how the stick turns the aircraft, see _turn()
	struct {
		float speed_min, speed_full; // m/s, controls do nothing below the first, everything above the second
		float pitch_input_max;       // degrees of angle of attack
		float yaw_input_max;         // degrees of sideslip
		float roll_input_max;        // degrees/s
		float pitch_spring, pitch_damper;
		float yaw_spring, yaw_damper;
		float roll_damper;
		glm::vec3 hover_omega;       // radians/s like angular_velocity, what thrust does where the air is too slow
	} maneuver;

	struct {
		float speed_percent; // 0 -> 1
		bool cutoff = false;
		float propeller_angle; // radians

		// at the sea, either propeller_power or the two others
		float thrust_mili;          // newtons
		float thrust_abrn;          // newtons with afterburner, 0 if it has none
		float propeller_power;      // watts
		float propeller_min_speed;  // m/s, thrust is the same below it
		float reverser_efficiency;  // of thrust, 0 if it has none
		glm::vec3 nozzle_dirs[2];   // to where thrust pushes the aircraft, at nozzle 0 and 1

		float fuel_mili = 0.45f;     // kg/s at military power
		float fuel_abrn = 0.0f;      // kg/s additional with afterburner
	} engine;

	// in newtons
	struct {
		float thrust, airlift, drag, weight;
		float side; // to the right
	} forces;

	// in kg
	struct {
		float clean, load, fuel;
	} mass;

	struct {
		bool visible = true;
		double time_left_secs = ANTI_COLL_LIGHT_PERIOD;
	} anti_coll_lights;

	bool should_be_loaded;
	bool should_be_removed;

	bool render_axes;
	bool render_total_force = true;

	bool has_propellers;
	bool has_afterburner;
	bool has_high_throttle_mesh;

	mu::Vec<ExternalCameraLocation> excameras;

	glm::vec3 cockpit_pos; // eye of the pilot, in the aircraft

	CollisionModel collision_model;
	Damage damage;

	// when the current simulation step began, what moves from there to here may touch something on the way
	struct {
		glm::vec3 translation, velocity;
		glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
	} step_start;

	// see damage.cpp
	struct {
		glm::vec3 wheels[3];           // WHELGEAR, LEFTGEAR and RIGHGEAR, in the aircraft
		float body_depth;              // m, the body may be that much lower than the wheels
		float load_min, load_max;      // g that break it
		mu::Vec<glm::vec3> points;     // vertices of collision_model, each of them once
		bool gear_is_fixed;
		bool was_on_ground;            // at the end of the last step, for a wreck too
	} crash;

	StartInfo start; // where aircraft_set_start() put it last, to begin again from there
	bool has_start;
};

Aircraft aircraft_new(AircraftTemplate aircraft_template);

void aircraft_load(Aircraft& self);

// what it takes to crash: collision model, strength and wheels. The model and the .dat must be there already.
void aircraft_load_crash(Aircraft& self);

LocalEulerAngles aircraft_angles(const Aircraft& self);

// from the coordinates of the aircraft to the ones of the world
glm::mat4 aircraft_transformation(const Aircraft& self);

// degrees between the nose and where the air comes from, +ve -> air comes from below, 0 if it stands still
float aircraft_angle_of_attack(const Aircraft& self);

float aircraft_calc_drag_coeff(const Aircraft& self, float angle_of_attack);

float aircraft_calc_lift_coeff(const Aircraft& self, float angle_of_attack);

// newtons, throttle: 0..1 of what the engine can do
float aircraft_calc_thrust(const Aircraft& self, float throttle, bool afterburner, float speed, float air_density);

void aircraft_unload(Aircraft& self);

void aircraft_set_start(Aircraft& self, const StartInfo& start_info);

// shortcut: every aircraft stands this high (m) above the ground, use WHELGEAR and friends of .dat when wheels are simulated
constexpr float AIRCRAFT_STAND_HEIGHT = 1.0f;

// ground_y: GroundSurface::y under the aircraft
bool aircraft_on_ground(const Aircraft& self, float ground_y);

// metres above the ground
inline float aircraft_altitude(const Aircraft& self, float ground_y) { return ground_y - self.translation.y; }

// kg
float aircraft_mass_total(const Aircraft& self);

// what the pilot feels, in g: lift over weight in the air, and at least 1 on the wheels
float aircraft_load_factor(const Aircraft& self, float ground_y);

// world vectors of Aircraft::forces
glm::vec3 aircraft_thrust(const Aircraft& self);
glm::vec3 aircraft_drag(const Aircraft& self);
glm::vec3 aircraft_airlift(const Aircraft& self);
glm::vec3 aircraft_side(const Aircraft& self);
glm::vec3 aircraft_weight(const Aircraft& self);
glm::vec3 aircraft_forces_total(const Aircraft& self);
