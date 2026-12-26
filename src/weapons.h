#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <mu/utils.h>

#include "damage.h"

struct Aircraft;
struct GroundObj;
struct World;

// what an aircraft can carry, in the order that SELECTWEAPON goes through
enum class WeaponKind : uint8_t {
	GUN,
	AIM9,   // short range, never finds a target again that it lost
	AIM9X,  // short range, turns back to its target as long as the one who fired it keeps the lock
	AIM120, // mid range, same
	AGM65,
	RKT,
	B500,
	B250,
	B500HD, // high drag
	FLR,
	SMOKE,  // not a weapon, but it's operated like one
	FUEL,   // external tanks
	NONE,
};
constexpr int WEAPON_KINDS = (int) WeaponKind::NONE;

enum class WeaponSeeker { NONE, AIRCRAFT, GROUND_OBJECT };

// SI units and radians, see weapons.cpp for where the numbers come from. 0 is for what it doesn't have.
struct WeaponSpec {
	const char* name;    // in LOADWEPN and HRDPOINT
	const char* label;   // in the manual
	float mass;          // kg of each
	float drag_area;     // m^2 times drag coefficient, of each that hangs outside. Of a pod if it's RKT or FLR.
	float damage;        // points, see Damage::strength
	float blast_radius;  // m, whatever is nearer takes a part of the damage, less the further away it is
	float fuse_radius;   // m, a missile that comes so close to its target explodes, and all in it take all of the damage
	float speed;         // m/s that a missile or a rocket reaches, or that a gun adds
	float accel;         // m/s^2 until then
	float range;         // m, then it's gone
	float terminal_speed; // m/s, it falls that fast at the sea after a while
	float turn_rate;     // radians/s
	float seeker_angle;  // radians, between the nose and all that it can see
	float lock_range;    // m, to a target with a radar cross section of 1
	bool reacquires;     // see WeaponKind
	float repeat_secs;   // between two while the trigger is held, 0 -> one for each press
	WeaponSeeker seeker; // what can be locked on while it's selected, the gun shoots straight but its sight needs a target
};
const WeaponSpec& weapon_spec(WeaponKind kind); // not of NONE
WeaponKind weapon_kind_find(mu::StrView name);  // NONE if no weapon has that name
inline bool weapon_is_aam(WeaponKind kind)  { return kind == WeaponKind::AIM9 || kind == WeaponKind::AIM9X || kind == WeaponKind::AIM120; }
inline bool weapon_is_bomb(WeaponKind kind) { return kind == WeaponKind::B500 || kind == WeaponKind::B250 || kind == WeaponKind::B500HD; }

// HRDPOINT, or AAMSLOT_, AGMSLOT_, BOMBSLOT and RKTSLOT_ of older files
struct Hardpoint {
	struct Option {
		WeaponKind kind;
		int max;        // that many of them
		float fuel_max; // kg, of a tank
	};
	glm::vec3 pos; // in the aircraft
	bool internal; // neither eyes, nor air, nor radar find what it carries
	mu::Vec<Option> options;

	WeaponKind kind = WeaponKind::NONE; // what it carries now
	int count;
	float fuel; // kg, in a tank
};

// kg of all that hangs there
float hardpoint_mass(const Hardpoint& self);

// How to fight: select a weapon, turn the nose to a target until locked_target isn't 0, and pull the trigger.
// Bombs of an aircraft with a bay need an open one, see AircraftControls::bomb_bay.
struct AircraftWeapons {
	// Pilots (keyboard, AI, replay, test) write these, or call aircraft_select_weapon() and aircraft_fire_weapon().
	// Triggers go back to false after each simulation step, to hold one set it in every step.
	bool trigger;           // fire what is selected
	bool trigger_gun;       // fire the gun, whatever is selected
	bool trigger_smoke;     // same
	WeaponKind selected = WeaponKind::NONE;
	ObjectId wanted_target; // lock on this one only, 0 -> on what is nearest to the nose
	float radar_range;      // m, 0 -> the radar is off

	// All below is for reading only.

	// What the seeker of the selected weapon sees now, 0 if nothing. A missile that is fired now follows it.
	ObjectId locked_target;

	int counts[WEAPON_KINDS];    // of each that are left, kg for FUEL and SMOKE. With the rounds of turrets that the pilot has.
	mu::Vec<Hardpoint> hardpoints;
	int gun_rounds;              // of the fixed guns
	int flares;                  // in the aircraft, pods with more of them are hardpoints
	float smoke_oil;             // kg
	bool smoke_on;

	mu::Vec<glm::vec3> guns;     // positions in the aircraft
	glm::vec3 gun_dir {0, 0, 1};
	float gun_interval, gun_power;
	struct FlareDispenser { glm::vec3 pos, velocity; }; // in the aircraft
	mu::Vec<FlareDispenser> flare_dispensers;
	int next_flare_dispenser;

	float radar_cross_section, bay_cross_section; // see aircraft_radar_cross_section()
	float payload;               // kg that isn't a weapon
	float drag_area;             // of all that hangs outside, see WeaponSpec
	bool limited_by_hardpoints;  // no more than Hardpoint::Option::max
	mu::Str tank_shape;          // .srf of a tank that isn't the usual one

	float reload_secs[WEAPON_KINDS]; // until the next one can go
	bool trigger_was;            // in the last step

	struct {
		int aircraft, ground_objs;
	} kills;
};

// What a turret fires, or a gun, cannon or launcher of a ground object.
struct TurretWeapon {
	// The gunner writes these, best by aircraft_turret_aim() or ground_obj_turret_aim().
	// The trigger goes back to false after each simulation step.
	bool trigger;
	ObjectId target; // for a missile, it doesn't leave without one

	WeaponKind kind = WeaponKind::GUN;
	int rounds;
	float interval;  // seconds between two shots
	float interval_max; // the next one takes up to that long if it's more
	float power;     // damage of each round, a missile has its own
	float range;     // m
	float spread;    // radians, rounds miss by up to that much
	float speed;     // m/s, that a missile reaches or the gun adds
	float turn_rate, seeker_angle; // radians/s and radians, of a missile
	bool anti_air, anti_ground; // what the gunner may shoot at

	glm::vec3 pos, angles;      // where it turns around, and how it stands at {0, 0}. In the aircraft or ground object
	mu::Vec<glm::vec3> muzzles; // from there, they turn with it and fire one after the other
	int shots;                  // so far
	float reload_secs;
};

// something that was fired, or falls
struct Projectile {
	ObjectId id;
	WeaponKind kind;
	glm::vec3 position, velocity;
	glm::quat orientation {1, 0, 0, 0};
	glm::vec3 step_start; // position when the last step began, frames are drawn between both
	ObjectId shooter;     // aircraft or ground object
	ObjectId target;      // what a missile flies to, 0 if it lost it or never had one. Also a flare that fools it.
	ObjectId wanted;      // what it was fired at
	float damage, blast_radius; // see WeaponSpec
	float speed_max;      // m/s
	float turn_rate, seeker_angle; // of a missile
	float range_left;     // m
	float secs;           // since it was fired
	mu::Str shape;        // see AircraftWeapons::tank_shape
	uint32_t trail;       // that effects_trail() continues
};

enum class WeaponEventKind {
	FIRED,    // a round, a missile, a bomb, a flare, a tank...
	EXPLODED, // or hit something, if it's a round or a tank
};
enum class WeaponHit { NOTHING, AIRCRAFT, GROUND_OBJECT, GROUND, WATER };

// For effects and sounds, which read World::weapon_events after each sim_advance(). World::damage_events has what was damaged.
// Missiles and rounds at the end of their range and flares that are burnt out disappear without an event.
struct WeaponEvent {
	WeaponEventKind kind;
	WeaponKind weapon;
	WeaponHit hit;                // what an EXPLODED one touched, NOTHING if it was near a target or a flare
	double time;                  // World::sim.time of the step that it happened in
	ObjectId projectile, shooter;
	glm::vec3 position, velocity; // of the projectile
};

///////////////////////////// load /////////////////////////////

// Guns, hardpoints, and what they carry in the beginning. The .dat and the turrets must be there already.
void aircraft_load_weapons(Aircraft& self);

// After hardpoints, rounds or flares changed: sets AircraftWeapons::counts, and weight and drag of what it carries.
void aircraft_count_weapons(Aircraft& self);

// kg that it could take from the tanks outside, up to the given ones
float aircraft_take_tank_fuel(Aircraft& self, float fuel);

// Take off everything but gun rounds, as UNLOADWP of missions does.
void aircraft_unload_weapons(Aircraft& self);

// LOADWEPN of .dat files and missions. IFLR is for flares in the aircraft, FUEL for one tank with `count` kg.
// Returns how many there was place for.
int aircraft_load_weapon(Aircraft& self, mu::StrView name, int count);

// what turrets_from_dat() leaves to it: the TURRET* keys that are about shooting
void turret_weapon_parse(TurretWeapon& self, mu::StrView key, const char* value);

// guns, cannon and launchers, the model and the .dat must be there already
void ground_obj_load_weapons(GroundObj& self);

///////////////////////////// pilots and gunners /////////////////////////////

// false if it has none of them left
bool aircraft_select_weapon(Aircraft& self, WeaponKind kind);
void aircraft_select_next_weapon(Aircraft& self);

// Fire or drop one now, whatever is selected. False if there is none left, the one before was just fired, or the bay is
// closed. A missile without a lock flies straight on, and a lock needs a missile of the same seeker to be selected.
bool aircraft_fire_weapon(World& world, int index, WeaponKind kind);

// Turn a turret to a target, as much ahead of it as the flight of a round takes, and pull the trigger once it points there
// and the target is in range. Call it in every step. Returns if the trigger is pulled.
bool aircraft_turret_aim(World& world, int aircraft, int turret, ObjectId target);
bool ground_obj_turret_aim(World& world, int ground_obj, int turret, ObjectId target);

// Nobody holds a gun still: where it points beside the target now, from -1 to 1 to the right and down.
glm::vec2 gunner_sway(double time, int aircraft, int turret);

///////////////////////////// for AI, HUD and views /////////////////////////////

// index in World::aircrafts, World::ground_objs or World::projectiles, -1 if it's gone
int world_find_aircraft(const World& world, ObjectId id);
int world_find_ground_obj(const World& world, ObjectId id);
int world_find_projectile(const World& world, ObjectId id);

// Where to aim at to hit an aircraft, a ground object or a flare, and how fast that moves. False if it's gone or destroyed.
bool world_target_at(const World& world, ObjectId target, glm::vec3& position, glm::vec3& velocity);

// 1 for most, less for a stealth aircraft with nothing outside, and more for it with an open bay or the gear down
float aircraft_radar_cross_section(const Aircraft& self);

// Does a radar at `from` see it? Not if it flies low and far away.
bool aircraft_on_radar(const World& world, const glm::vec3& from, const Aircraft& target);

// Where to aim at now, to hit something at `target` by what flies from `from` with that speed. False if it can't get there.
bool intercept_point(const glm::vec3& from, float speed, const glm::vec3& target, const glm::vec3& target_velocity, glm::vec3& point);

// The gun hits the target when its line goes through that point. False if the target is gone or out of range.
bool aircraft_gun_lead(const World& world, const Aircraft& self, ObjectId target, glm::vec3& point);

// Where a bomb would hit the ground if it was dropped now. False if that takes more than a minute.
bool aircraft_bomb_impact(const World& world, const Aircraft& self, WeaponKind kind, glm::vec3& point);

// index in World::projectiles of the nearest missile that follows it, -1 if there is none
int aircraft_missile_incoming(const World& world, const Aircraft& self);

// Has anybody a missile ready for it, or on its way?
bool aircraft_is_locked_on(const World& world, const Aircraft& self);
