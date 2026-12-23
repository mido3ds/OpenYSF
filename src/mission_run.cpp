// Fly World::mission: bring what the file says, give the computer pilots one intention after the other, change the weather
// and judge the goals.

#include "world.h"
#include "pilot_tasks.h"

#include <algorithm>

///////////////////////////// place /////////////////////////////

static bool _is_allowed(const Mission& self, WeaponKind kind) {
	return weapon_is_aam(kind) ? self.allowed.aam : weapon_is_bomb(kind) ? self.allowed.bomb
		: kind == WeaponKind::AGM65 ? self.allowed.agm : kind == WeaponKind::RKT ? self.allowed.rocket : true;
}

// Fuel and weapons of the mission in place of those of the .dat file, without what isn't allowed.
static void _load(const Mission& mission, const MissionLoadout& loadout, Aircraft& aircraft) {
	auto& weapons = aircraft.weapons;

	mu::Vec<MissionLoadout::Item> items;
	if (!loadout.unloads) {
		for (const auto& hardpoint : weapons.hardpoints) {
			if (hardpoint.kind != WeaponKind::NONE && hardpoint.count > 0) {
				items.push_back({
					.name = weapon_spec(hardpoint.kind).name,
					.count = hardpoint.kind == WeaponKind::FUEL ? (int) hardpoint.fuel : hardpoint.count,
				});
			}
		}
		if (weapons.flares > 0) {
			items.push_back({.name = "IFLR", .count = weapons.flares});
		}
	}
	const size_t count = items.size();
	for (const auto& item : loadout.items) {
		if (item.replaces) {
			std::erase_if(items, [&item](const auto& other) { return other.name == item.name; });
		}
		if (item.count > 0) {
			items.push_back(item);
		}
	}
	const size_t forbidden = std::erase_if(items, [&mission](const auto& item) { return !_is_allowed(mission, weapon_kind_find(item.name)); });

	if (loadout.unloads || !loadout.items.empty() || forbidden > 0 || items.size() != count) {
		aircraft_unload_weapons(aircraft);
		for (const auto& item : items) {
			if (const int loaded = aircraft_load_weapon(aircraft, item.name, item.count); loaded < item.count) {
				mu::log_warning("'{}' has only place for {} of {} {}", aircraft.aircraft_template.short_name, loaded, item.count, item.name);
			}
		}
	}
	if (!mission.allowed.gun) {
		weapons.gun_rounds = 0;
	}
	weapons.smoke_oil = loadout.smoke_oil.value_or(weapons.smoke_oil);
	aircraft_count_weapons(aircraft);
	if (loadout.fuel) {
		float capacity = aircraft.mass.fuel;
		datmap_get_floats(aircraft.dat, "WEIGFUEL", {&capacity});
		aircraft.mass.fuel = capacity * *loadout.fuel;
	}
}

static StartInfo _start_of(const World& world, const MissionAircraft& self, int index) {
	const auto& starts = world.scenery.start_infos;
	StartInfo start { .landing_gear_is_out = !self.speed || *self.speed == 0 };
	const auto it = std::find_if(starts.begin(), starts.end(), [&self](const auto& other) { return other.name == self.start; });
	if (it != starts.end()) {
		start = *it;
	} else if (!self.start.empty() || !self.position) {
		mu::log_warning("'{}' has no start '{}' for '{}'", world.scenery.scenery_template.name, self.start, self.name);
		if (!self.position && !starts.empty()) {
			start = starts[index % starts.size()];
		}
	}

	if (self.position) {
		start.position = *self.position;
		start.carrier.clear();
	}
	if (self.attitude) {
		start.attitude = *self.attitude;
	}
	if (self.speed) {
		start.speed = *self.speed;
		if (start.speed > 0 && start.throttle == 0) {
			start.throttle = 0.7f;
		}
	}
	start.landing_gear_is_out = self.landing_gear_is_out.value_or(start.landing_gear_is_out);
	return start;
}

static MissionRun::Crew _place(World& world, const Mission& mission, int index) {
	const auto& data = mission.aircrafts[index];
	const auto it = world.aircraft_templates.find(data.name);
	if (it == world.aircraft_templates.end()) {
		mu::log_warning("'{}' has a '{}', which isn't there, ignore it", mission.title, data.name);
		return {};
	}
	auto& aircraft = aircraft_add(world, it->second);
	aircraft_set_start(aircraft, _start_of(world, data, index));
	aircraft.iff = data.iff; // not of the start
	aircraft.tag = data.tag;
	aircraft_load(aircraft);
	_load(mission, data.loadout, aircraft);
	aircraft.pilot.ignores_radio = data.ignores_radio;
	aircraft.pilot.home = data.home;
	if (data.is_player) {
		world.camera.aircraft = &aircraft;
	}
	return {.id = aircraft.id, .base = aircraft.translation, .intention_time = world.sim.time};
}

bool mission_start(World& world, const Mission& mission) {
	const auto scenery = world.scenery_templates.find(mission.scenery);
	if (scenery == world.scenery_templates.end()) {
		mu::log_error("mission '{}' needs the scenery '{}', which isn't there", mission.title, mission.scenery);
		return false;
	}
	for (const auto& aircraft : mission.aircrafts) {
		if (aircraft.is_player && !world.aircraft_templates.contains(aircraft.name)) {
			mu::log_error("mission '{}' needs the aircraft '{}', which isn't there", mission.title, aircraft.name);
			return false;
		}
	}

	auto data = mission; // it may be World::mission
	world.mission = MissionRun { .data = std::move(data), .is_running = true, .should_be_placed = true };
	world.scenery.scenery_template = scenery->second;
	world.scenery.should_be_loaded = true;
	for (auto& aircraft : world.aircrafts) {
		aircraft.should_be_removed = true;
	}
	return true;
}

void mission_end(World& world) {
	world.mission.is_running = world.mission.should_be_placed = false;
}

void mission_change_scenery(World& world) {
	auto& self = world.mission;
	world.flight_result = {};
	self.start_time = world.sim.time;
	if (!self.should_be_placed) {
		mission_end(world); // it's another flight
		return;
	}
	const auto& mission = self.data;
	for (Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
		if (!mission.has_scenery_ground_objs) {
			field->gobs.clear();
		}
		for (auto& gob : field->gobs) {
			gob.iff = mission.scenery_iff.value_or(gob.iff);
		}
	}
	auto& gobs = world.scenery.root_fld.gobs;
	gobs.insert(gobs.end(), mission.ground_objs.begin(), mission.ground_objs.end());
}

void mission_aircraft_respawned(World& world, ObjectId from, ObjectId to) {
	for (auto& crew : world.mission.crews) {
		if (crew.id == from) {
			crew.id = to;
			crew.has_flown = false;
			crew.should_be_supplied = true; // it isn't loaded yet
		}
		if (crew.order.target == from) {
			crew.order.target = to;
		}
	}
}

bool mission_supply(World& world, int index) {
	const auto& self = world.mission;
	for (size_t i = 0; self.is_running && i < self.crews.size(); i++) {
		const auto& supply = self.data.aircrafts[i].supply;
		if (self.crews[i].id == world.aircrafts[index].id && (supply.fuel || supply.unloads || !supply.items.empty())) {
			_load(self.data, supply, world.aircrafts[index]);
			return true;
		}
	}
	return false;
}

void mission_rules_apply(const World& world, Aircraft& aircraft) {
	if (world.mission.is_running) {
		_load(world.mission.data, {}, aircraft);
	}
}

///////////////////////////// computer pilots /////////////////////////////

static bool _is_enemy_in_the_air(const World& world, const Aircraft& self, int iff) {
	return self.iff != iff && !self.is_traffic && self.visible && !self.damage.destroyed && !aircraft_on_ground(self);
}

// index of the nearest enemy to a place, -1 if there is none
static int _nearest_enemy(const World& world, const glm::vec3& pos, int iff, float& distance) {
	int found = -1;
	distance = INFINITY;
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (const float d = glm::distance(other.translation, pos); d < distance && _is_enemy_in_the_air(world, other, iff)) {
			distance = d;
			found = i;
		}
	}
	return found;
}

// index in World::aircrafts of the one that the mission brought with that tag and that still flies, or -1
static int _find_by_tag(const World& world, mu::StrView tag) {
	const auto& self = world.mission;
	for (size_t i = 0; i < self.crews.size(); i++) {
		const int index = world_find_aircraft(world, self.crews[i].id);
		if (index != -1 && self.data.aircrafts[i].tag == tag && !world.aircrafts[index].damage.destroyed) {
			return index;
		}
	}
	return -1;
}

static void _give_order(const MissionIntention& intention, MissionRun::Crew& crew, Aircraft& aircraft, const PilotOrder& order) {
	aircraft.pilot.load_max = intention.dogfight.load_max;
	aircraft.pilot.altitude_min = intention.altitude_min;
	aircraft.pilot.never_evades = intention.never_evades;
	pilot_command(aircraft, order);
	crew.order = order;
	crew.has_begun = true;
}

static bool _has_another_order(const PilotOrder& ours, const PilotOrder& now) {
	return ours.task != now.task || ours.target != now.target || ours.position != now.position || ours.name != now.name;
}

// All these return true when it's done with the intention.

static bool _go_to(World& world, const MissionIntention& self, MissionRun::Crew& crew, Aircraft& aircraft) {
	const auto& point = self.points[std::min(crew.step, (int) self.points.size() - 1)];
	const auto way = point - aircraft.translation;
	const float turn_radius = pilot_turn_radius(glm::length(aircraft.velocity), HOLDING_BANK);
	if (crew.has_begun && glm::length(glm::vec2(way.x, way.z)) < std::max(1.2f * turn_radius, 500.0f)) {
		crew.step++;
		crew.has_begun = false;
		return crew.step >= (int) self.points.size();
	}
	if (!crew.has_begun) {
		_give_order(self, crew, aircraft, {.task = PilotTask::GO_TO, .position = point, .altitude = -point.y, .speed = self.speed});
	}
	return false;
}

static bool _fly_formation(World& world, const MissionIntention& self, MissionRun::Crew& crew, Aircraft& aircraft) {
	auto& crews = world.mission.crews;
	const auto& formation = self.formation;
	const int leader = formation.leader < (int) crews.size() ? world_find_aircraft(world, crews[formation.leader].id) : -1;
	if (leader == -1 || crews[formation.leader].id == crew.id || world.aircrafts[leader].damage.destroyed) {
		return true;
	}
	const auto& other = world.aircrafts[leader];
	const auto& transitions = formation.transitions;
	const auto place = crew.place.value_or(crew.step == 0 ? formation.place : transitions[crew.step - 1]);

	if (!crew.has_begun) {
		// it takes off after the leader, and not over his head
		constexpr float TAXI_SPEED = 15;
		if (!aircraft_on_ground(aircraft) || !aircraft_on_ground(other) || glm::length(other.velocity - other.deck_velocity) > TAXI_SPEED) {
			_give_order(self, crew, aircraft, {.task = PilotTask::FORMATION, .target = other.id, .position = place});
			aircraft.pilot.returns_to_base = false;
			crew.step_time = world.sim.time;
		}
		return false;
	}
	aircraft.pilot.order.position = crew.order.position = place;

	aircraft.weapons.trigger_smoke = formation.smoke_with_leader && other.weapons.smoke_on;

	// the next place once it was for some seconds where it should be
	constexpr float NEAR = 6, SECONDS = 4;
	const auto front = heading_dir(heading_of(other.velocity));
	const auto wanted = other.translation + place.x * glm::vec3{front.z, 0, -front.x} + glm::vec3{0, place.y, 0} + place.z * front;
	if (aircraft_on_ground(other) || glm::distance(wanted, aircraft.translation) > NEAR) {
		crew.step_time = world.sim.time;
	} else if (world.sim.time - crew.step_time > SECONDS) {
		if (crew.step < (int) transitions.size()) {
			crew.step++;
			crew.step_time = world.sim.time;
		} else {
			for (const auto& follower : formation.followers) {
				if (follower.aircraft < (int) crews.size()) {
					crews[follower.aircraft].place = follower.place;
				}
			}
		}
	}
	return false;
}

// shortcut: the angle of the tail warning radar and the wingman (F) do nothing, pilots see all around and choose the nearest
// enemies. Give both to pilot_combat.cpp when fights need more cunning.
static bool _dogfight(World& world, const MissionIntention& self, MissionRun::Crew& crew, Aircraft& aircraft) {
	const auto& options = self.dogfight;
	float distance;
	int target = _nearest_enemy(world, aircraft.translation, aircraft.iff, distance);
	if (!self.target.empty()) {
		target = _find_by_tag(world, self.target);
		if (target == -1 && crew.has_begun) {
			return true; // shot down
		}
		distance = target == -1 ? INFINITY : glm::distance(world.aircrafts[target].translation, aircraft.translation);
	}

	if (!crew.has_begun) {
		const bool on_ground = aircraft_on_ground(aircraft);
		if (on_ground && (world.sim.time - crew.intention_time < options.wait_secs || (options.wait_until > 0 && distance > options.wait_until))) {
			return false;
		}
		if (!on_ground && options.hold_until > 0 && distance > options.hold_until) {
			if (crew.order.task != PilotTask::CIRCLE) {
				_give_order(self, crew, aircraft, {.task = PilotTask::CIRCLE});
				crew.has_begun = false;
			}
			return false;
		}
		_give_order(self, crew, aircraft, {.task = PilotTask::DOGFIGHT, .target = self.target.empty() ? 0 : world.aircrafts[target].id});
	}
	if (options.give_up_distance > 0 && crew.order.target != 0 && distance > options.give_up_distance) {
		aircraft.pilot.order.target = crew.order.target = 0; // whoever is near
	}
	return false;
}

static bool _attack_ground(World& world, const MissionIntention& self, MissionRun::Crew& crew, Aircraft& aircraft) {
	if (crew.has_begun && (self.target.empty() || world.sim.time < crew.step_time)) {
		return false;
	}
	crew.step_time = world.sim.time + 1;

	ObjectId target = 0; // the first with the tag that is left
	for (const auto& ground_obj : world.ground_objs) {
		if (!self.target.empty() && ground_obj.spawn.tag == self.target && !ground_obj.damage.destroyed) {
			target = ground_obj.id;
			break;
		}
	}
	if (target == 0 && crew.has_begun) {
		return true;
	}
	if (!crew.has_begun || target != crew.order.target) {
		_give_order(self, crew, aircraft, {
			.task = self.bomb_altitude > 0 ? PilotTask::BOMBING : PilotTask::GROUND_ATTACK, .target = target,
			.altitude = self.bomb_altitude, .speed = self.speed,
		});
	}
	return false;
}

// shortcut: RTBFUELTHR and RTBRUNOUT are what every pilot does, see Pilot::returns_to_base. The shipped missions say the same.
static bool _defend(World& world, const MissionIntention& self, MissionRun::Crew& crew, const MissionAircraft& data, int index) {
	auto& aircraft = world.aircrafts[index];
	auto& pilot = aircraft.pilot;
	const auto& options = self.defender;
	const double now = world.sim.time;

	if (pilot.phase == PilotPhase::ARRIVED) { // it had to land, and it's ready again
		pilot = pilot_new({});
		pilot.ignores_radio = data.ignores_radio;
		pilot.home = data.home;
		crew.order = {};
		if (!mission_supply(world, index)) {
			_load(world.mission.data, data.loadout, aircraft);
		}
	}
	if (pilot.lands_by_order || now < crew.step_time) {
		return false;
	}
	crew.step_time = now + 1;

	int in_the_air = 0, fighting = 0;
	bool runway_is_busy = false;
	for (const auto& tag : options.team) {
		if (const int i = _find_by_tag(world, tag); i != -1) {
			const auto& member = world.aircrafts[i];
			in_the_air += member.pilot.order.task != PilotTask::NONE;
			fighting += member.pilot.order.task == PilotTask::DOGFIGHT;
			runway_is_busy = runway_is_busy || (member.pilot.order.task != PilotTask::NONE && aircraft_on_ground(member));
		}
	}

	float distance;
	const int enemy = _nearest_enemy(world, crew.base, aircraft.iff, distance);
	const PilotOrder hold {.task = PilotTask::GO_TO, .position = crew.base, .altitude = options.altitude - crew.base.y};
	if (pilot.order.task == PilotTask::NONE) {
		if (!runway_is_busy && (in_the_air < options.in_the_air || distance < options.alarm_radius)) {
			_give_order(self, crew, aircraft, hold);
		}
	} else if (pilot.order.task == PilotTask::DOGFIGHT) {
		const bool is_tired = options.fight_secs > 0 && now - crew.intention_time > options.fight_secs;
		if (enemy == -1 || is_tired || distance > 1.5f * options.engage_radius) {
			_give_order(self, crew, aircraft, hold);
			crew.intention_time = now;
		}
	} else if (pilot.phase == PilotPhase::FLY && !aircraft_on_ground(aircraft) && fighting < options.engage && distance < options.engage_radius) {
		_give_order(self, crew, aircraft, {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[enemy].id});
		crew.intention_time = now;
	}
	return false;
}

static void _crew_update(World& world, int i) {
	auto& mission = world.mission;
	auto& crew = mission.crews[i];
	const auto& data = mission.data.aircrafts[i];
	const auto& intentions = data.intentions;
	const int index = world_find_aircraft(world, crew.id);
	if (index == -1) {
		return;
	}
	auto& aircraft = world.aircrafts[index];
	if (crew.should_be_supplied) {
		crew.should_be_supplied = false;
		_load(mission.data, data.loadout, aircraft);
	}
	crew.has_flown = crew.has_flown || (!aircraft_on_ground(aircraft) && aircraft.should_be_parked == false && glm::length(aircraft.velocity) > 20);
	if (crew.intention >= (int) intentions.size() || aircraft.damage.destroyed || index == player_index(world)) {
		return;
	}
	const auto& self = intentions[crew.intention];
	const bool is_away = self.kind == MissionIntentionKind::DEFEND && aircraft.pilot.lands_by_order;
	if (_has_another_order(crew.order, aircraft.pilot.order) && !is_away) {
		crew.intention = intentions.size();
		return;
	}
	if (!crew.has_begun && crew.intention == 0 && crew.step == 0) {
		// who comes from far away has nowhere to go back to
		aircraft.pilot.returns_to_base = aircraft_on_ground(aircraft) || !aircraft.pilot.home.empty();
	}

	bool is_done = false;
	switch (self.kind) {
	case MissionIntentionKind::GO_TO:         is_done = _go_to(world, self, crew, aircraft); break;
	case MissionIntentionKind::FORMATION:     is_done = _fly_formation(world, self, crew, aircraft); break;
	case MissionIntentionKind::DOGFIGHT:      is_done = _dogfight(world, self, crew, aircraft); break;
	case MissionIntentionKind::GROUND_ATTACK: is_done = _attack_ground(world, self, crew, aircraft); break;
	case MissionIntentionKind::DEFEND:        is_done = _defend(world, self, crew, data, index); break;
	case MissionIntentionKind::LAND:
		if (!crew.has_begun) {
			_give_order(self, crew, aircraft, {.task = PilotTask::LAND, .name = self.target});
		}
		break;
	}
	if (is_done) {
		// after the last one it goes on with its order
		crew.intention++;
		crew.has_begun = false;
		crew.step = 0;
		crew.step_time = crew.intention_time = world.sim.time;
	}
}

///////////////////////////// controller /////////////////////////////

// Tells the player when to turn and to descend until he is on the ILS.
static void _controller_update(World& world) {
	auto& self = world.mission.controller;
	const int player = player_index(world);
	Runway runway;
	if (world.mission.data.approaches.empty() || self.is_cleared || player == -1 || world.sim.time < self.time) {
		return;
	}
	self.time = world.sim.time + 5;
	const auto& approach = world.mission.data.approaches[0];
	const auto& aircraft = world.aircrafts[player];
	if (aircraft_on_ground(aircraft) || aircraft.damage.destroyed || !runway_find(world, approach.ils, runway)) {
		return;
	}

	constexpr float FINAL = 15000, NEAR = 3000, WIDTH = 6500, TURN = 4000; // metres
	const auto way = aircraft.translation - runway.touchdown;
	const auto right = glm::vec3{runway.dir.z, 0, -runway.dir.x};
	const float before = -glm::dot(way, runway.dir), side = glm::dot(way, right);
	const float track = heading_of(runway.dir);
	if (before > NEAR && before < FINAL + TURN && std::abs(side) < 0.1f * before
		&& std::abs(angle_between(heading_of(aircraft.velocity), track)) < 0.7f) {
		self.is_cleared = true;
		message_show(world, mu::str_tmpf("CLEARED FOR {} APPROACH {}", approach.type, approach.ils), 15);
		return;
	}

	// along the final, or to where it begins, or beside the runway back to there
	const bool is_too_near = before < NEAR || (before < FINAL - TURN && std::abs(side) > TURN);
	const auto to = runway.touchdown - aircraft.translation
		- (is_too_near ? (FINAL + TURN) * runway.dir - std::copysign(WIDTH, side) * right : FINAL * runway.dir);
	const float wanted = !is_too_near && std::abs(side) < TURN
		? pilot_line_track(pilot_flight_state(world, aircraft), aircraft.translation, runway.touchdown, track) : heading_of(to);
	const auto& field = world.scenery.root_fld;
	const int tens = std::lround(glm::degrees(wanted - field.magnetic_variation) / 10);
	const int heading = mod(tens - 1, 36) * 10 + 10; // 10 to 360

	constexpr float FEET = 0.3048f, FAR = 40000;
	const float distance = glm::length(glm::vec2(to.x, to.z));
	const float height = field.base_elevation - runway.touchdown.y + FINAL * std::tan(runway.glide) + (distance > FAR ? 1000 : 0);
	const int altitude = std::ceil(height / FEET / 500) * 500;

	if (std::abs(std::remainder((float) (heading - self.heading), 360.0f)) > 15 || altitude != self.altitude) {
		self.heading = heading;
		self.altitude = altitude;
		message_show(world, mu::str_tmpf("FLY HEADING {:03d}, MAINTAIN {} FEET", heading, altitude), 12);
	}
}

///////////////////////////// goals /////////////////////////////

mu::Str mission_goal_text(const MissionGoal& goal) {
	switch (goal.kind) {
	case MissionGoalKind::DESTROY_GROUND:  return mu::str_format("DESTROY {}", goal.tag);
	case MissionGoalKind::DESTROY_PRIMARY: return mu::str_format("DESTROY {} PRIMARY TARGETS", goal.count);
	case MissionGoalKind::DESTROY_ALL_AIR: return "SHOOT DOWN ALL ENEMIES";
	case MissionGoalKind::DEFEND_GROUND:   return mu::str_format("DEFEND {}", goal.tag);
	case MissionGoalKind::DEFEND_PRIMARY:  return mu::str_format("DEFEND {} PRIMARY TARGETS", goal.count);
	case MissionGoalKind::DEFEND_AIR:      return mu::str_format("ESCORT {}", goal.tag);
	case MissionGoalKind::OTHER_LANDS:     return mu::str_format("{} HAS TO LAND", goal.tag);
	case MissionGoalKind::LAND:            return "LAND AND STOP";
	case MissionGoalKind::LAND_REGION:
	case MissionGoalKind::LAND_CARRIER:    return mu::str_format("LAND ON {} AND STOP", goal.tag);
	}
	mu_unreachable();
}

static bool _is_landing(MissionGoalKind kind) {
	return kind == MissionGoalKind::LAND || kind == MissionGoalKind::LAND_REGION || kind == MissionGoalKind::LAND_CARRIER;
}

// Stands at a place where aircraft land, after it flew. tag: of the airport or of the ship if the kind asks for one
static bool _has_landed(const World& world, const MissionRun::Crew& crew, MissionGoalKind kind, mu::StrView tag) {
	const int index = world_find_aircraft(world, crew.id);
	if (index == -1 || !crew.has_flown) {
		return false;
	}
	const auto& self = world.aircrafts[index];
	if (self.damage.destroyed || !aircraft_on_ground(self) || glm::distance(self.velocity, self.deck_velocity) > 1) {
		return false;
	}
	if (kind == MissionGoalKind::LAND_CARRIER) {
		return self.deck != -1 && world.ground_objs[self.deck].spawn.tag == tag;
	}
	if (kind == MissionGoalKind::LAND_REGION) {
		return std::any_of(world.airports.places.begin(), world.airports.places.end(), [&](const auto& place) {
			const auto way = place.pos - self.translation;
			return place.tag == tag && glm::length(glm::vec2(way.x, way.z)) < place.radius;
		});
	}
	return self.deck != -1 || scenery_surface_at(world.scenery, self.translation.x, self.translation.z).region != FieldID::NONE;
}

static bool _is_defending(MissionGoalKind kind) {
	return kind == MissionGoalKind::DEFEND_GROUND || kind == MissionGoalKind::DEFEND_PRIMARY || kind == MissionGoalKind::DEFEND_AIR;
}

// others_done: for landing all other goals, for defending all that are neither
static MissionGoalState _judge(const World& world, const MissionGoal& goal, int iff, bool others_done) {
	using State = MissionGoalState;
	const auto& self = world.mission;
	const auto done_if = [](bool condition) { return condition ? State::DONE : State::PENDING; };

	int left = 0, destroyed = 0;
	switch (goal.kind) {
	case MissionGoalKind::DESTROY_GROUND:
	case MissionGoalKind::DEFEND_GROUND:
		for (const auto& ground_obj : world.ground_objs) {
			if (ground_obj.spawn.tag == goal.tag) {
				(ground_obj.damage.destroyed ? destroyed : left)++;
			}
		}
		return goal.kind == MissionGoalKind::DESTROY_GROUND ? done_if(left == 0) : destroyed > 0 ? State::FAILED : done_if(others_done);

	case MissionGoalKind::DESTROY_PRIMARY:
	case MissionGoalKind::DEFEND_PRIMARY:
		for (const auto& ground_obj : world.ground_objs) {
			const bool is_ours = ground_obj.spawn.iff == iff;
			if (ground_obj.spawn.is_primary_target && is_ours == (goal.kind == MissionGoalKind::DEFEND_PRIMARY)) {
				(ground_obj.damage.destroyed ? destroyed : left)++;
			}
		}
		if (goal.kind == MissionGoalKind::DESTROY_PRIMARY) {
			return done_if(destroyed >= goal.count || left == 0);
		}
		return destroyed > 0 && left < goal.count ? State::FAILED : done_if(others_done);

	case MissionGoalKind::DESTROY_ALL_AIR:
	case MissionGoalKind::DEFEND_AIR:
	case MissionGoalKind::OTHER_LANDS: {
		bool all_landed = true;
		for (size_t i = 0; i < self.crews.size(); i++) {
			const auto& data = self.data.aircrafts[i];
			if (self.crews[i].id == 0 || (goal.kind == MissionGoalKind::DESTROY_ALL_AIR ? data.iff == iff : data.tag != goal.tag)) {
				continue;
			}
			const int index = world_find_aircraft(world, self.crews[i].id);
			(index == -1 || world.aircrafts[index].damage.destroyed ? destroyed : left)++;
			all_landed = all_landed && _has_landed(world, self.crews[i], MissionGoalKind::LAND, "");
		}
		if (goal.kind == MissionGoalKind::DESTROY_ALL_AIR) {
			return done_if(left == 0);
		}
		return destroyed > 0 ? State::FAILED : done_if(goal.kind == MissionGoalKind::DEFEND_AIR ? others_done : all_landed);
	}

	case MissionGoalKind::LAND:
	case MissionGoalKind::LAND_REGION:
	case MissionGoalKind::LAND_CARRIER:
		for (size_t i = 0; others_done && i < self.crews.size(); i++) {
			if (self.data.aircrafts[i].is_player) {
				return done_if(_has_landed(world, self.crews[i], goal.kind, goal.tag));
			}
		}
		return State::PENDING;
	}
	mu_unreachable();
}

static void _finish(World& world, FlightOutcome outcome, const mu::Str& reason) {
	constexpr int SCORE = 500; // shortcut: all numbers of the score are made up, the manual has none
	auto& result = world.flight_result;
	result.outcome = outcome;
	result.reason = reason;
	const bool success = outcome == FlightOutcome::SUCCESS;
	result.score += success ? SCORE : 0;

	constexpr double SECONDS = 20;
	message_show(world, success ? "MISSION ACCOMPLISHED" : mu::str_tmpf("MISSION FAILED: {}", reason), SECONDS);
	message_show(world, mu::str_tmpf("SCORE {}   AIRCRAFT {}   GROUND {}   TIME {}:{:02d}",
		result.score, result.kills.aircraft, result.kills.ground_objs, (int) result.time / 60, (int) result.time % 60), SECONDS);
	mu::log_info("mission '{}': {} {}", world.mission.data.title, flight_outcome_name(outcome), reason);
}

static void _goals_update(World& world) {
	auto& self = world.mission;
	const auto& goals = self.data.goals;
	int player = -1; // in crews
	for (size_t i = 0; i < self.crews.size(); i++) {
		player = self.data.aircrafts[i].is_player ? i : player;
	}
	const int iff = player == -1 ? 0 : self.data.aircrafts[player].iff;

	const auto is_pending = [&](auto is_of_kind) {
		for (size_t i = 0; i < goals.size(); i++) {
			if (is_of_kind(goals[i].kind) && self.goals[i] != MissionGoalState::DONE) {
				return true;
			}
		}
		return false;
	};
	const auto is_task = [](MissionGoalKind kind) { return !_is_landing(kind) && !_is_defending(kind); };
	const auto is_not_landing = [](MissionGoalKind kind) { return !_is_landing(kind); };

	// who only has to defend something does it until no enemy is left
	const bool only_defends = std::none_of(goals.begin(), goals.end(), [&](const auto& goal) { return is_task(goal.kind); });
	const bool defended = only_defends ? _judge(world, {.kind = MissionGoalKind::DESTROY_ALL_AIR}, iff, false) == MissionGoalState::DONE
		: !is_pending(is_task);

	const bool had_to_do = is_pending(is_not_landing);
	for (size_t i = 0; i < goals.size(); i++) {
		const auto state = _judge(world, goals[i], iff, _is_landing(goals[i].kind) ? !had_to_do : defended);
		if (state == MissionGoalState::FAILED) {
			self.goals[i] = state;
			_finish(world, FlightOutcome::FAILURE, mission_goal_text(goals[i]));
			return;
		}
		// it isn't undone, for example when the aircraft that had to land takes off again
		if (state == MissionGoalState::DONE && self.goals[i] != state) {
			self.goals[i] = state;
			mu::log_info("done: {}", mission_goal_text(goals[i]));
		}
	}

	const int index = player == -1 ? -1 : world_find_aircraft(world, self.crews[player].id);
	if (!is_pending(is_not_landing) && !is_pending(_is_landing)) {
		_finish(world, FlightOutcome::SUCCESS, {});
	} else if (player != -1 && (index == -1 || world.aircrafts[index].damage.destroyed)) {
		_finish(world, FlightOutcome::FAILURE, "YOU CRASHED");
	} else if (had_to_do && !is_pending(is_not_landing)) {
		for (const auto& goal : goals) {
			if (_is_landing(goal.kind)) {
				message_show(world, mu::str_tmpf("WELL DONE, NOW {}", mission_goal_text(goal)), 15);
			}
		}
	}
}

///////////////////////////// the flight /////////////////////////////

static void _events_update(World& world) {
	auto& self = world.mission;
	const auto& events = self.data.events;
	const double time = world.sim.time - self.start_time;
	for (; self.next_event < (int) events.size() && events[self.next_event].time <= time; self.next_event++) {
		const auto& event = events[self.next_event];
		world.environment.visibility = event.visibility.value_or(world.environment.visibility);
		world.environment.clouds = event.clouds.value_or(world.environment.clouds);
	}
}

static void _briefing_update(World& world) {
	auto& self = world.mission;
	constexpr int LINES = 5;
	constexpr double SECONDS = 8;
	if (world.sim.time < self.text_time) {
		return;
	}
	const auto lines = mission_briefing(self.data);
	for (int i = 0; i < LINES && self.next_text < (int) lines.size(); self.next_text++) {
		if (!lines[self.next_text].empty()) {
			message_show(world, lines[self.next_text], SECONDS);
			i++;
		}
	}
	self.text_time = self.next_text < (int) lines.size() ? world.sim.time + SECONDS : INFINITY;
}

namespace sys {

	// the scenery is there, and nobody flies yet
	void mission_load(World& world) {
		DEF_SYSTEM

		auto& self = world.mission;
		if (!self.should_be_placed) {
			return;
		}
		self.should_be_placed = false;
		const auto& mission = self.data;

		world.environment = Environment { .night = mission.night, .clouds = mission.clouds };
		world.environment.visibility = mission.visibility.value_or(world.environment.visibility);
		world.wind = mission.wind.value_or(glm::vec3{});
		world.projectiles.clear();
		world.pilot_menu = {};
		world.instruments.messages.clear();

		for (size_t i = 0; i < mission.aircrafts.size(); i++) {
			self.crews.push_back(_place(world, mission, i));
		}
		if (player_index(world) == -1) {
			mu::log_warning("mission '{}' has no aircraft for the player", mission.title);
		}
		for (const auto& goal : mission.goals) {
			const auto& gobs = world.ground_objs;
			if ((goal.kind == MissionGoalKind::DESTROY_GROUND || goal.kind == MissionGoalKind::DEFEND_GROUND)
				&& std::none_of(gobs.begin(), gobs.end(), [&goal](const auto& gob) { return gob.spawn.tag == goal.tag; })) {
				mu::log_warning("mission '{}' has no '{}'", mission.title, goal.tag);
			}
		}
		self.goals.assign(mission.goals.size(), MissionGoalState::PENDING);
	}

	void mission_update(World& world) {
		DEF_SYSTEM

		constexpr int KILL_SCORE = 100, GROUND_SCORE = 50;
		auto& self = world.mission;
		auto& result = world.flight_result;
		if (const int player = player_index(world); player != -1 && result.outcome == FlightOutcome::NONE) {
			const auto& kills = world.aircrafts[player].weapons.kills;
			result.kills = {kills.aircraft, kills.ground_objs};
			result.time = world.sim.time - self.start_time;
			if (self.is_running) {
				result.score = KILL_SCORE * kills.aircraft + GROUND_SCORE * kills.ground_objs;
			}
		}
		if (!self.is_running) {
			return;
		}

		_events_update(world);
		_briefing_update(world);
		for (size_t i = 0; i < self.crews.size(); i++) {
			_crew_update(world, i);
		}
		_controller_update(world);

		constexpr int STEPS = 15; // the goals have time
		const bool looks_now = (int64_t) std::llround(world.sim.time / SIM_DT) % STEPS == 0;
		if (looks_now && !self.data.goals.empty() && result.outcome == FlightOutcome::NONE) {
			_goals_update(world);
		}
	}

} // namespace sys

///////////////////////////// save /////////////////////////////

Mission mission_from_world(const World& world) {
	const auto& self = world.mission;
	Mission out;
	if (self.is_running) {
		out = self.data; // rules, goals and briefing
	}
	out.scenery = world.scenery.scenery_template.name;
	out.has_scenery_traffic = std::any_of(world.aircrafts.begin(), world.aircrafts.end(), [](const auto& other) { return other.is_traffic; });
	out.night = world.environment.night;
	out.visibility = world.environment.visibility;
	out.clouds = world.environment.clouds;
	out.wind = world.wind;

	out.aircrafts.clear();
	mu::Vec<int> new_indices(self.crews.size(), -1); // of the crews that are left, others refer to them
	for (const auto& aircraft : world.aircrafts) {
		if (aircraft.is_traffic || aircraft.damage.destroyed) {
			continue;
		}
		MissionAircraft saved;
		for (size_t i = 0; self.is_running && i < self.crews.size(); i++) {
			if (self.crews[i].id == aircraft.id) {
				saved = self.data.aircrafts[i];
				auto& intentions = saved.intentions;
				intentions.erase(intentions.begin(), intentions.begin() + self.crews[i].intention);
				new_indices[i] = out.aircrafts.size();
			}
		}
		const auto& weapons = aircraft.weapons;
		const auto attitude = attitude_from_orientation(aircraft.orientation);
		saved.name = aircraft.aircraft_template.short_name;
		saved.is_player = &aircraft == world.camera.aircraft;
		saved.iff = aircraft.iff;
		saved.tag = aircraft.tag;
		saved.position = aircraft.translation;
		saved.attitude = glm::radians(glm::vec3{-attitude.heading, attitude.pitch, -attitude.bank});
		saved.speed = aircraft_on_ground(aircraft) ? 0 : glm::length(aircraft.velocity);
		saved.landing_gear_is_out = aircraft.controls.gear.command > 0.5f;
		saved.start.clear();
		if (aircraft.deck != -1 && !aircraft.start.carrier.empty()) { // ships begin where they did, so it does too
			saved.start = aircraft.start.name;
			saved.position.reset();
			saved.attitude.reset();
		}
		float capacity = 0;
		datmap_get_floats(aircraft.dat, "WEIGFUEL", {&capacity});
		saved.loadout = MissionLoadout { .smoke_oil = weapons.smoke_oil, .unloads = true };
		if (capacity > 0) {
			saved.loadout.fuel = clamp(aircraft.mass.fuel / capacity, 0.0f, 1.0f);
		}
		for (const auto& hardpoint : weapons.hardpoints) {
			if (hardpoint.kind != WeaponKind::NONE && hardpoint.count > 0) {
				saved.loadout.items.push_back({
					.name = weapon_spec(hardpoint.kind).name,
					.count = hardpoint.kind == WeaponKind::FUEL ? (int) hardpoint.fuel : hardpoint.count,
				});
			}
		}
		if (weapons.flares > 0) {
			saved.loadout.items.push_back({.name = "IFLR", .count = weapons.flares});
		}
		out.aircrafts.push_back(std::move(saved));
	}

	for (auto& aircraft : out.aircrafts) {
		for (auto& intention : aircraft.intentions) {
			for (int* index : {&intention.formation.leader, &intention.dogfight.partner}) {
				*index = *index >= 0 && *index < (int) new_indices.size() ? new_indices[*index] : -1;
			}
			std::erase_if(intention.formation.followers, [&new_indices](auto& follower) {
				follower.aircraft = follower.aircraft < (int) new_indices.size() ? new_indices[follower.aircraft] : -1;
				return follower.aircraft == -1;
			});
		}
		std::erase_if(aircraft.intentions, [](const auto& intention) {
			return intention.kind == MissionIntentionKind::FORMATION && intention.formation.leader == -1;
		});
	}
	return out;
}
