#pragma once

#include <cstdint>

#include <glm/vec3.hpp>

#include <mu/utils.h>

#include "math.h"
#include "audio.h"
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
	float elevator; // [-1,1], +ve -> elevator upside, both wings
	float aileron;  // [-1,1], +ve -> right aileron is right-side, left one is the opposite direction
	float rudder;   // [-1,1], +ve -> rudder is right-side
	float trim;     // [-1,1], same direction as elevator, physics ignores it for now
	bool wheel_brake = true;

	// physics and animation ignore all but the gear for now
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
	glm::vec3 angular_velocity{0.0f};
	glm::vec3 torque{0.0f};
	glm::mat3 inertia_tensor_inv{0.0f};
	glm::vec3 thrust_offset{0.0f};                 // engine→CG arm for thrust-pitch (body), default=off
	float wheelbase = 5.0f;                       // nose→main gear Z-distance, computed from DAT
	bool visible = true;

	glm::vec3 acceleration, velocity;
	float max_velocity;

	float wing_area; // m^2
	float friction_coeff = 0.032f;
	float thrust_multiplier = 500; // too lazy to calculate real thrust
	float pitch_input_max;
	float yaw_input_max;
	float roll_input_max;

	AircraftControls controls;

	struct {
		LinearFuncConsts linear;

		bool quad_funcs_dirty;
		float aoa_crit_neg, aoa_crit_pos;
		QuadraticFuncConsts quad_neg, quad_pos;
	} cl_consts;
	QuadraticFuncConsts cd_consts;

	struct {
		float speed_percent; // 0 -> 1
		bool cutoff = false;
		float propeller_angle; // radians
		float max_power, idle_power; // HP
		float fuel_mili = 0.45f;     // kg/s at military power
		float fuel_abrn = 0.0f;      // kg/s additional with afterburner
	} engine;

	// in newtons
	struct {
		float thrust, airlift, drag, weight;
	} forces;

	// in tons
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
};

Aircraft aircraft_new(AircraftTemplate aircraft_template);

void aircraft_load(Aircraft& self);

LocalEulerAngles aircraft_angles(const Aircraft& self);

// degrees
float aircraft_angle_of_attack(const Aircraft& self);

float aircraft_calc_drag_coeff(const Aircraft& self, float angle_of_attack);

float aircraft_calc_lift_coeff(const Aircraft& self, float angle_of_attack);

void aircraft_unload(Aircraft& self);

void aircraft_set_start(Aircraft& self, const StartInfo& start_info);

// shortcut: every aircraft stands this high (m) above the ground, use WHELGEAR and friends of .dat when wheels are simulated
constexpr float AIRCRAFT_STAND_HEIGHT = 1.0f;

// ground_y: GroundSurface::y under the aircraft
bool aircraft_on_ground(const Aircraft& self, float ground_y);

float aircraft_mass_total(const Aircraft& self);

// what the pilot feels, in g: lift over weight in the air, and at least 1 on the wheels
float aircraft_load_factor(const Aircraft& self, float ground_y);

inline glm::vec3 aircraft_thrust(const Aircraft& self)   { return aircraft_angles(self).front * self.forces.thrust; }
inline glm::vec3 aircraft_drag(const Aircraft& self)     { return -aircraft_angles(self).front * self.forces.drag;  }
inline glm::vec3 aircraft_airlift(const Aircraft& self)  { return aircraft_angles(self).up * self.forces.airlift;   }
inline glm::vec3 aircraft_weight(const Aircraft& self)   { return glm::vec3{0,1,0} * self.forces.weight;  }

glm::vec3 aircraft_forces_total(const Aircraft& self);
