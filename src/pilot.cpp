#include "world.h"
#include "pilot_tasks.h"

#include <algorithm>

constexpr struct { PilotTask task; mu::StrView name; } TASK_NAMES[] = {
	{PilotTask::NONE, "none"}, {PilotTask::CIRCLE, "circle"}, {PilotTask::STRAIGHT, "straight"},
	{PilotTask::HEADING, "heading"}, {PilotTask::GO_TO, "go-to"}, {PilotTask::FLY_OVER, "fly-over"}, {PilotTask::ROUTE, "route"},
	{PilotTask::LAND, "land"}, {PilotTask::FORMATION, "formation"}, {PilotTask::DOGFIGHT, "dogfight"},
	{PilotTask::COVER, "cover"}, {PilotTask::GROUND_ATTACK, "ground-attack"}, {PilotTask::BOMBING, "bombing"},
};

mu::StrView pilot_task_name(PilotTask task) {
	for (const auto& pair : TASK_NAMES) {
		if (pair.task == task) {
			return pair.name;
		}
	}
	return "";
}

PilotTask pilot_task_from_name(mu::StrView name) {
	for (const auto& pair : TASK_NAMES) {
		if (pair.name == name) {
			return pair.task;
		}
	}
	return PilotTask::NONE;
}

mu::StrView pilot_phase_name(PilotPhase phase) {
	switch (phase) {
	case PilotPhase::FLY:       return "fly";
	case PilotPhase::PARKED:    return "parked";
	case PilotPhase::TAXI_OUT:  return "taxi out";
	case PilotPhase::TAKE_OFF:  return "take off";
	case PilotPhase::CLIMB_OUT: return "climb out";
	case PilotPhase::APPROACH:  return "approach";
	case PilotPhase::FINAL:     return "final";
	case PilotPhase::ROLL_OUT:  return "roll out";
	case PilotPhase::TAXI_IN:   return "taxi in";
	case PilotPhase::ARRIVED:   return "arrived";
	}
	mu_unreachable();
	return {}; // it does nothing in a Release build
}

Pilot pilot_new(const PilotOrder& order) {
	return Pilot { .order = order };
}

void pilot_restart(Pilot& self) {
	Pilot fresh = pilot_new(self.order);
	fresh.ignores_radio = self.ignores_radio;
	fresh.returns_to_base = self.returns_to_base;
	self = std::move(fresh);
}

void pilot_set_phase(Pilot& self, PilotPhase phase) {
	self.phase = phase;
	self.phase_time = 0;
}

static bool _is_going_to_fly(PilotPhase phase) {
	return phase == PilotPhase::PARKED || phase == PilotPhase::TAXI_OUT || phase == PilotPhase::TAKE_OFF || phase == PilotPhase::CLIMB_OUT;
}

void pilot_command(Aircraft& self, const PilotOrder& order) {
	auto& pilot = self.pilot;
	const bool goes_on = pilot.order.task != PilotTask::NONE && _is_going_to_fly(pilot.phase) && order.task != PilotTask::NONE;
	pilot.order = order;
	pilot.lands_by_order = false;
	pilot.is_leaving = false;
	pilot.enemy = 0;
	pilot.enemy_time = 0;
	pilot.look_time = pilot.ground_look_time = 0;
	pilot.goes_around_terrain = false;
	pilot.climb_needed = 0;
	pilot.route_next = -1;
	pilot.altitude = order.altitude > 0 ? order.altitude : -self.translation.y;
	pilot.speed = order.speed > 0 ? order.speed : aircraft_airspeed(self);
	pilot.heading = order.task == PilotTask::HEADING ? order.heading : heading_of(aircraft_angles(self).front);
	pilot.turns_left = true;
	if (order.task == PilotTask::GO_TO) {
		pilot.center = order.position;
	} else {
		const auto front = heading_dir(pilot.heading);
		pilot.center = self.translation + glm::vec3{-front.z, 0, front.x} * pilot_turn_radius(std::max(pilot.speed, 50.0f), HOLDING_BANK);
	}
	if (!goes_on) {
		pilot_set_phase(pilot, PilotPhase::FLY);
	}
}

void pilot_disengage(Aircraft& self) {
	auto& controls = self.controls;
	controls.trim = self.rotor.exists ? 0 : clamp(controls.trim + controls.elevator, -1.0f, 1.0f); // a helicopter stops by itself
	controls.elevator = controls.aileron = controls.rudder = 0;
	self.weapons.wanted_target = 0; // who flies now chooses by himself
	self.pilot = pilot_new({});
}

mu::StrView pilot_why_not(const World& world, const Aircraft& self, PilotTask task) {
	if (self.damage.destroyed) {
		return "destroyed";
	}
	if (!self.rotor.exists && (self.maneuver.pitch_input_max <= 0 || self.cl_consts.slope <= 0)) {
		return "no wings";
	}
	if (task == PilotTask::LAND) {
		Runway runway;
		if (!pilot_find_base(world, self, !self.rotor.exists, runway)) {
			return self.rotor.exists ? "no place to land" : "no ILS and long runway";
		}
		if (glm::length(world.wind) > AUTOLAND_WIND_MAX) {
			return "too much wind";
		}
	}
	return "";
}

bool pilot_find_base(const World& world, const Aircraft& self, bool for_autopilot, Runway& runway) {
	const auto pos = self.translation;
	if (for_autopilot) {
		return runway_find_nearest(world, pos, AUTOLAND_RUNWAY_MIN, true, runway);
	}
	if (runway_find_nearest(world, pos, pilot_landing_distance(self, pilot_flight_state(world, self)), false, runway)
		|| runway_find_nearest(world, pos, 0, false, runway)) {
		return true;
	}
	const auto can_stop = [&self](const GroundObj& ship, const Runway& deck) {
		if (self.rotor.exists || (self.hook != glm::vec3{} && !ship.carrier.wires.vertices.empty())) {
			return true;
		}
		float speed = 0;
		datmap_get_floats(self.dat, "REFVLAND", {&speed});
		speed = std::max(speed - glm::dot(deck.velocity, deck.dir), 0.0f);
		return speed * speed / (2 * GRAVITY * std::max(self.brake_coeff, 0.01f)) < deck.after;
	};
	float best = INFINITY;
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		const auto& ship = world.ground_objs[i];
		Runway deck;
		if (const float distance = glm::distance(ship.translation, pos); ship.spawn.iff == self.iff && distance < best
			&& runway_on_ground_obj(world, i, deck) && can_stop(ship, deck)) {
			best = distance;
			runway = deck;
		}
	}
	return best < INFINITY;
}

float pilot_cruise_speed(const Pilot& self, const FlightState& state) {
	const float speed = self.cruise_speed * std::sqrt(air_density_at(0) / state.air_density);
	return std::max(speed, 1.5f * state.stall_speed);
}

// what the .dat file says, once
static void _prepare(const Aircraft& self, Pilot& pilot) {
	if (pilot.fuel_capacity > 0) {
		return;
	}
	// REFVCRUS 480kt, REFACRUS 10000m
	float speed = 0, altitude = 0;
	datmap_get_floats(self.dat, "REFVCRUS", {&speed});
	datmap_get_floats(self.dat, "REFACRUS", {&altitude});
	pilot.cruise_speed = speed * std::sqrt(air_density_at(altitude) / air_density_at(0));
	// REFVLAND 100kt
	datmap_get_floats(self.dat, "REFVLAND", {&pilot.landing_speed});
	pilot.fuel_capacity = std::max(self.mass.fuel, 1.0f);
	datmap_get_floats(self.dat, "WEIGFUEL", {&pilot.fuel_capacity});
	if (pilot.altitude == 0 && pilot.speed == 0) {
		pilot_command(const_cast<Aircraft&>(self), pilot.order);
	}
}

// Slope that brings it `margin` metres over all that is to that heading. Less than 0 if it's higher: so steep that it may go down.
static float _climb_needed(const World& world, const Aircraft& self, float heading, float speed, float margin) {
	float slope = -INFINITY;
	for (const float seconds : {2, 5, 10, 16, 24, 35}) {
		const float distance = seconds * speed;
		const auto pos = self.translation + distance * heading_dir(heading);
		const float ground = -scenery_surface_at(world.scenery, pos.x, pos.z).y;
		const float height = ground + margin + self.translation.y;
		constexpr float LEVEL_OFF = 10; // seconds from there, a valley further away doesn't matter
		if (height > 0 || seconds <= LEVEL_OFF) {
			slope = std::max(slope, height / distance);
		}
	}
	return slope;
}

void pilot_avoid_terrain(const World& world, Aircraft& self, const FlightState& state, Course& course, float margin) {
	auto& pilot = self.pilot;
	constexpr float PERIOD = 0.8f; // the ground costs time
	if (world.sim.time >= pilot.look_time) {
		pilot.look_time = world.sim.time + PERIOD;
		const float speed = std::max(state.ground_speed, 30.0f);
		// what it can climb for half a minute without getting too slow
		const float can = clamp(state.excess, 0.03f, 0.3f);

		pilot.climb_needed = std::max(_climb_needed(world, self, state.track, speed, margin),
			_climb_needed(world, self, course.track, speed, margin));
		pilot.goes_around_terrain = pilot.climb_needed > can;
		if (pilot.goes_around_terrain) {
			float best = INFINITY;
			// the side that it turns to already is better, so it doesn't change its mind all the time
			for (const float turn : {0.0f, 0.4f, -0.4f, 0.8f, -0.8f, 1.3f, -1.3f, 2.0f, -2.0f, 3.1f}) {
				const float heading = state.track + turn;
				const float slope = std::max(_climb_needed(world, self, heading, speed, margin), can)
					+ 0.02f * std::abs(turn) + 0.01f * std::abs(angle_between(heading, course.track));
				if (slope < best) {
					best = slope;
					pilot.detour_heading = heading;
				}
			}
			pilot.climb_needed = can;
		}
	}
	if (pilot.goes_around_terrain) {
		course.track = pilot.detour_heading;
		course.turn = 0;
		course.bank_max = std::max(course.bank_max, 0.8f);
		course.may_use_afterburner = true;
	}
	// who is fast can climb by that alone, even if his thrust isn't enough to stay as fast
	const float climb_max = pilot_climb_to(state, INFINITY, std::min({course.speed, state.airspeed, pilot_cruise_speed(pilot, state)}));
	course.climb = std::max(course.climb, std::min(pilot.climb_needed * state.ground_speed, climb_max));
}

glm::vec3 pilot_formation_offset(const Aircraft& leader, const glm::vec3& place) {
	constexpr float BANK_MAX = 0.8f; // nobody has to fly around him when he rolls
	const float bank = clamp(std::asin(clamp((leader.orientation * glm::vec3{1, 0, 0}).y, -1.0f, 1.0f)), -BANK_MAX, BANK_MAX);
	const auto front = heading_dir(heading_of(leader.velocity));
	const auto level = glm::vec3{front.z, 0, -front.x}, down = glm::vec3{0, 1, 0};
	return place.x * (std::cos(bank) * level + std::sin(bank) * down)
		+ place.y * (std::cos(bank) * down - std::sin(bank) * level) + place.z * front;
}

// who leads the formation that it flies in, itself if it's alone
static ObjectId _formation_leader(const World& world, const Aircraft& self) {
	const Aircraft* leader = &self;
	for (int i = 0; i < (int) world.aircrafts.size(); i++) { // not forever, two may follow each other
		const auto& order = leader->pilot.order;
		const int next = order.task == PilotTask::FORMATION || order.task == PilotTask::COVER ? world_find_aircraft(world, order.target) : -1;
		if (next == -1) {
			break;
		}
		leader = &world.aircrafts[next];
	}
	return leader->id;
}

void pilot_avoid_aircraft(const World& world, int index, Course& course, ObjectId by_plan) {
	const auto& self = world.aircrafts[index];
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (i == index || other.id == by_plan || other.pilot.order.target == self.id || !other.visible || aircraft_on_ground(other)) {
			continue;
		}
		constexpr float SECONDS = 12, DISTANCE = 80;
		const auto way = other.translation - self.translation;
		const auto velocity = other.velocity - self.velocity;
		const float closing = -glm::dot(way, velocity);
		if (closing <= 0) {
			continue;
		}
		const float time = closing / glm::length2(velocity);
		if (time < SECONDS && glm::length(way + time * velocity) < DISTANCE && _formation_leader(world, self) != _formation_leader(world, other)) {
			const bool goes_up = way.y > 0 || (way.y == 0 && self.id > other.id); // y is down
			course.climb = goes_up ? std::max(course.climb, 0.0f) + 6 : std::min(course.climb, 0.0f) - 6;
			const auto front = heading_dir(heading_of(self.velocity));
			if (glm::dot(self.velocity, other.velocity) > 0) { // beside each other: its own way may be on the other side
				course.track = heading_of(self.velocity) + (way.x * front.z - way.z * front.x > 0 ? -0.4f : 0.4f);
				course.turn = 0;
			} else {
				course.track += 0.4f;
			}
			course.bank_max = 0.8f;
		}
	}
}

void pilot_follow_safely(World& world, int index, const FlightState& state, Course course, float terrain_margin, ObjectId by_plan) {
	auto& self = world.aircrafts[index];
	pilot_avoid_aircraft(world, index, course, by_plan);
	pilot_avoid_terrain(world, self, state, course, terrain_margin);
	pilot_follow(self, state, course);
}

void pilot_hold(World& world, int index, const FlightState& state, const glm::vec3& center, float altitude, float speed) {
	const auto& self = world.aircrafts[index];
	Course course { .speed = speed };
	const float radius = 1.1f * pilot_turn_radius(std::max(speed, state.ground_speed), HOLDING_BANK);
	course.track = pilot_circle_track(state, self.translation, center, radius, self.pilot.turns_left, course.turn);
	course.climb = pilot_climb_to(state, altitude, speed);
	pilot_follow_safely(world, index, state, course, TERRAIN_MARGIN);
}

// 0 at the first point of the route if there is none better
static int _route_begin(const World& world, const Aircraft& self, const AirRoute& route) {
	int nearest = 0;
	float best = INFINITY;
	for (int i = 0; i < (int) route.points.size(); i++) {
		glm::vec3 pos;
		if (airport_place_find(world, route.points[i].label, pos) && glm::distance2(pos, self.translation) < best) {
			best = glm::distance2(pos, self.translation);
			nearest = i;
		}
	}
	return nearest;
}

const AirRoute* pilot_air_route(const World& world, const Pilot& self) {
	for (const auto& route : world.scenery.root_fld.air_routes) {
		if (route.name == self.order.name && !route.points.empty()) {
			return &route;
		}
	}
	return nullptr;
}

void pilot_route_advance(const World& world, Aircraft& self) {
	const auto* route = pilot_air_route(world, self.pilot);
	if (route) {
		self.pilot.route_next = (std::max(self.pilot.route_next, 0) + 1) % (int) route->points.size();
	}
}

bool pilot_route_begin(const World& world, Aircraft& self) {
	const auto* route = pilot_air_route(world, self.pilot);
	if (!route) {
		return false;
	}
	float nearest = INFINITY;
	for (int i = 0; i < (int) route->points.size(); i++) {
		glm::vec3 pos;
		if (airport_place_find(world, route->points[i].label, pos) && glm::distance(pos, self.translation) < nearest) {
			nearest = glm::distance(pos, self.translation);
			self.pilot.route_next = i;
		}
	}
	pilot_route_advance(world, self);
	return true;
}

// the best runway of an airport, or the deck of a ship
bool pilot_route_runway(const World& world, int index, const AirRoute::Point& point, Runway& out) {
	if (point.kind == AirRoute::Point::Kind::CARRIER) {
		return runway_find(world, point.label, out);
	}
	if (point.kind != AirRoute::Point::Kind::AIRPORT) {
		return false;
	}
	float best = INFINITY;
	for (const auto& name : point.ils) {
		Runway runway;
		if (runway_find(world, name, runway)) {
			if (const float cost = pilot_runway_cost(world, index, runway, point.approach_distance); cost < best) {
				best = cost;
				out = runway;
			}
		}
	}
	return best < INFINITY;
}

static void _fly_route(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto* route = pilot_air_route(world, pilot);
	if (!route) {
		mu::log_warning("'{}' has no air route '{}', '{}' circles", world.scenery.scenery_template.name, pilot.order.name, self.aircraft_template.short_name);
		pilot_command(self, {.task = PilotTask::CIRCLE});
		return;
	}
	if (pilot.route_next < 0 || pilot.route_next >= (int) route->points.size()) {
		pilot.route_next = _route_begin(world, self, *route);
	}
	const auto& point = route->points[pilot.route_next];

	glm::vec3 pos;
	if (!airport_place_find(world, point.label, pos)) {
		pilot_route_advance(world, self); // shortcut: nothing to see if no point of the route is there, it goes straight then
		pilot_follow_safely(world, index, state, {.track = pilot.heading, .climb = pilot_climb_to(state, pilot.altitude, pilot.speed), .speed = pilot_cruise_speed(pilot, state)}, TERRAIN_MARGIN);
		return;
	}

	const auto way = pos - self.translation;
	const float distance = glm::length(glm::vec2(way.x, way.z));
	// 250 kt, as below 10000 ft
	constexpr float SPEED_MAX = 129;
	const float speed = std::max(std::min(pilot.cruise_speed, SPEED_MAX) * std::sqrt(air_density_at(0) / state.air_density), 1.5f * state.stall_speed);
	pilot.speed = speed;
	if (Runway runway; distance < point.approach_distance + 20000 && pilot_route_runway(world, index, point, runway)) {
		pilot.runway = runway;
		pilot_begin_approach(world, index, state, point.approach_distance);
		return;
	}
	if (distance < std::max(1.2f * pilot_turn_radius(state.ground_speed, HOLDING_BANK), 500.0f)) {
		pilot_route_advance(world, self);
	}
	pilot_follow_safely(world, index, state, {
		.track = heading_of(way), .climb = pilot_climb_to(state, point.altitude, speed), .speed = speed,
	}, TERRAIN_MARGIN);
}

static void _fly_formation(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const int leader_index = world_find_aircraft(world, pilot.order.target);
	if (leader_index == -1 || leader_index == index || world.aircrafts[leader_index].damage.destroyed) {
		pilot_hold(world, index, state, pilot.center, std::max(state.altitude, 300.0f), pilot_cruise_speed(pilot, state));
		return;
	}
	const auto& leader = world.aircrafts[leader_index];
	const float leader_speed = aircraft_airspeed(leader);
	if (aircraft_on_ground(leader) || leader_speed < 1.1f * state.stall_speed) {
		const float ground = -world_surface_at(world, leader.translation).y;
		pilot_hold(world, index, state, leader.translation, ground + 600, 0.7f * pilot_cruise_speed(pilot, state));
		return;
	}
	pilot.center = self.translation; // where it circles when the leader is gone
	self.weapons.trigger_smoke = leader.weapons.smoke_on; // "other airplanes will draw a smoke with you"

	auto way = leader.translation + pilot_formation_offset(leader, pilot.order.position) - self.translation;

	// Each one comes from another height above the leader, because they don't get out of the way of each other.
	constexpr float LAYER = 25, IN_PLACE = 25, FAR = 125;
	const auto formation = _formation_leader(world, self);
	const int before = std::count_if(world.aircrafts.begin(), world.aircrafts.begin() + index,
		[&](const auto& other) { return _formation_leader(world, other) == formation; });
	way.y -= LAYER * std::max(before, 1) * clamp((glm::length(glm::vec2(way.x, way.z)) - IN_PLACE) / (FAR - IN_PLACE), 0.0f, 1.0f);
	// and from behind, not over or under others
	const auto front = heading_dir(heading_of(leader.velocity));
	way -= std::min(glm::length(way - glm::dot(way, front) * front), 40.0f) * front;
	const float distance = glm::length(way);

	constexpr float NEAR = 800;
	if (distance > NEAR) {
		// fly to where it will be, but not faster than it can slow down again
		// and turn, else it flies around him forever
		const float ahead = std::max(glm::dot(way, state.air_dir), 0.0f);
		const float speed = std::min(leader_speed + 0.05f * ahead, std::max(1.6f * leader_speed, pilot_cruise_speed(pilot, state)));
		const auto to = way + leader.velocity * std::min(distance / std::max(speed, 1.0f), 30.0f);
		pilot_follow_safely(world, index, state, {
			.track = heading_of(to), .climb = pilot_climb_to(state, state.altitude - way.y, speed), .speed = speed,
			.bank_max = 0.9f, .may_use_afterburner = true,
		}, 60, leader.id);
		return;
	}
	constexpr float SPRING = 0.2f, DAMPER = 0.9f, QUICKNESS = 4; // 1/s^2, 1/s, 1/s. There are few metres between wings.
	auto accel = glm::clamp(SPRING * way, -6.0f, 6.0f) + DAMPER * (leader.velocity - self.velocity) + leader.acceleration;
	const float ahead = glm::dot(way, state.air_dir);
	const float limit = 0.7f * state.load_max * GRAVITY;
	accel = glm::clamp(accel, -limit, limit);

	// Who follows his leader in a dive has to pull up by himself, as in a fight. He may be faster and need more room for it.
	constexpr float STEEP = 0.3f;
	if (self.is_realistic && state.climb < -STEEP * state.airspeed && pilot_stay_above_ground(world, self, state, 30)) {
		return;
	}
	// the ground, by the same look ahead as others
	Course course { .track = state.track, .climb = state.climb, .speed = leader_speed };
	pilot_avoid_terrain(world, self, state, course, 30);
	if (course.climb > state.climb + 1) {
		pilot_follow(self, state, course);
		return;
	}
	pilot_steer(self, state, accel, QUICKNESS);
	pilot_hold_speed(self, state, leader_speed + clamp(0.12f * ahead, -0.25f * leader_speed, 0.25f * leader_speed), true);
}

// Fuel or weapons run out. The autopilot of a human doesn't care, as the manual says nothing about it.
static bool _has_to_return(const World& world, int index) {
	const auto& self = world.aircrafts[index];
	const auto& pilot = self.pilot;
	constexpr float FUEL_LOW = 0.2f; // RTBFUELTHR of the missions
	if (!pilot.returns_to_base || pilot.lands_by_order || pilot.order.task == PilotTask::LAND || index == player_index(world)) {
		return false;
	}
	return self.mass.fuel < FUEL_LOW * pilot.fuel_capacity;
}

void pilot_return_to_base(World& world, int index) {
	auto& self = world.aircrafts[index];
	mu::log_info("'{}' returns to base", self.aircraft_template.short_name);
	pilot_command(self, {.task = PilotTask::LAND, .name = self.pilot.home});
	self.pilot.lands_by_order = true;
}

static void _fly(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const float speed_min = 1.25f * state.stall_speed;
	const float speed = std::max(pilot.speed, speed_min);
	switch (pilot.order.task) {
	case PilotTask::NONE:
		break;

	case PilotTask::CIRCLE:
	case PilotTask::GO_TO:
		pilot_hold(world, index, state, pilot.center, pilot.altitude,
			pilot.order.task == PilotTask::GO_TO && pilot.order.speed <= 0 ? pilot_cruise_speed(pilot, state) : speed);
		break;

	case PilotTask::FLY_OVER: {
		constexpr float BANK = 1.1f;
		const float fast = pilot.order.speed > 0 ? speed : pilot_cruise_speed(pilot, state);
		const auto way = pilot.order.position - self.translation;
		// inside of its turn it would circle around the place forever, so it goes away first
		const float off = std::abs(angle_between(state.track, heading_of(way)));
		const float diameter = 2.2f * pilot_turn_radius(std::max(state.ground_speed, 30.0f), BANK);
		const bool is_inside = glm::length(glm::vec2(way.x, way.z)) < diameter * std::sin(std::min(off, RADIANS_MAX / 4));
		pilot_follow_safely(world, index, state, {
			.track = is_inside ? state.track : heading_of(way), .climb = pilot_climb_to(state, pilot.altitude, fast), .speed = fast,
			.bank_max = BANK, .may_use_afterburner = true,
		}, 60);
		break;
	}

	case PilotTask::STRAIGHT:
	case PilotTask::HEADING: {
		if (pilot.order.follows_heading_bug) {
			pilot.heading = heading_bug_course(world);
		}
		// the nose is at the heading, wind moves the aircraft to the side
		const auto velocity = heading_dir(pilot.heading) * state.airspeed + self.wind;
		pilot_follow_safely(world, index, state, {
			.track = heading_of(velocity), .climb = pilot_climb_to(state, pilot.altitude, speed), .speed = speed,
		}, TERRAIN_MARGIN);
		break;
	}

	case PilotTask::ROUTE:
		_fly_route(world, index, state);
		break;

	case PilotTask::LAND: {
		Runway runway;
		const bool by_autopilot = index == player_index(world);
		if (runway_find(world, pilot.order.name, runway)
			|| pilot_find_base(world, self, by_autopilot, runway)) {
			pilot.runway = runway;
			pilot_begin_approach(world, index, state, 0);
		} else {
			pilot_hold(world, index, state, pilot.center, pilot.altitude, speed);
		}
		break;
	}

	case PilotTask::FORMATION:
		_fly_formation(world, index, state);
		break;

	case PilotTask::DOGFIGHT:
	case PilotTask::COVER:
	case PilotTask::GROUND_ATTACK:
	case PilotTask::BOMBING:
		if (!pilot_fight(world, index, state)) {
			if (pilot.order.task == PilotTask::COVER) {
				_fly_formation(world, index, state);
			} else {
				pilot_hold(world, index, state, pilot.center, std::max(pilot.altitude, 1000.0f), pilot_cruise_speed(pilot, state));
			}
		}
		break;
	}
}

// the human grabs the stick
static bool _is_overridden(const World& world, Pilot& pilot) {
	if (world.camera.mode == CameraMode::Observer) {
		return false; // the stick turns the camera
	}
	constexpr float MIN = 0.3f;
	const auto& events = world.events;
	const auto moved = [](const std::optional<float>& axis) { return std::abs(axis.value_or(0)) > MIN; };

	// who only touches the mouse doesn't want to fly, so it counts what it moved in about a third of a second
	constexpr float KEPT = 0.95f; // of it, from one step to the next
	pilot.mouse_pull = KEPT * pilot.mouse_pull + MOUSE_SENSITIVITY * glm::vec2{events.mouse_dx, events.mouse_dy};

	return events.stick_back || events.stick_front || events.stick_left || events.stick_right
		|| moved(events.aileron_axis) || moved(events.elevator_axis) || glm::length(pilot.mouse_pull) > MIN;
}

namespace sys {

	void pilots_update(World& world) {
		DEF_SYSTEM

		const int player = player_index(world);
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			auto& self = world.aircrafts[i];
			auto& pilot = self.pilot;
			if (pilot.order.task == PilotTask::NONE || !self.visible || self.damage.destroyed) {
				continue;
			}
			if (i == player && _is_overridden(world, pilot)) {
				pilot_disengage(self);
				continue;
			}
			if (!pilot_why_not(world, self, PilotTask::NONE).empty()) {
				continue;
			}

			_prepare(self, pilot);
			pilot.phase_time += SIM_DT;
			const auto state = pilot_flight_state(world, self);
			// the player has a key for that, unless the autopilot fights for him
			if ((i != player || pilot.order.task >= PilotTask::DOGFIGHT) && !self.is_traffic) {
				pilot_dispense_flares(world, i);
			}
			const bool flies = pilot.phase == PilotPhase::FLY && !aircraft_on_ground(self);
			if (flies && _has_to_return(world, i)) {
				pilot_return_to_base(world, i);
			}
			if (self.rotor.exists) {
				pilot_fly_helicopter(world, i, state);
			} else if (flies) {
				_fly(world, i, state);
			} else {
				pilot_use_runway(world, i, state);
			}
		}
	}

} // namespace sys
