// Between the messages of multiplayer and the world: where the aircraft of others are, what they fire and what is hit.

#include "world.h"

#include <algorithm>

constexpr float DT = SIM_DT;

///////////////////////////// aircraft /////////////////////////////

constexpr ControlDevice AircraftControls::* DEVICES[] = {
	&AircraftControls::gear, &AircraftControls::flap, &AircraftControls::spoiler, &AircraftControls::variable_wing,
	&AircraftControls::nozzle, &AircraftControls::reverser, &AircraftControls::bomb_bay, &AircraftControls::left_door,
	&AircraftControls::right_door, &AircraftControls::rear_door, &AircraftControls::arrester,
};

double net_time(const World& world) {
	return world.sim.time + (net_is_client(world.network) ? world.network.client.clock_offset : 0);
}

NetAircraftState net_state_of(const World& world, const Aircraft& self) {
	NetAircraftState out {
		.time = net_time(world),
		.position = self.translation,
		.velocity = self.velocity,
		.acceleration = self.acceleration,
		.angular_velocity = self.angular_velocity,
		.orientation = self.orientation,
		.controls = self.controls,
		.engine_speed = self.engine.speed_percent,
		.iff = self.iff,
		.on_ground = aircraft_on_ground(self),
		.smoke_on = self.weapons.smoke_on,
		.broken = self.damage.broken,
		.weapon = self.weapons.selected,
	};
	for (const auto& turret : self.turrets) {
		out.turrets.push_back(turret.actual);
	}
	return out;
}

NetPose net_state_at(const NetAircraftState& self, double time) {
	constexpr float TURNS = 0.5f; // seconds, nobody turns in the same way for longer
	constexpr float FLIES = 3;    // and then something is wrong
	const float secs = clamp(time - self.time, -0.5, (double) FLIES), turning = std::min(secs, TURNS);

	const float omega = glm::length(self.angular_velocity);
	return NetPose {
		.position = self.position + self.velocity * secs + self.acceleration * (turning * (secs - turning / 2)),
		.velocity = self.velocity + self.acceleration * turning,
		.orientation = omega > 0.0001f
			? glm::normalize(self.orientation * glm::angleAxis(omega * turning, self.angular_velocity / omega)) : self.orientation,
	};
}

static NetPose _pose_shown(const NetPuppet& self, double time) {
	auto pose = net_state_at(self.state, time);
	pose.position += self.position_error;
	pose.orientation = glm::normalize(self.orientation_error * pose.orientation);
	return pose;
}

void net_puppet_receive(World& world, NetPuppet& self, const NetAircraftState& state) {
	constexpr float JUMP = 100; // metres, that isn't an error of the guess
	if (state.time <= self.state.time) {
		return; // overtaken by a newer one
	}
	const double now = net_time(world);
	const auto before = _pose_shown(self, now), after = net_state_at(state, now);
	self.state = state;
	self.position_error = before.position - after.position;
	self.orientation_error = glm::normalize(before.orientation * glm::inverse(after.orientation));
	if (glm::length(self.position_error) > JUMP) {
		self.position_error = {};
		self.orientation_error = {1, 0, 0, 0};
		if (const int i = world_find_aircraft(world, self.aircraft); i != -1 && !world.aircrafts[i].damage.destroyed) {
			auto& aircraft = world.aircrafts[i]; // now, so that nothing on the way there touches it in the next step
			aircraft.translation = after.position;
			aircraft.orientation = after.orientation;
			aircraft.velocity = after.velocity;
			aircraft.step_start = {aircraft.translation, aircraft.velocity, aircraft.orientation};
		}
	}
}

void net_aircraft_advance(World& world, Aircraft& self) {
	constexpr float ERROR_SECS = 0.15f; // until about a third of it is left
	auto& puppets = world.network.puppets;
	const auto it = std::find_if(puppets.begin(), puppets.end(), [&](const NetPuppet& puppet) { return puppet.aircraft == self.id; });
	if (it == puppets.end()) {
		return;
	}
	const auto& state = it->state;

	const float left = std::exp(-DT / ERROR_SECS);
	it->position_error *= left;
	it->orientation_error = glm::normalize(glm::slerp(glm::quat{1, 0, 0, 0}, it->orientation_error, left));

	const auto pose = _pose_shown(*it, net_time(world) + SIM_DT);
	self.translation = pose.position;
	self.velocity = pose.velocity;
	self.orientation = pose.orientation;
	self.acceleration = state.acceleration;
	self.angular_velocity = state.angular_velocity;
	self.wind = wind_around(world, self.translation, {}).middle;
	self.deck = -1; // who simulates it moves it together with the ship
	self.iff = state.iff;

	auto controls = state.controls;
	for (const auto device : DEVICES) {
		(controls.*device).actual = (self.controls.*device).actual;
	}
	self.controls = controls;
	aircraft_controls_advance(self.controls, DT);
	self.engine.speed_percent = state.engine_speed;
	self.damage.broken = self.is_realistic ? state.broken : 0;
	for (size_t i = 0; i < std::min(self.turrets.size(), state.turrets.size()); i++) {
		self.turrets[i].command = state.turrets[i];
		turret_advance(self.turrets[i], DT);
	}

	// what others read: load factor, wheels on the ground, vapor
	const float mass = aircraft_mass_total(self);
	const auto up = self.orientation * glm::vec3{0, -1, 0};
	self.forces.ground = state.on_ground ? mass * GRAVITY : 0;
	self.forces.airlift = state.on_ground ? 0 : mass * glm::dot(state.acceleration - glm::vec3{0, GRAVITY, 0}, up);
	self.crash.was_on_ground = state.on_ground;
	if (state.on_ground) {
		self.wheel_distance += glm::dot(self.velocity, aircraft_angles(self).front) * DT;
	}

	self.weapons.selected = state.weapon;
	self.weapons.smoke_on = self.weapons.trigger_smoke = state.smoke_on;
	self.weapons.smoke_oil = std::max(self.weapons.smoke_oil, 1.0f); // whoever flies it knows how much there is

	self.current_aabb = aabb_transform(self.initial_aabb, aircraft_transformation(self));
}

NetPuppet* net_puppet_find(Network& self, uint32_t net_id) {
	const auto it = std::find_if(self.puppets.begin(), self.puppets.end(), [&](const NetPuppet& puppet) { return puppet.net_id == net_id; });
	return it == self.puppets.end() ? nullptr : &*it;
}

NetPuppet& net_puppet_add(World& world, const AircraftTemplate& aircraft_template, uint32_t net_id, uint8_t player, const NetAircraftState& state) {
	auto& added = aircraft_add(world, aircraft_template);
	const auto id = added.id;
	added.is_remote = true;
	added.has_start = true; // it has its own gear and throttle
	added.translation = state.position; // aircraft that are being loaded are somewhere too
	sim_load(world); // damage and loads that come next need the .dat

	auto& aircraft = world.aircrafts[world_find_aircraft(world, id)];
	aircraft.orientation = state.orientation;
	aircraft.velocity = state.velocity;
	aircraft.iff = state.iff;
	aircraft.step_start = {aircraft.translation, aircraft.velocity, aircraft.orientation};
	aircraft.controls = state.controls;
	for (const auto device : DEVICES) {
		(aircraft.controls.*device).actual = (aircraft.controls.*device).command;
	}
	return world.network.puppets.emplace_back(NetPuppet {
		.aircraft = id,
		.net_id = net_id ? net_id : id,
		.player = player,
		.state = state,
	});
}

void net_puppet_remove(World& world, uint32_t net_id) {
	auto& puppets = world.network.puppets;
	std::erase_if(puppets, [&](const NetPuppet& puppet) {
		if (puppet.net_id != net_id) {
			return false;
		}
		if (const int i = world_find_aircraft(world, puppet.aircraft); i != -1) {
			world.aircrafts[i].should_be_removed = true;
		}
		return true;
	});
}

///////////////////////////// names of things /////////////////////////////

static int _ground_obj_find(const World& world, uint32_t scenery_index) {
	if ((int) scenery_index < 0) {
		return -1;
	}
	const auto is_it = [&](size_t i) { return world.ground_objs[i].scenery_index == (int) scenery_index; };
	if (scenery_index < world.ground_objs.size() && is_it(scenery_index)) {
		return scenery_index;
	}
	for (size_t i = 0; i < world.ground_objs.size(); i++) {
		if (is_it(i)) {
			return i;
		}
	}
	return -1;
}

NetRef net_ref_of(const World& world, ObjectId id) {
	const auto& net = world.network;
	if (id == 0) {
		return {};
	}
	if (const int i = world_find_ground_obj(world, id); i != -1) {
		const int index = world.ground_objs[i].scenery_index;
		return index == -1 ? NetRef {} : NetRef { NetRef::GROUND_OBJECT, (uint32_t) index };
	}
	if (net_is_server(net)) {
		return world_find_aircraft(world, id) == -1 ? NetRef {} : NetRef { NetRef::AIRCRAFT, id };
	}
	if (id == net.client.announced) {
		return net.client.net_id == 0 ? NetRef {} : NetRef { NetRef::AIRCRAFT, net.client.net_id };
	}
	for (const auto& puppet : net.puppets) {
		if (puppet.aircraft == id) {
			return { NetRef::AIRCRAFT, puppet.net_id };
		}
	}
	return {};
}

ObjectId net_ref_find(const World& world, const NetRef& ref) {
	const auto& net = world.network;
	if (ref.kind == NetRef::GROUND_OBJECT) {
		const int i = _ground_obj_find(world, ref.id);
		return i == -1 ? 0 : world.ground_objs[i].id;
	}
	if (ref.kind != NetRef::AIRCRAFT || ref.id == 0) {
		return 0;
	}
	if (net_is_server(net)) {
		return world_find_aircraft(world, ref.id) == -1 ? 0 : ref.id;
	}
	if (ref.id == net.client.net_id) {
		return net.client.announced;
	}
	for (const auto& puppet : net.puppets) {
		if (puppet.net_id == ref.id) {
			return puppet.aircraft;
		}
	}
	return 0;
}

///////////////////////////// damage /////////////////////////////

bool net_may_damage(const World& world, bool is_aircraft, int index, DamageCause cause) {
	const auto& net = world.network;
	if (net.is_applying || (!net_is_server(net) && !net_is_client(net))) {
		return true;
	}
	const bool is_remote = is_aircraft && world.aircrafts[index].is_remote;
	if (net_is_server(net)) {
		return !is_remote || cause == DamageCause::WEAPON;
	}
	return is_aircraft && !is_remote && cause != DamageCause::WEAPON;
}

void net_damage_apply(World& world, const NetDamage& damage) {
	const auto id = net_ref_find(world, damage.target);
	const bool is_aircraft = damage.target.kind == NetRef::AIRCRAFT;
	const int index = is_aircraft ? world_find_aircraft(world, id) : world_find_ground_obj(world, id);
	if (index == -1) {
		return;
	}
	const auto& self = is_aircraft ? world.aircrafts[index].damage : world.ground_objs[index].damage;
	float more = damage.taken - self.taken;
	if (damage.destroyed && damage.taken < self.strength) { // its .dat says something else here
		more = self.strength - self.taken + 0.1f;
	}
	if (!is_aircraft && more > 0) {
		more = std::max(more, world.ground_objs[index].min_damage * 1.001f); // the server had a reason
	}
	world.network.is_applying = true;
	(is_aircraft ? aircraft_damage : ground_obj_damage)(world, index, more, damage.cause, damage.position, net_ref_find(world, damage.attacker));
	world.network.is_applying = false;
}

///////////////////////////// shots /////////////////////////////

// where an event of this frame was in the time of the server. Things have moved when a step ends.
static double _event_time(const World& world, double time) {
	return time + SIM_DT + (net_time(world) - world.sim.time);
}

static glm::quat _orientation_to(const glm::vec3& direction) {
	const auto front = normalize_or_zero(direction);
	if (front == glm::vec3{0, 0, 0}) {
		return {1, 0, 0, 0};
	}
	const glm::vec2 angles {std::atan2(-front.x, front.z), std::asin(clamp(-front.y, -1.0f, 1.0f))};
	return glm::normalize(glm::quat_cast(glm::mat3(transformation_matrix({}, {angles, 0}))));
}

NetShot net_shot_of(const World& world, const WeaponEvent& event) {
	NetShot shot {
		.token = event.projectile,
		.shooter = net_ref_of(world, event.shooter),
		.kind = event.weapon,
		.time = _event_time(world, event.time),
		.position = event.position,
		.velocity = event.velocity,
		.orientation = _orientation_to(event.velocity),
	};
	if (const int i = world_find_projectile(world, event.projectile); i != -1) { // else it has already hit something
		const auto& projectile = world.projectiles[i];
		shot.target = net_ref_of(world, projectile.target);
		shot.orientation = projectile.orientation;
		shot.speed_max = projectile.speed_max;
		shot.turn_rate = projectile.turn_rate;
		shot.seeker_angle = projectile.seeker_angle;
	}
	return shot;
}

// points of a shot that doesn't say it, because whoever sent it may lie
static float _shot_damage(const World& world, int shooter, WeaponKind kind) {
	if (kind != WeaponKind::GUN || shooter == -1) {
		return weapon_spec(kind).damage;
	}
	const auto& self = world.aircrafts[shooter];
	float power = self.weapons.guns.empty() ? 0 : self.weapons.gun_power;
	for (const auto& turret : self.turrets) {
		if (power == 0 && turret.weapon.kind == WeaponKind::GUN) {
			power = turret.weapon.power;
		}
	}
	return power;
}

void net_shot_apply(World& world, const NetShot& shot) {
	constexpr size_t PROJECTILES_MAX = 4096;
	if (world.projectiles.size() >= PROJECTILES_MAX || shot.kind == WeaponKind::SMOKE || shot.kind > WeaponKind::FUEL) {
		return;
	}
	const auto& spec = weapon_spec(shot.kind);
	const bool from_launcher = spec.turn_rate > 0 && shot.speed_max != spec.speed; // on the ground, those fly further
	const auto shooter = net_ref_find(world, shot.shooter), target = net_ref_find(world, shot.target);
	const int shooter_index = world_find_aircraft(world, shooter);

	Projectile self {
		.id = object_id_next(),
		.kind = shot.kind,
		.position = shot.position,
		.velocity = shot.velocity,
		.orientation = shot.kind == WeaponKind::GUN ? _orientation_to(shot.velocity) : shot.orientation,
		.step_start = shot.position,
		.shooter = shooter,
		.target = target,
		.wanted = target,
		.damage = _shot_damage(world, shooter_index, shot.kind),
		.blast_radius = spec.blast_radius,
		.speed_max = shot.speed_max,
		.turn_rate = shot.turn_rate,
		.seeker_angle = shot.seeker_angle,
		.range_left = from_launcher ? 20000 : spec.range > 0 ? spec.range : INFINITY,
	};
	// It left some time ago. Only the server decides if it hit something meanwhile, then it does so in the next step.
	const auto now = shot.position + shot.velocity * (float) clamp(net_time(world) - shot.time, 0.0, 0.5);
	SegmentHit hit;
	if (net_is_server(world.network) && shot.kind != WeaponKind::FLR && world_segment_hit(world, shot.position, now, shooter_index, hit)) {
		self.position = hit.point - normalize_or_zero(shot.velocity);
	} else {
		self.position = now;
	}
	self.step_start = self.position;

	if (shot.kind != WeaponKind::GUN) {
		world.network.shots.push_back({ .projectile = self.id, .id = shot.id ? shot.id : self.id, .token = shot.token, .player = shot.player });
	}
	world.weapon_events.push_back(WeaponEvent {
		.kind = WeaponEventKind::FIRED,
		.weapon = shot.kind,
		.time = world.sim.time,
		.projectile = self.id,
		.shooter = shooter,
		.position = self.position,
		.velocity = self.velocity,
	});
	world.projectiles.push_back(std::move(self));
}

NetLoadout net_loadout_of(const Aircraft& self, uint32_t net_id) {
	NetLoadout loadout { .id = net_id };
	for (const auto& hardpoint : self.weapons.hardpoints) {
		if (loadout.items.size() < NET_HARDPOINTS_MAX) {
			loadout.items.push_back({ .kind = hardpoint.kind, .count = (uint8_t) clamp(hardpoint.count, 0, 255) });
		}
	}
	return loadout;
}

// only for the eyes, and for its radar cross section: whoever flies it says what it fires
void net_loadout_apply(Aircraft& self, const NetLoadout& loadout) {
	auto& hardpoints = self.weapons.hardpoints;
	for (size_t i = 0; i < std::min(hardpoints.size(), loadout.items.size()); i++) {
		hardpoints[i].kind = loadout.items[i].kind;
		hardpoints[i].count = loadout.items[i].count;
	}
	aircraft_count_weapons(self);
}

///////////////////////////// weather and rules /////////////////////////////

NetEnvironment net_environment_of(const World& world) {
	const auto& environment = world.environment;
	const auto& settings = world.settings;
	return NetEnvironment {
		.wind = world.wind,
		.hour = environment.hour,
		.visibility = environment.visibility,
		.turbulence = environment.turbulence,
		.clouds = environment.clouds,
		.handle_collision = settings.handle_collision,
		.mid_air_collision = settings.mid_air_collision,
		.no_tail_strike = settings.no_tail_strike,
		.can_land_anywhere = settings.can_land_anywhere,
		.overstress = settings.overstress,
		.radar_altitude_min = settings.hud.radar_altitude_min,
	};
}

void net_clearings_send(const World& world, NetChannel& channel, size_t& known) {
	const auto& clearings = world.scenery.nature.clearings;
	for (known = std::min(known, clearings.size()); known < clearings.size();) {
		const auto end = std::min(known + NET_CLEARINGS_MAX, clearings.size());
		net_channel_send(channel, NetMessage::CLEARINGS, NetClearings(clearings.begin() + known, clearings.begin() + end));
		known = end;
	}
}

void net_clearings_apply(World& world, const NetClearings& clearings, size_t& known, NetBudget* budget) {
	auto& nature = world.scenery.nature;
	const bool is_all_known = known == nature.clearings.size();
	for (const auto& c : clearings) {
		if (budget == nullptr || net_budget_take(*budget, world.network.time, 5, 500)) {
			nature_clear(nature, c.a, c.b, std::abs(c.radius));
		}
	}
	if (is_all_known) {
		known = nature.clearings.size(); // who sent them has them
	}
}

static void _rules_apply(Settings& settings, const NetEnvironment& environment) {
	settings.handle_collision = environment.handle_collision;
	settings.mid_air_collision = environment.mid_air_collision;
	settings.no_tail_strike = environment.no_tail_strike;
	settings.can_land_anywhere = environment.can_land_anywhere;
	settings.overstress = environment.overstress;
	settings.hud.radar_altitude_min = environment.radar_altitude_min;
}

void net_environment_apply(World& world, const NetEnvironment& environment) {
	world.wind = environment.wind;
	world.environment.hour = environment.hour;
	world.environment.visibility = environment.visibility;
	world.environment.turbulence = environment.turbulence;
	world.environment.clouds = environment.clouds;
	_rules_apply(world.settings, environment);
}

Settings net_settings_of_user(const World& world) {
	auto settings = world.settings;
	if (net_is_client(world.network)) {
		_rules_apply(settings, world.network.client.environment);
		settings.traffic = world.network.client.traffic;
	}
	return settings;
}
