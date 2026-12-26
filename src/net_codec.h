#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <mu/utils.h>

#include "aircraft.h"
#include "canvas.h"
#include "damage.h"
#include "nature.h"
#include "weapons.h"

// The messages of multiplayer as bytes, docs/network.md describes them. Nothing here knows of sockets or the world.
// Whatever arrives may come from an attacker: reading never leaves the buffer, and gives only finite numbers in the
// ranges below, enums that exist and printable text.

constexpr uint32_t NET_MAGIC = 0x4653594F; // "OYSF", at the start of each packet
constexpr uint16_t NET_VERSION = 9;        // add 1 when anything in this file changes its meaning, or where trees and villages are

constexpr size_t NET_PACKET_MAX  = 1200; // bytes, fits in the MTU of all usual networks
constexpr size_t NET_MESSAGE_MAX = 1000; // bytes of one message
constexpr size_t NET_NAME_MAX    = 16;
constexpr size_t NET_CHAT_MAX    = 120;
constexpr size_t NET_FILE_NAME_MAX = 64; // of aircraft and sceneries
constexpr size_t NET_REASON_MAX  = 120;
constexpr size_t NET_ADDRESS_PROOF_SIZE = 256; // bytes of a HELLO at least, more than any answer to it, so nobody can use servers to flood others
constexpr int NET_PLAYERS_MAX    = 17;   // with the host, as many as YSFLIGHT accepts
constexpr int NET_CLOUDS_MAX     = 8;
constexpr int NET_CLEARINGS_MAX  = 40;   // of one message
constexpr int NET_TURRETS_MAX    = 8;    // of one aircraft, no original has more

constexpr double NET_TIME_MAX = 1e9; // seconds, a step still changes it
constexpr float NET_POSITION_MAX = 1e7f, NET_SPEED_MAX = 1e4f, NET_ACCEL_MAX = 1000, NET_OMEGA_MAX = 50, NET_CLEARING_RADIUS_MAX = 3000;

// Reads and writes with the same code, so that both always agree.
struct NetStream {
	mu::Vec<uint8_t>* out;  // where to write to, null -> read from `in`
	const uint8_t* in;
	size_t size, pos;
	bool failed;            // something was missing or not allowed, what was read since is 0
};
inline NetStream net_stream_writer(mu::Vec<uint8_t>& out)                { return NetStream { .out = &out }; }
inline NetStream net_stream_reader(const uint8_t* in, size_t size) { return NetStream { .in = in, .size = size }; }
inline bool net_stream_ended(const NetStream& self) { return self.failed || self.pos >= self.size; }

void net_sync(NetStream& s, uint8_t& v);
void net_sync(NetStream& s, uint16_t& v);
void net_sync(NetStream& s, uint32_t& v);
void net_sync(NetStream& s, uint64_t& v);
void net_sync(NetStream& s, bool& v);
void net_sync(NetStream& s, double& v);               // a time, up to NET_TIME_MAX
void net_sync(NetStream& s, float& v, float max);     // -max..max
void net_sync(NetStream& s, glm::vec3& v, float max);
void net_sync(NetStream& s, glm::quat& v);            // unit length
void net_sync(NetStream& s, mu::Str& v, size_t max);  // printable ASCII. A longer one is cut when it's written
// in one or two bytes, all outside of min..max is one of both
void net_sync_8(NetStream& s, float& v, float min, float max);
void net_sync_16(NetStream& s, float& v, float min, float max);

// last: the biggest one that is allowed
template<typename E>
void net_sync_enum(NetStream& s, E& v, E last) {
	uint8_t number = (uint8_t) v;
	net_sync(s, number);
	if (number > (uint8_t) last) {
		s.failed = true;
		number = 0;
	}
	v = (E) number;
}

// Only printable ASCII is left, without spaces at both ends, and `fallback` if that is nothing. What the user typed
// goes through text_to_ascii() before, or it loses its letters with accents.
mu::Str net_text_clean(mu::StrView str, size_t max, mu::StrView fallback = "");

///////////////////////////// messages /////////////////////////////

enum class NetPacketKind : uint8_t {
	HELLO = 1, // client: version, salt, and enough zeros that no reply is longer
	CHALLENGE, // server: salt, cookie
	JOIN,      // client: salt, cookie, name
	DENY,      // server: salt, reason
	DATA,      // both, see net_channel.h
	BYE,       // both: session, reason
};

enum class NetMessage : uint8_t {
	// client to server
	FLY = 1,  // NetAircraft: this is what I fly from now on
	STOP_FLYING,
	SELF_DAMAGE, // NetDamage: I crashed

	// both ways
	STATE,    // NetAircraftState
	SHOT,     // NetShot
	LOADOUT,  // NetLoadout
	CHAT,     // NetChat
	CLEARINGS, // NetClearings: trees that had to go, see nature_clear()

	// server to client
	WELCOME,  // NetWelcome: load this scenery, all that you know of the world is gone
	ENVIRONMENT,
	AIRCRAFT, // NetAircraft: there is a new one
	AIRCRAFT_GONE, // id
	SHOT_END, // NetShotEnd
	DAMAGE,   // NetDamage
	PLAYERS,
	GROUND_POSE,
	GROUND_OBJ,      // NetGroundObj: there is one that the files of the scenery don't have
	GROUND_OBJ_GONE, // GroundObj::scenery_index
};

// something in the world of the server
struct NetRef {
	enum Kind : uint8_t { NOTHING, AIRCRAFT, GROUND_OBJECT } kind;
	uint32_t id; // Aircraft::id at the server, or GroundObj::scenery_index
};

// where an aircraft is and what it does, enough to guess where it is a moment later
struct NetAircraftState {
	uint32_t id;  // NetAircraft::id, the server doesn't read it because a client has only one
	double time;  // World::sim.time of the server
	glm::vec3 position, velocity, acceleration, angular_velocity;
	glm::quat orientation {1, 0, 0, 0};
	AircraftControls controls; // of slow devices only the command
	float engine_speed;
	int iff;
	bool on_ground, smoke_on;
	uint8_t broken; // Damage::broken, for who sees it
	WeaponKind weapon = WeaponKind::NONE; // that is selected
	mu::Vec<glm::vec2> turrets; // Turret::actual
};

struct NetAircraft {
	uint32_t id;    // Aircraft::id at the server, 0 in FLY
	uint8_t player; // NetPlayer::id of who flies it, 0 if the computer of the server does
	uint32_t token; // Aircraft::id at the client that flies it
	mu::Str name;   // AircraftTemplate::short_name
	float damage_taken;
	bool destroyed;
	NetAircraftState state;
};

struct NetShot {
	uint32_t id;    // Projectile::id at the server
	uint32_t token; // Projectile::id at the client that fired it
	uint8_t player; // that fired it, or 0
	NetRef shooter, target;
	WeaponKind kind;
	double time;    // World::sim.time of the server when it was at `position`
	glm::vec3 position, velocity;
	glm::quat orientation {1, 0, 0, 0};
	float speed_max, turn_rate, seeker_angle; // see Projectile
};

struct NetShotEnd {
	uint32_t id, token; // same as NetShot
	uint8_t player;
	WeaponHit hit;
	glm::vec3 position;
};

struct NetDamage {
	NetRef target, attacker;
	float taken;     // SELF_DAMAGE: more than before, DAMAGE: in all
	bool destroyed;
	DamageCause cause;
	glm::vec3 position;
};

// what hangs under an aircraft
struct NetLoadout {
	uint32_t id;     // NetAircraft::id
	struct Item {
		WeaponKind kind = WeaponKind::NONE;
		uint8_t count;
	};
	mu::Vec<Item> items; // of each of AircraftWeapons::hardpoints
};
constexpr int NET_HARDPOINTS_MAX = 64;

struct NetWelcome {
	uint8_t player; // which one you are
	double time;    // World::sim.time of the server
	mu::Str scenery;
	uint32_t scenery_hash; // Scenery::ground_objs_hash
	bool is_realistic;     // World::is_realistic of the server
	bool is_one_team; // in a mission or a game mode all players are of the team `iff`, else everybody has his own
	int iff;
};

// weather and rules, the same for all
struct NetEnvironment {
	glm::vec3 wind;
	float hour, visibility, turbulence;
	mu::Vec<CloudLayer> clouds;
	bool handle_collision, mid_air_collision, no_tail_strike, can_land_anywhere, overstress;
	float radar_altitude_min;
};

struct NetPlayer {
	uint8_t id; // from 1
	mu::Str name;
	int iff;
	uint32_t aircraft; // NetAircraft::id, 0 if he doesn't fly
	uint16_t ping;     // milliseconds
	uint16_t kills, deaths;
};

struct NetChat {
	mu::Str from; // empty if it's the server itself, and in what a client sends
	mu::Str text;
};

// a ship or a vehicle that moves
struct NetGroundPose {
	uint32_t index; // GroundObj::scenery_index
	glm::vec3 position, front;
	float speed;
	uint16_t path_next;
};

// of a mission or a game mode, or a supply truck
struct NetGroundObj {
	uint32_t index; // GroundObj::scenery_index
	mu::Str name;   // GroundObjTemplate::short_name
	mu::Str tag;
	int iff;
	glm::vec3 position;
	glm::quat orientation {1, 0, 0, 0};
};

using NetClearings = mu::Vec<Nature::Clearing>;

void net_sync(NetStream& s, NetRef& v);
void net_sync(NetStream& s, NetAircraftState& v);
void net_sync(NetStream& s, NetAircraft& v);
void net_sync(NetStream& s, NetShot& v);
void net_sync(NetStream& s, NetShotEnd& v);
void net_sync(NetStream& s, NetDamage& v);
void net_sync(NetStream& s, NetLoadout& v);
void net_sync(NetStream& s, NetWelcome& v);
void net_sync(NetStream& s, NetEnvironment& v);
void net_sync(NetStream& s, mu::Vec<NetPlayer>& v);
void net_sync(NetStream& s, NetChat& v);
void net_sync(NetStream& s, NetGroundPose& v);
void net_sync(NetStream& s, NetGroundObj& v);
void net_sync(NetStream& s, NetClearings& v);

// Calls handle(message) if it was fine. Whatever makes no sense is counted by the channel.
template<typename T, typename F>
void net_read(NetStream& stream, F handle) {
	T message {};
	net_sync(stream, message);
	if (!stream.failed) {
		handle(message);
	}
}
