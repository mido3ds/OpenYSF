#include "world.h"

// slope that passengers and the traffic like
constexpr float CLIMB_SLOPE_MAX   = 0.25f;
constexpr float DESCENT_SLOPE_MAX = 0.1f;

FlightState pilot_flight_state(const World& world, const Aircraft& self) {
	FlightState state {};
	state.is_realistic = self.is_realistic;
	const auto air_velocity = self.velocity - self.wind;
	state.airspeed = glm::length(air_velocity);
	state.air_dir = state.airspeed > 1 ? air_velocity / state.airspeed : aircraft_angles(self).front;
	const auto up = self.orientation * glm::vec3{0, -1, 0};
	state.up = normalize_or_zero(up - glm::dot(up, state.air_dir) * state.air_dir);
	state.altitude = -self.translation.y;
	state.climb = -self.velocity.y;
	state.air_climb = self.is_realistic ? -self.wind.y : 0;
	state.ground_speed = glm::length(glm::vec2(self.velocity.x, self.velocity.z));
	state.track = heading_of(state.ground_speed > 1 ? self.velocity : aircraft_angles(self).front);
	state.air_density = air_density_at(world.scenery.root_fld.base_elevation + state.altitude);
	state.mass = aircraft_mass_total(self);
	state.stall_speed = aircraft_stall_speed(self, state.air_density);
	state.excess = (aircraft_calc_thrust(self, 1, false, state.airspeed, state.air_density) - self.forces.drag) / (state.mass * GRAVITY);
	const float wings = state.stall_speed > 0 ? glm::length2(state.airspeed / state.stall_speed) : 1;
	state.load_max = std::min(wings, self.crash.load_max / LOAD_BREAKS);
	if (self.pilot.load_max > 0) {
		state.load_max = std::min(state.load_max, self.pilot.load_max);
	}
	return state;
}

void pilot_steer(Aircraft& self, const FlightState& state, const glm::vec3& accel, float quickness) {
	auto& controls = self.controls;
	const auto& maneuver = self.maneuver;
	const auto turning = aircraft_turning(self);

	// what the wings have to do: gravity pulls to the other side
	auto lift = accel - glm::vec3{0, GRAVITY, 0};
	lift -= glm::dot(lift, state.air_dir) * state.air_dir;

	// The stick is a weak and slow spring where the air is slow, see _turn() of the physics. Move it farther until the nose
	// and the wings get to where they should be, and hold against what still moves, so all aircraft follow as fast as
	// critically damped springs with `quickness` radians/s.
	const float effect = clamp((state.airspeed - maneuver.speed_min) / std::max(maneuver.speed_full - maneuver.speed_min, 1.0f), 0.0f, 1.0f);

	const float bank_error = std::atan2(glm::dot(glm::cross(state.up, lift), state.air_dir), glm::dot(state.up, lift));
	const float roll_by_stick = effect * turning.roll_damper * turning.roll_rate; // radians/s^2
	controls.aileron = roll_by_stick <= 0.01f ? 0 : clamp((quickness * quickness * bank_error + self.forces.propeller_roll
		- (2 * quickness - turning.roll_damper) * self.angular_velocity.z) / roll_by_stick, -1.0f, 1.0f);
	const auto& c = self.cl_consts;
	const float aoa_now = aircraft_angle_of_attack(self), half_middle = aircraft_wing_half_middle(self);
	const float roll_max = effect * turning.roll_rate;
	if (self.is_realistic && roll_max * half_middle > 0) {
		// Not so much that the half whose aileron goes down stalls, or it rolls the other way. The stick makes room for more, see below. If a wing
		// drops they go with it, which lifts it out of the stall: against that they would hold it in a spin.
		const float room = std::max(0.95f * (aoa_now < 0 ? -c.aoa_crit_neg : c.aoa_crit_pos) - std::abs(aoa_now), 0.0f);
		const float faster = glm::radians(room) * state.airspeed / half_middle;
		const float roll = self.angular_velocity.z;
		controls.aileron = clamp(clamp(controls.aileron * roll_max, roll - faster, roll + faster) / roll_max, -1.0f, 1.0f);
	}
	controls.rudder = clamp(ADVERSE_YAW_COEFF * controls.aileron - self.forces.propeller_pull, -1.0f, 1.0f); // no sideslip, see _turn() of the physics

	// degrees of angle of attack that give that force, thrust helps when the nose is up
	const float pull = glm::dot(state.up, lift);
	const float dynamic = 0.5f * state.air_density * state.airspeed * state.airspeed * self.wing_area;
	const float lift_at_0 = dynamic * aircraft_calc_lift_coeff(self, 0);
	const float lift_by_degree = dynamic * aircraft_calc_lift_coeff(self, 1) - lift_at_0 + glm::radians(1.0f) * self.forces.thrust;
	const float aoa_max = maneuver.pitch_input_max;
	const float aoa_min = aircraft_stick_aoa(self, -1);
	float stick_back = 0;
	if (lift_by_degree > 0 && aoa_max > 0) {
		constexpr float STALL_MARGIN = 0.92f;
		float aoa = clamp((pull * state.mass - lift_at_0) / lift_by_degree,
			STALL_MARGIN * aoa_min, STALL_MARGIN * std::min(aoa_max, c.aoa_crit_pos));

		const float spring = effect * turning.pitch_spring;
		if (spring > 0.1f && !aircraft_on_ground(self)) {
			const auto path_omega = glm::inverse(self.orientation) * (glm::cross(state.air_dir, self.acceleration) / std::max(state.airspeed, 1.0f));
			const float now = aircraft_angle_of_attack(self);
			const float turns = glm::degrees(self.angular_velocity.x - path_omega.x);
			aoa = now + (quickness * quickness * (aoa - now) - (2 * quickness - turning.pitch_damper) * turns) / spring;
			if (self.is_realistic) {
				// The half of the wing that goes down, or whose aileron does, stalls before the other one. So roll first and pull then.
				// shortcut: both are guessed, parts of the critical angle
				constexpr float HALF_MARGIN = 0.85f; // sideslip and gusts take some more
				constexpr float ROLLING_MIN = 0.5f;  // what is left to pull with in any roll
				const float roll = std::abs(self.angular_velocity.z - controls.aileron * roll_max) * half_middle;
				const float by_roll = glm::degrees(roll / std::max(state.airspeed, 1.0f));
				aoa = clamp(aoa, std::min(HALF_MARGIN * c.aoa_crit_neg + by_roll, ROLLING_MIN * c.aoa_crit_neg),
					std::max(HALF_MARGIN * c.aoa_crit_pos - by_roll, ROLLING_MIN * c.aoa_crit_pos));
			}
			aoa = clamp(aoa, aoa_min, aoa_max);
		}
		stick_back = aoa > 0 ? aoa / aoa_max : aoa_min < 0 ? -aoa / aoa_min : 0;
	}
	controls.elevator = clamp(-stick_back - controls.trim, -1.0f, 1.0f);
}

void pilot_hold_speed(Aircraft& self, const FlightState& state, float speed, bool may_use_afterburner) {
	auto& controls = self.controls;

	// without the part of the spoiler, else it opens and closes forever
	const auto& c = self.cd_consts;
	const float by_spoiler = c.by_spoiler * controls.spoiler.actual;
	const float all = 1 + c.by_flap * controls.flap.actual + c.by_gear * controls.gear.actual + by_spoiler
		+ c.by_variable_wing * controls.variable_wing.actual;
	const float drag = self.forces.drag * (1 - by_spoiler / all);

	constexpr float GAIN = 0.3f; // m/s^2 for each m/s
	const float weight = state.mass * GRAVITY;
	const float slope = -state.air_dir.y;
	const float needed = drag + weight * slope + state.mass * clamp(GAIN * (speed - state.airspeed), -3.0f, 3.0f);

	const auto thrust = [&](float throttle, bool afterburner) {
		return aircraft_calc_thrust(self, throttle, afterburner, state.airspeed, state.air_density);
	};
	controls.afterburner = may_use_afterburner && self.engine.thrust_abrn > 0 && needed > 1.02f * thrust(1, false);
	// slow propellers don't get stronger evenly
	float from = controls.afterburner ? AFTERBURNER_THROTTLE_THRESHOLD : 0, to = 1;
	for (int i = 0; i < 7; i++) {
		const float middle = (from + to) / 2;
		(thrust(middle, controls.afterburner) < needed ? from : to) = middle;
	}
	controls.throttle = to < 0.01f ? 0 : to;

	const float too_much = -(needed - std::min(thrust(0, false), 0.0f)) / weight;
	constexpr float CLOSED_UNTIL = 0.03f; // g, engines take seconds to follow
	controls.spoiler.command = clamp((too_much - CLOSED_UNTIL) / 0.1f, 0.0f, 1.0f);
}

void pilot_follow(Aircraft& self, const FlightState& state, Course course) {
	// never so steep that the wings would have to give more than they can
	const float load = std::max(0.8f * state.load_max, 1.02f);
	const float bank_max = std::min(course.bank_max, std::acos(1 / load));

	// it doesn't get faster by itself anymore, so it has to go down
	constexpr float NEAR_STALL = 1.12f;
	if (state.airspeed < NEAR_STALL * state.stall_speed && course.speed > NEAR_STALL * state.stall_speed) {
		course.climb = std::min(course.climb, state.air_climb - 0.06f * state.airspeed);
	}

	constexpr float TURN_GAIN = 0.35f, CLIMB_GAIN = 0.8f; // 1/s, slower than aircraft roll and pitch
	// g that passengers like, but not in a steep dive after a fight
	const float too_steep = (course.climb - state.climb) / std::max(state.airspeed, 1.0f);
	const float pull_max = std::min(std::max(0.5f, 8 * too_steep), load - 1);
	const float up = clamp(CLIMB_GAIN * (course.climb - state.climb), -0.5f * GRAVITY, pull_max * GRAVITY);
	const float side_max = std::tan(bank_max) * (GRAVITY + up);
	const float side = clamp(state.ground_speed * (TURN_GAIN * angle_between(state.track, course.track) + course.turn), -side_max, side_max);

	const auto front = heading_dir(state.track);
	const auto right = glm::vec3{front.z, 0, -front.x};
	pilot_steer(self, state, side * right - glm::vec3{0, up, 0});
	pilot_hold_speed(self, state, course.speed, course.may_use_afterburner);
}

float pilot_climb_to(const FlightState& state, float altitude, float speed) {
	constexpr float GAIN = 0.15f; // 1/s
	// Speed first: who climbs with too little of it stalls.
	const float speed_min = std::max(1.25f * state.stall_speed, 0.85f * speed);
	// It may get slower, but doesn't have to go down as long as it isn't slow. In a realistic flight who is faster than his engine
	// can hold climbs a little too, or an F-104 at Mach 1 stays below the height that it wants until its fuel is gone.
	const float slope_min = state.airspeed <= speed_min ? -DESCENT_SLOPE_MAX : state.is_realistic ? 0.1f * (1 - speed_min / state.airspeed) : 0;
	const float slope_max = clamp(0.9f * state.excess + 0.5f * (1 - speed_min / std::max(state.airspeed, 1.0f)), slope_min, CLIMB_SLOPE_MAX);
	// Slopes are through the air. In air that sinks faster than it can climb it has to sink too, or it gets slower until it stalls.
	const float climb_max = state.air_climb + slope_max * state.airspeed;
	return clamp(GAIN * (altitude - state.altitude), std::min(-DESCENT_SLOPE_MAX * state.airspeed, climb_max), climb_max);
}

float pilot_circle_track(const FlightState& state, const glm::vec3& pos, const glm::vec3& center, float radius, bool turns_left, float& turn) {
	const auto way = center - pos;
	const float distance = glm::length(glm::vec2(way.x, way.z));
	const float to_center = heading_of(way);
	// The tangent is acos(radius/distance) away from the direction of the circle, which is too nervous near the circle.
	const float outside = distance / radius - 1;
	const float inwards = outside > 0 ? std::min(std::acos(1 / (1 + outside)), 2 * outside) : std::max(2 * outside, -1.0f);
	const float sign = turns_left ? -1 : 1;
	turn = outside < 0.1f ? sign * state.ground_speed / radius : 0;
	return to_center - sign * (RADIANS_MAX / 4 - inwards);
}

float pilot_line_track(const FlightState& state, const glm::vec3& pos, const glm::vec3& point, float track) {
	const auto dir = heading_dir(track);
	const auto right = glm::vec3{dir.z, 0, -dir.x};
	const float across = glm::dot(pos - point, right);
	constexpr float SECONDS = 8; // to get to a third of the distance
	return track - clamp(std::atan(across / (SECONDS * std::max(state.ground_speed, 10.0f))), -0.8f, 0.8f);
}

float pilot_turn_radius(float speed, float bank) {
	return speed * speed / (GRAVITY * std::tan(bank));
}
