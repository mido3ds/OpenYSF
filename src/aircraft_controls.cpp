#include <algorithm>

#include "world.h"

// shortcut: the same guessed travel times for all aircraft, replace when they can be measured in YSFLIGHT
constexpr float GEAR_TRAVEL_SECS          = 5.0f;
constexpr float FLAP_TRAVEL_SECS          = 5.0f;
constexpr float SPOILER_TRAVEL_SECS       = 1.0f;
constexpr float VARIABLE_WING_TRAVEL_SECS = 5.0f;
constexpr float NOZZLE_TRAVEL_SECS        = 3.0f;
constexpr float REVERSER_TRAVEL_SECS      = 1.0f;
constexpr float BOMB_BAY_TRAVEL_SECS      = 2.0f;
constexpr float DOOR_TRAVEL_SECS          = 2.0f;
constexpr float ARRESTER_TRAVEL_SECS      = 1.0f;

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
	_control_device_advance(self.left_door,     DOOR_TRAVEL_SECS,          dt);
	_control_device_advance(self.right_door,    DOOR_TRAVEL_SECS,          dt);
	_control_device_advance(self.rear_door,     DOOR_TRAVEL_SECS,          dt);

	// shortcut: YSFLIGHT has no key for the hook and calls its animation "brake", so who wants to catch a wire brakes before
	// he touches the deck. Change it if somebody finds out how it is.
	self.arrester.command = self.wheel_brake;
	_control_device_advance(self.arrester,      ARRESTER_TRAVEL_SECS,      dt);
}

void turret_advance(Turret& self, float dt) {
	self.command = glm::clamp(self.command, self.min, self.max);
	auto way = self.command - self.actual;
	const bool turns_around = self.max.x - self.min.x >= RADIANS_MAX - 0.001f;
	if (turns_around && std::abs(way.x) > RADIANS_MAX / 2) { // the other way is shorter
		way.x += way.x > 0 ? -RADIANS_MAX : RADIANS_MAX;
	}
	const auto max_step = self.speed * dt;
	self.actual += glm::clamp(way, -max_step, max_step);
	if (turns_around) {
		self.actual.x = std::remainder(self.actual.x, RADIANS_MAX);
	}
}

void aircraft_controls_limit(Aircraft& self) {
	const auto lock = [](ControlDevice& device) { device.command = device.actual; };
	auto& controls = self.controls;

	// nobody folds the gear that the aircraft stands on
	const bool stands_on_gear = aircraft_on_ground(self) && controls.gear.actual > GEAR_CARRIES;
	if (!self.has.retractable_gear || stands_on_gear)          { controls.gear.command = 1; }
	if (!self.has.spoiler)                                     { lock(controls.spoiler); }
	if (!self.has.variable_wing && !self.auto_variable_wing)   { lock(controls.variable_wing); }
	if (!self.has.nozzle)                                      { lock(controls.nozzle); }
	if (!self.has.reverser)                                    { lock(controls.reverser); }
	if (!self.has.bomb_bay)                                    { lock(controls.bomb_bay); }

	if (damage_broke(self.damage, AircraftPart::ENGINE)) { controls.afterburner = false; }
	if (damage_broke(self.damage, AircraftPart::FLAPS))  { lock(controls.flap); }
	if (damage_broke(self.damage, AircraftPart::GEAR))   { controls.gear.command = std::max(controls.gear.command, controls.gear.actual); }
}

// A stick or a pedal. The mouse moves it and leaves it there, a joystick is where it is, and keys move it until they are
// released, then it goes back to the center.
// by_mouse: see Input::elevator_by_mouse, range: how far it goes to each side, returns: times as fast as it went there
static void _control_surface_advance(float& self, bool& by_mouse, bool negative, bool positive, float mouse, std::optional<float> axis, float range,
	float returns = 1) {
	constexpr float STEP = CTRL_SURFACE_SPEED * SIM_DT;

	by_mouse = (by_mouse || mouse != 0) && positive == negative && !axis;
	self += mouse;
	if (positive != negative) {
		self += positive ? STEP : -STEP;
	} else if (axis) {
		self = *axis * range;
	} else if (!by_mouse) {
		self -= clamp(self, -returns * STEP, returns * STEP);
	}
	self = clamp(self, -range, range);
}

static void _toggle(ControlDevice& self) {
	self.command = self.command > 0.5f ? 0.0f : 1.0f;
}

// all off if any is on
static void _toggle_together(std::initializer_list<bool*> switches) {
	const bool any = std::any_of(switches.begin(), switches.end(), [](const bool* on) { return *on; });
	for (bool* on : switches) {
		*on = !any;
	}
}

// the next position to that direction, or the last one there
static float _flap_step(const mu::Vec<float>& positions, float from, int direction) {
	constexpr float EPSILON = 0.01f;
	if (direction > 0) {
		for (const float position : positions) {
			if (position > from + EPSILON) {
				return position;
			}
		}
	} else if (direction < 0) {
		for (auto it = positions.rbegin(); it != positions.rend(); it++) {
			if (*it < from - EPSILON) {
				return *it;
			}
		}
	}
	return from;
}

static void _apply_stick(const Events& events, Input& input, AircraftControls& controls) {
	const float sensitivity = input.stick_sensitivity;
	const float mouse = MOUSE_SENSITIVITY * sensitivity;
	const auto elevator_axis = events.elevator_axis ? std::optional(-*events.elevator_axis) : std::nullopt;
	_control_surface_advance(controls.elevator, input.elevator_by_mouse, events.stick_back, events.stick_front, -events.mouse_dy * mouse, elevator_axis, sensitivity);
	_control_surface_advance(controls.aileron, input.aileron_by_mouse, events.stick_left, events.stick_right, events.mouse_dx * mouse, events.aileron_axis, sensitivity, 3);
	bool rudder_by_mouse = false;
	_control_surface_advance(controls.rudder, rudder_by_mouse, events.rudder_left, events.rudder_right, 0, events.rudder_axis, 1);
	if (events.elevator_center) { controls.elevator = 0; }
	if (events.aileron_center)  { controls.aileron = 0; }
	if (events.rudder_center)   { controls.rudder = 0; }

	if (events.trim_by_stick) {
		controls.trim += controls.elevator;
	}
	controls.trim += (events.trim_down - events.trim_up) * TRIM_SPEED * (float) SIM_DT;
	controls.trim = clamp(events.trim_lever.value_or(controls.trim), -1.0f, 1.0f);
}

// With the stick in the middle an aircraft flies straight on, whatever happens to its speed, but not in a stall of a realistic flight. The
// keys of the trim end that until the next start.
// in_turns: it does that when it leans too. Else it loses height then, and the player has to pull.
static void _trim_follow(const Events& events, Aircraft& self, float air_density, bool in_turns) {
	const auto& maneuver = self.maneuver;
	auto& controls = self.controls;
	auto& held = self.climb_held;
	if (events.trim_up || events.trim_down || events.trim_by_stick || events.trim_lever) {
		self.trims_itself = false;
	}
	constexpr float MIDDLE = 0.02f; // of the stick
	if (!self.trims_itself || self.pilot.order.task != PilotTask::NONE || std::abs(controls.elevator) > MIDDLE || !(maneuver.pitch_input_max > 0)) {
		held.reset();
		return;
	}

	float trim = 0;
	const float speed = aircraft_airspeed(self);
	const float aoa = aircraft_angle_of_attack(self);
	const bool stalled = self.is_realistic && (aoa > self.cl_consts.aoa_crit_pos || aoa < self.cl_consts.aoa_crit_neg);
	if (aircraft_on_ground(self) || speed < maneuver.speed_min || stalled) {
		held.reset(); // back to the middle, to hold the height would hold it in the stall
	} else {
		constexpr float NEAR = 1;       // degrees, the wings still pull after the stick is released
		constexpr float SECONDS = 6;    // until it climbs as before, airliners need some of them to turn the nose
		constexpr float LOAD_MAX = 0.5f; // g
		const float upright = -(self.orientation * glm::vec3{0, -1, 0}).y;
		const float turn_load = in_turns ? 1 / std::max(upright, 0.7f) - 1 : 0;
		const float level_aoa = aircraft_level_aoa(self, air_density, turn_load);
		const float climb = -self.velocity.y / speed;
		if (!held && std::abs(aoa - level_aoa) < NEAR) {
			held = climb;
		} else if (held && level_aoa > aircraft_trim_aoa_max(self)) {
			held = std::min(*held, std::max(climb, 0.0f)); // too steep for the engine
		}
		const float load = turn_load + (held ? upright * clamp((*held - climb) * speed / (GRAVITY * SECONDS), -LOAD_MAX, LOAD_MAX) : 0);
		trim = aircraft_trim_for_aoa(self, aircraft_level_aoa(self, air_density, load));
	}
	constexpr float STEP = 0.5f * SIM_DT; // half of its travel in a second
	controls.trim += clamp(trim - controls.trim, -STEP, STEP);
}

static void _apply_engine_controls(const Events& events, Aircraft& aircraft) {
	auto& controls = aircraft.controls;

	if (events.afterburner_toggle && aircraft.engine.thrust_abrn > 0) {
		controls.afterburner = !controls.afterburner;
		if (controls.afterburner) { // less throttle turns it off
			controls.throttle = std::max(controls.throttle, AFTERBURNER_THROTTLE_THRESHOLD);
		}
	}

	constexpr float HALF_STEP = 0.025f; // as ctlassign.cfg says
	controls.throttle = events.throttle_lever.value_or(controls.throttle);
	controls.throttle += (events.throttle_increase - events.throttle_decrease) * THROTTLE_SPEED * (float) SIM_DT;
	controls.throttle += (events.throttle_half_step_up - events.throttle_half_step_down) * HALF_STEP;
	if (events.throttle_to_idle) { controls.throttle = 0; }
	if (events.throttle_to_max)  { controls.throttle = 1; }
	controls.throttle = clamp(controls.throttle, 0.0f, 1.0f);

	if (events.reverser_toggle)    { _toggle(controls.reverser); }
	if (events.nozzle_to_cruise)   { controls.nozzle.command = 0; }
	if (events.nozzle_to_vertical) { controls.nozzle.command = 1; }
	controls.nozzle.command = events.nozzle_lever.value_or(controls.nozzle.command);
}

static void _apply_brakes_and_wings(const Events& events, Aircraft& aircraft) {
	auto& controls = aircraft.controls;

	if (events.brake) {
		controls.wheel_brake = !controls.wheel_brake;
		controls.spoiler.command = controls.wheel_brake;
	}
	if (events.wheel_brake_toggle) { controls.wheel_brake = !controls.wheel_brake; }
	if (events.wheel_brake_on)     { controls.wheel_brake = true; }
	if (events.wheel_brake_off)    { controls.wheel_brake = false; }
	if (events.spoiler_toggle)     { _toggle(controls.spoiler); }
	if (events.spoiler_extend)     { controls.spoiler.command = 1; }
	if (events.spoiler_retract)    { controls.spoiler.command = 0; }
	controls.spoiler.command = events.spoiler_lever.value_or(controls.spoiler.command);
	if (const auto lever = events.brake_lever) {
		controls.wheel_brake = *lever > 0.5f; // shortcut: brakes are on or off, use the whole lever when physics can brake a little
	}
	if (const auto lever = events.spoiler_brake_lever) {
		controls.wheel_brake = *lever > 0.5f;
		controls.spoiler.command = *lever;
	}

	if (events.variable_wing_extend || events.variable_wing_retract || events.variable_wing_lever) {
		if (aircraft.has.variable_wing) {
			aircraft.auto_variable_wing = false; // the pilot has it now
			controls.variable_wing.command = events.variable_wing_lever.value_or(events.variable_wing_extend);
		}
	}

	if (events.landing_gear_toggle) { _toggle(controls.gear); }
	if (events.gear_lever)          { controls.gear.command = *events.gear_lever > 0.5f; }

	auto& flap = controls.flap.command;
	if (events.flap_toggle)  { _toggle(controls.flap); }
	flap = _flap_step(aircraft.flap_positions, flap, events.flap_step_down - events.flap_step_up);
	if (events.flap_to_up)   { flap = 0; }
	if (events.flap_to_down) { flap = 1; }
	flap = events.flap_lever.value_or(flap);
}

static void _apply_doors_and_lights(const Events& events, AircraftControls& controls) {
	if (events.bomb_bay_toggle) { _toggle(controls.bomb_bay); }

	if (events.doors_toggle) {
		const bool any_open = controls.left_door.command + controls.right_door.command + controls.rear_door.command > 0;
		controls.left_door.command = controls.right_door.command = controls.rear_door.command = !any_open;
	}
	if (events.left_door_toggle)  { _toggle(controls.left_door); }
	if (events.right_door_toggle) { _toggle(controls.right_door); }
	if (events.rear_door_toggle)  { _toggle(controls.rear_door); }

	auto& lights = controls.lights;
	if (events.lights_toggle)         { _toggle_together({&lights.nav, &lights.beacon, &lights.strobe, &lights.landing}); }
	if (events.nav_lights_toggle)     { lights.nav = !lights.nav; }
	if (events.beacon_toggle)         { lights.beacon = !lights.beacon; }
	if (events.strobe_toggle)         { lights.strobe = !lights.strobe; }
	if (events.landing_lights_toggle) { lights.landing = !lights.landing; }
}

static void _apply_turrets(const Events& events, Aircraft& aircraft) {
	for (auto& turret : aircraft.turrets) {
		if (!turret.by_pilot) {
			continue;
		}
		constexpr float KEY_STEP = TURRET_KEY_SPEED * SIM_DT;
		turret.command.x += (events.turret_left - events.turret_right) * KEY_STEP - events.turret_mouse_dx * TURRET_MOUSE_SENSITIVITY;
		turret.command.y += (events.turret_up - events.turret_down) * KEY_STEP - events.turret_mouse_dy * TURRET_MOUSE_SENSITIVITY;
		if (events.turret_heading_axis) {
			const float axis = *events.turret_heading_axis;
			turret.command.x = std::abs(axis) * (axis > 0 ? turret.min.x : turret.max.x); // headings are +ve to the left
		}
		if (events.turret_pitch_axis) { // pulled back is up
			turret.command.y = glm::mix(turret.min.y, turret.max.y, (1 + *events.turret_pitch_axis) / 2);
		}
		if (events.turret_center) {
			turret.command = turret.neutral;
		}
		turret.command = glm::clamp(turret.command, turret.min, turret.max);
	}
}

namespace sys {

	// allow user control over camera tracked aircraft
	void _aircrafts_apply_user_controls(World& world) {
		DEF_SYSTEM

		const auto& events = world.events;

		auto& sensitivity = world.input.stick_sensitivity;
		if (events.sensitivity_cycle) {
			sensitivity = sensitivity < 1 ? sensitivity + STICK_SENSITIVITY_STEP : STICK_SENSITIVITY_STEP;
		}
		sensitivity += (events.sensitivity_up - events.sensitivity_down) * STICK_SENSITIVITY_STEP;
		sensitivity = clamp(sensitivity, STICK_SENSITIVITY_STEP, 1.0f);

		if (world.camera.aircraft == nullptr) {
			return;
		}
		auto& aircraft = *world.camera.aircraft;
		const auto stick_events = world.camera.mode == CameraMode::Observer ? Events{} : events; // it turns the camera then
		_apply_stick(stick_events, world.input, aircraft.controls);
		_trim_follow(stick_events, aircraft, air_density_at(world.scenery.root_fld.base_elevation - aircraft.translation.y),
			world.mode.is_running && world.mode.settings.kind == ModeKind::LESSON);
		_apply_engine_controls(events, aircraft);
		_apply_brakes_and_wings(events, aircraft);
		_apply_doors_and_lights(events, aircraft.controls);
		if (events.smoke_selector_cycle) { // all together, then each one
			const int count = aircraft.effects.smoke_generators.size();
			auto& selector = aircraft.controls.smoke_selector;
			selector = count > 1 && selector + 1 < count ? selector + 1 : SMOKE_ALL;
		}
		_apply_turrets(events, aircraft);
		_weapons_apply_user_controls(world);
	}

	void _aircrafts_update_systems(World& world) {
		DEF_SYSTEM

		for (auto& aircraft : world.aircrafts) {
			if (!aircraft.visible) {
				continue;
			}
			aircraft_controls_limit(aircraft);
			for (auto& turret : aircraft.turrets) {
				turret_advance(turret, SIM_DT);
			}
		}
	}

} // namespace sys
