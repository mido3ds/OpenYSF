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
	// Only the newest shipped files know IFLR. Where a file says nothing about flares, the aircraft keeps its own: against the
	// missiles of ships nobody lives long without them.
	const bool says_flares = std::any_of(loadout.items.begin(), loadout.items.end(), [](const auto& item) { return item.name == "IFLR" || item.name == "FLR"; });
	if (loadout.unloads && !says_flares && weapons.flares > 0) {
		items.push_back({.name = "IFLR", .count = weapons.flares});
	}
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

static StartInfo _start_of(mu::StrView scenery, const mu::Vec<StartInfo>& starts, const MissionAircraft& self, int index) {
	StartInfo start { .landing_gear_is_out = !self.speed || *self.speed == 0 };
	const auto it = std::find_if(starts.begin(), starts.end(), [&self](const auto& other) { return other.name == self.start; });
	if (it != starts.end()) {
		start = *it;
	} else if (!self.start.empty() || !self.position) {
		mu::log_warning("'{}' has no start '{}' for '{}'", scenery, self.start, self.name);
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

static void _load_at_start(const Mission& mission, const MissionAircraft& data, const StartInfo& start, bool is_realistic, Aircraft& aircraft) {
	aircraft_set_start(aircraft, start);
	aircraft.iff = data.iff; // not of the start
	aircraft.tag = data.tag;
	aircraft_load(aircraft, is_realistic);
	_load(mission, data.loadout, aircraft);
}

static MissionRun::Crew _place(World& world, const Mission& mission, int index) {
	const auto& data = mission.aircrafts[index];
	const auto it = world.aircraft_templates.find(data.name);
	if (it == world.aircraft_templates.end()) {
		mu::log_warning("'{}' has a '{}', which isn't there, ignore it", mission.title, data.name);
		return {};
	}
	auto& aircraft = aircraft_add(world, it->second);
	_load_at_start(mission, data, _start_of(mission.scenery, world.scenery.start_infos, data, index), world.is_realistic, aircraft);
	aircraft.pilot.ignores_radio = data.ignores_radio;
	aircraft.pilot.home = data.home;
	if (data.is_player) {
		world.camera.aircraft = &aircraft;
	}
	return {.id = aircraft.id, .base = aircraft.translation, .intention_time = world.sim.time};
}

// index in Mission::aircrafts, the last one if a file has more, -1 if it has none
static int _player_of(const Mission& self) {
	int player = -1;
	for (size_t i = 0; i < self.aircrafts.size(); i++) {
		player = self.aircrafts[i].is_player ? i : player;
	}
	return player;
}

bool mission_player_load(const World& world, const Mission& mission, Aircraft& out) {
	const int player = _player_of(mission);
	if (player == -1 || !mission_why_not_flown(world, mission).empty()) {
		return false;
	}
	const auto& data = mission.aircrafts[player];
	const auto starts = start_info_from_stp_file(world.scenery_templates.at(mission.scenery).stp);
	out = aircraft_new(world.aircraft_templates.at(data.name));
	_load_at_start(mission, data, _start_of(mission.scenery, starts, data, player), world.settings.realistic_flight, out);
	return true;
}

mu::Str mission_why_not_flown(const World& world, const Mission& mission) {
	if (!world.scenery_templates.contains(mission.scenery)) {
		return mu::str_format("You don't have its field '{}'", mission.scenery);
	}
	for (const auto& aircraft : mission.aircrafts) {
		if (aircraft.is_player && !world.aircraft_templates.contains(aircraft.name)) {
			return mu::str_format("You don't have its aircraft '{}'", aircraft.name);
		}
	}
	return {};
}

bool mission_start(World& world, const Mission& mission) {
	if (const auto why_not = mission_why_not_flown(world, mission); !why_not.empty()) {
		mu::log_error("mission '{}': {}", mission.title, why_not);
		return false;
	}

	auto data = mission; // it may be World::mission
	mode_end(world);
	vehicle_leave(world);
	world.mission = MissionRun { .data = std::move(data), .is_running = true, .should_be_placed = true };
	world.scenery.scenery_template = world.scenery_templates.at(world.mission.data.scenery);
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
	world.flight_result.record = record_of_mission(mission.file_path);
	for (Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
		if (!mission.has_scenery_ground_objs) {
			field->gobs.clear();
		}
		for (auto& gob : field->gobs) {
			if (const int iff = mission.scenery_iff.value_or(gob.iff); iff != gob.iff) {
				gob.iff = iff;
				gob.scenery_index = -1; // the scenery of others doesn't have it like that
			}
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

bool mission_may_respawn(const World& world) {
	const auto& self = world.mission;
	return !self.is_running || self.data.can_continue || (world.flight_result.outcome != FlightOutcome::NONE && !self.player_is_lost);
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

static bool _is_enemy_in_the_air(const Aircraft& self, int iff) {
	return self.iff != iff && !self.is_traffic && self.visible && !self.damage.destroyed && !aircraft_on_ground(self);
}

// index of the nearest enemy to a place, -1 if there is none
static int _nearest_enemy(const World& world, const glm::vec3& pos, int iff, float& distance) {
	int found = -1;
	distance = INFINITY;
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (const float d = glm::distance(other.translation, pos); d < distance && _is_enemy_in_the_air(other, iff)) {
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

static bool _go_to(const MissionIntention& self, MissionRun::Crew& crew, Aircraft& aircraft) {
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
	const auto wanted = other.translation + pilot_formation_offset(other, place);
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
	_nearest_enemy(world, aircraft.translation, aircraft.iff, distance);
	const int target = self.target.empty() ? -1 : _find_by_tag(world, self.target); // -1 -> whoever is near
	if (target != -1) {
		distance = glm::distance(world.aircrafts[target].translation, aircraft.translation);
	} else if (!self.target.empty() && crew.has_begun) {
		return true; // shot down, maybe by somebody else before this one began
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
		_give_order(self, crew, aircraft, {.task = PilotTask::DOGFIGHT, .target = target == -1 ? 0 : world.aircrafts[target].id});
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
	case MissionIntentionKind::GO_TO:         is_done = _go_to(self, crew, aircraft); break;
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
	return {}; // it does nothing in a Release build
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

mu::Vec<MissionGoal> mission_goals(const World& world, const Mission& mission) {
	const int player = _player_of(mission);
	if (!mission.goals.empty() || mission.title.empty() || player == -1) {
		return mission.goals;
	}
	const bool has_enemy = std::any_of(mission.aircrafts.begin(), mission.aircrafts.end(), [&](const auto& other) {
		return other.iff != mission.aircrafts[player].iff && world.aircraft_templates.contains(other.name);
	});
	return has_enemy ? mu::Vec<MissionGoal>{{.kind = MissionGoalKind::DESTROY_ALL_AIR}} : mu::Vec<MissionGoal>{};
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
	return {}; // it does nothing in a Release build
}

// or the end of a flight without goals, which can only be lost
static void _goals_update(World& world) {
	auto& self = world.mission;
	const auto& goals = self.data.goals;
	const int player = _player_of(self.data); // in crews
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
			flight_finish(world, FlightOutcome::FAILURE, mission_goal_text(goals[i]));
			return;
		}
		// it isn't undone, for example when the aircraft that had to land takes off again
		if (state == MissionGoalState::DONE && self.goals[i] != state) {
			self.goals[i] = state;
			mu::log_info("done: {}", mission_goal_text(goals[i]));
		}
	}

	const int index = player == -1 ? -1 : world_find_aircraft(world, self.crews[player].id);
	if (!goals.empty() && !is_pending(is_not_landing) && !is_pending(_is_landing)) {
		flight_finish(world, FlightOutcome::SUCCESS, {});
	} else if (player != -1 && (index == -1 || world.aircrafts[index].damage.destroyed) && !self.data.can_continue) {
		const bool by_weapon = index != -1 && world.aircrafts[index].damage.cause == DamageCause::WEAPON;
		self.player_is_lost = true;
		flight_finish(world, FlightOutcome::FAILURE, by_weapon ? "YOU WERE SHOT DOWN" : "YOU CRASHED");
	} else if (had_to_do && !is_pending(is_not_landing)) {
		for (const auto& goal : goals) {
			if (_is_landing(goal.kind)) {
				net_message_show(world, mu::str_tmpf("WELL DONE, NOW {}", mission_goal_text(goal)), 15);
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
			net_message_show(world, lines[self.next_text], SECONDS);
			i++;
		}
	}
	self.text_time = self.next_text < (int) lines.size() ? world.sim.time + SECONDS : INFINITY;
}

Environment mission_environment(const Mission& mission) {
	Environment out { .hour = mission.night ? 0.0f : 12.0f, .clouds = mission.clouds };
	out.visibility = mission.visibility.value_or(out.visibility);
	return out;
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

		world.environment = mission_environment(mission);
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
		self.data.goals = mission_goals(world, mission);
		self.goals.assign(mission.goals.size(), MissionGoalState::PENDING);
	}

	void mission_update(World& world) {
		DEF_SYSTEM

		auto& self = world.mission;
		auto& result = world.flight_result;
		if (const int player = player_index(world); player != -1 && result.outcome == FlightOutcome::NONE) {
			const auto& kills = world.aircrafts[player].weapons.kills;
			result.kills = {kills.aircraft, kills.ground_objs};
			result.time = world.sim.time - self.start_time;
			if (self.is_running) {
				result.score = flight_score(result);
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
		if (looks_now && result.outcome == FlightOutcome::NONE) {
			_goals_update(world);
		}
	}

} // namespace sys

///////////////////////////// save /////////////////////////////

// see transformation_matrix()
static glm::vec3 _rotation_of(const glm::quat& orientation) {
	const auto attitude = attitude_from_orientation(orientation);
	return glm::radians(glm::vec3{-attitude.heading, attitude.pitch, -attitude.bank});
}

// A start is where the aircraft flies to, the nose gets its angle of attack when it's loaded, see aircraft_begin_in_the_air().
static void _save_flight_direction(const Aircraft& self, MissionAircraft& out) {
	const bool hovers = self.rotor.exists || (self.has.nozzle && self.controls.nozzle.actual > 0.5f);
	const auto velocity = hovers ? self.velocity : self.velocity - self.wind;
	const auto front = aircraft_angles(self).front;
	const float ahead = aircraft_on_ground(self) ? 0 : glm::dot(velocity, front);
	constexpr float NEAR = 0.5f, SPEED_MIN = 10; // cosine, m/s: else it hovers, stands or falls somehow
	if (const float speed = glm::length(velocity); speed > SPEED_MIN && ahead > NEAR * speed) {
		out.speed = speed;
		out.attitude = _rotation_of(glm::normalize(glm::quat(front, velocity / speed) * self.orientation));
	} else {
		out.speed = std::max(ahead, 0.0f);
		out.attitude = _rotation_of(self.orientation);
	}
}

// What a pilot does now, for one without an intention of the mission. saved: of all aircraft of the file, in their order
static mu::Vec<MissionIntention> _intentions_of_pilot(const World& world, const Aircraft& self, const mu::Vec<ObjectId>& saved) {
	const auto& pilot = self.pilot;
	const auto& order = pilot.order;
	MissionIntention out { .altitude_min = pilot.altitude_min };
	const int ground_obj = world_find_ground_obj(world, order.target);
	const int leader = std::find(saved.begin(), saved.end(), order.target) - saved.begin();
	float distance;
	if (order.task == PilotTask::DOGFIGHT || (order.task == PilotTask::COVER && _nearest_enemy(world, self.translation, self.iff, distance) != -1)) {
		out.kind = MissionIntentionKind::DOGFIGHT;
		if (pilot.load_max > 0 || pilot.skill < 1) { // files have only the g
			const float allowed = self.crash.load_max / LOAD_BREAKS;
			out.dogfight.load_max = pilot.skill * (pilot.load_max > 0 ? std::min(pilot.load_max, allowed) : allowed);
		}
	} else if ((order.task == PilotTask::COVER || order.task == PilotTask::FORMATION) && leader < (int) saved.size()) {
		out.kind = MissionIntentionKind::FORMATION;
		out.formation.leader = leader;
		out.formation.place = order.position;
	} else if (order.task == PilotTask::GROUND_ATTACK || order.task == PilotTask::BOMBING) {
		out.kind = MissionIntentionKind::GROUND_ATTACK;
		out.target = ground_obj == -1 ? mu::Str() : world.ground_objs[ground_obj].spawn.tag;
		out.bomb_altitude = order.task == PilotTask::BOMBING ? pilot.altitude : 0;
	} else if (order.task == PilotTask::LAND) {
		out.kind = MissionIntentionKind::LAND;
		out.landing[0] = out.landing[1] = 1;
		out.target = order.name;
	} else if (order.task != PilotTask::NONE || !aircraft_on_ground(self)) {
		out.kind = MissionIntentionKind::GO_TO; // and circle there
		out.points = {order.task == PilotTask::GO_TO ? glm::vec3{order.position.x, -pilot.altitude, order.position.z} : self.translation};
	} else {
		return {};
	}
	return {out};
}

// What is left of the intentions of the mission for this one.
static mu::Vec<MissionIntention> _intentions_left(const World& world, int crew_index) {
	const auto& crew = world.mission.crews[crew_index];
	const auto& all = world.mission.data.aircrafts[crew_index].intentions;
	mu::Vec<MissionIntention> left(all.begin() + std::min(crew.intention, (int) all.size()), all.end());
	if (left.empty()) {
		return left;
	}
	auto& now = left[0];
	const auto skip = [&crew](auto& list) { list.erase(list.begin(), list.begin() + std::min(crew.step, (int) list.size())); };
	switch (now.kind) {
	case MissionIntentionKind::GO_TO:
		skip(now.points);
		if (now.points.empty()) {
			left.erase(left.begin());
		}
		break;
	case MissionIntentionKind::FORMATION:
		now.formation.place = crew.has_begun ? crew.order.position : now.formation.place;
		skip(now.formation.transitions);
		break;
	case MissionIntentionKind::DOGFIGHT:
		now.dogfight.wait_secs = std::max(now.dogfight.wait_secs - (float) (world.sim.time - crew.intention_time), 0.0f);
		if (crew.has_begun) {
			now.dogfight.wait_secs = now.dogfight.hold_until = now.dogfight.wait_until = 0;
		}
		break;
	default: break;
	}
	return left;
}

static GroundObjSpawn _ground_obj_saved(const GroundObj& self) {
	auto out = self.spawn;
	out.name = self.ground_obj_template.short_name;
	out.pos = self.translation;
	out.rotation = _rotation_of(glm::quat_cast(glm::mat3(local_euler_angles_matrix(self.angles, {}))));
	if (const auto& motion = self.motion; !motion.path.empty()) { // on from here
		out.path_tag.clear();
		out.mps = false;
		out.path_points = motion.path;
		out.path_is_loop = motion.path_is_loop;
		const auto next = out.path_points.begin() + std::min(motion.path_next, (int) motion.path.size());
		if (motion.path_is_loop) {
			std::rotate(out.path_points.begin(), next, out.path_points.end());
		} else {
			out.path_points.erase(out.path_points.begin(), next);
			if (!out.path_points.empty()) {
				out.path_points.insert(out.path_points.begin(), self.translation);
			}
		}
	}
	return out;
}

static void _keep_what_is_left(const World& world, Mission& out) {
	const auto& self = world.mission;
	const int player = player_index(world);
	const int iff = player == -1 ? 0 : world.aircrafts[player].iff;
	const int primary_lost = std::count_if(world.ground_objs.begin(), world.ground_objs.end(), [iff](const GroundObj& other) {
		return other.spawn.is_primary_target && other.spawn.iff != iff && other.damage.destroyed;
	});
	out.goals.clear();
	for (size_t i = 0; i < self.data.goals.size(); i++) {
		if (i < self.goals.size() && self.goals[i] != MissionGoalState::PENDING) {
			continue; // nobody can do anything about it anymore
		}
		auto goal = self.data.goals[i];
		goal.count -= goal.kind == MissionGoalKind::DESTROY_PRIMARY ? primary_lost : 0; // they aren't in the file
		out.goals.push_back(goal);
	}
	out.events.erase(out.events.begin(), out.events.begin() + self.next_event);
	for (auto& event : out.events) {
		event.time = std::max(event.time - (world.sim.time - self.start_time), 0.0);
	}
}

mu::StrView mission_why_not_saved(const World& world) {
	const auto& mode = world.mode;
	if (mode.is_running && mode.settings.kind != ModeKind::FREE_FLIGHT && mode.settings.kind != ModeKind::AIR_COMBAT) {
		return "Flights with waves, a time limit or a race can't be saved";
	}
	if (world.camera.aircraft == nullptr || world.camera.aircraft->damage.destroyed) {
		return "You have no aircraft that could fly on";
	}
	return "";
}

Mission mission_from_world(const World& world) {
	const auto& self = world.mission;
	Mission out;
	if (self.is_running) {
		out = self.data; // rules, goals and briefing
		_keep_what_is_left(world, out);
	} else if (world.mode.is_running && world.mode.settings.kind == ModeKind::AIR_COMBAT) {
		out.goals = {{.kind = MissionGoalKind::DESTROY_ALL_AIR}};
		out.texts = {{.text = mission_goal_text(out.goals[0])}};
		out.ground_fire = false; // see mode_judge_combat()
	}
	out.scenery = world.scenery.scenery_template.name;
	out.has_scenery_traffic = std::any_of(world.aircrafts.begin(), world.aircrafts.end(), [](const auto& other) { return other.is_traffic; });
	out.night = environment_is_night(world.environment); // shortcut: files only know these two, the hour is lost
	out.visibility = world.environment.visibility;
	out.clouds = world.environment.clouds;
	out.wind = world.wind;

	// all of them, because the format can't leave out one of the scenery
	out.has_scenery_ground_objs = false;
	out.scenery_iff.reset();
	out.ground_objs.clear();
	for (const auto& ground_obj : world.ground_objs) {
		if (!ground_obj.damage.destroyed && !ground_obj.should_be_removed) {
			out.ground_objs.push_back(_ground_obj_saved(ground_obj));
		}
	}

	mu::Vec<ObjectId> ids;
	for (const auto& aircraft : world.aircrafts) {
		if (!aircraft.is_traffic && !aircraft.damage.destroyed) {
			ids.push_back(aircraft.id);
		}
	}
	// index in `out` for an index of the mission, -1 if it's gone
	const auto new_index = [&](int crew) {
		const auto it = crew < 0 || crew >= (int) self.crews.size() ? ids.end() : std::find(ids.begin(), ids.end(), self.crews[crew].id);
		return it == ids.end() ? -1 : (int) (it - ids.begin());
	};

	out.aircrafts.clear();
	for (const ObjectId id : ids) {
		const auto& aircraft = world.aircrafts[world_find_aircraft(world, id)];
		MissionAircraft saved;
		for (size_t i = 0; self.is_running && i < self.crews.size(); i++) {
			if (self.crews[i].id != id) {
				continue;
			}
			saved = self.data.aircrafts[i];
			saved.intentions = _intentions_left(world, i);
			for (auto& intention : saved.intentions) {
				for (int* index : {&intention.formation.leader, &intention.dogfight.partner}) {
					*index = new_index(*index);
				}
				std::erase_if(intention.formation.followers, [&new_index](auto& follower) {
					follower.aircraft = new_index(follower.aircraft);
					return follower.aircraft == -1;
				});
			}
			std::erase_if(saved.intentions, [](const auto& intention) {
				return intention.kind == MissionIntentionKind::FORMATION && intention.formation.leader == -1;
			});
		}
		const auto& weapons = aircraft.weapons;
		saved.name = aircraft.aircraft_template.short_name;
		saved.is_player = &aircraft == world.camera.aircraft;
		if (saved.intentions.empty() && !saved.is_player) {
			saved.intentions = _intentions_of_pilot(world, aircraft, ids);
		}
		saved.iff = aircraft.iff;
		saved.tag = aircraft.tag;
		saved.position = aircraft.translation;
		_save_flight_direction(aircraft, saved);
		saved.landing_gear_is_out = aircraft.controls.gear.command > 0.5f;
		saved.start.clear();
		if (aircraft.deck != -1 && !aircraft.start.carrier.empty()) { // this place goes with the ship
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
		saved.loadout.items.push_back({.name = "IFLR", .count = weapons.flares}); // without any it would get new ones, see _load()
		out.aircrafts.push_back(std::move(saved));
	}
	return out;
}
