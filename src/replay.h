#pragma once

#include <type_traits>

#include <SDL3/SDL_keycode.h>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "aircraft.h"
#include "canvas.h"
#include "damage.h"
#include "ground_obj.h"
#include "instruments.h"
#include "vehicle.h"
#include "weapons.h"

struct World;

// Every flight is recorded in memory from when its scenery is loaded, and replay_start() shows it again from the beginning.
// Nothing is simulated meanwhile, and replay_stop() goes on with the flight where it was. replay_save() makes a file of the recording,
// and replay_open() shows one, with no flight to go on with.

constexpr int REPLAY_STEPS = 3; // simulation steps from one frame of the recording to the next, 0.05 s as the manual says

constexpr int REPLAY_TURRETS_MAX = 8; // of one object, no original has more

struct ReplayTurret {
	glm::vec2 actual;
	int rounds;
};

// All of an aircraft that a replay changes, so that the same puts it back at the end.
struct ReplayAircraft {
	glm::vec3 translation, velocity, acceleration, wind, deck_velocity;
	glm::quat orientation;
	ObjectId deck; // of the ground object below it, 0 -> none
	AircraftControls controls;
	float engine_speed, rotor_speed, wheel_distance, load, fuel;
	decltype(Aircraft::forces) forces;
	Damage damage;
	CarrierPull carrier_pull;
	ReplayTurret turrets[REPLAY_TURRETS_MAX];
	float burning;
	int gun_rounds;
	Wreck wreck;
	bool smoke_on, visible;
};

// same of a ground object
struct ReplayGroundObj {
	glm::vec3 translation;
	LocalEulerAngles angles;
	float speed, wheel_distance, burning;
	Damage damage;
	ReplayTurret turrets[REPLAY_TURRETS_MAX];
	bool visible;
};

struct ReplayProjectile {
	glm::vec3 position, velocity;
	glm::quat orientation;
};

// how something was from its first to its last time, with no frames in between as long as nothing changes
template<typename T>
struct ReplayTrack {
	static_assert(std::is_trivially_copyable_v<T>); // they are compared by memcmp()

	ObjectId id;
	struct Frame { double time; T state; }; // World::sim.time
	mu::Vec<Frame> frames;
	double last_time; // when it was seen the last time
	int index;        // where it was in the list of the world, it's probably still there
};

struct ReplayAircraftTrack : ReplayTrack<ReplayAircraft> {
	AircraftTemplate aircraft_template;
	mu::Str tag;
	int iff;
	struct Load { double time; AircraftWeapons weapons; };
	mu::Vec<Load> loads; // whenever it has another number of anything
};

struct ReplayGroundObjTrack : ReplayTrack<ReplayGroundObj> {
	GroundObjTemplate ground_obj_template;
	GroundObjSpawn spawn;
};

struct ReplayProjectileTrack : ReplayTrack<ReplayProjectile> {
	Projectile projectile; // when it was fired
};

// World::environment and World::wind
struct ReplayWeather {
	double time;
	glm::vec3 wind;
	float hour, visibility, turbulence;
	mu::Vec<CloudLayer> clouds;
};

struct Replay {
	// of the recording
	double begin = -1, end;    // World::sim.time, begin is negative before the first frame
	int next_frame;            // simulation steps until then
	size_t bytes, bytes_max = 512 * 1024 * 1024; // about an hour of 20 aircraft, then it forgets the older half
	mu::Vec<ReplayAircraftTrack> aircrafts;
	mu::Vec<ReplayGroundObjTrack> ground_objs;
	mu::Vec<ReplayProjectileTrack> projectiles;
	mu::Map<ObjectId, size_t> flying; // index in projectiles of those that were there at the last frame
	mu::Vec<ReplayWeather> weather;   // whenever it changes
	struct Player { double time; ObjectId id; };
	mu::Vec<Player> players;          // whenever it's another aircraft
	struct Driver { double time; Vehicle vehicle; };
	mu::Vec<Driver> drivers;          // World::vehicle, whenever its instruments show something else
	struct DamageRecord { DamageEvent event; ObjectId id; }; // of what was hit
	mu::Vec<DamageRecord> damage_events;
	mu::Vec<WeaponEvent> weapon_events;

	// of the replay
	bool is_on;
	double time;               // that is shown, World::sim.time is the same
	int speed;                 // 1 -> as it was, 0 -> pause, negative -> backwards
	ObjectId viewed;           // chosen by replay_next_aircraft(), 0 -> the player
	mu::Vec<ObjectId> added;   // aircraft and ground objects that weren't there anymore
	bool is_of_file;           // by replay_open(). Of AircraftWeapons in `loads` only what changes in a flight is there until replay_start()

	// how it goes on after the replay
	struct {
		bool paused;
		double time;
		ObjectId player;
		Vehicle vehicle;
		mu::Vec<ReplayAircraftTrack> aircrafts; // each with one frame
		mu::Vec<ReplayGroundObjTrack> ground_objs;
		mu::Vec<Projectile> projectiles;
		mu::Vec<ReplayWeather> weather;
		mu::Vec<Message> messages;
	} live;
};

enum class ReplayCommand { PLAY, PAUSE, REWIND, FAST_REWIND, FAST_FORWARD, VERY_FAST_FORWARD, TO_BEGIN, TO_END, NEXT_AIRCRAFT };

// Show the flight from its beginning. False if there is nothing recorded, if it's shown already, and in a network game, where the
// others don't wait.
bool replay_start(World& world);

// Go on with the flight. After replay_open() there is only an empty field.
void replay_stop(World& world);

// replay_file.cpp: both return what went wrong, or an empty string
constexpr mu::StrView REPLAY_EXTENSION = ".replay";
mu::Str replay_save(const World& world, mu::StrView path); // all that was recorded of this flight
mu::Str replay_open(World& world, mu::StrView path);       // ends the flight, and shows the one of the file

void replay_command(World& world, ReplayCommand command);

// Keys of the manual, only in a replay. False -> the key does what it does otherwise.
bool replay_takes_key(World& world, SDL_Keycode key);

// Forget it, because another flight begins.
void replay_clear(World& world);

// One simulation step of the replay, in place of the simulation.
void replay_advance(World& world);
