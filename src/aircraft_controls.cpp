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

// a stick or a pedal that goes back to the center when nobody holds it
static void _control_surface_advance(float& self, bool negative, bool positive, float mouse) {
	constexpr float STEP = CTRL_SURFACE_SPEED * SIM_DT;

	self += mouse;
	if (positive != negative) {
		self += positive ? STEP : -STEP;
	} else {
		self -= glm::sign(self) * STEP;
		if (std::abs(self) <= 0.1f) {
			self = 0;
		}
	}
	self = clamp(self, -1.0f, 1.0f);
}

static void _toggle(ControlDevice& self) {
	self.command = self.command > 0.5f ? 0.0f : 1.0f;
}

namespace sys {

	// allow user control over camera tracked aircraft
	void _aircrafts_apply_user_controls(World& world) {
		DEF_SYSTEM

		if (world.camera.aircraft == nullptr) {
			return;
		}
		const auto& events = world.events;
		auto& controls = world.camera.aircraft->controls;

		_control_surface_advance(controls.elevator, events.stick_back, events.stick_front, -events.mouse_dy * MOUSE_SENSITIVITY);
		_control_surface_advance(controls.aileron, events.stick_left, events.stick_right, events.mouse_dx * MOUSE_SENSITIVITY);
		_control_surface_advance(controls.rudder, events.rudder_left, events.rudder_right, 0);
		if (events.rudder_center) {
			controls.rudder = 0;
		}

		if (events.trim_by_stick) {
			controls.trim += controls.elevator;
		}
		controls.trim += (events.trim_down - events.trim_up) * TRIM_SPEED * (float) SIM_DT;
		controls.trim = clamp(controls.trim, -1.0f, 1.0f);

		if (events.afterburner_toggle && world.camera.aircraft->engine.thrust_abrn > 0) {
			controls.afterburner = !controls.afterburner;
		}
		if (controls.afterburner && controls.throttle < AFTERBURNER_THROTTLE_THRESHOLD) {
			controls.throttle = AFTERBURNER_THROTTLE_THRESHOLD;
		}

		if (events.throttle_increase) {
			controls.throttle += THROTTLE_SPEED * SIM_DT;
		}
		if (events.throttle_decrease) {
			controls.throttle -= THROTTLE_SPEED * SIM_DT;
		}

		if (events.brake) {
			controls.wheel_brake = !controls.wheel_brake;
			controls.spoiler.command = controls.wheel_brake;
		}
		if (events.landing_gear_toggle) {
			_toggle(controls.gear);
		}
		if (events.bomb_bay_toggle) {
			_toggle(controls.bomb_bay);
		}
		if (events.reverser_toggle) {
			_toggle(controls.reverser);
		}
		if (events.nozzle_to_cruise) {
			controls.nozzle.command = 0;
		}
		if (events.nozzle_to_vertical) {
			controls.nozzle.command = 1;
		}
		if (events.flap_toggle) {
			_toggle(controls.flap);
		}
		controls.flap.command += (events.flap_step_down - events.flap_step_up) * FLAP_STEP;
		controls.flap.command = clamp(controls.flap.command, 0.0f, 1.0f);
	}

} // namespace sys
