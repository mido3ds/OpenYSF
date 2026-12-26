// Recordings as files in a format of our own, because no file of YSFLIGHT that we know has one.
// Whatever is in a file may come from an attacker: reading never leaves the buffer and gives only finite numbers, enums that exist,
// times in their order, and ids that nobody else in this program has. Names are only looked up, they are never a path.

#include "world.h"

#include <algorithm>
#include <bit>
#include <utility>

#include "config.h"
#include "net_codec.h"

constexpr uint32_t REPLAY_MAGIC = 0x5253594F; // "OYSR"
constexpr uint16_t REPLAY_VERSION = 2;        // add 1 when anything in this file changes its meaning
constexpr uint16_t REPLAY_VERSION_OLDEST = 1; // that is still read. 2 has Damage::broken, in a number that was 0 or 1 before

constexpr size_t FILE_TEXT_MAX = 200;
constexpr float NUMBER_MAX = 1e9f;

// The members of something as 32 bits each, in both directions by the same code.
struct ReplayWords {
	bool writes, failed;
	mu::Vec<uint32_t> words;
	size_t pos;
	mu::Map<ObjectId, ObjectId>* ids; // of the file -> ours

	uint32_t next(uint32_t value) {
		if (writes) {
			words.push_back(value);
			return value;
		}
		failed |= pos >= words.size();
		return failed ? 0 : words[pos++];
	}

	void operator()(float& v) {
		const float written = std::isfinite(v) ? clamp(v, -NUMBER_MAX, NUMBER_MAX) : 0;
		v = std::bit_cast<float>(next(std::bit_cast<uint32_t>(written)));
		if (!(std::abs(v) <= NUMBER_MAX)) { // true for NaN too
			failed = true;
			v = 0;
		}
	}
	void operator()(bool& v) { v = next(v) != 0; }
	void operator()(int& v)  { v = (int) next(v); }
	void operator()(glm::vec2& v) { for (int i = 0; i < 2; i++) { (*this)(v[i]); } }
	void operator()(glm::vec3& v) { for (int i = 0; i < 3; i++) { (*this)(v[i]); } }
	void operator()(glm::quat& v) {
		for (int i = 0; i < 4; i++) {
			(*this)(v[i]);
		}
		const float length = glm::length(v);
		v = length > 0.5f && length < 2 ? v / length : glm::quat {1, 0, 0, 0};
	}
	void operator()(ControlDevice& v) { (*this)(v.command); (*this)(v.actual); }

	void number(int& v, int min, int max) {
		(*this)(v);
		v = clamp(v, min, max);
	}
	void id(ObjectId& v) {
		v = next(v);
		if (!writes && v != 0) {
			auto [it, is_new] = ids->try_emplace(v, 0);
			v = it->second = is_new ? object_id_next() : it->second;
		}
	}
	template<typename E>
	void choice(E& v, E last) {
		const auto number = next((uint32_t) v);
		failed |= number > (uint32_t) last;
		v = failed ? E {} : (E) number;
	}
};

///////////////////////////// members /////////////////////////////

static void _members(ReplayWords& s, Damage& v) {
	s(v.strength); s(v.taken);
	const auto state = s.next(v.destroyed | v.broken << 1);
	v.destroyed = state & 1;
	v.broken = (state >> 1) & AIRCRAFT_PARTS_ALL;
	s.choice(v.cause, DamageCause::WEAPON);
}

static void _members(ReplayWords& s, ReplayTurret (&v)[REPLAY_TURRETS_MAX]) {
	for (auto& turret : v) {
		s(turret.actual); s(turret.rounds);
	}
}

static_assert(sizeof(ReplayAircraft) == 404 && sizeof(ReplayGroundObj) == 176, "is there something new in it? Then it belongs into _members() and changes REPLAY_VERSION");

static void _members(ReplayWords& s, ReplayAircraft& v) {
	s(v.translation); s(v.velocity); s(v.acceleration); s(v.wind); s(v.deck_velocity); s(v.orientation); s.id(v.deck);

	auto& c = v.controls;
	s(c.throttle); s(c.afterburner); s(c.elevator); s(c.aileron); s(c.rudder); s(c.trim); s(c.wheel_brake);
	for (auto* device : {&c.gear, &c.flap, &c.spoiler, &c.variable_wing, &c.nozzle, &c.reverser, &c.bomb_bay, &c.left_door, &c.right_door, &c.rear_door, &c.arrester}) {
		s(*device);
	}
	s(c.lights.nav); s(c.lights.beacon); s(c.lights.strobe); s(c.lights.landing); s.number(c.smoke_selector, SMOKE_ALL, 100);

	s(v.engine_speed); s(v.rotor_speed); s(v.wheel_distance); s(v.load); s(v.fuel);
	auto& f = v.forces;
	for (auto* force : {&f.thrust, &f.airlift, &f.drag, &f.weight, &f.side, &f.ground, &f.dynamic, &f.buffet, &f.propeller_pull, &f.propeller_roll}) {
		s(*force);
	}
	_members(s, v.damage);
	auto& pull = v.carrier_pull;
	s.choice(pull.kind, CarrierPull::Kind::WIRE); s.id(pull.ship); s(pull.accel); s(pull.was_ready); s(pull.was_over_wires);
	_members(s, v.turrets);
	s(v.burning); s(v.gun_rounds); s.choice(v.wreck, Wreck::IN_WATER); s(v.smoke_on); s(v.visible);
}

static void _members(ReplayWords& s, ReplayGroundObj& v) {
	s(v.translation); s(v.angles.roll); s(v.angles.pitch); s(v.angles.yaw); s(v.angles.up); s(v.angles.front);
	s(v.speed); s(v.wheel_distance); s(v.burning);
	_members(s, v.damage);
	_members(s, v.turrets);
	s(v.visible);
}

static void _members(ReplayWords& s, ReplayProjectile& v) {
	s(v.position); s(v.velocity); s(v.orientation);
}

static void _members(ReplayWords& s, Projectile& v) {
	s.choice(v.kind, WeaponKind::FUEL); s.id(v.shooter); s.id(v.target); s.id(v.wanted);
	s(v.damage); s(v.blast_radius); s(v.speed_max); s(v.turn_rate); s(v.seeker_angle); s(v.range_left); s(v.secs);
}

static void _members(ReplayWords& s, DamageEvent& v) {
	s.choice(v.kind, DamageEventKind::WRECK_LANDED); s.choice(v.cause, DamageCause::WEAPON); s(v.is_aircraft);
	s(v.position); s(v.velocity); s(v.damage); s.id(v.attacker); s.id(v.target);
}

static void _members(ReplayWords& s, WeaponEvent& v) {
	s.choice(v.kind, WeaponEventKind::EXPLODED); s.choice(v.weapon, WeaponKind::FUEL); s.choice(v.hit, WeaponHit::WATER);
	s.id(v.projectile); s.id(v.shooter); s(v.position); s(v.velocity);
}

static void _members(ReplayWords& s, Vehicle& v) {
	s.id(v.id); s(v.throttle); s(v.brake); s(v.reverse); s(v.steering); s.choice(v.selected, WeaponKind::NONE); s(v.aim);
	s(v.drives); s(v.reverse_speed_max); s(v.accel); s(v.reverse_accel); s(v.brake_accel); s(v.drift_speeds); s(v.seat); s(v.gunner);
}

///////////////////////////// lists /////////////////////////////

struct ReplayStream {
	NetStream bytes;
	double begin;  // of the recording, times are written as steps since then
	mu::Map<ObjectId, ObjectId> ids;
	size_t memory, memory_max; // that all this takes when it's read
};

static bool _writes(const ReplayStream& s) { return s.bytes.out != nullptr; }

// never more items than there are bytes for
template<typename T>
static void _sync_count(ReplayStream& s, mu::Vec<T>& list, size_t bytes_min) {
	uint32_t count = list.size();
	net_sync(s.bytes, count);
	if (_writes(s)) {
		return;
	}
	s.memory += (size_t) count * sizeof(T);
	if (s.bytes.failed || count > (s.bytes.size - s.bytes.pos) / bytes_min || s.memory > s.memory_max) {
		s.bytes.failed = true;
		count = 0;
	}
	list.clear();
	list.resize(count);
}

// not before `last`, which is that time after it
static void _sync_time(ReplayStream& s, double& time, double& last) {
	uint32_t steps = _writes(s) ? std::lround(std::max(time - s.begin, 0.0) / SIM_DT) : 0;
	net_sync(s.bytes, steps);
	if (!_writes(s)) {
		time = steps * (double) SIM_DT;
		s.bytes.failed |= time < last || time > NET_TIME_MAX;
		last = time;
	}
}

// Only what is another number than in `before`: a bit for each, and then those.
template<typename T>
static void _sync_members(ReplayStream& s, T& item, mu::Vec<uint32_t>& before) {
	ReplayWords words { .writes = true, .ids = &s.ids };
	auto copy = item;
	_members(words, copy); // also tells how many there are
	const size_t count = words.words.size();
	before.resize(count);
	for (size_t begin = 0; begin < count; begin += 8) {
		uint8_t changed = 0;
		for (size_t i = begin; _writes(s) && i < std::min(begin + 8, count); i++) {
			changed |= (words.words[i] != before[i]) << (i - begin);
		}
		net_sync(s.bytes, changed);
		for (size_t i = begin; i < std::min(begin + 8, count); i++) {
			if (changed >> (i - begin) & 1) {
				before[i] = _writes(s) ? words.words[i] : 0;
				net_sync(s.bytes, before[i]);
			}
		}
	}
	if (!_writes(s)) {
		words = { .writes = false, .words = before, .ids = &s.ids };
		_members(words, item);
		s.bytes.failed |= words.failed;
	}
}

template<typename T>
static void _sync_item(ReplayStream& s, T& item) {
	mu::Vec<uint32_t> before(mu::memory::tmp());
	_sync_members(s, item, before);
}

static void _sync_id(ReplayStream& s, ObjectId& id) {
	ReplayWords words { .writes = false, .ids = &s.ids };
	words.words.push_back(id);
	net_sync(s.bytes, words.words[0]);
	if (!_writes(s)) {
		words.id(id);
	}
}

static void _sync_number(ReplayStream& s, int& number, int min, int max) {
	uint32_t bits = number;
	net_sync(s.bytes, bits);
	number = clamp((int) bits, min, max);
}

template<typename T>
static void _sync_frames(ReplayStream& s, ReplayTrack<T>& track) {
	_sync_id(s, track.id);
	_sync_count(s, track.frames, 5);
	double last = 0;
	mu::Vec<uint32_t> before(mu::memory::tmp());
	for (auto& frame : track.frames) {
		if (s.bytes.failed) {
			return;
		}
		_sync_time(s, frame.time, last);
		_sync_members(s, frame.state, before);
	}
	_sync_time(s, track.last_time, last);
	s.bytes.failed |= track.frames.empty() || track.id == 0;
}

static void _sync_loads(ReplayStream& s, ReplayAircraftTrack& track) {
	constexpr int MANY = 100000;
	_sync_count(s, track.loads, 13);
	double last = 0;
	for (auto& [time, weapons] : track.loads) {
		_sync_time(s, time, last);
		net_sync_enum(s.bytes, weapons.selected, WeaponKind::NONE);
		_sync_number(s, weapons.flares, 0, MANY);
		_sync_count(s, weapons.hardpoints, 9);
		for (auto& hardpoint : weapons.hardpoints) {
			net_sync_enum(s.bytes, hardpoint.kind, WeaponKind::NONE);
			_sync_number(s, hardpoint.count, 0, 1000);
			net_sync(s.bytes, hardpoint.fuel, NUMBER_MAX);
		}
	}
	s.bytes.failed |= track.loads.empty();
}

static void _sync_replay(ReplayStream& s, Replay& self, mu::Vec<Nature::Clearing>& clearings) {
	double last = 0;
	_sync_time(s, self.end, last);
	if (!_writes(s)) {
		self.begin = 0;
	}

	_sync_count(s, self.aircrafts, 20);
	for (auto& track : self.aircrafts) {
		net_sync(s.bytes, track.aircraft_template.short_name, FILE_TEXT_MAX);
		net_sync(s.bytes, track.tag, FILE_TEXT_MAX);
		_sync_number(s, track.iff, 0, 3);
		_sync_frames(s, track);
		_sync_loads(s, track);
	}
	_sync_count(s, self.ground_objs, 20);
	for (auto& track : self.ground_objs) {
		net_sync(s.bytes, track.ground_obj_template.short_name, FILE_TEXT_MAX);
		net_sync(s.bytes, track.spawn.tag, FILE_TEXT_MAX);
		_sync_number(s, track.spawn.iff, 0, 3);
		net_sync(s.bytes, track.spawn.is_primary_target);
		_sync_frames(s, track);
	}
	_sync_count(s, self.projectiles, 20);
	for (auto& track : self.projectiles) {
		if (s.bytes.failed) {
			return;
		}
		_sync_item(s, track.projectile);
		_sync_frames(s, track);
		track.projectile.id = track.id;
	}

	last = 0;
	_sync_count(s, self.weather, 20);
	for (auto& weather : self.weather) {
		_sync_time(s, weather.time, last);
		net_sync(s.bytes, weather.wind, NET_SPEED_MAX);
		for (auto* number : {&weather.hour, &weather.visibility, &weather.turbulence}) {
			net_sync(s.bytes, *number, NUMBER_MAX);
		}
		weather.visibility = std::max(weather.visibility, 1.0f);
		_sync_count(s, weather.clouds, 12);
		for (auto& layer : weather.clouds) {
			for (auto* number : {&layer.coverage, &layer.bottom, &layer.top}) {
				net_sync(s.bytes, *number, NUMBER_MAX);
			}
		}
	}
	last = 0;
	_sync_count(s, self.players, 8);
	for (auto& player : self.players) {
		_sync_time(s, player.time, last);
		_sync_id(s, player.id);
	}
	last = 0;
	_sync_count(s, self.drivers, 7);
	for (auto& [time, vehicle] : self.drivers) {
		_sync_time(s, time, last);
		_sync_item(s, vehicle);
		_sync_count(s, vehicle.weapons, 1);
		for (auto& weapon : vehicle.weapons) {
			net_sync_enum(s.bytes, weapon, WeaponKind::FUEL);
		}
	}
	last = 0;
	_sync_count(s, self.damage_events, 8);
	for (auto& [event, id] : self.damage_events) {
		_sync_time(s, event.time, last);
		_sync_id(s, id);
		_sync_item(s, event);
	}
	last = 0;
	_sync_count(s, self.weapon_events, 8);
	for (auto& event : self.weapon_events) {
		_sync_time(s, event.time, last);
		_sync_item(s, event);
	}

	_sync_count(s, clearings, 20);
	for (auto& clearing : clearings) {
		for (auto* number : {&clearing.a.x, &clearing.a.y, &clearing.b.x, &clearing.b.y}) {
			net_sync(s.bytes, *number, NET_POSITION_MAX);
		}
		net_sync(s.bytes, clearing.radius, NET_CLEARING_RADIUS_MAX);
	}
}

struct ReplayHeader {
	mu::Str scenery;
	bool is_realistic;
};

static void _sync_header(ReplayStream& s, ReplayHeader& self) {
	uint32_t magic = REPLAY_MAGIC;
	uint16_t version = REPLAY_VERSION;
	net_sync(s.bytes, magic);
	net_sync(s.bytes, version);
	s.bytes.failed |= magic != REPLAY_MAGIC || version < REPLAY_VERSION_OLDEST || version > REPLAY_VERSION;
	net_sync(s.bytes, self.scenery, FILE_TEXT_MAX);
	net_sync(s.bytes, self.is_realistic);
}

///////////////////////////// files /////////////////////////////

mu::Str replay_save(const World& world, mu::StrView path) {
	const auto& replay = world.replay;
	if (replay.begin < 0 || replay.is_on) {
		return "There is no recording of this flight";
	}
	mu::Vec<uint8_t> bytes;
	ReplayStream s { .bytes = net_stream_writer(bytes), .begin = replay.begin };
	ReplayHeader header { .scenery = world.scenery.scenery_template.name, .is_realistic = world.is_realistic };
	_sync_header(s, header);
	// one function writes and reads, so it takes what it could change, but writing doesn't
	auto clearings = world.scenery.nature.clearings;
	_sync_replay(s, const_cast<Replay&>(replay), clearings);
	return config_write_file(path, {(const char*) bytes.data(), bytes.size()});
}

mu::Str replay_open(World& world, mu::StrView path) {
	const auto content = config_read_file(path);
	ReplayStream s { .bytes = net_stream_reader((const uint8_t*) content.data(), content.size()), .memory_max = world.replay.bytes_max };
	ReplayHeader header {};
	Replay replay { .bytes_max = world.replay.bytes_max, .is_of_file = true };
	mu::Vec<Nature::Clearing> clearings;
	_sync_header(s, header);
	if (s.bytes.failed) {
		return "This file is no replay, or one of another version";
	}
	_sync_replay(s, replay, clearings);
	if (s.bytes.failed) {
		return "This replay is damaged";
	}
	if (!world.scenery_templates.contains(header.scenery)) {
		return mu::str_format("You don't have its field '{}'", header.scenery);
	}

	// what isn't there can't be shown
	const auto keep_known = [](auto& tracks, const auto& templates, auto template_of) {
		std::erase_if(tracks, [&](auto& track) {
			auto& wanted = template_of(track);
			const auto it = templates.find(wanted.short_name);
			if (it == templates.end()) {
				mu::log_warning("the replay has a '{}', which you don't have", wanted.short_name);
				return true;
			}
			wanted = it->second;
			return false;
		});
	};
	keep_known(replay.aircrafts, world.aircraft_templates, [](auto& track) -> auto& { return track.aircraft_template; });
	keep_known(replay.ground_objs, world.ground_obj_templates, [](auto& track) -> auto& { return track.ground_obj_template; });

	// its field, without all that begins there
	const bool wanted = std::exchange(world.settings.realistic_flight, header.is_realistic);
	flight_clear(world, header.scenery);
	world.settings.realistic_flight = wanted;
	for (auto& aircraft : world.aircrafts) {
		aircraft.should_be_removed = true;
	}
	for (auto& ground_obj : world.ground_objs) {
		ground_obj.should_be_removed = true;
	}
	world.camera.aircraft = nullptr;
	world.flight_result = {};
	sim_load(world);
	for (const auto& clearing : clearings) {
		nature_clear(world.scenery.nature, clearing.a, clearing.b, clearing.radius);
	}
	world.replay = std::move(replay);
	return replay_start(world) ? mu::Str() : mu::Str("There is nothing in this replay");
}
