#include "world.h"

// shortcut: the same guessed travel times for all aircraft, replace when they can be measured in YSFLIGHT
constexpr float GEAR_TRAVEL_SECS          = 5.0f;
constexpr float FLAP_TRAVEL_SECS          = 5.0f;
constexpr float SPOILER_TRAVEL_SECS       = 1.0f;
constexpr float VARIABLE_WING_TRAVEL_SECS = 5.0f;
constexpr float NOZZLE_TRAVEL_SECS        = 3.0f;
constexpr float REVERSER_TRAVEL_SECS      = 1.0f;
constexpr float BOMB_BAY_TRAVEL_SECS      = 2.0f;

static void _control_device_advance(ControlDevice& self, float travel_secs, float dt) {
	self.command = clamp(self.command, 0.0f, 1.0f);
	const float max_step = dt / travel_secs;
	self.actual += clamp(self.command - self.actual, -max_step, max_step);
}

void aircraft_controls_advance(AircraftControls& self, float dt) {
	_control_device_advance(self.gear,          GEAR_TRAVEL_SECS,          dt);
	_control_device_advance(self.flap,          FLAP_TRAVEL_SECS,          dt);
	_control_device_advance(self.spoiler,       SPOILER_TRAVEL_SECS,       dt);
	_control_device_advance(self.variable_wing, VARIABLE_WING_TRAVEL_SECS, dt);
	_control_device_advance(self.nozzle,        NOZZLE_TRAVEL_SECS,        dt);
	_control_device_advance(self.reverser,      REVERSER_TRAVEL_SECS,      dt);
	_control_device_advance(self.bomb_bay,      BOMB_BAY_TRAVEL_SECS,      dt);
}

namespace sys {

	// allow user control over camera tracked aircraft
	void _aircrafts_apply_user_controls(World& world) {
		DEF_SYSTEM

		if (world.camera.aircraft == nullptr) {
			return;
		}
		auto& self = *world.camera.aircraft;

		if (world.events.mouse_plane_control_enabled) {
			self.controls.elevator += -world.events.mouse_dy * MOUSE_SENSITIVITY;
			self.controls.elevator -= glm::sign(self.controls.elevator) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			if (std::abs(self.controls.elevator) <= 0.1f) {
				self.controls.elevator = 0;
			}
			self.controls.elevator = glm::clamp(self.controls.elevator, -1.0f, 1.0f);

			self.controls.aileron += world.events.mouse_dx * MOUSE_SENSITIVITY;
			self.controls.aileron -= glm::sign(self.controls.aileron) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			if (std::abs(self.controls.aileron) <= 0.1f) {
				self.controls.aileron = 0;
			}
			self.controls.aileron = glm::clamp(self.controls.aileron, -1.0f, 1.0f);
		} else {
			if (world.events.stick_front) {
				self.controls.elevator += CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else if (world.events.stick_back) {
				self.controls.elevator -= CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else {
				self.controls.elevator -= glm::sign(self.controls.elevator) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
				if (std::abs(self.controls.elevator) <= 0.1f) {
					self.controls.elevator = 0;
				}
			}
			self.controls.elevator = glm::clamp(self.controls.elevator, -1.0f, 1.0f);

			if (world.events.stick_right) {
				self.controls.aileron += CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else if (world.events.stick_left) {
				self.controls.aileron -= CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			} else {
				self.controls.aileron -= glm::sign(self.controls.aileron) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
				if (std::abs(self.controls.aileron) <= 0.1f) {
					self.controls.aileron = 0;
				}
			}
			self.controls.aileron = glm::clamp(self.controls.aileron, -1.0f, 1.0f);
		}

		if (world.events.rudder_right) {
			self.controls.rudder += CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
		} else if (world.events.rudder_left) {
			self.controls.rudder -= CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
		} else {
			self.controls.rudder -= glm::sign(self.controls.rudder) * CTRL_SURFACE_SPEED * world.loop_timer.delta_time;
			if (std::abs(self.controls.rudder) <= 0.1f) {
				self.controls.rudder = 0;
			}
		}
		self.controls.rudder = glm::clamp(self.controls.rudder, -1.0f, 1.0f);

		TEXT_OVERLAY("elevator = {}%", int(self.controls.elevator * 100));
		TEXT_OVERLAY("aileron = {}%", int(self.controls.aileron * 100));
		TEXT_OVERLAY("rudder = {}%", int(self.controls.rudder * 100));
		TEXT_OVERLAY("fuel = {:.1f}t", self.mass.fuel);
		float eff_burn = self.engine.fuel_mili + (self.controls.afterburner ? self.engine.fuel_abrn : 0);
		TEXT_OVERLAY("burn = {:.2f}kg/s", (self.engine.cutoff ? 0.0f : eff_burn * self.engine.speed_percent));



		if (world.events.afterburner_toggle) {
			self.controls.afterburner = ! self.controls.afterburner;
		}
		if (self.controls.afterburner && self.controls.throttle < AFTERBURNER_THROTTLE_THRESHOLD) {
			self.controls.throttle = AFTERBURNER_THROTTLE_THRESHOLD;
		}

		if (world.events.throttle_increase) {
			self.controls.throttle += THROTTLE_SPEED * world.loop_timer.delta_time;
		}
		if (world.events.throttle_decrease) {
			self.controls.throttle -= THROTTLE_SPEED * world.loop_timer.delta_time;
		}

		if (world.events.brake) {
			self.controls.wheel_brake = !self.controls.wheel_brake;
		}

		if (world.events.landing_gear_toggle) {
			self.controls.gear.command = self.controls.gear.command > 0.5f ? 0.0f : 1.0f;
		}
	}

} // namespace sys
