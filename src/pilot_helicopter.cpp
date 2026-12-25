// Computers that fly helicopters. They move the same stick and throttle as the player, which ask for a lean and a climb, see
// helicopter.h. The orders are those of all pilots, but a helicopter can stop, so none of the ways of wings is needed.
#include "world.h"
#include "pilot_tasks.h"

#include <algorithm>

// shortcut: guessed, as a careful pilot flies
constexpr float ACCEL = 2.5f;         // m/s^2, to get faster and to stop
constexpr float CLIMB = 6, SINK = 6;  // m/s
constexpr float SINK_SLOW = 2.5f;     // m/s, any faster and a rotor that hardly moves falls into its own air
constexpr float MARGIN = 60;          // metres above the ground, for trees and houses too
constexpr float TAKE_OFF_HEIGHT = 25; // metres, it goes straight up until then

static glm::vec3 _level(const glm::vec3& v) { return {v.x, 0, v.z}; }
static float _heading(const Aircraft& self) { return heading_of(self.orientation * glm::vec3{0, 0, 1}); }

// of the wheels
static float _height(const World& world, const Aircraft& self) {
	return aircraft_altitude(self, world_surface_at(world, self.translation).y) - self.landing_gear.rest_height;
}

// the ground or the deck under it, which the stick in the middle holds it over
static glm::vec3 _velocity_over(const World& world, const Aircraft& self) {
	const int deck = world_surface_at(world, self.translation).deck;
	return deck == -1 ? self.velocity : self.velocity - ground_obj_velocity_at(world.ground_objs[deck], self.translation);
}

// accel: m/s^2, level. turn: radians/s to the right
static void _steer(const World& world, Aircraft& self, const glm::vec3& accel, float turn, float climb) {
	auto& controls = self.controls;
	const auto front = heading_dir(_heading(self)), right = glm::vec3{front.z, 0, -front.x};
	// what holds against the drag of the air is a part of the lean
	const auto air = self.velocity - self.wind;
	const auto push = accel / GRAVITY + self.forces.drag / std::max(self.forces.weight, 1.0f) * _level(normalize_or_zero(air));
	const auto stick = helicopter_stick_for(self, {hover_pitch(self) - std::atan(glm::dot(push, front)), std::atan(glm::dot(push, right))}, _velocity_over(world, self));
	controls.trim = 0;
	controls.elevator = stick.x;
	controls.aileron = stick.y;
	controls.rudder = clamp(turn / std::max(self.maneuver.hover_omega.y, 0.1f) - self.rotor.swings, -1.0f, 1.0f);
	controls.throttle = helicopter_throttle_for(self, climb);
	controls.wheel_brake = false;
}

static void _stand(Aircraft& self) {
	auto& controls = self.controls;
	controls.throttle = controls.elevator = controls.aileron = controls.rudder = controls.trim = 0;
	controls.wheel_brake = true;
}

static float _climb_to(const FlightState& state, float altitude) {
	constexpr float GAIN = 0.4f; // 1/s
	return clamp(GAIN * (altitude - state.altitude), state.ground_speed > 15 ? -SINK : -SINK_SLOW, CLIMB);
}

// How high it has to be for what comes, and how slow it has to be to get there in time.
static void _look_ahead(const World& world, Aircraft& self, const glm::vec3& velocity) {
	auto& pilot = self.pilot;
	constexpr float PERIOD = 0.4f, SECONDS = 10; // the ground costs time
	if (world.sim.time < pilot.ground_look_time) {
		return;
	}
	pilot.ground_look_time = world.sim.time + PERIOD;
	pilot.ground_ahead = -world_surface_at(world, self.translation).y;
	pilot.speed_safe = INFINITY;
	const float reach = std::max(SECONDS * glm::length(_level(self.velocity)), 100.0f);
	for (const auto& dir : {normalize_or_zero(_level(self.velocity)), normalize_or_zero(_level(velocity))}) {
		for (const float distance : {20, 50, 100, 150, 200, 300, 400, 550, 700}) {
			const float ground = -world_surface_at(world, self.translation + distance * dir).y;
			if (distance <= reach) {
				pilot.ground_ahead = std::max(pilot.ground_ahead, ground);
			}
			if (const float missing = ground + 0.7f * MARGIN + self.translation.y; missing > 0) {
				pilot.speed_safe = std::min(pilot.speed_safe, distance * CLIMB / 2 / missing);
			}
		}
	}
}

void pilot_helicopter_go(World& world, int index, const FlightState& state, const glm::vec3& velocity, float altitude, float heading, ObjectId by_plan) {
	auto& self = world.aircrafts[index];
	const auto& pilot = self.pilot;
	_look_ahead(world, self, velocity);
	const float speed = std::min({glm::length(velocity), pilot.speed_safe, 0.9f * self.rotor.speed_max});

	Course course {.track = speed > 0.1f ? heading_of(velocity) : state.track,
		.climb = _climb_to(state, std::max(altitude, pilot.ground_ahead + MARGIN))};
	pilot_avoid_aircraft(world, index, course, by_plan);
	// who is fast turns by his bank, to stop and to fly back would take longer
	constexpr float FAST = 15, TURN_MAX = 1;
	const float off = angle_between(state.track, course.track);
	const float track = state.ground_speed > FAST ? state.track + clamp(off, -TURN_MAX, TURN_MAX) : course.track;

	constexpr float GAIN = 0.6f; // 1/s
	auto accel = GAIN * (speed * heading_dir(track) - _level(self.velocity));
	if (const float most = state.ground_speed > FAST ? 1.6f * ACCEL : ACCEL; glm::length(accel) > most) {
		accel *= most / glm::length(accel);
	}
	const float fast = glm::smoothstep(5.0f, FAST, glm::dot(self.velocity, heading_dir(_heading(self))));
	_steer(world, self, accel, (1 - fast) * clamp(angle_between(_heading(self), heading), -0.5f, 0.5f), clamp(course.climb, -SINK, CLIMB));
}

void pilot_helicopter_point(World& world, int index, const FlightState& state, const glm::vec3& dir, float altitude) {
	auto& self = world.aircrafts[index];
	const auto front = heading_dir(_heading(self)), right = glm::vec3{front.z, 0, -front.x};
	_look_ahead(world, self, self.velocity);
	constexpr float GAIN = 2; // 1/s
	_steer(world, self, -0.5f * glm::dot(self.velocity, right) * right, GAIN * angle_between(_heading(self), heading_of(dir)),
		_climb_to(state, std::max(altitude, self.pilot.ground_ahead + MARGIN)));
	// the nose goes where the stick leans it to, whatever speed that gives
	self.controls.elevator = helicopter_stick_for(self, {std::asin(clamp(-dir.y, -1.0f, 1.0f)), 0}, _velocity_over(world, self)).x;
}

// It slows down in time to stop at a place. velocity: of that place
static glm::vec3 _velocity_to(const glm::vec3& way, float speed_max, const glm::vec3& velocity = {}) {
	const float distance = glm::length(_level(way));
	return _level(velocity) + std::min({speed_max, 0.4f * distance, std::sqrt(ACCEL * distance)}) * normalize_or_zero(_level(way));
}

////////////////////////////// landing //////////////////////////////

// level ground, with nobody and nothing on it
static bool _is_free(const World& world, int index, const glm::vec3& pos) {
	constexpr float RADIUS = 12, UNEVEN = 1, APART = 35; // metres
	const auto middle = scenery_surface_at(world.scenery, pos.x, pos.z);
	for (const auto& side : {glm::vec2{0, 0}, {RADIUS, 0}, {-RADIUS, 0}, {0, RADIUS}, {0, -RADIUS}}) {
		const auto surface = scenery_surface_at(world.scenery, pos.x + side.x, pos.z + side.y);
		if (surface.area == AreaKind::WATER || std::abs(surface.y - middle.y) > UNEVEN) {
			return false;
		}
	}
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (i != index && other.visible && glm::length(_level(other.translation - pos)) < APART) {
			return false;
		}
	}
	return std::none_of(world.ground_objs.begin(), world.ground_objs.end(), [&](const GroundObj& other) {
		const auto& box = other.current_aabb;
		return other.visible && !other.damage.destroyed && pos.x > box.min.x - RADIUS && pos.x < box.max.x + RADIUS
			&& pos.z > box.min.z - RADIUS && pos.z < box.max.z + RADIUS;
	});
}

// Not on the runway if there is room beside it, others need that.
static void _choose_place(World& world, int index, Runway& runway) {
	if (runway.carrier_id != 0) {
		return;
	}
	const auto right = glm::vec3{runway.dir.z, 0, -runway.dir.x};
	for (const float beside : {50, -50, 90, -90, 140, -140}) {
		for (const float along : {300, 0, 600}) {
			auto pos = runway.touchdown + along * runway.dir + (runway.middle + beside + std::copysign(runway.width / 2, beside)) * right;
			if (_is_free(world, index, pos)) {
				pos.y = scenery_surface_at(world.scenery, pos.x, pos.z).y;
				nature_clear(world.scenery.nature, {pos.x, pos.z}, {pos.x, pos.z}, 25);
				runway.touchdown = pos;
				return;
			}
		}
	}
}

static void _touched_down(World& world, int index) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	_stand(self);
	if (index == player_index(world)) {
		mu::log_info("the autopilot has landed");
		pilot_disengage(self);
		return;
	}
	if (pilot.order.task == PilotTask::ROUTE) {
		pilot_route_advance(world, self);
	}
	pilot_set_phase(pilot, pilot.order.task == PilotTask::LAND ? PilotPhase::ARRIVED : PilotPhase::PARKED);
}

// to Pilot::runway, first over it and then straight down
static void _land(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	auto& runway = pilot.runway;
	if (runway.carrier_id != 0) {
		const int ship = world_find_ground_obj(world, runway.carrier_id);
		if (ship == -1 || !runway_on_ground_obj(world, ship, runway)) {
			pilot_set_phase(pilot, PilotPhase::FLY); // it has sunk, look for another one
			return;
		}
	}
	if (aircraft_on_ground(self)) {
		_touched_down(world, index);
		return;
	}
	const auto way = runway.touchdown - self.translation;
	const float distance = glm::length(_level(way)), height = way.y - self.landing_gear.rest_height;
	const auto relative = _level(self.velocity - runway.velocity);

	constexpr float OVER = 3, LOST = 12, SLOW = 1.5f, HEIGHT = 25; // metres, m/s, metres
	if (pilot.phase == PilotPhase::FINAL ? distance > LOST : distance > OVER || glm::length(relative) > SLOW || height > 2 * HEIGHT) {
		pilot_set_phase(pilot, PilotPhase::APPROACH);
	} else if (pilot.phase != PilotPhase::FINAL) {
		pilot_set_phase(pilot, PilotPhase::FINAL);
	}
	const auto velocity = _velocity_to(way, pilot_helicopter_cruise_speed(self), runway.velocity);
	if (pilot.phase == PilotPhase::APPROACH) {
		constexpr float SLOPE = 0.15f;
		const float altitude = -runway.touchdown.y + self.landing_gear.rest_height + HEIGHT;
		if (distance > (MARGIN - HEIGHT) / SLOPE) {
			pilot_helicopter_go(world, index, state, velocity, altitude + SLOPE * distance, distance > 100 ? heading_of(way) : _heading(self));
			return;
		}
		// the margin above the ground ends here
		_steer(world, self, glm::clamp(0.6f * (velocity - _level(self.velocity)), -ACCEL, ACCEL), 0,
			_climb_to(state, altitude + SLOPE * distance));
		return;
	}
	const float sink = clamp(0.2f * height, 0.8f, SINK_SLOW);
	_steer(world, self, glm::clamp(0.6f * (velocity - _level(self.velocity)), -ACCEL, ACCEL), 0, -sink - runway.velocity.y);
}

static void _begin_landing(World& world, int index, const Runway& runway) {
	auto& pilot = world.aircrafts[index].pilot;
	pilot.runway = runway;
	_choose_place(world, index, pilot.runway);
	pilot_set_phase(pilot, PilotPhase::APPROACH);
}

////////////////////////////// orders //////////////////////////////

float pilot_helicopter_cruise_speed(const Aircraft& self) {
	const float most = 0.75f * self.rotor.speed_max; // REFVCRUS of some is more than their MAXSPEED
	return self.pilot.cruise_speed > 0 ? std::min(self.pilot.cruise_speed, most) : most;
}

// around a place, or over it if it doesn't move
static void _hold(World& world, int index, const FlightState& state, const glm::vec3& center, float altitude, float speed) {
	auto& self = world.aircrafts[index];
	constexpr float HOVERS = 5; // m/s, any slower and nobody flies circles
	if (speed < HOVERS) {
		pilot_helicopter_go(world, index, state, {}, altitude, self.pilot.heading);
		return;
	}
	Course course {};
	const float radius = 1.2f * pilot_turn_radius(std::max(speed, 10.0f), 0.3f);
	course.track = pilot_circle_track(state, self.translation, center, radius, self.pilot.turns_left, course.turn);
	pilot_helicopter_go(world, index, state, speed * heading_dir(course.track + 1.5f * course.turn), altitude, course.track);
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
	pilot.route_next = clamp(pilot.route_next, 0, (int) route->points.size() - 1);
	const auto& point = route->points[pilot.route_next];
	glm::vec3 pos;
	if (!airport_place_find(world, point.label, pos)) {
		pilot_route_advance(world, self);
		pilot_helicopter_go(world, index, state, self.velocity, pilot.altitude, pilot.heading);
		return;
	}
	const auto way = pos - self.translation;
	constexpr float NEAR = 3000;
	if (Runway runway; glm::length(_level(way)) < NEAR && pilot_route_runway(world, index, point, runway)) {
		_begin_landing(world, index, runway);
		return;
	}
	if (glm::length(_level(way)) < 200) {
		pilot_route_advance(world, self);
	}
	// airliners fly these routes some kilometres high
	constexpr float HEIGHT_MAX = 1000;
	pilot_helicopter_go(world, index, state, pilot_helicopter_cruise_speed(self) * normalize_or_zero(_level(way)),
		std::min(point.altitude, pilot.ground_ahead + HEIGHT_MAX), heading_of(way));
}

static void _fly_formation(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const int leader_index = world_find_aircraft(world, pilot.order.target);
	if (leader_index == -1 || leader_index == index || world.aircrafts[leader_index].damage.destroyed) {
		_hold(world, index, state, pilot.center, pilot.altitude, 0);
		return;
	}
	const auto& leader = world.aircrafts[leader_index];
	pilot.altitude = state.altitude; // where it stays when the leader is gone
	pilot.heading = _heading(leader);
	// a leader who hovers may drift to anywhere, so his nose says where the front is
	const auto front = heading_dir(pilot.heading), right = glm::vec3{front.z, 0, -front.x};
	const auto& place = pilot.order.position;
	auto way = leader.translation + place.x * right + glm::vec3{0, place.y, 0} + place.z * front - self.translation;
	constexpr float APART = 40; // metres, blades need more room than wings
	if (glm::length(_level(place)) < APART) {
		way += APART * (glm::length(_level(place)) > 1 ? glm::normalize(place.x * right + place.z * front) : -front);
	}
	const auto velocity = _velocity_to(way, self.rotor.speed_max, leader.velocity);
	pilot_helicopter_go(world, index, state, velocity, state.altitude - way.y, glm::length(_level(way)) > 200 ? heading_of(way) : pilot.heading, leader.id);
}

static void _fly(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const float cruise = pilot_helicopter_cruise_speed(self);
	const auto way = pilot.order.position - self.translation;
	switch (pilot.order.task) {
	case PilotTask::NONE:
		break;
	case PilotTask::CIRCLE:
		_hold(world, index, state, pilot.center, pilot.altitude, std::min(pilot.speed, cruise));
		break;
	case PilotTask::GO_TO: // and hover there
		pilot_helicopter_go(world, index, state, _velocity_to(way, pilot.order.speed > 0 ? pilot.order.speed : cruise), pilot.altitude,
			glm::length(_level(way)) > 50 ? heading_of(way) : _heading(self));
		break;
	case PilotTask::FLY_OVER:
		pilot_helicopter_go(world, index, state, (pilot.order.speed > 0 ? pilot.order.speed : cruise) * normalize_or_zero(_level(way)), pilot.altitude, heading_of(way));
		break;
	case PilotTask::STRAIGHT:
	case PilotTask::HEADING:
		if (pilot.order.follows_heading_bug) {
			pilot.heading = heading_bug_course(world);
		}
		pilot_helicopter_go(world, index, state, pilot.speed * heading_dir(pilot.heading), pilot.altitude, pilot.heading);
		break;
	case PilotTask::ROUTE:
		_fly_route(world, index, state);
		break;
	case PilotTask::LAND:
		if (Runway runway; runway_find(world, pilot.order.name, runway) || pilot_find_base(world, self, false, runway)) {
			_begin_landing(world, index, runway);
		} else {
			_hold(world, index, state, pilot.center, pilot.altitude, 0);
		}
		break;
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
				_hold(world, index, state, pilot.center, pilot.altitude, 0);
			}
		}
		break;
	}
}

void pilot_fly_helicopter(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	switch (pilot.phase) {
	case PilotPhase::APPROACH:
	case PilotPhase::FINAL:
		_land(world, index, state);
		break;

	case PilotPhase::TAKE_OFF: {
		const float height = _height(world, self);
		_steer(world, self, glm::clamp(-0.6f * _level(self.velocity - self.deck_velocity), -ACCEL, ACCEL), 0, height < 3 ? 2 : CLIMB);
		if (height > TAKE_OFF_HEIGHT) {
			pilot_set_phase(pilot, PilotPhase::FLY);
			// what the order leaves open was measured on the ground
			pilot.altitude = pilot.order.altitude > 0 ? pilot.order.altitude : std::max(pilot.altitude, state.altitude + 100);
			pilot.speed = pilot.order.speed > 0 ? pilot.order.speed : pilot_helicopter_cruise_speed(self);
		}
		break;
	}

	case PilotPhase::FLY:
		if (!aircraft_on_ground(self)) {
			_fly(world, index, state);
			break;
		}
		pilot_set_phase(pilot, pilot.order.task == PilotTask::LAND ? PilotPhase::ARRIVED : PilotPhase::PARKED);
		_stand(self);
		break;

	default: { // it stands
		_stand(self);
		constexpr float SECONDS = 5;
		if (pilot.order.task == PilotTask::LAND) {
			pilot.phase = PilotPhase::ARRIVED;
		} else if (pilot.phase_time > SECONDS) {
			if (pilot.order.task == PilotTask::ROUTE && pilot.route_next < 0) {
				pilot_route_begin(world, self);
			}
			pilot_set_phase(pilot, PilotPhase::TAKE_OFF);
		}
		break;
	}
	}
}
