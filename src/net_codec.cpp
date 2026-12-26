#include "net_codec.h"

#include <algorithm>
#include <bit>
#include <cmath>

///////////////////////////// numbers and text /////////////////////////////

// little-endian on all machines
template<typename T>
static void _sync_int(NetStream& s, T& v) {
	if (s.out) {
		for (size_t i = 0; i < sizeof(T); i++) {
			s.out->push_back((uint8_t) (v >> (8 * i)));
		}
		return;
	}
	if (s.failed || s.size - s.pos < sizeof(T)) {
		s.failed = true;
		v = 0;
		return;
	}
	uint64_t value = 0;
	for (size_t i = 0; i < sizeof(T); i++) {
		value |= (uint64_t) s.in[s.pos++] << (8 * i);
	}
	v = (T) value;
}

void net_sync(NetStream& s, uint8_t& v)  { _sync_int(s, v); }
void net_sync(NetStream& s, uint16_t& v) { _sync_int(s, v); }
void net_sync(NetStream& s, uint32_t& v) { _sync_int(s, v); }
void net_sync(NetStream& s, uint64_t& v) { _sync_int(s, v); }

void net_sync(NetStream& s, bool& v) {
	uint8_t number = v;
	net_sync(s, number);
	v = number != 0;
}

void net_sync(NetStream& s, double& v) {
	auto bits = std::bit_cast<uint64_t>(v);
	net_sync(s, bits);
	if (s.out) {
		return;
	}
	v = std::bit_cast<double>(bits);
	if (!(std::abs(v) <= NET_TIME_MAX)) { // true for NaN too
		s.failed = true;
		v = 0;
	}
}

void net_sync(NetStream& s, float& v, float max) {
	auto bits = std::bit_cast<uint32_t>(s.out ? clamp(v, -max, max) : v);
	net_sync(s, bits);
	if (s.out) {
		return;
	}
	v = std::bit_cast<float>(bits);
	if (!(std::abs(v) <= max)) { // true for NaN too
		s.failed = true;
		v = 0;
	}
}

void net_sync(NetStream& s, glm::vec3& v, float max) {
	for (int i = 0; i < 3; i++) {
		net_sync(s, v[i], max);
	}
}

template<typename T>
static void _sync_rounded(NetStream& s, float& v, float min, float max) {
	constexpr float STEPS = (T) -1;
	T number = s.out && std::isfinite(v) ? (T) std::lround((clamp(v, min, max) - min) / (max - min) * STEPS) : 0;
	net_sync(s, number);
	if (!s.out) {
		v = min + number / STEPS * (max - min);
	}
}

void net_sync_8(NetStream& s, float& v, float min, float max)  { _sync_rounded<uint8_t>(s, v, min, max); }
void net_sync_16(NetStream& s, float& v, float min, float max) { _sync_rounded<uint16_t>(s, v, min, max); }

void net_sync(NetStream& s, glm::quat& v) {
	for (float* part : {&v.w, &v.x, &v.y, &v.z}) {
		net_sync_16(s, *part, -1, 1);
	}
	if (s.out) {
		return;
	}
	const float length = glm::length(v);
	if (s.failed || length < 0.5f) {
		s.failed = true;
		v = {1, 0, 0, 0};
	} else {
		v = v / length;
	}
}

mu::Str net_text_clean(mu::StrView str, size_t max, mu::StrView fallback) {
	mu::Str out;
	for (const unsigned char c : str.substr(0, max)) {
		if (c >= 0x20 && c < 0x7F) {
			out += (char) c;
		}
	}
	mu::str_trim_spaces(out);
	return out.empty() ? mu::Str(fallback) : out;
}

void net_sync(NetStream& s, mu::Str& v, size_t max) {
	uint8_t length = std::min(v.size(), max);
	net_sync(s, length);
	if (s.out) {
		s.out->insert(s.out->end(), v.begin(), v.begin() + length);
		return;
	}
	v.clear();
	if (s.failed || length > max || s.size - s.pos < length) {
		s.failed = true;
		return;
	}
	v = net_text_clean({(const char*) s.in + s.pos, length}, max);
	s.pos += length;
}

// how many come, at most max. Keeps `v` as long as that, so that a small packet can't ask for much memory.
template<typename T>
static void _sync_count(NetStream& s, mu::Vec<T>& v, int max) {
	uint8_t count = std::min((int) v.size(), max);
	net_sync(s, count);
	if (count > max) {
		s.failed = true;
		count = 0;
	}
	v.resize(count);
}

///////////////////////////// messages /////////////////////////////

void net_sync(NetStream& s, NetRef& v) {
	net_sync_enum(s, v.kind, NetRef::GROUND_OBJECT);
	net_sync(s, v.id);
}

static void _sync_iff(NetStream& s, int& v) {
	uint8_t iff = v & 3;
	net_sync(s, iff);
	v = iff & 3;
}

static void _sync(NetStream& s, AircraftControls& v) {
	net_sync_8(s, v.throttle, 0, 1);
	for (float* stick : {&v.elevator, &v.aileron, &v.rudder}) {
		net_sync_8(s, *stick, -1, 1);
	}
	for (auto* device : {&v.gear, &v.flap, &v.spoiler, &v.variable_wing, &v.nozzle, &v.reverser, &v.bomb_bay, &v.left_door, &v.right_door, &v.rear_door}) {
		net_sync_8(s, device->command, 0, 1);
	}
	uint8_t selector = v.smoke_selector + 1; // SMOKE_ALL is -1
	net_sync(s, selector);
	v.smoke_selector = selector - 1;

	uint8_t bits = 0;
	int bit = 0;
	bool* const flags[] = {&v.afterburner, &v.wheel_brake, &v.lights.nav, &v.lights.beacon, &v.lights.strobe, &v.lights.landing};
	for (const bool* flag : flags) {
		bits |= *flag << bit++;
	}
	net_sync(s, bits);
	bit = 0;
	for (bool* flag : flags) {
		*flag = bits >> bit++ & 1;
	}
}

void net_sync(NetStream& s, NetAircraftState& v) {
	net_sync(s, v.id);
	net_sync(s, v.time);
	net_sync(s, v.position, NET_POSITION_MAX);
	net_sync(s, v.velocity, NET_SPEED_MAX);
	for (int i = 0; i < 3; i++) {
		net_sync_16(s, v.acceleration[i], -NET_ACCEL_MAX, NET_ACCEL_MAX);
		net_sync_16(s, v.angular_velocity[i], -NET_OMEGA_MAX, NET_OMEGA_MAX);
	}
	net_sync(s, v.orientation);
	_sync(s, v.controls);
	net_sync_8(s, v.engine_speed, 0, 1);
	_sync_iff(s, v.iff);
	net_sync(s, v.on_ground);
	net_sync(s, v.smoke_on);
	net_sync(s, v.broken);
	v.broken &= AIRCRAFT_PARTS_ALL;
	net_sync_enum(s, v.weapon, WeaponKind::NONE);
	_sync_count(s, v.turrets, NET_TURRETS_MAX);
	for (auto& turret : v.turrets) {
		net_sync_16(s, turret.x, -RADIANS_MAX, RADIANS_MAX);
		net_sync_16(s, turret.y, -RADIANS_MAX, RADIANS_MAX);
	}
}

void net_sync(NetStream& s, NetAircraft& v) {
	net_sync(s, v.id);
	net_sync(s, v.player);
	net_sync(s, v.token);
	net_sync(s, v.name, NET_FILE_NAME_MAX);
	net_sync(s, v.damage_taken, 1e9f);
	net_sync(s, v.destroyed);
	net_sync(s, v.state);
}

void net_sync(NetStream& s, NetShot& v) {
	net_sync(s, v.id);
	net_sync(s, v.token);
	net_sync(s, v.player);
	net_sync(s, v.shooter);
	net_sync_enum(s, v.kind, WeaponKind::FUEL);
	net_sync(s, v.time);
	net_sync(s, v.position, NET_POSITION_MAX);
	net_sync(s, v.velocity, NET_SPEED_MAX);
	if (v.kind != WeaponKind::GUN) { // there are many rounds
		net_sync(s, v.target);
		net_sync(s, v.orientation);
		net_sync(s, v.speed_max, NET_SPEED_MAX);
		net_sync(s, v.turn_rate, NET_OMEGA_MAX);
		net_sync(s, v.seeker_angle, 4);
	}
}

void net_sync(NetStream& s, NetShotEnd& v) {
	net_sync(s, v.id);
	net_sync(s, v.token);
	net_sync(s, v.player);
	net_sync_enum(s, v.hit, WeaponHit::WATER);
	net_sync(s, v.position, NET_POSITION_MAX);
}

void net_sync(NetStream& s, NetDamage& v) {
	net_sync(s, v.target);
	net_sync(s, v.attacker);
	net_sync(s, v.taken, 1e9f);
	net_sync(s, v.destroyed);
	net_sync_enum(s, v.cause, DamageCause::WEAPON);
	net_sync(s, v.position, NET_POSITION_MAX);
}

void net_sync(NetStream& s, NetLoadout& v) {
	net_sync(s, v.id);
	_sync_count(s, v.items, NET_HARDPOINTS_MAX);
	for (auto& item : v.items) {
		net_sync_enum(s, item.kind, WeaponKind::NONE);
		net_sync(s, item.count);
	}
}

void net_sync(NetStream& s, NetWelcome& v) {
	net_sync(s, v.player);
	net_sync(s, v.time);
	net_sync(s, v.scenery, NET_FILE_NAME_MAX);
	net_sync(s, v.scenery_hash);
	net_sync(s, v.is_realistic);
	net_sync(s, v.is_one_team);
	_sync_iff(s, v.iff);
}

void net_sync(NetStream& s, NetEnvironment& v) {
	net_sync(s, v.wind, 200);
	net_sync(s, v.hour, 24);
	s.failed |= v.hour < 0;
	net_sync(s, v.visibility, 1e7f);
	net_sync(s, v.turbulence, 100);
	_sync_count(s, v.clouds, NET_CLOUDS_MAX);
	for (auto& layer : v.clouds) {
		net_sync(s, layer.coverage, 1);
		net_sync(s, layer.bottom, 1e6f);
		net_sync(s, layer.top, 1e6f);
	}
	for (bool* rule : {&v.handle_collision, &v.mid_air_collision, &v.no_tail_strike, &v.can_land_anywhere, &v.overstress}) {
		net_sync(s, *rule);
	}
	net_sync(s, v.radar_altitude_min, 1e6f);
	// the others may be negative
	v.visibility = std::max(v.visibility, 1.0f);
	v.turbulence = std::max(v.turbulence, 0.0f);
}

void net_sync(NetStream& s, mu::Vec<NetPlayer>& v) {
	_sync_count(s, v, NET_PLAYERS_MAX);
	for (auto& player : v) {
		net_sync(s, player.id);
		net_sync(s, player.name, NET_NAME_MAX);
		_sync_iff(s, player.iff);
		net_sync(s, player.aircraft);
		net_sync(s, player.ping);
		net_sync(s, player.kills);
		net_sync(s, player.deaths);
	}
}

void net_sync(NetStream& s, NetChat& v) {
	net_sync(s, v.from, NET_NAME_MAX);
	net_sync(s, v.text, NET_CHAT_MAX);
}

void net_sync(NetStream& s, NetGroundPose& v) {
	net_sync(s, v.index);
	net_sync(s, v.position, NET_POSITION_MAX);
	net_sync(s, v.front, 1);
	net_sync(s, v.speed, NET_SPEED_MAX);
	net_sync(s, v.path_next);
}

void net_sync(NetStream& s, NetGroundObj& v) {
	net_sync(s, v.index);
	net_sync(s, v.name, NET_FILE_NAME_MAX);
	net_sync(s, v.tag, NET_FILE_NAME_MAX);
	_sync_iff(s, v.iff);
	net_sync(s, v.position, NET_POSITION_MAX);
	net_sync(s, v.orientation);
}

void net_sync(NetStream& s, NetClearings& v) {
	_sync_count(s, v, NET_CLEARINGS_MAX);
	for (auto& clearing : v) {
		for (float* place : {&clearing.a.x, &clearing.a.y, &clearing.b.x, &clearing.b.y}) {
			net_sync(s, *place, NET_POSITION_MAX);
		}
		net_sync(s, clearing.radius, NET_CLEARING_RADIUS_MAX);
	}
}
