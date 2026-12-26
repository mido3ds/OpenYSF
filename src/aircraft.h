#pragma once

#include <cstdint>

#include <glm/vec3.hpp>

#include <mu/utils.h>

#include "math.h"
#include "carrier.h"
#include "cockpit.h"
#include "collision_model.h"
#include "damage.h"
#include "instrument_panel.h"
#include "dat.h"
#include "effects.h"
#include "helicopter.h"
#include "model.h"
#include "paint.h"
#include "pilot.h"
#include "propeller.h"
#include "stp.h"
#include "templates.h"
#include "weapons.h"

// shortcut: guessed, all that is known of YSFLIGHT is that beacons blink longer than strobes
constexpr double BEACON_PERIOD = 2, BEACON_FLASH = 1; // seconds, lit in the first BEACON_FLASH of each period
constexpr double STROBE_PERIOD = 1, STROBE_FLASH = 0.1;

// 14 CFR 23.303: aircraft are built for that much more than the biggest load that is allowed
constexpr float LOAD_BREAKS = 1.5f;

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
	ControlDevice left_door, right_door, rear_door; // 1 -> open
	ControlDevice arrester;      // 1 -> hook is down, aircraft_controls_advance() commands it by wheel_brake

	struct {
		bool nav = true, beacon = true, strobe = true, landing = true;
	} lights;

	int smoke_selector = SMOKE_ALL; // index in AircraftEffects::smoke_generators, of what AircraftWeapons::smoke_on turns on
};

// move every device towards its command for dt seconds
void aircraft_controls_advance(AircraftControls& self, float dt);

// a gun that turns, from the TURRET* keys of the .dat file. Angles are {heading, pitch} in radians, relative to the POS of
// its meshes and with the signs of transformation_matrix()
struct Turret {
	mu::Str heading_mesh, pitch_mesh; // names, the same if one mesh does both, empty if none does
	glm::vec2 min, max, neutral;
	bool by_pilot; // else a gunner has it
	glm::vec2 command; // where the pilot or the gunner wants it
	glm::vec2 actual;  // where it is now, only turret_advance() writes it
	glm::vec2 speed {1.5f, 1.5f}; // radians/s, guessed: no TURRET* key says it
	TurretWeapon weapon;
};

// turn it towards its command for dt seconds, not further than it can
void turret_advance(Turret& self, float dt);

// turn the mesh if it belongs to one of them
void turrets_animate(Mesh& mesh, const mu::Vec<Turret>& turrets);

// from the TURRET* keys, of aircraft and ground objects
mu::Vec<Turret> turrets_from_dat(const DATMap& dat);

// What the thrust of an engine follows from, and how fast it gets to full power
enum class EngineKind { PISTON, TURBOPROP, TURBOJET, LOW_BYPASS, HIGH_BYPASS };

struct Pose {
	glm::vec3 translation;
	glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
};

struct Aircraft {
	ObjectId id; // another one after it respawns
	int iff;     // team, 0 to 3, the others are enemies
	int own_iff; // before a start put it in another team, see aircraft_set_start()
	mu::Str tag; // how missions call it, may be empty
	Pilot pilot; // the computer that flies it, if any
	bool is_traffic; // came with the scenery and goes with it
	bool is_remote;  // another computer simulates it, see network.h
	bool is_lost;    // its files have numbers that nobody can calculate with, it stands still

	AircraftTemplate aircraft_template;
	Model model;
	Model cockpit_model;
	Cockpit cockpit; // what the model lacks
	Model coarse_model; // drawn from far away, optional
	DATMap dat;

	AABB initial_aabb;
	AABB current_aabb;
	bool render_aabb;

	glm::vec3 translation;
	glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 angular_velocity{0.0f}; // radians/s around right, down and front, +ve -> nose up, nose right, right wing down
	bool visible = true;

	glm::vec3 acceleration, velocity; // of the mass center, over the ground
	glm::vec3 wind;                   // m/s, where the air around the aircraft goes to, see wind_around()

	float wing_area; // m^2
	float half_span; // m, 0 if unknown
	float friction_coeff;            // of rolling wheels
	float brake_coeff;               // additional friction of braked wheels while they roll, 0 if unknown
	bool auto_variable_wing;         // wings go from extended to swept between these speeds (m/s)
	glm::vec2 variable_wing_speeds;

	AircraftControls controls;

	// Springs with dampers. All positions are in the aircraft.
	struct {
		// Left, right, and nose or tail. The bottom of each as the parked aircraft stands on it.
		// The last two aren't wheels: the end of the aircraft that has none, for when it falls down, and the middle of the
		// aircraft, for when it lies on its back.
		glm::vec3 wheels[5];
		float loads[5];        // part of the weight that each carries then, or could carry
		float rest_height;     // m, of the aircraft above the ground then
		float rest_pitch;      // radians, +ve -> nose up
		float wheelbase;       // m, between the main wheels and the other one
		glm::vec3 mass_center; // the aircraft turns around it
		float pitch_inertia, roll_inertia; // m^2, for each kg of the aircraft
	} landing_gear;

	// What the .dat file says that it has, commands to the rest do nothing.
	struct {
		bool retractable_gear = true, spoiler = true;
		bool variable_wing; // that the pilot can move, auto_variable_wing works without it
		bool nozzle;        // or a nose that goes down
		bool reverser, bomb_bay;
	} has;

	mu::Vec<float> flap_positions; // of ControlDevice::command, where flaps stop when they move by steps, ascending

	mu::Vec<Turret> turrets;

	// what warns the pilot, see sounds.cpp
	struct {
		bool stall, gear;
		float landing_speed; // m/s, 0 if unknown
	} horns;

	// what sounds_update() saw of it last time, changes make sounds
	struct {
		bool is_known; // false before the first time
		bool on_ground;
		float gear; // ControlDevice::command
		double ground_time; // World::sim.time when it was on the ground last
	} heard;

	float wheel_distance; // metres that the wheels rolled so far

	// See aircraft_calc_lift_coeff() and aircraft_calc_drag_coeff(). by_*: how much of the whole such a part adds.
	struct {
		float zero;                       // at no angle of attack
		float slope;                      // for each degree
		float aoa_crit_neg, aoa_crit_pos; // degrees, the wing stalls outside
		float flat_neg, flat_pos;         // for so many degrees after that lift stays the same
		float decay_neg, decay_pos;       // and then it's gone after so many more
		float by_flap, by_variable_wing;
	} cl_consts;
	// In a realistic flight drag by lift begins at the angle without lift, `zero` is what is left there, and the speeds of the waves are
	// Mach numbers: m/s in air at the sea, SPEED_OF_SOUND_AT_SEA is Mach 1.
	struct {
		float zero;    // at no angle of attack
		float induced; // for each squared degree
		float aoa_max; // degrees, drag doesn't grow after it
		// Between these speeds (m/s) drag grows from what `zero` makes to what the engine can overcome at most.
		// wave_max is `zero` at the second one and faster. Both speeds are 0 if there is nothing to add.
		float wave_speed_from, wave_speed_to, wave_max;
		// only in a realistic flight: the second one is Mach 1.1 at most, and from there to MAXSPEED `zero` changes to wave_end
		float wave_speed_end, wave_end;
		// Who cruises faster than sound, only in a realistic flight: before the cruise `zero` grows to barrier_max and is as before again after it.
		// All are 0 for the others.
		float barrier_speed_from, barrier_speed_to, barrier_speed_end, barrier_max;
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
		glm::vec2 hover_speeds;      // m/s, thrust turns the aircraft fully below the first, and not above the second.
		                             // 0 -> it does what is missing from speed_min and speed_full
		glm::vec2 hover_powers;      // of engine.speed_percent, not below the first, fully above the second
	} maneuver;

	Rotor rotor; // of a helicopter

	struct {
		float speed_percent; // 0 -> 1
		bool cutoff = false;
		float propeller_angle; // radians

		// only for a realistic flight
		EngineKind kind;
		float throttle_ratio;    // the engine is made for air that is as hot in the inlet as in the cruise, see _jet_share()
		float full_power_altitude; // m, a propeller engine loses power only above it
		float burner;            // 0..1, how much of the afterburner burns, some seconds after AircraftControls::afterburner

		// at the sea, propellers if there are any, then propeller_power, then the two others
		mu::Vec<Propeller> propellers;
		float thrust_mili;          // newtons
		float thrust_abrn;          // newtons with afterburner, 0 if it has none
		float propeller_power;      // watts
		float propeller_min_speed;  // m/s, T=P/V from there on
		float propeller_landing_speed; // m/s, slower it pulls more, see aircraft_calc_thrust()
		float reverser_efficiency;  // of thrust, 0 if it has none
		glm::vec3 nozzle_dirs[2];   // to where thrust pushes the aircraft, at nozzle 0 and 1

		float fuel_mili = 0.45f;     // kg/s at military power
		float fuel_abrn = 0.0f;      // kg/s additional with afterburner
	} engine;

	// in newtons
	struct {
		float thrust, airlift, drag, weight;
		float side;   // to the right
		float ground; // of all wheels, away from the ground
		float dynamic; // pressure of the air that comes from the front, on all of the wing
		float buffet;  // 0..1 and not newtons, how much the air shakes it before and in a stall
		float propeller_pull; // to the side, in parts of the full rudder, -ve -> to the left
		float propeller_roll; // radians/s^2, to the left
	} forces;

	// in kg
	struct {
		float clean, load, fuel;
	} mass;

	bool should_be_loaded;
	bool is_realistic; // it's loaded for a World that is, see World::is_realistic
	bool should_be_parked; // put it on its wheels if it's near the ground, the next sim_load() does
	bool should_be_trimmed; // it begins in the air, the next sim_load() makes it fly level
	bool trims_itself = true; // AircraftControls::trim follows the speed, until the player trims by himself. See _trim_follow()
	std::optional<float> climb_held; // sine of the angle that it goes on to climb with, while nobody touches the stick
	bool should_be_removed;

	bool render_axes;
	bool render_total_force = true;

	bool has_propellers;
	bool has_afterburner;
	bool has_low_throttle_mesh, has_high_throttle_mesh;
	bool has_start; // see Aircraft::start. It gave a gear and a throttle, so aircraft_load() must not

	mu::Vec<ExternalCameraLocation> excameras;
	InstrumentPanel panel;

	glm::vec3 cockpit_pos; // eye of the pilot, in the aircraft
	glm::vec3 cockpit_angles; // where the eye looks to, {heading, pitch, bank}
	glm::vec2 screen_center; // where that is in the picture, see PerspectiveProjection::center
	float initial_zoom = 1; // magnification of the views from the cockpit

	AircraftWeapons weapons;

	CollisionModel collision_model;
	Damage damage;

	// When the last simulation step began. What moves from there to here may touch something on the way, and frames are
	// drawn between both.
	struct {
		glm::vec3 translation, velocity;
		glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
	} step_start;

	// see damage.cpp
	struct {
		float body_depth;              // m, the body may be that much lower than the wheels
		float load_min, load_max;      // g that break it, LOAD_BREAKS times what the pilot may pull
		mu::Vec<glm::vec3> points;     // vertices of collision_model, each of them once
		float speed_max;               // m/s through the air that breaks it, at least, see aircraft_breaking_speed()
		bool was_on_ground;            // at the end of the last step, for a wreck too
		Wreck wreck;                   // only if it's destroyed
	} crash;

	bool steers_by_wheel = false; // the nose or tail wheel touches the ground, else only the fin turns it there
	// the ship or bridge that the wheels are on, -1 if they are on the ground or in the air, see GroundSurface::deck
	int deck = -1;
	glm::vec3 deck_velocity; // m/s where the aircraft is, zero if the wheels are on the ground or in the air

	glm::vec3 hook;          // ARRESTER of the .dat, its end when it's down
	CarrierPull carrier_pull;

	AircraftEffects effects; // only effects.cpp needs it
	AircraftPaint paint;

	StartInfo start; // where aircraft_set_start() put it last, to begin again from there
};

struct GroundSurface; // scenery.h

Aircraft aircraft_new(AircraftTemplate aircraft_template);

// is_realistic: see World::is_realistic
void aircraft_load(Aircraft& self, bool is_realistic);

// take back the commands to what the aircraft doesn't have, see Aircraft::has
void aircraft_controls_limit(Aircraft& self);

LocalEulerAngles aircraft_angles(const Aircraft& self);

// m/s through the air, which may move
inline float aircraft_airspeed(const Aircraft& self) { return glm::length(self.velocity - self.wind); }

// what it takes to crash: collision model and strength. The model, the .dat and the wheels must be there already.
void aircraft_load_crash(Aircraft& self);

// m/s through the air that breaks it there. In a realistic flight that is a Mach number if waves of shocked air limit its speed, as they
// do at MAXSPEED: lower down, where the air is warm, the same one is faster.
float aircraft_breaking_speed(const Aircraft& self, float air_density);

// what it can leave in the air, the .dat must be there already
void aircraft_load_effects(Aircraft& self);

// from the coordinates of the aircraft to the ones of the world
glm::mat4 aircraft_transformation(const Aircraft& self);

// degrees between the nose and where the air comes from, +ve -> air comes from below, 0 if it stands still
float aircraft_angle_of_attack(const Aircraft& self);
// radians, +ve -> air comes from the right
float aircraft_sideslip(const Aircraft& self);

// soon it has no lift anymore, upside down too
bool aircraft_is_near_stall(const Aircraft& self);

// altitude: m above the ground, wings that are near to it have less drag
float aircraft_calc_drag_coeff(const Aircraft& self, float angle_of_attack, float airspeed, float air_density, float altitude);

// degrees, below 0 where the wings lift nothing, 0 if they never lift anything
float aircraft_no_lift_aoa(const Aircraft& self);

float aircraft_calc_lift_coeff(const Aircraft& self, float angle_of_attack);

// degrees of angle of attack that the stick reaches (MXIPTAOA), less with a damaged elevator
float aircraft_aoa_max(const Aircraft& self);

// m/s through the air, slower than that the wings can't carry the aircraft with the weight and the flaps that it has now
float aircraft_stall_speed(const Aircraft& self, float air_density);

// degrees, the angle of attack where the wings carry it straight on, with its speed and what the engine lifts now. More than any
// real one if nothing can. load: g more than that
float aircraft_level_aoa(const Aircraft& self, float air_density, float load = 0);

// degrees, the angle of attack that the stick asks for, 1 -> all the way back. And the trim (AircraftControls::trim) that holds one,
// as far as aircraft_trim_aoa_max() lets it, that is TRIM_MAX of what the stick can do, or of the stall if that comes first
float aircraft_stick_aoa(const Aircraft& self, float stick_back);
float aircraft_trim_for_aoa(const Aircraft& self, float aoa);
float aircraft_trim_aoa_max(const Aircraft& self);
// metres from the middle to where the air meets one half of the wing
float aircraft_wing_half_middle(const Aircraft& self);

// newtons, throttle: 0..1 of what the engine can do. Negative if a slow propeller holds the aircraft back
float aircraft_calc_thrust(const Aircraft& self, float throttle, bool afterburner, float speed, float air_density);

// what one sees and hears of the afterburner. AircraftControls::afterburner is only what the pilot wants, a slow engine needs seconds until it can
bool aircraft_burner_is_lit(const Aircraft& self);

// 0..1, how fast its propellers or its rotor turn
float aircraft_propeller_speed(const Aircraft& self);

// kg/s that the engine burns now, at that airspeed in m/s
float aircraft_fuel_rate(const Aircraft& self, float speed, float air_density);

// How strong the stick, the wings and the tail turn it with the mass and the speed that it has now, see _turn()
struct AircraftTurning {
	float pitch_spring, pitch_damper, yaw_spring, yaw_damper; // 1/s^2, 1/s
	float roll_damper;
	float roll_rate; // radians/s, with the stick at its side
};
AircraftTurning aircraft_turning(const Aircraft& self);

void aircraft_unload(Aircraft& self);

void aircraft_set_start(Aircraft& self, const StartInfo& start_info);

// stand on the wheels, with the same heading. ground: what is under the aircraft
void aircraft_park(Aircraft& self, const GroundSurface& ground);

// Begin to fly: not faster than MAXSPEED, and level with nobody at the stick. Helicopters and Harriers hover if they are too slow, a Harrier in a
// realistic flight only if it's light enough for that without most of its fuel.
// Its velocity is without the wind, the one of wings is through the air from then on.
void aircraft_begin_in_the_air(Aircraft& self, float air_density);

// at least one wheel pressed on the ground or a deck in the last simulation step, or the belly if the wheels are up
inline bool aircraft_on_ground(const Aircraft& self) { return self.forces.ground > 0; }

// parts of a landing gear that is folded more than that don't carry the aircraft
constexpr float GEAR_CARRIES = 0.5f;

// It's destroyed and has hit land, water, a building or a tree. False as long as a wreck flies on.
inline bool aircraft_has_crashed(const Aircraft& self) { return self.damage.destroyed && self.crash.wreck != Wreck::FLIES; }

// metres above the ground, ground_y: GroundSurface::y under the aircraft
inline float aircraft_altitude(const Aircraft& self, float ground_y) { return ground_y - self.translation.y; }

// kg
float aircraft_mass_total(const Aircraft& self);

// what the pilot feels, in g: what wings, nozzles and wheels carry over weight, and at least 1 on the wheels
float aircraft_load_factor(const Aircraft& self);

// world vectors of Aircraft::forces
glm::vec3 aircraft_thrust(const Aircraft& self);
glm::vec3 aircraft_drag(const Aircraft& self);
glm::vec3 aircraft_airlift(const Aircraft& self);
glm::vec3 aircraft_side(const Aircraft& self);
glm::vec3 aircraft_weight(const Aircraft& self);
glm::vec3 aircraft_forces_total(const Aircraft& self);
