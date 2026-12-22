#include "world.h"

// shortcut: guessed grip of tyres, the .dat files only have REFLNRWY, use it when landings are compared to YSFLIGHT
constexpr float WHEEL_SIDE_GRIP = 0.8f;

// how fast (1/s) the wheels bring an aircraft that stands on them back to level
constexpr float WHEEL_LEVELING = 2.0f;

// side force for each radian of sideslip, about what a fuselage and a fin have
constexpr float SIDE_FORCE_SLOPE = 1.0f;

// how many degrees after the critical angle of attack a wing takes to lose its lift
constexpr float STALL_RANGE = 10.0f;

// 0 at from, 1 at to, straight between them
static float _ramp(float x, float from, float to) {
	return x <= from ? 0.0f : x >= to ? 1.0f : (x - from) / (to - from);
}

static float _sideslip(const Aircraft& self) {
	const auto v = glm::inverse(self.orientation) * self.velocity;
	return glm::length(v) < 0.1f ? 0.0f : std::atan2(v.x, std::sqrt(v.y * v.y + v.z * v.z));
}

float aircraft_angle_of_attack(const Aircraft& self) {
	const auto v = glm::inverse(self.orientation) * self.velocity;
	if (std::hypot(v.y, v.z) < 0.1f) {
		return 0;
	}
	return glm::degrees(std::atan2(v.y, v.z));
}

// 0 -> air follows the wing, 1 -> it's a flat plate in the wind
static float _stall_ratio(const Aircraft& self, float angle_of_attack) {
	const auto& c = self.cl_consts;
	return std::max(_ramp(angle_of_attack, c.aoa_crit_pos, c.aoa_crit_pos + STALL_RANGE),
		_ramp(-angle_of_attack, -c.aoa_crit_neg, -c.aoa_crit_neg + STALL_RANGE));
}

float aircraft_calc_drag_coeff(const Aircraft& self, float angle_of_attack) {
	const auto& c = self.cd_consts;
	const float aoa = clamp(angle_of_attack, self.cl_consts.aoa_crit_neg, self.cl_consts.aoa_crit_pos);
	const float flying = c.zero + c.induced * aoa * aoa;
	const float plate = c.zero + 2 * std::pow(std::sin(glm::radians(angle_of_attack)), 2.0f);
	return glm::mix(flying, plate, _stall_ratio(self, angle_of_attack))
		* (1 + c.by_flap * self.controls.flap.actual
			+ c.by_gear * self.controls.gear.actual
			+ c.by_spoiler * self.controls.spoiler.actual
			+ c.by_variable_wing * self.controls.variable_wing.actual);
}

float aircraft_calc_lift_coeff(const Aircraft& self, float angle_of_attack) {
	const auto& c = self.cl_consts;
	const float flying = c.zero + c.slope * clamp(angle_of_attack, c.aoa_crit_neg, c.aoa_crit_pos);
	const float plate = std::sin(2 * glm::radians(angle_of_attack));
	return glm::mix(flying, plate, _stall_ratio(self, angle_of_attack))
		* (1 + c.by_flap * self.controls.flap.actual
			+ c.by_variable_wing * self.controls.variable_wing.actual);
}

float aircraft_calc_thrust(const Aircraft& self, float throttle, bool afterburner, float speed, float air_density) {
	const auto& engine = self.engine;
	const float force = engine.propeller_power > 0
		? engine.propeller_power / std::max(speed, engine.propeller_min_speed) // T=P/V
		: afterburner ? engine.thrust_abrn : engine.thrust_mili;
	return throttle * force * air_density / air_density_at(0);
}

bool aircraft_on_ground(const Aircraft& self, float ground_y) {
	return self.translation.y >= ground_y - AIRCRAFT_STAND_HEIGHT - 0.01f;
}

float aircraft_mass_total(const Aircraft& self) {
	return self.mass.clean + self.mass.fuel + self.mass.load;
}

float aircraft_load_factor(const Aircraft& self, float ground_y) {
	const float lift_g = self.forces.airlift / (aircraft_mass_total(self) * GRAVITY);
	return aircraft_on_ground(self, ground_y) ? std::max(lift_g, 1.0f) : lift_g;
}

glm::vec3 aircraft_thrust(const Aircraft& self) {
	const auto dir = glm::mix(self.engine.nozzle_dirs[0], self.engine.nozzle_dirs[1], self.controls.nozzle.actual);
	return self.orientation * normalize_or_zero(dir) * self.forces.thrust;
}

glm::vec3 aircraft_drag(const Aircraft& self) {
	return -normalize_or_zero(self.velocity) * self.forces.drag;
}

glm::vec3 aircraft_airlift(const Aircraft& self) {
	const auto right = self.orientation * glm::vec3{1, 0, 0};
	return normalize_or_zero(glm::cross(right, self.velocity)) * self.forces.airlift;
}

glm::vec3 aircraft_side(const Aircraft& self) {
	return self.orientation * glm::vec3{1, 0, 0} * self.forces.side;
}

glm::vec3 aircraft_weight(const Aircraft& self) {
	return glm::vec3{0, 1, 0} * self.forces.weight;
}

glm::vec3 aircraft_forces_total(const Aircraft& self) {
	return aircraft_weight(self) + aircraft_airlift(self) + aircraft_side(self) + aircraft_drag(self) + aircraft_thrust(self);
}

static void _engine_advance(Aircraft& self) {
	constexpr float DT = SIM_DT;

	self.controls.throttle = clamp(self.controls.throttle, 0.0f, 1.0f);
	if (self.controls.throttle < AFTERBURNER_THROTTLE_THRESHOLD || self.engine.thrust_abrn <= 0) {
		self.controls.afterburner = false;
	}

	if (self.mass.fuel > 0) {
		const float rate = self.engine.fuel_mili + (self.controls.afterburner ? self.engine.fuel_abrn : 0);
		self.mass.fuel = std::max(self.mass.fuel - rate * self.engine.speed_percent * DT, 0.0f);
	}
	self.engine.cutoff = self.mass.fuel <= 0;

	const float target = self.engine.cutoff ? 0.0f : self.controls.throttle;
	constexpr float MAX_STEP = DT / ENGINE_PROPELLERS_RESISTENCE;
	self.engine.speed_percent += clamp(target - self.engine.speed_percent, -MAX_STEP, MAX_STEP);
}

static void _forces_update(Aircraft& self) {
	const float air_density = air_density_at(-self.translation.y);
	const float speed = glm::length(self.velocity);
	const float aoa = aircraft_angle_of_attack(self);
	const float dynamic_force = 0.5f * air_density * speed * speed * self.wing_area;

	const float reverse = 1 - self.controls.reverser.actual * (1 + self.engine.reverser_efficiency);
	self.forces.thrust = self.engine.cutoff ? 0.0f
		: aircraft_calc_thrust(self, self.engine.speed_percent, self.controls.afterburner, speed, air_density)
			* (self.engine.reverser_efficiency > 0 ? reverse : 1.0f);
	self.forces.weight  = aircraft_mass_total(self) * GRAVITY;
	self.forces.airlift = dynamic_force * aircraft_calc_lift_coeff(self, aoa);
	self.forces.drag    = dynamic_force * aircraft_calc_drag_coeff(self, aoa);
	self.forces.side    = -dynamic_force * SIDE_FORCE_SLOPE * std::sin(_sideslip(self));
}

// wheels roll to the front and hold sideways. normal_accel: how strong (m/s^2) they are pressed to the ground
static void _wheels_apply(Aircraft& self, float brake_coeff, float normal_accel) {
	const auto front = self.orientation * glm::vec3{0, 0, 1};
	const auto along = normalize_or_zero({front.x, 0, front.z});
	const glm::vec3 side {along.z, 0, -along.x};

	// friction stops, and holds what stands, but never pushes back
	const auto slow_down = [&](float v, float coeff) {
		const float max_change = coeff * normal_accel * (float) SIM_DT;
		return v - clamp(v, -max_change, max_change);
	};
	const float rolling = self.friction_coeff + (self.controls.wheel_brake ? brake_coeff : 0);
	self.velocity = along * slow_down(glm::dot(self.velocity, along), rolling)
		+ side * slow_down(glm::dot(self.velocity, side), WHEEL_SIDE_GRIP)
		+ glm::vec3{0, self.velocity.y, 0};
}

// The stick asks for an angle of attack (MXIPTAOA) and a roll speed (MXIPTROL), the rudder for a sideslip (MXIPTSSA).
// "CPITMANE corresponds to Spring Constant K, CPITSTAB corresponds to Damper Constant B" say the files, and that
// "to be critically damped, B=2*sqrt(K)".
// shortcut: damped at least critically, else most jets swing for seconds, use only B when compared to YSFLIGHT.
static void _turn(Aircraft& self, bool on_ground) {
	constexpr float DT = SIM_DT;
	const auto& maneuver = self.maneuver;
	const auto& controls = self.controls;
	const float speed = glm::length(self.velocity);

	// 0 -> too slow for wings and tail to do anything. A helicopter has no input angles, it always hovers.
	const float effect = maneuver.pitch_input_max > 0 ? _ramp(speed, maneuver.speed_min, maneuver.speed_full) : 0.0f;

	// the nose has to turn with the path of flight to keep its angles to the air
	glm::vec3 path_omega {};
	if (speed > 1) {
		path_omega = glm::inverse(self.orientation) * (glm::cross(self.velocity, self.acceleration) / (speed * speed));
	}

	const float stick_back = clamp(-(controls.elevator + controls.trim), -1.0f, 1.0f);
	const float aoa_target = stick_back * (stick_back > 0 ? maneuver.pitch_input_max
		: std::min(maneuver.pitch_input_max, -self.cl_consts.aoa_crit_neg));
	// the wing that goes down has less drag, so a roll to the right pulls the nose to the left
	const float sideslip_target = (ADVERSE_YAW_COEFF * controls.aileron - controls.rudder) * maneuver.yaw_input_max;

	const auto damper = [](float spring, float damper) { return std::max(damper, 2 * std::sqrt(spring)); };
	const float pitch_damper = damper(maneuver.pitch_spring, maneuver.pitch_damper);
	const float yaw_damper   = damper(maneuver.yaw_spring, maneuver.yaw_damper);

	const auto hover_omega = glm::vec3{stick_back, controls.rudder, controls.aileron} * maneuver.hover_omega;
	auto& omega = self.angular_velocity;
	omega += DT * glm::vec3 {
		effect * maneuver.pitch_spring * (glm::radians(aoa_target - aircraft_angle_of_attack(self)))
			- pitch_damper * (omega.x - glm::mix(hover_omega.x, path_omega.x, effect)),
		effect * maneuver.yaw_spring * (_sideslip(self) - glm::radians(sideslip_target))
			- yaw_damper * (omega.y - glm::mix(hover_omega.y, path_omega.y, effect)),
		maneuver.roll_damper
			* (glm::mix(hover_omega.z, controls.aileron * glm::radians(maneuver.roll_input_max), effect) - omega.z),
	};

	if (on_ground) {
		const auto right = self.orientation * glm::vec3{1, 0, 0};
		const auto front = self.orientation * glm::vec3{0, 0, 1};
		const float pitch = std::asin(clamp(-front.y, -1.0f, 1.0f));
		const float bank  = std::asin(clamp(right.y, -1.0f, 1.0f));

		// the nose wheel comes down when the elevator can't hold it up, and doesn't sink
		const float level_omega = -pitch * WHEEL_LEVELING;
		omega.x = glm::mix(level_omega, std::max(omega.x, level_omega), effect);
		omega.z = -bank * WHEEL_LEVELING;

		// steer, but not more than tyres can hold
		const float along = glm::dot(self.velocity, front);
		const float max_omega = WHEEL_SIDE_GRIP * GRAVITY / std::max(speed, 0.1f);
		omega.y = clamp(along * std::tan(controls.rudder * MAX_WHEEL_STEER_ANGLE) / self.wheelbase, -max_omega, max_omega);
	}

	const float omega_mag = glm::length(omega);
	if (omega_mag > 0.0001f) {
		self.orientation = glm::normalize(self.orientation * glm::angleAxis(omega_mag * DT, omega / omega_mag));
	}
}

namespace sys {

	void _aircrafts_apply_physics(World& world) {
		DEF_SYSTEM

		for (Aircraft& aircraft : world.aircrafts) {
			if (!aircraft.visible) {
				continue;
			}
			if (aircraft.damage.destroyed) {
				aircraft_wreck_advance(world, &aircraft - world.aircrafts.data());
				continue;
			}

			if (aircraft.auto_variable_wing) {
				const auto speeds = aircraft.variable_wing_speeds;
				aircraft.controls.variable_wing.command = 1 - _ramp(glm::length(aircraft.velocity), speeds[0], speeds[1]);
			}
			aircraft_controls_advance(aircraft.controls, SIM_DT);
			_engine_advance(aircraft);
			_forces_update(aircraft);

			aircraft.acceleration = aircraft_forces_total(aircraft) / aircraft_mass_total(aircraft);
			aircraft.velocity += aircraft.acceleration * (float) SIM_DT;

			// the ground carries what the wings don't
			const auto stand_y = [&] {
				return world_surface_at(world, aircraft.translation).y - AIRCRAFT_STAND_HEIGHT;
			};
			bool on_ground = aircraft.translation.y + aircraft.velocity.y * (float) SIM_DT >= stand_y();
			if (on_ground) {
				aircraft.translation.y = stand_y();
				_wheels_apply(aircraft, world.settings.brake_coeff, std::max(aircraft.acceleration.y, 0.0f));
				aircraft.velocity.y = std::min(aircraft.velocity.y, 0.0f);
				aircraft.acceleration.y = std::min(aircraft.acceleration.y, 0.0f);
			}

			// shortcut: no aircraft is faster than MAXSPEED, even in a dive, drop it when high speed drag is modelled
			const float speed = glm::length(aircraft.velocity);
			if (speed > aircraft.max_velocity) {
				aircraft.velocity *= aircraft.max_velocity / speed;
			}

			aircraft.translation += (float) SIM_DT * aircraft.velocity;
			if (const float y = stand_y(); on_ground && y - aircraft.translation.y < 1) { // more is the edge of a deck
				aircraft.translation.y = y;
			}

			_turn(aircraft, on_ground);

			aircraft.current_aabb = aabb_transform(aircraft.initial_aabb,
				local_euler_angles_matrix(aircraft_angles(aircraft), aircraft.translation));
		}
	}

} // namespace sys
