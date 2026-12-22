#include "world.h"

namespace sys {

	// allow user control over camera tracked aircraft
	void _aircrafts_apply_user_controls(World& world) {
		DEF_SYSTEM

		if (world.camera.aircraft == nullptr) {
			return;
		}
		auto& self = *world.camera.aircraft;

		if (world.events.mouse_plane_control_enabled) {
			self.elevator_perc += -world.events.mouse_dy * MOUSE_SENSITIVITY;
			self.elevator_perc -= glm::sign(self.elevator_perc) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			if (std::abs(self.elevator_perc) <= 0.1f) {
				self.elevator_perc = 0;
			}
			self.elevator_perc = glm::clamp(self.elevator_perc, -1.0f, 1.0f);

			self.right_aileron_perc += world.events.mouse_dx * MOUSE_SENSITIVITY;
			self.right_aileron_perc -= glm::sign(self.right_aileron_perc) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			if (std::abs(self.right_aileron_perc) <= 0.1f) {
				self.right_aileron_perc = 0;
			}
			self.right_aileron_perc = glm::clamp(self.right_aileron_perc, -1.0f, 1.0f);
		} else {
			if (world.events.stick_front) {
				self.elevator_perc += CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else if (world.events.stick_back) {
				self.elevator_perc -= CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else {
				self.elevator_perc -= glm::sign(self.elevator_perc) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
				if (std::abs(self.elevator_perc) <= 0.1f) {
					self.elevator_perc = 0;
				}
			}
			self.elevator_perc = glm::clamp(self.elevator_perc, -1.0f, 1.0f);

			if (world.events.stick_right) {
				self.right_aileron_perc += CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else if (world.events.stick_left) {
				self.right_aileron_perc -= CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else {
				self.right_aileron_perc -= glm::sign(self.right_aileron_perc) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
				if (std::abs(self.right_aileron_perc) <= 0.1f) {
					self.right_aileron_perc = 0;
				}
			}
			self.right_aileron_perc = glm::clamp(self.right_aileron_perc, -1.0f, 1.0f);
		}

		if (world.events.rudder_right) {
			self.rudder_perc += CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
		} else if (world.events.rudder_left) {
			self.rudder_perc -= CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
		} else {
			self.rudder_perc -= glm::sign(self.rudder_perc) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			if (std::abs(self.rudder_perc) <= 0.1f) {
				self.rudder_perc = 0;
			}
		}
		self.rudder_perc = glm::clamp(self.rudder_perc, -1.0f, 1.0f);

		TEXT_OVERLAY("elevator = {}%", int(self.elevator_perc * 100));
		TEXT_OVERLAY("aileron = {}%", int(self.right_aileron_perc * 100));
		TEXT_OVERLAY("rudder = {}%", int(self.rudder_perc * 100));
		TEXT_OVERLAY("fuel = {:.1f}t", self.mass.fuel);
		float eff_burn = self.engine.fuel_mili + (self.engine.burner_enabled ? self.engine.fuel_abrn : 0);
		TEXT_OVERLAY("burn = {:.2f}kg/s", (self.engine.cutoff ? 0.0f : eff_burn * self.engine.speed_percent));



		if (world.events.afterburner_toggle) {
			self.engine.burner_enabled = ! self.engine.burner_enabled;
		}
		if (self.engine.burner_enabled && self.throttle < AFTERBURNER_THROTTLE_THRESHOLD) {
			self.throttle = AFTERBURNER_THROTTLE_THRESHOLD;
		}

		if (world.events.throttle_increase) {
			self.throttle += THROTTLE_SPEED * world.loop_timer.delta_time;
		}
		if (world.events.throttle_decrease) {
			self.throttle -= THROTTLE_SPEED * world.loop_timer.delta_time;
		}

		if (world.events.brake) {
			self.braking = !self.braking;
		}

		if (world.events.landing_gear_toggle) {
			self.landing_gear_alpha = self.landing_gear_alpha > 0.5f ? 0.0f : 1.0f;
		}
	}

} // namespace sys
