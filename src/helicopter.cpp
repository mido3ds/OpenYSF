#include "helicopter.h"

#include <algorithm>

#include "world.h"

// shortcut: guessed and the same for all, as a careful pilot flies. No .dat file has such numbers.
constexpr float LEAN_MAX  = 25 * RADIANS_MAX / DEGREES_MAX; // of the nose, at MAXSPEED the air holds the whole weight that it makes
constexpr float BANK_MAX  = 40 * RADIANS_MAX / DEGREES_MAX;
constexpr float CLIMB_MAX = 10, SINK_MAX = 12; // m/s, at both ends of the throttle
constexpr float THROTTLE_MIDDLE = 0.07f;       // so far from hover_throttle it neither climbs nor sinks, a tap of a key can't jump over that
constexpr float CLIMB_SECONDS = 0.7f;          // until it climbs as the throttle says
constexpr float LIFT_MAX = 1.7f;               // times the weight at the sea, so it can't climb forever

void helicopter_load(Aircraft& self) {
	auto& rotor = self.rotor = {};
	// AIRCLASS HELICOPTER
	rotor.exists = datmap_get_str(self.dat, "AIRCLASS") == "HELICOPTER";
	if (!rotor.exists) {
		return;
	}
	// REFTCRUS 0.8                  #CRUISING THROTTLE SETTING
	rotor.hover_throttle = 0.8f;
	datmap_get_floats(self.dat, "REFTCRUS", {&rotor.hover_throttle});
	rotor.hover_throttle = clamp(rotor.hover_throttle, 0.3f, 0.9f);
	// MAXSPEED 250km/h              #MAXIMUM SPEED
	rotor.speed_max = 250 / 3.6f;
	datmap_get_floats(self.dat, "MAXSPEED", {&rotor.speed_max});
	rotor.speed_max = std::max(rotor.speed_max, 10.0f);
	// PSTMPTCH, PSTMYAW_ and PSTMROLL are how fast it turns
	auto& omega = self.maneuver.hover_omega;
	omega = {omega.x > 0 ? omega.x : 0.7f, omega.y > 0 ? omega.y : 0.5f, omega.z > 0 ? omega.z : 1.4f};
}

// unit, where the thrust pushes to, in the aircraft
static glm::vec3 _thrust_dir(const Aircraft& self) {
	const auto dir = normalize_or_zero(glm::mix(self.engine.nozzle_dirs[0], self.engine.nozzle_dirs[1], self.controls.nozzle.actual));
	return dir == glm::vec3{} ? glm::vec3{0, -1, 0} : dir;
}

// m/s that the throttle asks for, height: of the wheels above the ground
static float _climb_target(const Aircraft& self, float height) {
	const auto& rotor = self.rotor;
	const float throttle = self.engine.cutoff ? 0.0f : self.engine.speed_percent;
	const float more = throttle - rotor.hover_throttle - THROTTLE_MIDDLE, less = rotor.hover_throttle - THROTTLE_MIDDLE - throttle;
	if (more > 0) {
		return CLIMB_MAX * more / (1 - rotor.hover_throttle - THROTTLE_MIDDLE);
	}
	// the air under the rotor can't get away near the ground, so it comes down softly
	return less > 0 ? -std::min(SINK_MAX * less / (rotor.hover_throttle - THROTTLE_MIDDLE), 1 + 0.4f * std::max(height, 0.0f)) : 0;
}

void helicopter_forces_update(Aircraft& self, float ground_y, float air_density) {
	const float weight = aircraft_mass_total(self) * GRAVITY;
	const float speed = aircraft_airspeed(self) / self.rotor.speed_max;
	auto& forces = self.forces;
	forces.weight = weight;
	forces.airlift = forces.side = forces.dynamic = 0;
	forces.drag = weight * std::tan(LEAN_MAX) * speed * (0.4f + 0.6f * speed);

	const float up = -(self.orientation * _thrust_dir(self)).y; // 1 -> it lifts, 0 -> it only pushes
	if (aircraft_on_ground(self) && self.engine.speed_percent < self.rotor.hover_throttle) {
		forces.thrust = 0.9f * weight * self.engine.speed_percent / self.rotor.hover_throttle; // stands on its wheels
		return;
	}
	const float height = aircraft_altitude(self, ground_y) - self.landing_gear.rest_height;
	const float climb = -self.velocity.y;
	const float lift = 1 + (_climb_target(self, height) - climb) / (CLIMB_SECONDS * GRAVITY);
	forces.thrust = weight * clamp(lift / std::max(up, 0.6f), 0.0f, LIFT_MAX * air_density / air_density_at(0));
}

glm::vec3 hover_steer(const Aircraft& self, glm::vec2 stick, float rudder, const glm::vec3& velocity) {
	const auto front = self.orientation * glm::vec3{0, 0, 1};
	const auto right = self.orientation * glm::vec3{1, 0, 0};
	const auto up = self.orientation * glm::vec3{0, -1, 0};
	const float pitch = std::asin(clamp(-front.y, -1.0f, 1.0f));
	const float bank = std::atan2(right.y, -up.y);

	const auto along = heading_dir(heading_of(front));
	const glm::vec2 speed {glm::dot(velocity, along), glm::dot(velocity, glm::vec3{along.z, 0, -along.x})}; // to the front, to the right

	// nobody pushes the stick: lean back until it stands still, when it's slow enough for that
	constexpr float BRAKE = 0.07f, BRAKE_MAX = 0.3f; // radians for each m/s, radians
	const float slow = 1 - glm::smoothstep(12.0f, 25.0f, glm::length(speed));
	const auto hold = [&](float stick, float speed) {
		return slow * (1 - glm::smoothstep(0.02f, 0.2f, std::abs(stick))) * clamp(-BRAKE * speed, -BRAKE_MAX, BRAKE_MAX);
	};
	const auto dir = _thrust_dir(self);
	const float rest = std::atan2(dir.z, -dir.y); // with the nose so high the thrust points straight up
	const float pitch_target = rest - LEAN_MAX * stick.x - hold(stick.x, speed.x);
	const float bank_target = BANK_MAX * stick.y + hold(stick.y, speed.y);

	const auto& omega_max = self.maneuver.hover_omega;
	constexpr float SPRING = 3; // 1/s
	const float pitch_rate = clamp(SPRING * (pitch_target - pitch), -omega_max.x, omega_max.x);
	const float bank_rate = clamp(SPRING * std::remainder(bank_target - bank, RADIANS_MAX), -omega_max.z, omega_max.z);

	// the pedals turn it, and where it's fast the tail follows the way that it leans to
	const float fast = glm::smoothstep(5.0f, 20.0f, speed.x);
	float turn = rudder * omega_max.y;
	if (fast > 0) {
		turn += fast * (GRAVITY * std::tan(clamp(bank, -1.0f, 1.0f)) / std::max(speed.x, 5.0f) + std::atan2(speed.y, speed.x));
	}

	// from heading, pitch and bank to the axes of the aircraft
	return {
		pitch_rate * std::cos(bank) + turn * std::sin(bank) * std::cos(pitch),
		turn * std::cos(bank) * std::cos(pitch) - pitch_rate * std::sin(bank),
		bank_rate - turn * std::sin(pitch),
	};
}
