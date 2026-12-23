#pragma once

#include <memory>
#include <optional>

#include <mu/utils.h>

#include "net_channel.h"
#include "net_codec.h"
#include "net_socket.h"
#include "settings.h"

struct Aircraft;
struct World;

// Multiplayer. docs/network.md describes the protocol and who decides what.
//
// Everybody simulates his own aircraft and sends where it is. The server has all the others too: those of the computer,
// ground objects, weather and rules. It decides what weapons hit, and tells everybody.
// Aircraft that somebody else simulates have Aircraft::is_remote, and nothing but net_aircraft_advance() moves them.

constexpr uint16_t NET_PORT_DEFAULT = 7915; // same number as YSFLIGHT, but it doesn't understand our protocol

constexpr double NET_STATE_INTERVAL = 1 / 20.0; // seconds
constexpr double NET_TIMEOUT = 20;              // seconds without a packet, scenery takes long to load
constexpr double NET_JOIN_TIMEOUT = 10;

enum class NetRole {
	NONE,
	SERVER,
	JOINING, // asks a server, the world is still the one of this computer
	CLIENT,
};

// what the user chooses before it starts, and the user's config/network.cfg has defaults for some
struct NetOptions {
	mu::Str name = "Pilot";
	mu::Str host;                    // to join, "name" or "name:port"
	uint16_t port = NET_PORT_DEFAULT; // to host at or to join, 0 -> any free one to host at
	mu::Str bind = "127.0.0.1";      // address to host at. Only this computer can join there, others can at 0.0.0.0
	bool dedicated = false;          // nobody plays at the server itself
	bool chat = true;                // DISABLCHAT, of the server
	int same_address_max = 0;        // MLTCONNLMT, players from the same address, 0 -> no limit
	float name_distance = 4000;      // SHWUSRNAME, metres, to see the names of players next to their aircraft
	int iff_host = -1, iff_join = -1; // DEFIFFSRVR, DEFIFFCLNT: team of the own aircraft, -1 -> as it is
	mu::Str start;                   // StartInfo::name for who joins. Empty, or one that the server's scenery doesn't have -> where nobody is
	mu::Vec<mu::Str> welcome;        // lines of netwelcomemsg.txt, for who joins
};
NetOptions net_options_from_cfg(mu::StrView file_path); // defaults if there is no such file

// `rate` for each second, but many at once after a while without any
struct NetBudget {
	float used;
	double time;
};
bool net_budget_take(NetBudget& self, double now, float rate, float burst);

// an aircraft that another computer simulates
struct NetPuppet {
	ObjectId aircraft; // Aircraft::id
	uint32_t net_id;   // NetAircraft::id, the same at the server as `aircraft`
	uint8_t player;    // who flies it, 0 if the server does
	NetAircraftState state; // the last one that came
	// How far it is from where that state says, because the one before was a bit wrong. It gets smaller, so nobody sees a jump.
	glm::vec3 position_error;
	glm::quat orientation_error {1, 0, 0, 0};
};

// somebody who joined, at the server
struct NetPeer {
	NetAddress address;
	uint64_t salt;       // that he chose
	NetChannel channel;
	uint8_t player;      // NetPlayer::id
	uint32_t token;      // see NetAircraft
	std::optional<NetAircraft> wants; // to fly, it comes when he may have another one
	NetBudget packets, shots, rounds, chats, flights, crashes, clearings;
	size_t clearings_known; // of Nature::clearings, by this client
	mu::Str leaves;      // reason, he's gone after this frame if it isn't empty
};

// an aircraft that all clients were told of
struct NetKnown {
	ObjectId id;
	mu::Str name; // AircraftTemplate::short_name
	mu::Vec<uint8_t> loadout; // NetLoadout that was sent last
};

// a ground object that all clients have
struct NetKnownGround {
	ObjectId id;
	int index; // GroundObj::scenery_index
};

// a missile, bomb... that others know too
struct NetShotKnown {
	ObjectId projectile; // here
	uint32_t id, token;  // see NetShot
	uint8_t player;
};

struct Network {
	NetRole role;
	NetOptions options;
	mu::Str error;      // why it ended or didn't start, empty if the user wanted that
	NetLink link;
	double time;        // seconds since the program started, goes on when the simulation is paused
	double last_state;  // when states were sent last
	double last_players, last_ground, last_loadouts;

	mu::Vec<NetPlayer> players; // all, at the server and at clients. Whoever draws a list of them takes this one.
	uint8_t player;             // NetPlayer::id of this computer, 0 if it has none
	mu::Vec<NetPuppet> puppets;
	mu::Vec<NetShotKnown> shots;

	struct {
		uint64_t secret[2];
		bool is_locked;         // nobody else can join
		mu::Vec<NetPeer> peers;
		mu::Vec<NetKnown> known;
		mu::Vec<NetKnownGround> known_ground;
		mu::Vec<uint8_t> environment; // that was sent last
		int scenery_loads;      // Scenery::loads of the scenery that everybody was told of
		NetBudget strangers;    // packets of who hasn't joined
	} server;

	struct {
		std::shared_ptr<NetLookup> lookup;
		NetAddress address; // of the server, port 0 as long as it's unknown
		uint64_t salt, cookie;
		double began, last_try;
		NetChannel channel;
		double clock_offset; // World::sim.time of the server is World::sim.time + clock_offset
		bool clock_is_known;
		ObjectId announced;  // Aircraft::id of the aircraft that the server knows to be ours
		mu::Str announced_name; // AircraftTemplate::short_name of that
		uint32_t net_id;     // of that, 0 until the server has it
		mu::Vec<uint8_t> loadout; // of that, as it was sent
		size_t clearings_known;   // of Nature::clearings, by the server
		NetEnvironment environment; // of this computer, comes back when he leaves
		bool traffic;               // same
		mu::Str leaves;      // reason, he's gone after this frame if it isn't empty
	} client;

	bool is_applying; // what the others say: net_may_damage() lets everything pass

	struct {
		bool is_open; // F12: keys write a line
		mu::Str line, last_line;
		mu::Vec<mu::Str> log; // the last ones, the newest at the end
	} chat;
};

///////////////////////////// for menus and the command line /////////////////////////////

// Let others join the world as it is now. Returns what went wrong, or an empty string.
mu::Str net_host(World& world, const NetOptions& options);

// Ask a server. The game goes on until it answers, then the world becomes the one of the server.
// Network::role says how far it is, and Network::error why it failed.
mu::Str net_join(World& world, const NetOptions& options);

// End it, and tell the others.
void net_leave(World& world);

// server only
bool net_kick(World& world, uint8_t player, mu::StrView reason = "the server sent you away");
void net_lock(World& world, bool is_locked);

void net_chat_send(World& world, mu::StrView text);
void net_chat_open(World& world); // begin to write a line, does nothing without a network game

const NetPlayer* net_player_find(const World& world, uint8_t id); // null if he's gone

///////////////////////////// for the simulation /////////////////////////////

inline bool net_is_server(const Network& self) { return self.role == NetRole::SERVER; }
inline bool net_is_client(const Network& self) { return self.role == NetRole::CLIENT; }

// Does this computer decide that? See who decides what in docs/network.md
bool net_may_damage(const World& world, bool is_aircraft, int index, DamageCause cause);

// A line to the player, and to all others if this is the server: what the mission or the game mode has to say to everybody.
void net_message_show(World& world, mu::StrView text, double seconds = 8);

// The settings of the user, without the rules of the server that he plays at.
Settings net_settings_of_user(const World& world);

// Move an aircraft with is_remote by one simulation step, to where it should be now.
void net_aircraft_advance(World& world, Aircraft& self);

// true if the line that the user writes takes it
bool net_chat_event(World& world, const union SDL_Event& event);

///////////////////////////// for its own files and tests /////////////////////////////

struct NetPose {
	glm::vec3 position, velocity;
	glm::quat orientation;
};
// where an aircraft with that state is at another time, not far from it
NetPose net_state_at(const NetAircraftState& self, double time);

NetAircraftState net_state_of(const World& world, const Aircraft& self);
void net_puppet_receive(World& world, NetPuppet& self, const NetAircraftState& state);

// World::sim.time of the server, now
double net_time(const World& world);

NetRef net_ref_of(const World& world, ObjectId id);
ObjectId net_ref_find(const World& world, const NetRef& ref); // 0 if there is none

NetPuppet* net_puppet_find(Network& self, uint32_t net_id);
NetPuppet& net_puppet_add(World& world, const AircraftTemplate& aircraft_template, uint32_t net_id, uint8_t player, const NetAircraftState& state);
void net_puppet_remove(World& world, uint32_t net_id);

void net_damage_apply(World& world, const NetDamage& damage); // in all
void net_shot_apply(World& world, const NetShot& shot);
NetShot net_shot_of(const World& world, const WeaponEvent& event);
NetLoadout net_loadout_of(const Aircraft& self, uint32_t net_id);
void net_loadout_apply(Aircraft& self, const NetLoadout& loadout);

// Both sides tell each other which trees had to go, or somebody would crash into one that nobody else sees. known: how many of
// Nature::clearings the other side has.
void net_clearings_send(const World& world, NetChannel& channel, size_t& known);
// budget: of who sent it, or null
void net_clearings_apply(World& world, const NetClearings& clearings, size_t& known, NetBudget* budget);
NetEnvironment net_environment_of(const World& world);
void net_environment_apply(World& world, const NetEnvironment& environment);
void net_chat_show(World& world, const NetChat& chat);

// a packet of a kind that has no channel yet
void net_packet_send(Network& self, const NetAddress& to, NetPacketKind kind, const std::function<void(NetStream&)>& write, size_t size_min = 0);
void net_bye_send(Network& self, const NetAddress& to, uint64_t session, mu::StrView reason);
uint64_t net_random();
uint64_t net_hash(const uint64_t key[2], const mu::Vec<uint8_t>& data); // SipHash

void net_server_receive(World& world, const NetAddress& from, NetPacketKind kind, NetStream& packet);
void net_server_update(World& world);
void net_server_leave(World& world, mu::StrView reason);
void net_client_receive(World& world, const NetAddress& from, NetPacketKind kind, NetStream& packet);
void net_client_update(World& world);
void net_client_leave(World& world, mu::StrView reason);

namespace sys {
	// At the start of each simulation step, so that what others say happens in that step, for effects and sounds too.
	void network_receive(World& world);
	void network_update(World& world); // once after each sim_advance(): tell the others what happened
	void network_prepare_render(World& world);
}
