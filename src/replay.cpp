// Record the flight and show it again.

#include "world.h"

#include <algorithm>
#include <cstring>
#include <utility>

///////////////////////////// one frame /////////////////////////////

static void _turrets_store(const mu::Vec<Turret>& turrets, ReplayTurret (&out)[REPLAY_TURRETS_MAX]) {
	for (size_t i = 0; i < std::min(turrets.size(), std::size(out)); i++) {
		out[i] = {turrets[i].actual, turrets[i].weapon.rounds};
	}
}

static void _turrets_apply(const ReplayTurret (&states)[REPLAY_TURRETS_MAX], mu::Vec<Turret>& turrets) {
	for (size_t i = 0; i < std::min(turrets.size(), std::size(states)); i++) {
		turrets[i].actual = states[i].actual;
		turrets[i].weapon.rounds = states[i].rounds;
	}
}

static ReplayAircraft _state_of(const World& world, const Aircraft& self) {
	ReplayAircraft out;
	std::memset((void*) &out, 0, sizeof(out)); // what is between the members is compared too
	out.translation = self.translation;
	out.velocity = self.velocity;
	out.acceleration = self.acceleration;
	out.wind = self.wind;
	out.deck_velocity = self.deck_velocity;
	out.orientation = self.orientation;
	out.deck = self.deck == -1 ? 0 : world.ground_objs[self.deck].id;
	out.controls = self.controls;
	out.engine_speed = self.engine.speed_percent;
	out.rotor_speed = self.rotor.speed;
	out.wheel_distance = self.wheel_distance;
	out.load = self.mass.load;
	out.fuel = self.mass.fuel;
	out.forces = self.forces;
	out.damage = self.damage;
	out.carrier_pull = self.carrier_pull;
	_turrets_store(self.turrets, out.turrets);
	out.burning = self.effects.burning;
	out.gun_rounds = self.weapons.gun_rounds;
	out.wreck = self.crash.wreck;
	out.smoke_on = self.weapons.smoke_on;
	out.visible = self.visible;
	return out;
}

static void _apply(const World& world, const ReplayAircraft& state, Aircraft& self) {
	self.translation = state.translation;
	self.velocity = state.velocity;
	self.acceleration = state.acceleration;
	self.wind = state.wind;
	self.deck_velocity = state.deck_velocity;
	self.orientation = state.orientation;
	self.deck = state.deck == 0 ? -1 : world_find_ground_obj(world, state.deck);
	self.controls = state.controls;
	self.engine.speed_percent = state.engine_speed;
	self.rotor.speed = state.rotor_speed;
	self.wheel_distance = state.wheel_distance;
	self.mass.load = state.load;
	self.mass.fuel = state.fuel;
	self.forces = state.forces;
	self.damage = state.damage;
	self.carrier_pull = state.carrier_pull;
	_turrets_apply(state.turrets, self.turrets);
	self.effects.burning = state.burning;
	self.weapons.gun_rounds = state.gun_rounds;
	self.crash.wreck = state.wreck;
	self.weapons.smoke_on = state.smoke_on;
	self.visible = state.visible;
	self.current_aabb = aabb_transform(self.initial_aabb, aircraft_transformation(self));
}

static ReplayGroundObj _state_of(const GroundObj& self) {
	ReplayGroundObj out;
	std::memset((void*) &out, 0, sizeof(out));
	out.translation = self.translation;
	out.angles = self.angles;
	out.speed = self.speed;
	out.wheel_distance = self.wheel_distance;
	out.burning = self.burning;
	out.damage = self.damage;
	_turrets_store(self.turrets, out.turrets);
	out.visible = self.visible;
	return out;
}

static void _apply(const ReplayGroundObj& state, GroundObj& self) {
	self.translation = state.translation;
	self.angles = state.angles;
	self.speed = state.speed;
	self.wheel_distance = state.wheel_distance;
	self.burning = state.burning;
	self.damage = state.damage;
	_turrets_apply(state.turrets, self.turrets);
	self.visible = state.visible;
}

static ReplayProjectile _state_of(const Projectile& self) {
	return {self.position, self.velocity, self.orientation};
}

// t: 0 -> from, 1 -> to. All that hardly moves in 0.05 s stays as in `from`.
static ReplayAircraft _mix(const ReplayAircraft& from, const ReplayAircraft& to, float t) {
	auto out = from;
	out.translation = glm::mix(from.translation, to.translation, t);
	out.velocity = glm::mix(from.velocity, to.velocity, t);
	out.orientation = glm::slerp(from.orientation, to.orientation, t);
	return out;
}

static ReplayGroundObj _mix(const ReplayGroundObj& from, const ReplayGroundObj& to, float t) {
	auto out = from;
	out.translation = glm::mix(from.translation, to.translation, t);
	return out;
}

static ReplayProjectile _mix(const ReplayProjectile& from, const ReplayProjectile& to, float t) {
	return {glm::mix(from.position, to.position, t), glm::mix(from.velocity, to.velocity, t), glm::slerp(from.orientation, to.orientation, t)};
}

static const glm::vec3& _place(const ReplayAircraft& self) { return self.translation; }
static const glm::vec3& _place(const ReplayGroundObj& self) { return self.translation; }
static const glm::vec3& _place(const ReplayProjectile& self) { return self.position; }

constexpr double FRAME = REPLAY_STEPS * SIM_DT;

// False if it wasn't there at that time.
template<typename T>
static bool _state_at(const ReplayTrack<T>& self, double time, T& out) {
	const auto& frames = self.frames;
	constexpr double EPSILON = SIM_DT / 2;
	if (frames.empty() || time < frames.front().time - EPSILON || time > self.last_time + EPSILON) {
		return false;
	}
	const auto next = std::upper_bound(frames.begin(), frames.end(), time, [](double t, const auto& frame) { return t < frame.time; });
	const auto& to = next == frames.end() ? frames.back() : *next;
	const auto& from = next == frames.begin() ? to : *(next - 1);
	const double secs = to.time - from.time;
	constexpr float SPEED_MAX = 3000; // m/s, who is faster was put somewhere else
	const bool jumps = glm::distance(_place(from.state), _place(to.state)) > SPEED_MAX * std::max(secs, FRAME);
	out = secs <= 0 || jumps ? from.state : _mix(from.state, to.state, (time - from.time) / secs);
	return true;
}

// the last one of a list that began before that time
template<typename T>
static const T* _last_before(const mu::Vec<T>& list, double time) {
	const auto next = std::upper_bound(list.begin(), list.end(), time + SIM_DT / 2, [](double t, const auto& item) { return t < item.time; });
	return list.empty() ? nullptr : next == list.begin() ? &list.front() : &*(next - 1);
}

///////////////////////////// record /////////////////////////////

template<typename T>
static void _record(Replay& replay, ReplayTrack<T>& self, const T& state, double time) {
	auto& frames = self.frames;
	const size_t count = frames.size();
	if (frames.empty() || std::memcmp(&frames.back().state, &state, sizeof(T)) != 0) {
		if (!frames.empty() && self.last_time > frames.back().time) {
			frames.push_back({self.last_time, frames.back().state}); // it was still the same then
		}
		frames.push_back({time, state});
	}
	self.last_time = time;
	replay.bytes += (frames.size() - count) * sizeof(frames[0]);
}

// the track of an object that is at that place in the list of the world, a new one if there is none
template<typename Track>
static Track& _track_of(mu::Vec<Track>& tracks, ObjectId id, int index) {
	if (index < (int) tracks.size() && tracks[index].id == id) {
		return tracks[index];
	}
	auto it = std::find_if(tracks.begin(), tracks.end(), [id](const auto& track) { return track.id == id; });
	if (it == tracks.end()) {
		it = tracks.insert(tracks.end(), Track {});
		it->id = id;
	}
	it->index = index;
	return *it;
}

static bool _is_same(const AircraftWeapons& a, const AircraftWeapons& b) {
	return a.flares == b.flares && a.selected == b.selected && std::equal(a.hardpoints.begin(), a.hardpoints.end(), b.hardpoints.begin(), b.hardpoints.end(),
		[](const auto& a, const auto& b) { return a.kind == b.kind && a.count == b.count; });
}

static ReplayWeather _weather_of(const World& world) {
	const auto& [hour, visibility, clouds, turbulence] = world.environment;
	return {.time = world.sim.time, .wind = world.wind, .hour = hour, .visibility = visibility, .turbulence = turbulence, .clouds = clouds};
}

static bool _is_same(const ReplayWeather& a, const ReplayWeather& b) {
	return a.wind == b.wind && a.hour == b.hour && a.visibility == b.visibility && a.turbulence == b.turbulence
		&& std::equal(a.clouds.begin(), a.clouds.end(), b.clouds.begin(), b.clouds.end(),
			[](const auto& a, const auto& b) { return a.coverage == b.coverage && a.bottom == b.bottom && a.top == b.top; });
}

// Everything as it is now, about 0.2 MB each second with 20 aircraft in the air.
static void _record_frame(World& world, double time) {
	auto& self = world.replay;
	if (self.begin < 0) {
		self.begin = time;
	}
	self.end = time;

	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& aircraft = world.aircrafts[i];
		auto& track = _track_of(self.aircrafts, aircraft.id, i);
		if (track.frames.empty()) {
			track.aircraft_template = aircraft.aircraft_template;
			track.tag = aircraft.tag;
			track.iff = aircraft.iff;
		}
		_record(self, track, _state_of(world, aircraft), time);
		if (track.loads.empty() || !_is_same(track.loads.back().weapons, aircraft.weapons)) {
			track.loads.push_back({time, aircraft.weapons});
		}
	}

	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		const auto& ground_obj = world.ground_objs[i];
		auto& track = _track_of(self.ground_objs, ground_obj.id, i);
		if (track.frames.empty()) {
			track.ground_obj_template = ground_obj.ground_obj_template;
			track.spawn = ground_obj.spawn;
		}
		_record(self, track, _state_of(ground_obj), time);
	}

	mu::Map<ObjectId, size_t> flying;
	for (const auto& projectile : world.projectiles) {
		const auto it = self.flying.find(projectile.id);
		const size_t index = it == self.flying.end() ? self.projectiles.size() : it->second;
		if (it == self.flying.end()) {
			auto& track = self.projectiles.emplace_back();
			track.id = projectile.id;
			track.projectile = projectile;
			track.projectile.trail = 0;
			self.bytes += sizeof(track);
		}
		auto& track = self.projectiles[index];
		if (projectile.kind == WeaponKind::GUN && track.frames.size() == 2) {
			track.frames.pop_back(); // bullets fly almost straight
			self.bytes -= sizeof(track.frames[0]);
		}
		_record(self, track, _state_of(projectile), time);
		flying[projectile.id] = index;
	}
	self.flying = std::move(flying);

	if (const auto weather = _weather_of(world); self.weather.empty() || !_is_same(self.weather.back(), weather)) {
		self.weather.push_back(weather);
	}
	const int player = player_index(world);
	const ObjectId player_id = player == -1 ? 0 : world.aircrafts[player].id;
	if (self.players.empty() || self.players.back().id != player_id) {
		self.players.push_back({time, player_id});
	}
	const auto& vehicle = world.vehicle;
	if (const auto* last = self.drivers.empty() ? nullptr : &self.drivers.back().vehicle;
		last == nullptr || last->id != vehicle.id || last->aim != vehicle.aim || last->selected != vehicle.selected
		|| last->throttle != vehicle.throttle || last->brake != vehicle.brake || last->reverse != vehicle.reverse) {
		self.drivers.push_back({time, vehicle});
	}
}

// the older half
static void _forget(Replay& self) {
	self.begin += std::round((self.end - self.begin) / 2 / SIM_DT) * SIM_DT; // events have the times of steps
	const auto forget_tracks = [&self](auto& tracks) {
		std::erase_if(tracks, [&self](const auto& track) { return track.last_time < self.begin; });
		for (auto& track : tracks) {
			// one frame before the begin stays
			auto& frames = track.frames;
			const auto next = std::upper_bound(frames.begin(), frames.end(), self.begin, [](double t, const auto& frame) { return t < frame.time; });
			if (next - frames.begin() > 1) {
				frames.erase(frames.begin(), next - 1);
				frames.shrink_to_fit(); // else the memory stays
			}
			self.bytes += sizeof(track) + frames.size() * sizeof(frames[0]);
		}
	};
	self.bytes = 0;
	forget_tracks(self.aircrafts);
	forget_tracks(self.ground_objs);
	forget_tracks(self.projectiles);
	std::erase_if(self.damage_events, [&self](const auto& record) { return record.event.time < self.begin; });
	std::erase_if(self.weapon_events, [&self](const auto& event) { return event.time < self.begin; });

	self.flying.clear();
	for (size_t i = 0; i < self.projectiles.size(); i++) {
		if (self.projectiles[i].last_time == self.end) {
			self.flying[self.projectiles[i].id] = i;
		}
	}
}

void replay_clear(World& world) {
	world.replay = Replay { .bytes_max = world.replay.bytes_max };
}

///////////////////////////// show /////////////////////////////

// index of an object of the world, or -1
template<typename Track, typename Object>
static int _index_of(Track& self, const mu::Vec<Object>& objects) {
	if (self.index < 0 || self.index >= (int) objects.size() || objects[self.index].id != self.id) {
		self.index = std::find_if(objects.begin(), objects.end(), [&self](const auto& other) { return other.id == self.id; }) - objects.begin();
	}
	return self.index < (int) objects.size() ? self.index : -1;
}

static void _show_weather(World& world, const ReplayWeather& weather) {
	world.environment = {.hour = weather.hour, .visibility = weather.visibility, .clouds = weather.clouds, .turbulence = weather.turbulence};
	world.wind = weather.wind;
}

// 0 -> none, who drives a vehicle has none
static void _view_aircraft(World& world, ObjectId id) {
	const int index = world_find_aircraft(world, id);
	if (index != -1 || id == 0) {
		world.camera.aircraft = id == 0 ? nullptr : &world.aircrafts[index];
	}
}

static void _show(World& world, double time) {
	auto& self = world.replay;
	for (auto& track : self.aircrafts) {
		const int index = _index_of(track, world.aircrafts);
		if (index == -1) {
			continue;
		}
		auto& aircraft = world.aircrafts[index];
		ReplayAircraft state;
		if (_state_at(track, time, state)) {
			aircraft.weapons = _last_before(track.loads, time)->weapons;
			_apply(world, state, aircraft);
		} else {
			aircraft.visible = false;
		}
	}
	for (auto& track : self.ground_objs) {
		const int index = _index_of(track, world.ground_objs);
		if (index == -1) {
			continue;
		}
		if (ReplayGroundObj state; _state_at(track, time, state)) {
			_apply(state, world.ground_objs[index]);
		} else {
			world.ground_objs[index].visible = false;
		}
	}

	mu::Map<ObjectId, uint32_t> trails(mu::memory::tmp()); // they go on
	mu::Map<ObjectId, glm::vec3> places(mu::memory::tmp());
	for (const auto& projectile : world.projectiles) {
		trails[projectile.id] = projectile.trail;
		places[projectile.id] = projectile.position;
	}
	world.projectiles.clear();
	for (const auto& track : self.projectiles) {
		ReplayProjectile state;
		if (!_state_at(track, time, state)) {
			continue;
		}
		auto projectile = track.projectile;
		projectile.position = state.position;
		projectile.velocity = state.velocity;
		projectile.orientation = state.orientation;
		const auto place = places.find(projectile.id);
		projectile.step_start = place == places.end() ? state.position : place->second;
		const auto trail = trails.find(projectile.id);
		projectile.trail = trail == trails.end() ? 0 : trail->second;
		world.projectiles.push_back(projectile);
	}

	if (const auto* weather = _last_before(self.weather, time)) {
		_show_weather(world, *weather);
	}
	const auto is_there = [&world](ObjectId id) {
		const int index = world_find_aircraft(world, id);
		return index != -1 && world.aircrafts[index].visible;
	};
	if (self.viewed != 0 && !is_there(self.viewed)) {
		self.viewed = 0;
	}
	if (self.viewed == 0 && !self.players.empty()) {
		_view_aircraft(world, _last_before(self.players, time)->id);
	}
	if (const auto* driver = _last_before(self.drivers, time)) {
		world.vehicle = driver->vehicle;
	}
	self.time = world.sim.time = time;
}

// Meshes where the objects are. Rendering, the camera and damage of the next steps need it.
static void _place_models(World& world) {
	sys::_aircrafts_animate(world);
	sys::_ground_objs_animate(world);
	for (auto& ground_obj : world.ground_objs) {
		if (ground_obj.visible) {
			const auto transformation = local_euler_angles_matrix(ground_obj.angles, ground_obj.translation);
			ground_obj.current_aabb = aabb_transform(ground_obj.initial_aabb, transformation);
			meshes_transform(ground_obj.model.meshes, transformation);
		}
	}
}

// Go there at once. Smoke that would be there isn't, it comes again when the replay goes on.
static void _jump(World& world, double time) {
	effects_clear(world);
	_show(world, clamp(time, world.replay.begin, world.replay.end));
}

// what happened in the step that begins at that time, for effects and sounds
static void _repeat_events(World& world, double time) {
	const auto is_now = [time](double event_time) { return std::abs(event_time - time) < SIM_DT / 2; };
	const auto begin_of = [time](const auto& list, auto time_of) {
		return std::partition_point(list.begin(), list.end(), [&](const auto& item) { return time_of(item) < time - SIM_DT / 2; });
	};

	const auto& damage = world.replay.damage_events;
	for (auto it = begin_of(damage, [](const auto& record) { return record.event.time; }); it != damage.end() && is_now(it->event.time); it++) {
		auto event = it->event;
		event.index = event.is_aircraft ? world_find_aircraft(world, it->id) : world_find_ground_obj(world, it->id);
		event.time = world.sim.time;
		if (event.index != -1) {
			world.damage_events.push_back(event);
		}
	}
	const auto& weapons = world.replay.weapon_events;
	for (auto it = begin_of(weapons, [](const auto& event) { return event.time; }); it != weapons.end() && is_now(it->time); it++) {
		world.weapon_events.push_back(*it);
		world.weapon_events.back().time = world.sim.time;
	}
}

void replay_advance(World& world) {
	auto& self = world.replay;
	sim_load(world);
	if (!self.is_on) {
		return;
	}
	sys::collisions_begin_step(world);

	if (self.speed < 0) {
		_jump(world, self.time + self.speed * SIM_DT);
	}
	for (int i = 0; i < self.speed && self.time < self.end; i++) {
		// same order as in the simulation: what a step does has the time when it began
		const double time = self.time, next = std::min(time + SIM_DT, self.end);
		_show(world, next);
		world.sim.time = time;
		_repeat_events(world, time);
		sys::effects_update(world);
		world.sim.time = next;
	}
	if ((self.speed < 0 && self.time <= self.begin) || (self.speed > 0 && self.time >= self.end)) {
		self.speed = 0;
	}
	_place_models(world);
	events_clear_once(world.events);
}

// A file only has what changes of the weapons, all else is as it's loaded.
static void _weapons_complete(Aircraft& aircraft, AircraftWeapons& of_file) {
	const auto loaded = aircraft.weapons;
	auto& weapons = aircraft.weapons;
	weapons.selected = of_file.selected;
	weapons.flares = of_file.flares;
	of_file.hardpoints.resize(weapons.hardpoints.size());
	for (size_t i = 0; i < weapons.hardpoints.size(); i++) {
		weapons.hardpoints[i].kind = of_file.hardpoints[i].kind;
		weapons.hardpoints[i].count = of_file.hardpoints[i].count;
		weapons.hardpoints[i].fuel = of_file.hardpoints[i].fuel;
	}
	aircraft_count_weapons(aircraft);
	of_file = std::exchange(weapons, loaded);
}

bool replay_start(World& world) {
	auto& self = world.replay;
	if (self.is_on || self.begin < 0 || world.network.role != NetRole::NONE) {
		return false;
	}
	if (!self.is_of_file) {
		_record_frame(world, world.sim.time);
	}

	auto& live = self.live;
	const int player = player_index(world);
	live = {.paused = world.sim.paused, .time = world.sim.time, .player = player == -1 ? 0 : world.aircrafts[player].id,
		.vehicle = world.vehicle, .messages = std::exchange(world.instruments.messages, {})};
	for (const auto& aircraft : world.aircrafts) {
		auto& track = live.aircrafts.emplace_back();
		track.id = aircraft.id;
		track.frames.push_back({live.time, _state_of(world, aircraft)});
		track.loads.push_back({live.time, aircraft.weapons});
	}
	for (const auto& ground_obj : world.ground_objs) {
		auto& track = live.ground_objs.emplace_back();
		track.id = ground_obj.id;
		track.frames.push_back({live.time, _state_of(ground_obj)});
	}
	live.projectiles = world.projectiles;
	live.weather.push_back(_weather_of(world));

	// those that crashed before the player began again, and what made place for others
	self.added.clear();
	for (const auto& track : self.ground_objs) {
		if (world_find_ground_obj(world, track.id) == -1) {
			auto& ground_obj = world.ground_objs.emplace_back(ground_obj_new(track.ground_obj_template, glm::mat4(1)));
			ground_obj_load(ground_obj);
			ground_obj.id = track.id;
			ground_obj.spawn = track.spawn;
			ground_obj.visible = false;
			self.added.push_back(track.id);
		}
	}
	for (auto& track : self.aircrafts) {
		if (world_find_aircraft(world, track.id) == -1) {
			auto& aircraft = aircraft_add(world, track.aircraft_template);
			aircraft_load(aircraft, world.is_realistic);
			aircraft.id = track.id;
			aircraft.iff = track.iff;
			aircraft.tag = track.tag;
			aircraft.visible = false;
			self.added.push_back(track.id);
			for (size_t i = 0; self.is_of_file && i < track.loads.size(); i++) {
				_weapons_complete(aircraft, track.loads[i].weapons);
			}
		}
	}

	self.is_on = true;
	self.speed = 1;
	self.viewed = 0;
	world.sim.paused = false;
	menus_close(world);
	_jump(world, self.begin);
	sys::collisions_begin_step(world);
	_place_models(world);
	return true;
}

void replay_stop(World& world) {
	auto& self = world.replay;
	if (!self.is_on) {
		return;
	}
	self.is_on = false;

	const auto live = std::move(self.live);
	self.live = {};
	world.sim.time = live.time;
	world.sim.paused = live.paused;
	for (const auto& track : live.aircrafts) {
		if (const int index = world_find_aircraft(world, track.id); index != -1) {
			world.aircrafts[index].weapons = track.loads[0].weapons;
			_apply(world, track.frames[0].state, world.aircrafts[index]);
		}
	}
	for (const auto& track : live.ground_objs) {
		if (const int index = world_find_ground_obj(world, track.id); index != -1) {
			_apply(track.frames[0].state, world.ground_objs[index]);
		}
	}
	world.projectiles = live.projectiles;
	for (auto& projectile : world.projectiles) {
		projectile.trail = 0;
	}
	_show_weather(world, live.weather[0]);
	_view_aircraft(world, live.player);
	world.vehicle = live.vehicle;
	world.instruments.messages = live.messages;
	for (const ObjectId id : self.added) {
		if (const int index = world_find_aircraft(world, id); index != -1) {
			world.aircrafts[index].visible = false;
			world.aircrafts[index].should_be_removed = true;
		} else if (const int index = world_find_ground_obj(world, id); index != -1) {
			world.ground_objs[index].visible = false;
			world.ground_objs[index].should_be_removed = true;
		}
	}
	effects_clear(world);
	sys::collisions_begin_step(world);
	_place_models(world);
	if (self.is_of_file) {
		replay_clear(world); // what comes now belongs to no flight
	}
}

void replay_command(World& world, ReplayCommand command) {
	auto& self = world.replay;
	if (!self.is_on) {
		return;
	}
	const auto jump = [&](double time) {
		_jump(world, time);
		sys::collisions_begin_step(world); // nothing flies there
		_place_models(world);
		self.speed = 0;
	};
	switch (command) {
	case ReplayCommand::PLAY:              self.speed = 1; break;
	case ReplayCommand::PAUSE:             self.speed = 0; break;
	case ReplayCommand::REWIND:            self.speed = -2; break;
	case ReplayCommand::FAST_REWIND:       self.speed = -8; break;
	case ReplayCommand::FAST_FORWARD:      self.speed = 4; break;
	case ReplayCommand::VERY_FAST_FORWARD: self.speed = 16; break;
	case ReplayCommand::TO_BEGIN:          jump(self.begin); break;
	case ReplayCommand::TO_END:            jump(self.end); break;
	case ReplayCommand::NEXT_AIRCRAFT: {
		const int count = world.aircrafts.size();
		const int from = std::max(player_index(world), 0);
		for (int i = 1; i <= count; i++) {
			const auto& other = world.aircrafts[mod(world.events.cycle_backward ? from - i : from + i, count)];
			if (other.visible) {
				self.viewed = other.id;
				_view_aircraft(world, other.id);
				break;
			}
		}
		break;
	}
	}
}

bool replay_takes_key(World& world, SDL_Keycode key) {
	constexpr struct { SDL_Keycode key; ReplayCommand command; } KEYS[] = {
		{SDLK_Z, ReplayCommand::FAST_REWIND},  {SDLK_X, ReplayCommand::REWIND},
		{SDLK_C, ReplayCommand::PLAY},         {SDLK_D, ReplayCommand::PAUSE},
		{SDLK_V, ReplayCommand::FAST_FORWARD}, {SDLK_B, ReplayCommand::VERY_FAST_FORWARD},
		{SDLK_HOME, ReplayCommand::TO_BEGIN},  {SDLK_END, ReplayCommand::TO_END},
		{SDLK_F5, ReplayCommand::NEXT_AIRCRAFT},
	};
	if (!world.replay.is_on) {
		return false;
	}
	for (const auto& [replay_key, command] : KEYS) {
		if (key == replay_key) {
			replay_command(world, command);
			return true;
		}
	}
	return key == SDLK_RETURN || key == SDLK_KP_ENTER; // nobody begins again
}

namespace sys {

	void replay_record(World& world) {
		DEF_SYSTEM

		auto& self = world.replay;
		for (const auto& event : world.damage_events) {
			const int count = event.is_aircraft ? world.aircrafts.size() : world.ground_objs.size();
			if (event.time == world.sim.time && event.index < count) {
				self.damage_events.push_back({event, event.is_aircraft ? world.aircrafts[event.index].id : world.ground_objs[event.index].id});
			}
		}
		for (const auto& event : world.weapon_events) {
			if (event.time == world.sim.time) {
				self.weapon_events.push_back(event);
			}
		}

		if (self.next_frame > 0) {
			self.next_frame--;
			return;
		}
		self.next_frame = REPLAY_STEPS - 1;
		_record_frame(world, world.sim.time + SIM_DT);
		if (self.bytes > self.bytes_max) {
			_forget(self);
		}
	}

} // namespace sys
