#include "world.h"
#include "pilot_tasks.h"

#include <algorithm>

// m/s
constexpr float TAXI_SPEED      = 9;
constexpr float TAXI_TURN_SPEED = 4;
constexpr float SPEED_STOPPED   = 0.3f;

constexpr float FINAL_HEIGHT = 500; // metres above the runway, where the final begins if nobody says otherwise
constexpr float GO_AROUND_HEIGHT = 60; // who isn't lined up below that tries again

constexpr float FLARE_SECONDS = 2.5f, TOUCHDOWN_SINK = 0.8f; // m/s
constexpr float TAKEOFF_FLAPS = 0.5f;

// metres on the runway from its touchdown, to where it lands, and to the right
struct RunwayPlace {
	float along, across;
};

static RunwayPlace _place(const Runway& runway, const glm::vec3& pos) {
	const auto way = pos - runway.touchdown;
	return {glm::dot(way, runway.dir), glm::dot(way, glm::vec3{runway.dir.z, 0, -runway.dir.x})};
}

static bool _is_on(const Runway& runway, const RunwayPlace& place, float margin) {
	return place.along > -runway.before - margin && place.along < runway.after + margin && std::abs(place.across - runway.middle) < runway.width / 2 + margin;
}

// one of both directions of the same runway
static bool _same_strip(const Runway& a, const Runway& b) {
	return a.carrier_id == b.carrier_id && std::abs(glm::dot(a.dir, b.dir)) > 0.99f && _is_on(a, _place(a, b.touchdown), 0);
}

// where ships have moved it to since the last step
static void _runway_refresh(const World& world, Pilot& pilot) {
	auto& self = pilot.runway;
	if (self.carrier_id == 0) {
		return;
	}
	const int index = world_find_ground_obj(world, self.carrier_id);
	if (index != -1 && (pilot.phase == PilotPhase::TAXI_OUT || pilot.phase == PilotPhase::TAKE_OFF || pilot.phase == PilotPhase::CLIMB_OUT)) {
		// the deck from where it stands, see _plan_departure(), isn't the one to land on
		const auto& ship = world.ground_objs[index];
		self.velocity = ground_obj_velocity_at(ship, self.touchdown);
		self.touchdown += self.velocity * (float) SIM_DT;
		self.dir = heading_dir(heading_of(self.dir) + ship.motion.turn_rate * (float) SIM_DT);
	} else if (index == -1 || !runway_on_ground_obj(world, index, self)) {
		self.carrier_id = 0;
		self.velocity = {};
	}
}

// over the ground, to the middle of the runway, which may sail to the side
static float _line_track(const FlightState& state, const Aircraft& self, const Runway& runway) {
	const float track = pilot_line_track(state, self.translation, runway.touchdown, heading_of(runway.dir));
	const float speed = std::max(state.ground_speed - glm::dot(runway.velocity, runway.dir), 10.0f); // over the deck
	return heading_of(heading_dir(track) * speed + runway.velocity);
}

float pilot_landing_distance(const Aircraft& self, const FlightState& state) {
	const float speed = std::max(1.3f * state.stall_speed, self.pilot.landing_speed);
	const float brakes = GRAVITY * (self.brake_coeff > 0 ? self.brake_coeff : 0.25f);
	// drag and spoilers brake too, so all aircraft need less than 0.65 of what the brakes alone would
	constexpr float FLARE = 250, PART = 0.75f;
	return FLARE + PART * speed * speed / (2 * brakes);
}

static float _pattern_speed(const Pilot& pilot, const FlightState& state) {
	return clamp(1.6f * state.stall_speed, 1.2f * pilot.landing_speed, std::max(pilot_cruise_speed(pilot, state), 1.2f * pilot.landing_speed));
}

static bool _clear_to_land(const World& world, int index, const Runway& runway) {
	const float own = _place(runway, world.aircrafts[index].translation).along;
	const float needed = pilot_landing_distance(world.aircrafts[index], pilot_flight_state(world, world.aircrafts[index]));
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (i == index || other.damage.destroyed || !other.visible) {
			continue;
		}
		const auto place = _place(runway, other.translation);
		if (aircraft_on_ground(other)) {
			// who stands at one of its ends isn't in the way
			if (_is_on(runway, place, 0) && place.along > 0 && place.along < needed) {
				return false;
			}
		} else if (other.pilot.order.task != PilotTask::NONE && other.pilot.phase == PilotPhase::FINAL
			&& _same_strip(runway, other.pilot.runway) && place.along > own && place.along < own + 4000) {
			return false;
		}
	}
	return true;
}

// what one costs, in metres of flight: the way there, the wind from behind, and that somebody is on it
float pilot_runway_cost(const World& world, int index, const Runway& runway, float final_length) {
	constexpr float WIND_COST = 3000, BUSY_COST = 50000;
	const auto entry = runway.touchdown - final_length * runway.dir;
	return glm::distance(entry, world.aircrafts[index].translation) + WIND_COST * glm::dot(world.wind, runway.dir)
		+ (_clear_to_land(world, index, runway) ? 0 : BUSY_COST);
}

static bool _clear_to_take_off(const World& world, int index) {
	const auto& self = world.aircrafts[index];
	const auto& runway = self.pilot.runway;
	const auto own = _place(runway, self.translation);
	// does it have to wait for one that stands or rolls there
	const auto is_before = [&](const Aircraft& other, int i, const RunwayPlace& place) {
		constexpr float ABREAST = 30, MARGIN = 3; // metres
		const float ahead = place.along - own.along;
		if (ahead <= -ABREAST) {
			return false;
		}
		if (ahead >= ABREAST || other.pilot.phase == PilotPhase::TAKE_OFF) {
			return true;
		}
		if (std::abs(place.across - own.across) < std::max(self.half_span, 5.0f) + std::max(other.half_span, 5.0f) + MARGIN) {
			return ahead > 0 || (ahead == 0 && i < index); // they would touch
		}
		// side by side, one after the other
		return other.pilot.order.task != PilotTask::NONE && other.pilot.phase == PilotPhase::TAXI_OUT && i < index;
	};
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (i == index || other.damage.destroyed || !other.visible) {
			continue;
		}
		const auto place = _place(runway, other.translation);
		const float height = runway.touchdown.y - other.translation.y;
		if (_is_on(runway, place, 0) && height < 60 && (!aircraft_on_ground(other) || is_before(other, i, place))) {
			return false;
		}
		if (other.pilot.order.task != PilotTask::NONE && other.pilot.phase == PilotPhase::FINAL
			&& _same_strip(runway, other.pilot.runway) && std::abs(place.along) < 4000) {
			return false;
		}
	}
	return true;
}

////////////////////////////// on the ground //////////////////////////////

static float _speed_on_ground(const Aircraft& self) {
	return glm::dot(self.velocity - self.deck_velocity, aircraft_angles(self).front);
}

// The stick for who rolls. Wheels steer better than the fin, so with the switch on a nose wheel is pushed down, and a tail wheel is held down as far as
// the wings don't carry more than that share of the weight then.
static float _stick_on_ground(const Aircraft& self, const FlightState& state, float share) {
	float aoa = 0;
	if (self.is_realistic) {
		constexpr float NOSE_DOWN = -5; // degrees
		const auto& wheels = self.landing_gear.wheels;
		aoa = wheels[2].z > wheels[0].z ? NOSE_DOWN : clamp(aircraft_level_aoa(self, state.air_density, share - 1), 0.0f, self.maneuver.pitch_input_max);
	}
	return clamp(-aoa / std::max(self.maneuver.pitch_input_max, 1.0f) - self.controls.trim, -1.0f, 1.0f);
}

// turn the wheels so that it rolls through the target, by a part of a circle
static void _steer_wheels(Aircraft& self, const glm::vec3& target) {
	const auto way = target - self.translation;
	const float turn = angle_between(heading_of(aircraft_angles(self).front), heading_of(way));
	const float distance = std::max(glm::length(glm::vec2(way.x, way.z)), 1.0f);
	const float angle = std::abs(turn) > RADIANS_MAX / 4 ? std::copysign(MAX_WHEEL_STEER_ANGLE, turn)
		: std::atan(2 * self.landing_gear.wheelbase * std::sin(turn) / distance);
	float rudder = angle / MAX_WHEEL_STEER_ANGLE;
	const auto& maneuver = self.maneuver;
	const auto turning = aircraft_turning(self);
	if (self.is_realistic && !self.steers_by_wheel && maneuver.yaw_input_max > 0 && turning.yaw_spring > 0) {
		// The tail, or the nose after a landing, is up and only the fin turns it, which wants to go into the wind. This is the sideslip that turns it as fast, see _turn() of the physics.
		constexpr float QUICKNESS = 2; // 1/s
		const float wanted = 2 * _speed_on_ground(self) * std::sin(turn) / distance, turns = self.angular_velocity.y; // radians/s
		const float from_front = glm::dot(self.velocity - self.wind, aircraft_angles(self).front);
		const float effect = clamp((from_front - maneuver.speed_min) / std::max(maneuver.speed_full - maneuver.speed_min, 1.0f), 0.1f, 1.0f);
		const float sideslip = glm::degrees(aircraft_sideslip(self)
			- (QUICKNESS * (wanted - turns) + turning.yaw_damper * (1 - effect) * turns) / (turning.yaw_spring * effect));
		rudder = -sideslip / maneuver.yaw_input_max;
	}
	self.controls.rudder = clamp(rudder - self.forces.propeller_pull, -1.0f, 1.0f);
	self.controls.aileron = 0;
}

// the middle of the runway, some seconds ahead
static glm::vec3 _runway_ahead(const Aircraft& self, const Runway& runway, float speed) {
	const float ahead = std::max(3 * speed, 4 * self.landing_gear.wheelbase);
	return runway.touchdown + (_place(runway, self.translation).along + ahead) * runway.dir;
}

static void _stand(Aircraft& self) {
	auto& controls = self.controls;
	controls.throttle = 0;
	controls.wheel_brake = true;
	controls.elevator = -controls.trim;
	controls.aileron = controls.rudder = 0;
	controls.spoiler.command = 0;
	controls.reverser.command = 0;
}

static void _roll_at(Aircraft& self, const FlightState& state, float speed) {
	auto& controls = self.controls;
	const float now = _speed_on_ground(self);
	const float accel = clamp(0.5f * (speed - now), -1.0f, 1.0f);
	const float needed = self.forces.drag + state.mass * (self.friction_coeff * GRAVITY + accel);
	const float thrust = aircraft_calc_thrust(self, 1, false, state.airspeed, state.air_density);
	// what holds it isn't exact, and a small push can't start the wheels
	controls.throttle = thrust > 0 ? clamp(1.1f * needed / thrust, 0.0f, 0.6f) : 0;
	controls.wheel_brake = now > speed + 1;
	controls.afterburner = false;
	controls.elevator = -controls.trim;
	controls.spoiler.command = controls.reverser.command = 0;
}

// somebody stands or rolls right in front of it
static bool _is_blocked(const World& world, int index) {
	const auto& self = world.aircrafts[index];
	const auto front = aircraft_angles(self).front;
	const float size = std::max(self.half_span, 5.0f);
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (i == index || !other.visible || !aircraft_on_ground(other)) {
			continue;
		}
		const auto way = other.translation - self.translation;
		const float ahead = glm::dot(way, front);
		const float aside = glm::length(way - ahead * front);
		if (ahead > 0 && ahead < 40 + 2 * size && aside < size + std::max(other.half_span, 5.0f)) {
			return true;
		}
	}
	return false;
}

// Along Pilot::taxi_path, true at its end.
static bool _taxi(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto& path = pilot.taxi_path;
	if (pilot.taxi_next >= (int) path.size()) {
		return true;
	}

	const auto way = path[pilot.taxi_next] - self.translation;
	const float distance = glm::length(glm::vec2(way.x, way.z));
	const float radius = self.landing_gear.wheelbase / std::tan(MAX_WHEEL_STEER_ANGLE);
	const bool is_last = pilot.taxi_next + 1 == (int) path.size();
	const float turn = std::abs(angle_between(heading_of(aircraft_angles(self).front), heading_of(way)));

	// a point that is inside of its smallest circle can't be reached
	if (distance < (is_last ? 3 : std::max(1.2f * radius, 8.0f)) || (distance < 2.5f * radius && turn > RADIANS_MAX / 4)) {
		pilot.taxi_next++;
		return pilot.taxi_next >= (int) path.size();
	}

	// aim at the line between the points, so it doesn't cut corners
	auto target = path[pilot.taxi_next];
	if (pilot.taxi_next > 0) {
		const auto from = path[pilot.taxi_next-1];
		const auto line = target - from;
		const float length = std::max(glm::length(glm::vec2(line.x, line.z)), 0.1f);
		const float at = clamp(glm::dot(self.translation - from, line) / (length * length) + std::max(3 * radius, 20.0f) / length, 0.0f, 1.0f);
		target = from + at * line;
	}
	_steer_wheels(self, target);

	const bool slowly = turn > 0.3f || distance < 40;
	const bool blocked = _is_blocked(world, index);
	if (!blocked) {
		_roll_at(self, state, slowly ? TAXI_TURN_SPEED : TAXI_SPEED);
	} else {
		_stand(self);
	}
	return false;
}

// Where the nose goes up. Slower than it lands the drag of a propeller aircraft may take all of its power, near the ground it
// flies then but doesn't climb.
static float _takeoff_speed(const Pilot& pilot, const FlightState& state) {
	return std::max(1.3f * state.stall_speed, pilot.landing_speed);
}

// metres until it flies
static float _takeoff_run(const Aircraft& self, const FlightState& state, bool afterburner) {
	float speed = 1.35f * state.stall_speed, drag = 0;
	float middle = 0.6f, margin = 1.3f, seconds = 5; // engines need some to get strong
	if (self.is_realistic) {
		// the flaps are up while it is parked
		const float others = 1 + self.cl_consts.by_variable_wing * self.controls.variable_wing.actual, by_flap = self.cl_consts.by_flap;
		speed *= std::sqrt((others + by_flap * self.controls.flap.actual) / (others + by_flap * TAKEOFF_FLAPS));
		// Half of the square of the speed, by which drag grows. A propeller gets weaker until then, and a weak engine has little more than that drag.
		middle = 0.7f;
		drag = 0.5f * state.air_density * middle * middle * speed * speed * self.wing_area * aircraft_calc_drag_coeff(self, 0, speed, state.air_density, 0);
		// all original aircraft are in the air more than 100 m before that is over
		margin = 1.35f;
		seconds = 3;
	}
	const float thrust = aircraft_calc_thrust(self, 1, afterburner, middle * speed, state.air_density);
	const float accel = (thrust - drag) / state.mass - 1.3f * self.friction_coeff * GRAVITY;
	if (self.has.nozzle && accel > 0.1f && (!self.is_realistic || thrust > state.mass * GRAVITY)) {
		return 0.8f * speed * speed / (2 * accel); // a Harrier flies off a small deck, it isn't heavier than its thrust
	}
	return accel > 0.1f ? margin * speed * speed / (2 * accel) + seconds * speed : INFINITY;
}

// Which runway to take off from, and how to get there. False if there is none.
static bool _plan_departure(const World& world, int index, const FlightState& state) {
	auto& self = const_cast<Aircraft&>(world.aircrafts[index]);
	auto& pilot = self.pilot;
	const auto pos = self.translation;
	const auto front = heading_dir(heading_of(aircraft_angles(self).front)); // some stand on their tail
	const float run = _takeoff_run(self, state, self.engine.thrust_abrn > 0);
	pilot.taxi_path.clear();
	pilot.taxi_next = 0;

	if (self.deck != -1) {
		Runway runway;
		if (!runway_on_ground_obj(world, self.deck, runway)) {
			return false;
		}
		// along the ship, from where it stands
		const auto& ship = world.ground_objs[self.deck];
		runway.dir = heading_dir(heading_of(ship.angles.front));
		runway.touchdown = pos;
		runway.before = 0;
		runway.after = 0;
		while (runway.after < 2000 && world_surface_at(world, pos + (runway.after + 5) * runway.dir).deck == self.deck) {
			runway.after += 5;
		}
		pilot.runway = runway;
		return glm::dot(front, runway.dir) > 0.98f && (runway.after > run || carrier_on_catapult(world, self));
	}

	// it stands on one already
	for (const auto& runway : world.airports.runways) {
		const auto place = _place(runway, pos);
		if (_is_on(runway, place, 0) && glm::dot(front, runway.dir) > 0.98f && runway.after - place.along > run) {
			// from where it stands, because a formation takes off side by side, one after the other
			pilot.runway = runway;
			pilot.runway.touchdown += place.along * runway.dir + place.across * glm::vec3{runway.dir.z, 0, -runway.dir.x};
			pilot.runway.middle = -place.across;
			pilot.runway.before += place.along;
			pilot.runway.after -= place.along;
			return true;
		}
	}

	constexpr float WIND_COST = 300; // metres for each m/s from behind
	constexpr float PATH_DISTANCE = 1500, RUNWAY_DISTANCE = 6000;
	float best = INFINITY;
	for (const auto& path : world.airports.to_runway) {
		const auto& points = path.points;
		const int count = points.size();
		const auto from = points[count-2];
		const auto dir = heading_dir(heading_of(points[count-1] - from));

		int join = 0;
		glm::vec3 join_pos {};
		float distance = INFINITY;
		for (int i = 0; i + 1 < count; i++) {
			const auto way = points[i+1] - points[i];
			const float t = clamp(glm::dot(pos - points[i], way) / std::max(glm::length2(way), 1e-6f), 0.0f, 1.0f);
			if (const float d = glm::distance(pos, points[i] + t * way); d < distance) {
				distance = d;
				join = i + 1;
				join_pos = points[i] + t * way;
			}
		}
		const float cost = distance + WIND_COST * glm::dot(world.wind, dir);
		if (distance > PATH_DISTANCE || cost >= best) {
			continue;
		}

		Runway runway { .touchdown = from, .dir = dir, .after = glm::distance(from, points[count-1]), .width = 45 };
		for (const auto& other : world.airports.runways) {
			if (glm::dot(other.dir, dir) > 0.99f && _is_on(other, _place(other, from), 20)) {
				runway = other;
				break;
			}
		}
		if (runway.after - _place(runway, from).along < run) {
			continue; // shortcut: too short for a loaded one, it doesn't look for another way to a longer runway
		}

		best = cost;
		pilot.runway = runway;
		pilot.taxi_path.clear();
		if (join == count - 1) {
			pilot.taxi_path.push_back(from); // from the runway back to its start
		} else {
			pilot.taxi_path.push_back(join_pos);
			pilot.taxi_path.insert(pilot.taxi_path.end(), points.begin() + join, points.end() - 1);
		}
		pilot.taxi_path.push_back(from + std::min(80.0f, runway.after / 4) * dir);
	}
	if (best < INFINITY) {
		return true;
	}

	// shortcut: straight over the grass if the scenery has no way to it
	for (const auto& runway : world.airports.runways) {
		const auto start = runway.touchdown - 0.9f * runway.before * runway.dir;
		const float distance = glm::distance(pos, start);
		const float cost = distance + WIND_COST * glm::dot(world.wind, runway.dir);
		if (distance < RUNWAY_DISTANCE && cost < best && runway.after + 0.9f * runway.before > run) {
			best = cost;
			pilot.runway = runway;
			pilot.taxi_path = {start, start + 80.0f * runway.dir};
		}
	}
	return best < INFINITY;
}

// from the end of the landing to where it isn't in the way
static void _plan_arrival(const World& world, Aircraft& self) {
	auto& pilot = self.pilot;
	const auto& runway = pilot.runway;
	const auto front = aircraft_angles(self).front;
	pilot.taxi_path.clear();
	pilot.taxi_next = 0;

	float best = INFINITY;
	const float own = _place(runway, self.translation).along;
	for (const auto& path : world.airports.from_runway) {
		const auto place = _place(runway, path.points[0]);
		const float ahead = place.along - own;
		if (_is_on(runway, place, 20)) {
			// one that it passed already costs a turn on the runway
			const float cost = ahead > 40 ? ahead : 1000 - ahead;
			if (cost < best) {
				best = cost;
				pilot.taxi_path = path.points;
			}
		}
	}
	if (pilot.taxi_path.empty()) {
		const auto right = glm::vec3{front.z, 0, -front.x};
		const auto off = right * (runway.width / 2 + 2 * std::max(self.half_span, 10.0f));
		pilot.taxi_path = {self.translation + 80.0f * front + off, self.translation + 160.0f * front + off};
	}
}

static float _departure_altitude(const World& world, const Aircraft& self) {
	const auto& pilot = self.pilot;
	constexpr float HEIGHT = 250;
	float altitude = HEIGHT - pilot.runway.touchdown.y;
	const auto* route = pilot.order.task == PilotTask::ROUTE ? pilot_air_route(world, pilot) : nullptr;
	if (route && pilot.route_next >= 0) {
		const int count = route->points.size();
		altitude = std::max(altitude, route->points[(pilot.route_next + count - 1) % count].departure_altitude);
	}
	return altitude;
}

// some bases are in a cave, the way out is along the deck
static bool _is_under_roof(const World& world, int index) {
	constexpr float FROM = 10, TO = 150; // metres above the aircraft
	const auto& self = world.aircrafts[index];
	SegmentHit hit;
	return self.deck != -1 && world_segment_hit(world, self.translation - glm::vec3{0, FROM, 0}, self.translation - glm::vec3{0, TO, 0}, index, hit) && !hit.is_aircraft;
}

static void _take_off(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	auto& controls = self.controls;
	const auto& runway = pilot.runway;

	controls.wheel_brake = false;
	controls.throttle = 1;
	controls.spoiler.command = controls.reverser.command = 0;
	controls.flap.command = TAKEOFF_FLAPS;
	controls.gear.command = 1;
	const float left = runway.after - _place(runway, self.translation).along;
	const float speed = _speed_on_ground(self);
	if (pilot.phase_time < 2 * SIM_DT) {
		controls.afterburner = self.engine.thrust_abrn > 0 && _takeoff_run(self, state, false) > 0.6f * left;
	}

	if (!aircraft_on_ground(self) && state.climb > 0.5f && pilot.phase_time > 2) {
		pilot_set_phase(pilot, PilotPhase::CLIMB_OUT);
		return;
	}
	// The nose goes up when the wings are strong enough to climb well, or barely fly if the runway ends.
	const float seconds_left = left / std::max(speed, 1.0f);
	if (!_is_under_roof(world, index) && state.airspeed > (seconds_left < 4 ? 1.1f * state.stall_speed : _takeoff_speed(pilot, state))) {
		const float flaps = controls.throttle;
		pilot_steer(self, state, {0, -2.5f, 0});
		controls.throttle = flaps;
		if (aircraft_on_ground(self)) {
			controls.rudder = clamp(-self.forces.propeller_pull, -1.0f, 1.0f);
			// what is enough in the air doesn't lift a nose that points down on its wheels
			constexpr float NOSE_UP = 10; // degrees, no tail touches the ground there
			controls.elevator = std::min(controls.elevator, clamp(-NOSE_UP / std::max(self.maneuver.pitch_input_max, NOSE_UP) - controls.trim, -1.0f, 1.0f));
		}
		return;
	}
	controls.elevator = _stick_on_ground(self, state, 0.8f);
	_steer_wheels(self, _runway_ahead(self, runway, speed));
}

static void _climb_out(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	auto& controls = self.controls;
	const float height = aircraft_altitude(self, world_surface_at(world, self.translation).y) - self.landing_gear.rest_height;

	if (height > 10 && state.climb > 1) {
		controls.gear.command = 0;
	}
	const float stall_clean = state.stall_speed * std::sqrt(1 + self.cl_consts.by_flap * controls.flap.actual);
	if (state.airspeed > 1.35f * stall_clean) {
		controls.flap.command = 0;
	}
	controls.wheel_brake = false;
	controls.reverser.command = 0;

	const float altitude = _departure_altitude(world, self);
	const float speed = std::max(1.7f * stall_clean, 0.6f * pilot_cruise_speed(pilot, state));
	const float track = heading_of(pilot.runway.dir);
	const bool afterburner = controls.afterburner && height < 150;
	Course course {
		.track = pilot_line_track(state, self.translation, pilot.runway.touchdown, track),
		.climb = std::max(pilot_climb_to(state, altitude + 200, 1.4f * _takeoff_speed(pilot, state)), height < 30 ? 1.0f : -INFINITY),
		.speed = speed, .bank_max = height < 50 ? 0.1f : 0.4f, .may_use_afterburner = afterburner,
	};
	if (height > 80) {
		pilot_follow_safely(world, index, state, course, 60);
	} else {
		pilot_follow(self, state, course);
	}
	controls.throttle = std::max(controls.throttle, height < 150 ? 1.0f : 0.0f);

	if (state.altitude > altitude || pilot.phase_time > 180) {
		controls.flap.command = 0;
		controls.gear.command = 0;
		pilot_set_phase(pilot, PilotPhase::FLY);
		// what the order leaves open was measured on the ground
		if (pilot.order.altitude <= 0) {
			pilot.altitude = std::max(pilot.altitude, altitude + 300);
		}
		if (pilot.order.speed <= 0) {
			pilot.speed = 0.7f * pilot_cruise_speed(pilot, state);
		}
	}
}

////////////////////////////// landing //////////////////////////////

// Down to a ship nobody flares, that would miss the wires, and with a real landing speed 5 degrees are too steep for the wheels then. So it
// comes in flatter, and aims so much further that it's as high above the end of the deck.
constexpr float DECK_SINK = 3.5f; // m/s, damage.cpp has what is harmless
constexpr float DECK_AIM = 15;

static float _glide_slope(const Aircraft& self, const Runway& runway) {
	const float slope = std::tan(runway.glide);
	if (!self.is_realistic || runway.carrier_id == 0) {
		return slope;
	}
	return std::min(slope, DECK_SINK / std::max(self.pilot.landing_speed - glm::dot(runway.velocity, runway.dir), 1.0f));
}

void pilot_begin_approach(World& world, int index, const FlightState& state, float distance) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto& runway = pilot.runway;
	const float slope = _glide_slope(self, runway);
	pilot.final_length = clamp(distance > 0 ? distance : FINAL_HEIGHT / slope, 3000.0f, 28000.0f);

	// shorter way first
	const auto right = glm::vec3{runway.dir.z, 0, -runway.dir.x};
	const float radius = 1.2f * pilot_turn_radius(_pattern_speed(pilot, state), HOLDING_BANK);
	const auto entry = runway.touchdown - pilot.final_length * runway.dir;
	const auto length_by = [&](bool left) {
		const auto way = entry + (left ? -radius : radius) * right - self.translation;
		const float d = glm::length(glm::vec2(way.x, way.z));
		if (d < radius) {
			return INFINITY;
		}
		const float sign = left ? -1 : 1;
		const float tangent = heading_of(way) - sign * std::asin(radius / d);
		float arc = sign * angle_between(tangent, heading_of(runway.dir));
		arc = arc < -0.05f ? arc + RADIANS_MAX : arc;
		return std::sqrt(d * d - radius * radius) + arc * radius;
	};
	pilot.turns_left = length_by(true) < length_by(false);

	const auto place = _place(runway, self.translation);
	const float off = std::abs(angle_between(state.track, heading_of(runway.dir)));
	const float height = state.altitude + runway.touchdown.y;
	const bool on_final = -place.along > 2500 && -place.along < pilot.final_length + 2 * radius && off < 0.4f
		&& std::abs(place.across) < 0.15f * -place.along && height < 1.2f * -place.along * slope + 50;
	pilot_set_phase(pilot, on_final ? PilotPhase::FINAL : PilotPhase::APPROACH);
}

static void _approach(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	const auto& runway = pilot.runway;
	const auto right = glm::vec3{runway.dir.z, 0, -runway.dir.x};

	const float speed = _pattern_speed(pilot, state);
	const float radius = 1.2f * pilot_turn_radius(speed, HOLDING_BANK);
	const auto entry = runway.touchdown - pilot.final_length * runway.dir;
	const auto center = entry + (pilot.turns_left ? -radius : radius) * right;

	Course course {};
	course.track = pilot_circle_track(state, self.translation, center, radius, pilot.turns_left, course.turn);
	const auto way = center - self.translation;
	const float path_left = std::max(glm::length(glm::vec2(way.x, way.z)) - radius, 0.0f);

	// as fast as before until it's near, then slow enough for the pattern
	const float cruise = clamp(pilot.speed, speed, pilot_cruise_speed(pilot, state));
	course.speed = path_left > 8000 ? cruise : speed;
	const float height = pilot.final_length * _glide_slope(self, runway);
	const float altitude = height - runway.touchdown.y;
	const float farther = std::max(path_left - 3000, 0.0f) * 0.06f;
	course.climb = pilot_climb_to(state, clamp(state.altitude, altitude, altitude + farther), course.speed);

	const auto place = _place(runway, self.translation);
	const float off = std::abs(angle_between(state.track, heading_of(runway.dir)));
	if (off < 0.6f && std::abs(place.across) < 0.3f * radius && -place.along > 0.45f * pilot.final_length
		&& -place.along < pilot.final_length + 2 * radius && state.altitude < altitude + 0.25f * height && _clear_to_land(world, index, runway)) {
		pilot_set_phase(pilot, PilotPhase::FINAL);
	}
	constexpr float PATIENCE = 600; // seconds
	if (pilot.phase_time > PATIENCE && path_left < radius) {
		pilot_set_phase(pilot, PilotPhase::FLY); // maybe another runway is free
	}
	pilot_follow_safely(world, index, state, course, 100);
}

static void _go_around(Aircraft& self, const char* why) {
	mu::log_debug("'{}' goes around: {}", self.aircraft_template.short_name, why);
	self.controls.throttle = 1;
	self.controls.spoiler.command = self.controls.reverser.command = 0;
	pilot_set_phase(self.pilot, PilotPhase::CLIMB_OUT);
}

static void _final(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	auto& controls = self.controls;
	const auto& runway = pilot.runway;
	const auto place = _place(runway, self.translation);
	const float distance = -place.along;
	const float slope = _glide_slope(self, runway);
	const auto ground = world_surface_at(world, self.translation);
	const float height = aircraft_altitude(self, ground.y) - self.landing_gear.rest_height;
	const bool on_ship = runway.carrier_id != 0;

	if (aircraft_on_ground(self)) {
		pilot.times_too_fast = 0;
		pilot_set_phase(pilot, PilotPhase::ROLL_OUT);
		return;
	}

	constexpr float CONFIGURE_DISTANCE = 7000;
	const bool slow = distance < CONFIGURE_DISTANCE;
	if (slow) {
		controls.gear.command = 1;
		controls.flap.command = 1;
		controls.wheel_brake = on_ship; // it has the hook too
	}
	float speed = slow ? std::max(1.3f * state.stall_speed, pilot.landing_speed) : _pattern_speed(pilot, state);

	// down the glide slope, or level until it's there
	const float aim = slope < std::tan(runway.glide) ? DECK_AIM : 0;
	const float altitude = std::max(distance + aim, 0.0f) * slope - runway.touchdown.y + self.landing_gear.rest_height;
	const float closing = glm::dot(self.velocity - runway.velocity, runway.dir);
	float climb = clamp(-closing * slope + 0.25f * (altitude - state.altitude), -2 * closing * slope, 0.0f);

	if (height < GO_AROUND_HEIGHT && height > 15) {
		const float off = std::abs(angle_between(state.track, heading_of(runway.dir)));
		if (std::abs(place.across) > runway.width / 2 + 5 || off > 0.15f) {
			_go_around(self, "not lined up");
			return;
		}
		if (!_clear_to_land(world, index, runway)) {
			_go_around(self, "the runway isn't clear");
			return;
		}
		// some glide so well that they can't get slower on the way down, take what comes when it tries again
		if (state.airspeed > (1.15f + 0.15f * pilot.times_too_fast) * speed + 5) {
			pilot.times_too_fast++;
			_go_around(self, "too fast");
			return;
		}
	}
	if (distance < -0.5f * runway.after) {
		_go_around(self, "too far");
		return;
	}
	if (!on_ship && height < FLARE_SECONDS * -std::min(state.climb, 0.0f) + 1) {
		climb = std::max(climb, -std::max(height / FLARE_SECONDS, TOUCHDOWN_SINK));
		// Air that sinks pushes it down faster than the engine can wait for. shortcut: both numbers are guessed
		const bool falls = self.is_realistic && state.climb < climb - 1.5f;
		speed = falls ? speed + 10 : 1.05f * state.stall_speed;
		if (self.is_realistic) {
			// It has to brake all the way down, but pilot_follow() only gives 0.8 m/s^2 for each m/s that is missing. So ask for that much more.
			climb += std::max(-state.climb - TOUCHDOWN_SINK, 0.0f) / (0.8f * FLARE_SECONDS);
		}
	}

	Course course {
		.track = _line_track(state, self, runway), .climb = climb, .speed = speed, .bank_max = height < 30 ? 0.1f : 0.45f,
	};
	pilot_follow(self, state, course);
	if (slow && height < 100) {
		controls.spoiler.command = 0; // it takes too long to close
	}
}

static void _roll_out(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	auto& controls = self.controls;
	const auto& runway = pilot.runway;
	const float speed = _speed_on_ground(self);

	if (!aircraft_on_ground(self)) { // it jumped
		constexpr float JUMP_MAX = 15;
		if (aircraft_altitude(self, world_surface_at(world, self.translation).y) > JUMP_MAX + self.landing_gear.rest_height) {
			_go_around(self, "it flies again");
			return;
		}
		pilot_follow(self, state, {
			.track = _line_track(state, self, runway), .climb = -TOUCHDOWN_SINK, .speed = 0, .bank_max = 0.05f,
		});
		controls.throttle = 0;
		controls.spoiler.command = 0;
		return;
	}
	controls.throttle = 0;
	controls.afterburner = false;
	controls.elevator = _stick_on_ground(self, state, 0.9f); // it shall not jump
	controls.spoiler.command = 1;
	controls.wheel_brake = true;
	_steer_wheels(self, _runway_ahead(self, runway, speed));
	if (self.has.reverser) {
		controls.reverser.command = speed > 25;
		controls.throttle = controls.reverser.actual > 0.9f && speed > 25 ? 0.7f : 0.0f;
	}

	if (speed < SPEED_STOPPED) {
		_stand(self);
		if (index == player_index(world)) {
			mu::log_info("the autopilot has landed");
			pilot_disengage(self);
			return;
		}
		if (pilot.order.task == PilotTask::ROUTE) {
			pilot_route_advance(world, self);
		} else if (pilot.order.task != PilotTask::LAND) {
			pilot_set_phase(pilot, PilotPhase::PARKED);
			return;
		}
		if (runway.carrier_id != 0) {
			pilot_set_phase(pilot, pilot.order.task == PilotTask::LAND ? PilotPhase::ARRIVED : PilotPhase::PARKED);
			return;
		}
		_plan_arrival(world, self);
		pilot_set_phase(pilot, PilotPhase::TAXI_IN);
	}
}

void pilot_use_runway(World& world, int index, const FlightState& state) {
	auto& self = world.aircrafts[index];
	auto& pilot = self.pilot;
	_runway_refresh(world, pilot);

	switch (pilot.phase) {
	case PilotPhase::FLY: // but its wheels are on the ground
		if (_speed_on_ground(self) < TAXI_SPEED) {
			pilot_set_phase(pilot, pilot.order.task == PilotTask::LAND ? PilotPhase::ARRIVED : PilotPhase::PARKED);
		} else if (pilot.order.task == PilotTask::LAND) {
			pilot.runway = {.touchdown = self.translation, .dir = heading_dir(state.track), .after = 3000, .width = 45};
			pilot_set_phase(pilot, PilotPhase::ROLL_OUT);
		} else {
			pilot.runway = {.touchdown = self.translation, .dir = heading_dir(state.track), .after = 3000, .width = 45};
			pilot_set_phase(pilot, PilotPhase::TAKE_OFF);
		}
		break;

	case PilotPhase::PARKED: {
		_stand(self);
		constexpr float SECONDS = 5;
		if (pilot.phase_time < SECONDS) {
			break;
		}
		if (pilot.order.task == PilotTask::ROUTE && pilot.route_next < 0) {
			// it stands at the airport where the route begins, so it goes to the one after that
			const auto* route = pilot_air_route(world, pilot);
			if (!route) {
				break;
			}
			float nearest = INFINITY;
			for (int i = 0; i < (int) route->points.size(); i++) {
				glm::vec3 pos;
				if (airport_place_find(world, route->points[i].label, pos) && glm::distance(pos, self.translation) < nearest) {
					nearest = glm::distance(pos, self.translation);
					pilot.route_next = i;
				}
			}
			pilot_route_advance(world, self);
		}
		if (_plan_departure(world, index, state)) {
			pilot_set_phase(pilot, PilotPhase::TAXI_OUT);
			break;
		}
		const auto place = carrier_bring_to_take_off(world, self); // the deck may be too short only from where it stands
		pilot.phase_time = place == DeckPlace::THERE ? 0 : PILOT_WAITS; // look again later
		if (place == DeckPlace::NONE && index == player_index(world)) {
			message_show(world, "AUTOPILOT: NO RUNWAY HERE IS LONG ENOUGH");
		}
		break;
	}

	case PilotPhase::TAXI_OUT: {
		// the last two points are on the runway
		const int left = (int) pilot.taxi_path.size() - pilot.taxi_next;
		if (left <= 2 && !_is_on(pilot.runway, _place(pilot.runway, self.translation), 0) && !_clear_to_take_off(world, index)) {
			_stand(self);
			break;
		}
		const auto place = _place(pilot.runway, self.translation);
		const float off = std::abs(angle_between(heading_of(aircraft_angles(self).front), heading_of(pilot.runway.dir)));
		const bool lined_up = left <= 1 && off < 0.06f && std::abs(place.across) < pilot.runway.width / 4;
		if (_taxi(world, index, state) || lined_up) {
			if (off > 0.2f) {
				// it couldn't turn in time, so take some more metres of the runway. With only a few of them a long one snakes to the other end of it
				const float more = self.is_realistic ? std::max(60.0f, 8 * self.landing_gear.wheelbase / std::tan(MAX_WHEEL_STEER_ANGLE)) : 60;
				pilot.taxi_path.push_back(pilot.runway.touchdown + (place.along + more) * pilot.runway.dir);
				break;
			}
			if (_clear_to_take_off(world, index)) {
				pilot_set_phase(pilot, PilotPhase::TAKE_OFF);
			} else {
				_stand(self);
			}
		}
		break;
	}

	case PilotPhase::TAKE_OFF:
		_take_off(world, index, state);
		break;
	case PilotPhase::CLIMB_OUT:
		_climb_out(world, index, state);
		break;
	case PilotPhase::APPROACH:
		_approach(world, index, state);
		break;
	case PilotPhase::FINAL:
		_final(world, index, state);
		break;
	case PilotPhase::ROLL_OUT:
		_roll_out(world, index, state);
		break;

	case PilotPhase::TAXI_IN:
		if (_taxi(world, index, state)) {
			_stand(self);
			self.controls.flap.command = 0;
			pilot_set_phase(pilot, pilot.order.task == PilotTask::LAND ? PilotPhase::ARRIVED : PilotPhase::PARKED);
		}
		break;

	case PilotPhase::ARRIVED:
		_stand(self);
		if (pilot.order.task != PilotTask::LAND) {
			pilot_set_phase(pilot, PilotPhase::PARKED);
		}
		break;
	}
}
