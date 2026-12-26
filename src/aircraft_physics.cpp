#include "world.h"

// shortcut: guessed grip of tyres, the .dat files only have REFLNRWY, use it when landings are compared to YSFLIGHT
constexpr float WHEEL_SIDE_GRIP = 0.8f;

// shortcut: guessed suspension, the same for all aircraft because the files only have the places of wheels. The weight of
// a parked aircraft bends it (m), landing bends it by TRAVEL more at most, and it's a bit less than critically damped.
constexpr float SUSPENSION_DEFLECTION = 0.1f;
constexpr float SUSPENSION_TRAVEL     = 0.3f;
constexpr float SUSPENSION_DAMPING    = 0.7f;

// shortcut: an aircraft without its gear slides on a belly that is at half of the height of the wheels, use the collision
// model when it matters
constexpr float BELLY_HEIGHT   = 0.5f;
constexpr float BELLY_FRICTION = 0.4f; // metal on concrete

// side force for each radian of sideslip, about what a fuselage and a fin have
constexpr float SIDE_FORCE_SLOPE = 1.0f;

// drag of a flat plate across the wind, nothing with wings has more
constexpr float DRAG_COEFF_PLATE = 2.0f;

// 0 at from, 1 at to, straight between them
static float _ramp(float x, float from, float to) {
	return x >= to ? 1.0f : x <= from ? 0.0f : (x - from) / (to - from);
}

float aircraft_sideslip(const Aircraft& self) {
	const auto v = glm::inverse(self.orientation) * (self.velocity - self.wind);
	return glm::length(v) < 0.1f ? 0.0f : std::atan2(v.x, std::sqrt(v.y * v.y + v.z * v.z));
}

float aircraft_angle_of_attack(const Aircraft& self) {
	const auto v = glm::inverse(self.orientation) * (self.velocity - self.wind);
	if (std::hypot(v.y, v.z) < 0.1f) {
		return 0;
	}
	return glm::degrees(std::atan2(v.y, v.z));
}

// Wings and tail need air from the front. In flight it always comes from there, but wheels hold an aircraft across to the wind, and gusts would lift
// its nose wheel then and turn it.
static float _speed_from_front(const Aircraft& self, bool on_ground) {
	return self.is_realistic && on_ground ? std::max((glm::inverse(self.orientation) * (self.velocity - self.wind)).z, 0.0f) : aircraft_airspeed(self);
}

bool aircraft_is_near_stall(const Aircraft& self) {
	constexpr float WARNING = 0.9f; // of the critical angle, 14 CFR 23.207 wants it at least 5 kt before the stall
	constexpr float SPEED_MIN = 10; // m/s, who hovers has any angle
	const float aoa = aircraft_angle_of_attack(self);
	return !aircraft_on_ground(self) && aircraft_airspeed(self) > SPEED_MIN && !self.rotor.exists
		&& (aoa > WARNING * self.cl_consts.aoa_crit_pos || aoa < WARNING * self.cl_consts.aoa_crit_neg);
}

float aircraft_no_lift_aoa(const Aircraft& self) {
	return self.cl_consts.slope > 0 ? -self.cl_consts.zero / self.cl_consts.slope : 0;
}

float aircraft_calc_drag_coeff(const Aircraft& self, float angle_of_attack, float airspeed, float air_density, float altitude) {
	const auto& c = self.cd_consts;
	if (self.is_realistic) {
		airspeed *= SPEED_OF_SOUND_AT_SEA / speed_of_sound_in(air_density);
	}

	// the force grows evenly, so there is one speed for each throttle setting
	const auto growing = [&](float from, float to, float max) {
		const auto squared = [](float v) { return v * v; };
		return glm::mix(c.zero * squared(from), max * squared(to), _ramp(airspeed, from, to)) / squared(airspeed);
	};

	float zero = c.zero;
	if (airspeed >= c.wave_speed_to && c.wave_speed_to > 0) {
		zero = c.wave_max;
		if (self.is_realistic) {
			// And faster than MAXSPEED it grows again, else the air that rams into the inlets would push some even further. Who doesn't get
			// faster than sound has the worst of the waves still before him, a B747 would reach Mach 1.03 without that.
			// shortcut: both are guessed
			const float growth = c.wave_speed_to < c.wave_speed_end ? 2 : 10;
			zero = glm::mix(c.wave_max, c.wave_end, _ramp(airspeed, c.wave_speed_to, c.wave_speed_end))
				* std::pow(std::max(airspeed / c.wave_speed_end, 1.0f), growth);
		}
	} else if (airspeed > c.wave_speed_from && c.wave_speed_to > 0) {
		zero = growing(c.wave_speed_from, c.wave_speed_to, c.wave_max);
	} else if (airspeed > c.barrier_speed_from && airspeed < c.barrier_speed_end) {
		zero = airspeed < c.barrier_speed_to ? growing(c.barrier_speed_from, c.barrier_speed_to, c.barrier_max)
			: glm::mix(c.barrier_max, c.zero, _ramp(airspeed, c.barrier_speed_to, c.barrier_speed_end));
	}

	// The ground is in the way of the vortices at the wing tips.
	// McCormick, Aerodynamics, Aeronautics and Flight Mechanics
	float ground_effect = 1;
	if (self.half_span > 0) {
		const float height = 16 * std::max(altitude, 0.0f) / (2 * self.half_span);
		ground_effect = height * height / (1 + height * height);
	}

	const float no_lift_aoa = aircraft_no_lift_aoa(self);
	float aoa = clamp(angle_of_attack, -c.aoa_max, c.aoa_max);
	if (self.is_realistic) {
		aoa -= no_lift_aoa;
	} else {
		// wings add nothing between no lift at all and cruise, that is at no angle of attack
		aoa = aoa > 0 ? aoa : std::min(aoa - no_lift_aoa, 0.0f);
	}
	return (zero + ground_effect * std::min(c.induced * aoa * aoa, DRAG_COEFF_PLATE))
		* (1 + c.by_flap * self.controls.flap.actual
			+ c.by_gear * self.controls.gear.actual
			+ c.by_spoiler * self.controls.spoiler.actual
			+ c.by_variable_wing * self.controls.variable_wing.actual)
		+ self.weapons.drag_area / self.wing_area;
}

float aircraft_calc_lift_coeff(const Aircraft& self, float angle_of_attack) {
	const auto& c = self.cl_consts;
	const float stall = std::max(
		_ramp(angle_of_attack, c.aoa_crit_pos + c.flat_pos, c.aoa_crit_pos + c.flat_pos + c.decay_pos),
		_ramp(-angle_of_attack, -c.aoa_crit_neg + c.flat_neg, -c.aoa_crit_neg + c.flat_neg + c.decay_neg));
	return (c.zero + c.slope * clamp(angle_of_attack, c.aoa_crit_neg, c.aoa_crit_pos))
		* (1 - stall)
		* (1 + c.by_flap * self.controls.flap.actual
			+ c.by_variable_wing * self.controls.variable_wing.actual);
}

static bool _is_jet(EngineKind kind) {
	return kind == EngineKind::TURBOJET || kind == EngineKind::LOW_BYPASS || kind == EngineKind::HIGH_BYPASS;
}

// The part of its thrust at the sea and standing still that a jet has left, at full throttle. Mattingly, Heiser and Pratt, Aircraft
// Engine Design, 2nd ed., equations 2.53 (high bypass), 2.54a and 2.54b (low bypass with and without afterburner), 2.55a and 2.55b
// (the same of a turbojet). The dry ones have a factor in the book that makes dry thrust of that with afterburner, THRMILIT has it already.
static float _jet_share(const Aircraft& self, bool afterburner, float speed, float air_density) {
	const auto kind = self.engine.kind;
	const float density = air_density / air_density_at(0);
	if (!_is_jet(kind)) {
		return density; // no wheel turns a propeller here, see _aircraft_fit_coeffs()
	}
	const float temperature = air_temperature_ratio(air_density);
	const float mach = speed / (SPEED_OF_SOUND_AT_SEA * std::sqrt(temperature));
	// how hot and how dense the air is when the inlet has stopped it, 1 -> as at the sea and standing still
	const float ram = 1 + 0.2f * mach * mach;
	const float inlet_temperature = temperature * ram;
	const float inlet_pressure = density * temperature * ram * ram * ram * std::sqrt(ram);
	// Hotter than this an engine has to burn less fuel, or its turbine melts. 1.08 fits an F100 best (NASA TP-1538, table VI). It's
	// made for the cruise of its aircraft too, else Concorde would have no thrust there.
	const float hot = std::max(inlet_temperature - std::max(afterburner ? 1.08f : 1.0f, self.engine.throttle_ratio), 0.0f);

	float share;
	const float turbojet_with_afterburner = 1 - 0.3f * (inlet_temperature - 1) - 0.1f * std::sqrt(mach) - 1.5f * hot / inlet_temperature;
	if (kind == EngineKind::HIGH_BYPASS) {
		share = 1 - 0.49f * std::sqrt(mach) - 3 * hot / (1.5f + mach);
	} else if (kind == EngineKind::LOW_BYPASS && afterburner) {
		// by 2.54a alone nothing is left at Mach 2.2, where an F-15 flies
		share = std::max(1 - 3.5f * hot / inlet_temperature, turbojet_with_afterburner);
	} else if (kind == EngineKind::LOW_BYPASS) {
		share = 1 - 3.8f * hot / inlet_temperature;
	} else if (afterburner) {
		share = turbojet_with_afterburner;
	} else {
		share = 1 - 0.16f * std::sqrt(mach) - 24 * hot / ((9 + mach) * inlet_temperature);
	}
	return std::max(inlet_pressure * share, 0.0f);
}

// times the power that a propeller engine has by the density of the air alone
static float _power_scale(const Aircraft& self, float air_density) {
	const float altitude = self.engine.full_power_altitude;
	return altitude > 0 ? air_density_at(0) / std::max(air_density, air_density_at(altitude)) : 1;
}

float aircraft_calc_thrust(const Aircraft& self, float throttle, bool afterburner, float speed, float air_density) {
	const auto& engine = self.engine;
	if (!engine.propellers.empty()) {
		float force = 0;
		for (const auto& propeller : engine.propellers) {
			force += propeller_calc_thrust(propeller, throttle, speed, air_density, _power_scale(self, air_density));
		}
		return force;
	}
	float force = afterburner ? engine.thrust_abrn : engine.thrust_mili;
	if (engine.propeller_power > 0) {
		// T=P/V
		force = engine.propeller_power / std::max(speed, engine.propeller_min_speed);
		// shortcut: guessed, files don't tell what is below PROPVMIN, and heavy bombers would need a minute to take off if it
		// stayed the same. It pulls twice as strong when it stands, and in the air it's what the reference values are made of.
		if (speed < engine.propeller_landing_speed) {
			force *= 2 - speed / engine.propeller_landing_speed;
		}
		return throttle * force * air_density / air_density_at(0) * _power_scale(self, air_density);
	}
	if (self.is_realistic) {
		return throttle * force * _jet_share(self, afterburner, speed, air_density);
	}
	return throttle * force * air_density / air_density_at(0);
}

// shortcut: how much a damaged aircraft has left is guessed, so that most still come home
constexpr float DAMAGED_ENGINE = 0.6f, DAMAGED_ELEVATOR = 0.7f, DAMAGED_AILERONS = 0.4f;
constexpr float LEAK_SECONDS = 300; // until a third of the fuel is left

float aircraft_aoa_max(const Aircraft& self) {
	const float all = self.maneuver.pitch_input_max;
	return damage_broke(self.damage, AircraftPart::ELEVATOR) ? DAMAGED_ELEVATOR * all : all;
}

float aircraft_stall_speed(const Aircraft& self, float air_density) {
	const float aoa = std::min(self.cl_consts.aoa_crit_pos, aircraft_aoa_max(self));
	const float lift_coeff = aircraft_calc_lift_coeff(self, aoa);
	return lift_coeff > 0 ? std::sqrt(2 * aircraft_mass_total(self) * GRAVITY / (air_density * self.wing_area * lift_coeff)) : 0;
}

float aircraft_level_aoa(const Aircraft& self, float air_density, float load) {
	const auto way = self.velocity - self.wind;
	const float speed = glm::length(way);
	const float dynamic_force = 0.5f * air_density * speed * speed * self.wing_area;
	const float at_0 = aircraft_calc_lift_coeff(self, 0);
	const float by_degree = aircraft_calc_lift_coeff(self, 1) - at_0;
	const float across = speed > 0 ? glm::length(glm::vec2(way.x, way.z)) / speed : 1; // what the wings carry of the weight, in a climb too
	const float lift = (across + load) * aircraft_mass_total(self) * GRAVITY
		- glm::dot(aircraft_thrust(self), self.orientation * glm::vec3{0, -1, 0});
	const float aoa = (lift / dynamic_force - at_0) / by_degree; // maybe not a number, see is_lost
	return dynamic_force * by_degree > 0 && std::isfinite(aoa) ? aoa : INFINITY;
}

// for angles up or down
static float _stick_range(const Aircraft& self, bool up) {
	// Nobody stalls by the stick forward, or who holds it there after a spin begins the next one, upside down. A full rudder takes a part of the
	// critical angle from one half of the wing, see _wing_halves().
	constexpr float PUSH_MAX = 0.7f; // of the critical angle
	const float down = -self.cl_consts.aoa_crit_neg * (self.is_realistic ? PUSH_MAX : 1);
	return up ? aircraft_aoa_max(self) : std::min(aircraft_aoa_max(self), down);
}

float aircraft_stick_aoa(const Aircraft& self, float stick_back) {
	return stick_back * _stick_range(self, stick_back > 0);
}

float aircraft_trim_aoa_max(const Aircraft& self) {
	const float stick = aircraft_aoa_max(self);
	return TRIM_MAX * (self.is_realistic ? std::min(stick, self.cl_consts.aoa_crit_pos) : stick);
}

float aircraft_trim_for_aoa(const Aircraft& self, float aoa) {
	const float range = _stick_range(self, aoa > 0);
	const float back_max = self.is_realistic ? aircraft_trim_aoa_max(self) / range : TRIM_MAX;
	return range > 0 ? -clamp(aoa / range, -TRIM_MAX, back_max) : 0;
}

// See Aircraft::landing_gear, or the belly without the gear.
static glm::vec3 _wheel(const Aircraft& self, int index) {
	auto wheel = self.landing_gear.wheels[index];
	wheel.y *= glm::mix(BELLY_HEIGHT, 1.0f, self.controls.gear.actual);
	return wheel;
}

float aircraft_mass_total(const Aircraft& self) {
	return self.mass.clean + self.mass.fuel + self.mass.load;
}

float aircraft_load_factor(const Aircraft& self) {
	const auto up = self.orientation * glm::vec3{0, -1, 0};
	const float lift = self.forces.airlift + glm::dot(aircraft_thrust(self), up);
	const float g = (lift + self.forces.ground) / (aircraft_mass_total(self) * GRAVITY);
	return aircraft_on_ground(self) ? std::max(g, 1.0f) : g;
}

glm::vec3 aircraft_thrust(const Aircraft& self) {
	const auto dir = glm::mix(self.engine.nozzle_dirs[0], self.engine.nozzle_dirs[1], self.controls.nozzle.actual);
	return self.orientation * normalize_or_zero(dir) * self.forces.thrust;
}

glm::vec3 aircraft_drag(const Aircraft& self) {
	return -normalize_or_zero(self.velocity - self.wind) * self.forces.drag;
}

glm::vec3 aircraft_airlift(const Aircraft& self) {
	const auto right = self.orientation * glm::vec3{1, 0, 0};
	return normalize_or_zero(glm::cross(right, self.velocity - self.wind)) * self.forces.airlift;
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

bool aircraft_burner_is_lit(const Aircraft& self) {
	return self.controls.afterburner && (!self.is_realistic || self.engine.speed_percent >= AFTERBURNER_THROTTLE_THRESHOLD);
}

float aircraft_propeller_speed(const Aircraft& self) {
	if (!self.is_realistic || !self.rotor.exists || (self.is_remote && aircraft_on_ground(self))) {
		return self.engine.speed_percent;
	}
	return self.is_remote ? 1 : self.rotor.speed; // shortcut: nobody sends it to other computers, but who is in the air has it
}

float aircraft_fuel_rate(const Aircraft& self, float speed, float air_density) {
	const auto& engine = self.engine;
	if (self.mass.fuel <= 0) {
		return 0;
	}
	if (self.is_realistic && self.rotor.exists) {
		// 1000 of 1350 lb/h for 67% of the power in a UH-60A, TM 1-1520-237-10 page 7-19, and 1040 of 1420 for 64% in an AH-64A, TM 1-1520-238-10 page 7-21
		constexpr float IDLE = 0.25f;
		return engine.fuel_mili * glm::mix(IDLE, 1.0f, self.rotor.power / self.rotor.power_max);
	}
	if (!self.is_realistic) {
		return (engine.fuel_mili + (self.controls.afterburner ? engine.fuel_abrn : 0)) * engine.speed_percent;
	}

	// ICAO Aircraft Engine Emissions Databank as copied by OpenAP (github.com/TUDelft-CNS-ATM/openap, engines.csv): idle is 9.9% of the
	// flow at take-off, the median of 426 engines
	constexpr float IDLE = 0.1f;
	if (!_is_jet(engine.kind)) {
		const float power = engine.speed_percent * air_density / air_density_at(0) * _power_scale(self, air_density);
		return engine.fuel_mili * std::max(power, IDLE);
	}
	// FUELMILI is for all of THRMILIT, and each newton costs more the faster it flies. The same table has 1.71 times as much for the
	// cruise at Mach 0.8, and 1.34 times for a JT8D, which has little bypass.
	const float by_mach = engine.kind == EngineKind::HIGH_BYPASS ? 0.9f : 0.4f;
	const float dry = engine.speed_percent * _jet_share(self, false, speed, air_density);
	float rate = engine.fuel_mili * std::max(dry * (1 + by_mach * speed / speed_of_sound_in(air_density)), IDLE);
	if (engine.burner > 0) {
		rate += engine.fuel_abrn * engine.burner * engine.speed_percent * _jet_share(self, true, speed, air_density);
	}
	return rate;
}

// how much Aircraft::engine.speed_percent changes in a step at most
static float _engine_step(const Aircraft& self) {
	constexpr float DT = SIM_DT;
	const auto& engine = self.engine;
	if (!self.is_realistic) {
		return DT / ENGINE_PROPELLERS_RESISTENCE;
	}
	if (engine.kind == EngineKind::PISTON && !self.rotor.exists) {
		return 1;
	}
	if (engine.kind == EngineKind::TURBOPROP || self.rotor.exists) {
		return DT / 2; // shortcut: guessed, the propeller turns as fast as before and only its blades have to follow
	}
	// 4.7 seconds from idle to 95%, and most of them near idle. 14 CFR 33.73(b) allows 5 for that, from idle to 95% of the thrust.
	return DT * (0.05f + 0.5f * engine.speed_percent);
}

static void _engine_advance(Aircraft& self, float air_density) {
	constexpr float DT = SIM_DT;

	self.controls.throttle = clamp(self.controls.throttle, 0.0f, 1.0f);
	if (self.controls.throttle < AFTERBURNER_THROTTLE_THRESHOLD || self.engine.thrust_abrn <= 0) {
		self.controls.afterburner = false;
	}

	if (self.mass.fuel > 0) {
		const float burnt = aircraft_fuel_rate(self, aircraft_airspeed(self), air_density) * DT;
		self.mass.fuel = std::max(self.mass.fuel - (burnt - aircraft_take_tank_fuel(self, burnt)), 0.0f);
	}
	self.engine.cutoff = self.mass.fuel <= 0;

	if (damage_broke(self.damage, AircraftPart::FUEL_TANK)) {
		self.mass.fuel *= 1 - DT / LEAK_SECONDS;
	}

	const float power = damage_broke(self.damage, AircraftPart::ENGINE) ? DAMAGED_ENGINE : 1;
	const float target = self.engine.cutoff ? 0.0f : power * self.controls.throttle;
	const float max_step = _engine_step(self);
	self.engine.speed_percent += clamp(target - self.engine.speed_percent, -max_step, max_step);

	// NASA, Augmentor transient capability of an F100 engine (Burcham and Pai, https://ntrs.nasa.gov/citations/19860015882), page 9 of the PDF:
	// all of it burns 4 seconds after the throttle has moved. shortcut: guessed that it's out after half a second
	const bool is_lit = aircraft_burner_is_lit(self) && !self.engine.cutoff;
	self.engine.burner = clamp(self.engine.burner + (is_lit ? DT / 4 : -DT / 0.5f), 0.0f, 1.0f);
}

static bool _points_down(const glm::vec3& nozzle_dir) {
	return -normalize_or_zero(nozzle_dir).y >= 0.7f;
}

// 1 -> it stands on its nozzles as a Harrier does when it lands, and flies as a helicopter: see hover_steer().
// 0 -> it needs its wings, or the nozzles don't point down.
static float _hovers(const Aircraft& self) {
	const auto dir = glm::mix(self.engine.nozzle_dirs[0], self.engine.nozzle_dirs[1], self.controls.nozzle.actual);
	if (!self.has.nozzle || !_points_down(dir) || !(self.forces.weight > 0)) {
		return 0;
	}
	const auto& maneuver = self.maneuver;
	const float on_thrust = clamp(-aircraft_thrust(self).y / self.forces.weight, 0.0f, 1.0f);
	return on_thrust * (1 - _ramp(aircraft_airspeed(self), maneuver.speed_min, maneuver.speed_full));
}

void aircraft_begin_in_the_air(Aircraft& self, float air_density) {
	auto& controls = self.controls;
	const auto set_throttle = [&self](float throttle) { self.controls.throttle = self.engine.speed_percent = clamp(throttle, 0.0f, 1.0f); };
	if (self.rotor.exists) {
		set_throttle(self.rotor.hover_throttle);
		return;
	}
	const float aoa_max = self.maneuver.pitch_input_max;
	const auto over_ground = self.velocity;
	self.velocity += self.wind;
	if (self.has.nozzle && _points_down(self.engine.nozzle_dirs[1]) && !(aircraft_level_aoa(self, air_density) < aoa_max)) {
		self.velocity = over_ground;
		const float thrust = aircraft_calc_thrust(self, 1, false, aircraft_airspeed(self), air_density);
		// A real one is too heavy for that with much fuel, so its pilot has burnt or dumped the rest before. shortcut: both are guessed
		constexpr float SPARE = 0.97f, SECONDS = 60; // of the thrust, how long it can hover at least
		const float fuel = SPARE * thrust / GRAVITY - (aircraft_mass_total(self) - self.mass.fuel);
		const bool hovers = !self.is_realistic || fuel >= std::min(self.mass.fuel, SECONDS * self.engine.fuel_mili);
		if (hovers) {
			self.mass.fuel = self.is_realistic ? std::min(self.mass.fuel, fuel) : self.mass.fuel;
			controls.nozzle = {1, 1};
			set_throttle(aircraft_mass_total(self) * GRAVITY / thrust);
			return;
		}
		// nothing helps with so many weapons or so high up, so it begins on its wings
		self.velocity = self.wind + aircraft_angles(self).front * (1.3f * aircraft_stall_speed(self, air_density));
		set_throttle(1);
	}

	// the starts of a scenery are for jets
	float speed_max = 0;
	datmap_get_floats(self.dat, "MAXSPEED", {&speed_max});
	if (const float speed = aircraft_airspeed(self); speed_max > 0 && speed > speed_max) {
		self.velocity = self.wind + (self.velocity - self.wind) * (speed_max / speed);
	}
	if (const float level_aoa = aircraft_level_aoa(self, air_density); aoa_max > 0 && std::isfinite(level_aoa)) {
		controls.trim = aircraft_trim_for_aoa(self, level_aoa);
		const float aoa = aircraft_stick_aoa(self, -controls.trim);
		// airliners need some seconds until the nose is there
		self.orientation *= glm::angleAxis(glm::radians(aoa) - glm::radians(aircraft_angle_of_attack(self)), glm::vec3{1, 0, 0});
	}
	self.step_start = {self.translation, self.velocity, self.orientation};
}

// aircraft_controls_advance(), but the nozzles of who hovers turn back only as fast as the wings take over. A key turns them all
// the way, and a Harrier would fall out of the air.
static void _controls_advance(Aircraft& self, float air_density) {
	const float nozzle = self.controls.nozzle.actual;
	aircraft_controls_advance(self.controls, SIM_DT);
	constexpr float SINK = 1; // m/s, a second later
	if (self.controls.nozzle.actual < nozzle && self.velocity.y + self.acceleration.y > SINK && !aircraft_on_ground(self)
		&& aircraft_level_aoa(self, air_density) > aircraft_trim_aoa_max(self)) {
		self.controls.nozzle.actual = nozzle;
	}
}

float aircraft_wing_half_middle(const Aircraft& self) {
	// the radius of gyration of an even wing, so that both halves damp a roll as much as the whole wing does
	return (self.half_span > 0 ? self.half_span : std::sqrt(self.wing_area)) / std::sqrt(3.0f);
}

// What both halves of the wing do once one of them has stalled, to add to aircraft_calc_lift_coeff() and to the springs and dampers of
// _turn(), which are for a wing that flies.
struct WingHalves {
	float gust;      // radians/s, how fast the air around it rolls, +ve -> right wing down. Also of a wing that flies
	bool stalled;    // at least one of them, else all that follows is 0
	float lift, drag; // coefficients
	float roll, yaw; // radians/s^2, +ve -> right wing down, nose right
};

static WingHalves _wing_halves(const Aircraft& self, const WindAround& wind, bool on_ground, float air_density) {
	// shortcut: both are guessed. The fuselage keeps the air away from the half behind it, so in a slip or skid that one stalls first
	// (FAA-H-8083-3C, chapter 5). And nobody has ever built two halves that are the same.
	constexpr float SHADOW = 0.7f;       // degrees of angle of attack for each degree of sideslip
	constexpr float BADLY_RIGGED = 0.3f; // degrees, the left one has more
	constexpr float HIGH = 10000;        // metres, the ground helps both halves the same

	const auto to_body = glm::inverse(self.orientation);
	const auto air = to_body * (self.velocity - self.wind); // down is +ve, so that is air from below
	const float speed = std::hypot(air.y, air.z); // what comes from the side doesn't lift
	if (!self.is_realistic || self.rotor.exists || on_ground || speed < 1) {
		return {};
	}
	const auto& c = self.cl_consts;
	const auto& maneuver = self.maneuver;
	const float aoa = aircraft_angle_of_attack(self);
	const float sideslip = clamp(glm::degrees(aircraft_sideslip(self)), -maneuver.yaw_input_max, maneuver.yaw_input_max);
	const float left_more = SHADOW * (aoa < 0 ? -sideslip : sideslip) + BADLY_RIGGED;
	const float middle = aircraft_wing_half_middle(self);
	WingHalves out {.gust = middle > 0 ? (to_body * (wind.right - wind.left)).y / (2 * middle) : 0}; // down is +ve

	// most of the time none is near its stall, whatever it rolls and the gusts do
	const float fastest = (std::abs(self.angular_velocity.z) + glm::radians(maneuver.roll_input_max)) * middle + std::max(glm::length(wind.left), glm::length(wind.right));
	const float margin = std::abs(left_more) + glm::degrees(std::atan(fastest / speed));
	if (aoa + margin < c.aoa_crit_pos && aoa - margin > c.aoa_crit_neg) {
		return out;
	}

	const float lift_at_0 = aircraft_calc_lift_coeff(self, 0), slope = aircraft_calc_lift_coeff(self, 1) - lift_at_0;
	const auto turning = aircraft_turning(self);
	// as much as _turn() lets the ailerons do at this speed, or they would only stall the wing that they should lift
	const float ailerons = self.controls.aileron * turning.roll_rate * _ramp(speed, maneuver.speed_min, maneuver.speed_full);
	const float roll = self.angular_velocity.z - ailerons;
	float lift[2], lost[2], drag[2]; // coefficients, lost: what is missing to a wing that never stalls
	for (int i = 0; i < 2; i++) {
		const float side = i == 0 ? -1 : 1;
		auto there = air;
		there.y += roll * side * middle;
		there -= to_body * (i == 0 ? wind.left : wind.right);
		// from the angle in the middle on, because it may fall backwards, where 180 degrees are next to -180
		const float angle = aoa + std::remainder(glm::degrees(std::atan2(there.y, there.z)) - aoa, (float) DEGREES_MAX);
		const float lift_angle = angle - side * left_more;
		lift[i] = aircraft_calc_lift_coeff(self, lift_angle);
		lost[i] = lift_at_0 + slope * lift_angle - lift[i];
		drag[i] = aircraft_calc_drag_coeff(self, angle, speed, air_density, HIGH);
		if (const float crit = clamp(lift_angle, c.aoa_crit_neg, c.aoa_crit_pos); lift_angle != crit) {
			out.stalled = true;
			// Air that has left the wing sucks nothing to the front anymore. The force is as strong as before but right across the wing, so it
			// holds back what falls. With the drag of a wing that flies nobody has a steady spin, he would get faster and faster. The air leaves
			// it while the lift decays (CLDECAY1 and CLDECAY2). With all of that drag right at the stall who holds the key in a take-off falls back.
			const float plate = std::abs((lift_at_0 + slope * crit) * std::sin(glm::radians(angle)));
			const bool above = lift_angle > crit;
			const float flat = above ? c.flat_pos : c.flat_neg, decay = above ? c.decay_pos : c.decay_neg;
			const float left = _ramp(std::abs(lift_angle - crit), flat, flat + decay);
			drag[i] = std::max(drag[i], glm::mix(drag[i], plate, left));
		}
	}
	if (!out.stalled || !(slope > 0) || !(middle > 0)) {
		return {.gust = out.gust};
	}
	out.lift = (lift[0] + lift[1]) / 2 - aircraft_calc_lift_coeff(self, aoa);
	out.drag = (drag[0] + drag[1]) / 2 - aircraft_calc_drag_coeff(self, aoa, speed, air_density, HIGH);
	// CROLLMAN is what damps a roll while both halves lift. It makes up for the angle that the roll gives them, so it also tells how much
	// it rolls when one of them has lost the lift of some degrees.
	out.roll = turning.roll_damper * glm::radians((lost[1] - lost[0]) / slope) * speed / (2 * middle);
	const auto& gear = self.landing_gear;
	out.yaw = self.forces.dynamic / 2 * (drag[1] - drag[0]) * middle / (aircraft_mass_total(self) * (gear.pitch_inertia + gear.roll_inertia));
	return out;
}

// base_elevation: metres from the sea up to y=0
static void _forces_update(Aircraft& self, float ground_y, float base_elevation, const WingHalves& halves, bool on_ground) {
	const float air_density = air_density_at(base_elevation - self.translation.y);
	if (self.rotor.exists) {
		helicopter_forces_update(self, ground_y, air_density);
		return;
	}
	const float speed = aircraft_airspeed(self);
	const float aoa = aircraft_angle_of_attack(self);
	const float from_front = _speed_from_front(self, on_ground);
	const float dynamic_force = self.forces.dynamic = 0.5f * air_density * from_front * from_front * self.wing_area;

	self.forces.thrust = self.engine.cutoff ? 0.0f
		: aircraft_calc_thrust(self, self.engine.speed_percent, self.controls.afterburner && !self.is_realistic, speed, air_density);
	if (self.is_realistic && self.engine.burner > 0 && !self.engine.cutoff) {
		self.forces.thrust = glm::mix(self.forces.thrust, aircraft_calc_thrust(self, self.engine.speed_percent, true, speed, air_density),
			self.engine.burner);
	}
	if (self.engine.reverser_efficiency > 0 && self.forces.thrust > 0) {
		self.forces.thrust *= 1 - self.controls.reverser.actual * (1 + self.engine.reverser_efficiency);
	}
	// shortcut: guessed, so that each throttle has a speed to climb with and a human can hold the height
	constexpr float NO_THRUST_CLIMB = 40; // m/s
	self.forces.thrust *= clamp(1 + _hovers(self) * self.velocity.y / NO_THRUST_CLIMB, 0.5f, 1.5f);
	self.forces.weight  = aircraft_mass_total(self) * GRAVITY;
	self.forces.airlift = dynamic_force * (aircraft_calc_lift_coeff(self, aoa) + halves.lift);
	self.forces.drag    = dynamic_force * (aircraft_calc_drag_coeff(self, aoa, speed, air_density, aircraft_altitude(self, ground_y)) + halves.drag);
	self.forces.side    = -0.5f * air_density * speed * speed * self.wing_area * SIDE_FORCE_SLOPE * std::sin(aircraft_sideslip(self));
}

// what the ground does to the wheels in this step
struct GroundContact {
	glm::vec3 normal;        // of the ground under the wheels that touch it
	int deck = -1;           // see Aircraft::deck
	glm::vec3 velocity;      // m/s of what is under them, it may be a ship
	float normal_accel;      // m/s^2, how strong they are pressed to it
	glm::vec3 angular_accel; // radians/s^2, like Aircraft::angular_velocity
	bool wheels[5];          // which touch it, same order as Aircraft::landing_gear
};

// Springs with dampers push the aircraft away from the ground.
// shortcut: they are as strong as the weight needs, so a loaded aircraft doesn't sit deeper, and brakes and turns don't
// tilt it. Add moments of the friction when somebody misses that.
static GroundContact _ground_contact(Aircraft& self, const World& world) {
	constexpr float STIFFNESS = GRAVITY / SUSPENSION_DEFLECTION;
	const float damping = 2 * SUSPENSION_DAMPING * std::sqrt(STIFFNESS);
	const auto& gear = self.landing_gear;

	// from a wheel to the ground, positive -> it's under the ground
	const auto depth_of = [&](const glm::vec3& wheel, const GroundSurface& ground) {
		return glm::dot(glm::vec3{wheel.x, ground.y, wheel.z} - wheel, ground.normal);
	};

	// the suspension is at its end, the aircraft can't go deeper
	for (int i = 0; i < 5; i++) {
		const auto wheel = self.translation + self.orientation * _wheel(self, i);
		const auto ground = world_surface_at(world, wheel);
		const float too_deep = depth_of(wheel, ground) - SUSPENSION_TRAVEL;
		if (too_deep > 0) {
			self.translation += too_deep * ground.normal;
			self.velocity -= std::min(glm::dot(self.velocity, ground.normal), 0.0f) * ground.normal;
		}
	}

	GroundContact contact {};
	glm::vec3 angular_accel {};
	for (int i = 0; i < 5; i++) {
		const auto arm = self.orientation * (_wheel(self, i) - gear.mass_center);
		const auto wheel = self.translation + self.orientation * _wheel(self, i);
		const auto ground = world_surface_at(world, wheel);
		const float bent = depth_of(wheel, ground) + SUSPENSION_DEFLECTION;
		if (bent <= 0) {
			continue;
		}

		if (ground.deck != -1) {
			contact.deck = ground.deck;
			contact.velocity = ground_obj_velocity_at(world.ground_objs[ground.deck], self.translation);
		}
		const auto wheel_velocity = self.velocity - contact.velocity + glm::cross(self.orientation * self.angular_velocity, arm);
		const float accel = gear.loads[i] * std::max(STIFFNESS * bent - damping * glm::dot(wheel_velocity, ground.normal), 0.0f);
		contact.wheels[i] = true;
		contact.normal += ground.normal;
		contact.normal_accel += accel;
		angular_accel += glm::cross(arm, accel * ground.normal);
	}
	contact.normal = normalize_or_zero(contact.normal);
	contact.angular_accel = glm::inverse(self.orientation) * angular_accel / glm::vec3{gear.pitch_inertia, 1, gear.roll_inertia};
	contact.angular_accel.y = 0; // see _friction_apply() and _turn()
	return contact;
}

// What the propeller does to the side, in Aircraft::forces: the torque of the engine, the air that turns behind the blades and hits the fin, and the blade
// that bites more when the nose is up, in one number. It's strongest at full power and low speed. From 1.2 to 1.5 times the stall speed the trim takes over.
static void _propeller_pull(Aircraft& self, const GroundContact& contact, float air_density) {
	// shortcut: all but the most are guessed. A fighter of the war needs half to 0.7 of its pedals in a take-off, a C172 a tenth, big ones little.
	// Look at them again when a source tells how much rudder somebody needs, or how fast the propeller of an aircraft without REALPROP turns.
	constexpr float PULL = 40;          // parts of the full rudder, where the torque is the weight times the span
	constexpr float PULL_MAX = 0.7f;    // with more nobody takes off with keys
	constexpr float ON_WHEEL = 0.02f;   // that part is left. Tires hold the nose, and the same pedal turns the wheel by 29 degrees and the air by 5
	constexpr float ROLL = 0.2f;        // of the torque, wings are rigged against the rest. With a third of it an MU-2 rolls over when a key pulls it off too early
	constexpr float BLADES_OMEGA = 150; // radians/s, of who has no REALPROP

	auto& forces = self.forces;
	const auto& engine = self.engine;
	forces.propeller_pull = forces.propeller_roll = 0;
	if (!self.is_realistic || self.rotor.exists || engine.cutoff) {
		return;
	}
	float torque = engine.propeller_power / BLADES_OMEGA * engine.speed_percent; // Nm at the sea, of all engines
	if (!engine.propellers.empty()) {
		torque = 0;
		for (const auto& propeller : engine.propellers) {
			torque += glm::mix(propeller.power_idle, propeller.power_max, engine.speed_percent) / propeller_omega_max(propeller, 0);
		}
	}
	const float stall_speed = aircraft_stall_speed(self, air_density), span = 2 * (self.half_span > 0 ? self.half_span : std::sqrt(self.wing_area));
	if (!(torque > 0) || !(stall_speed > 0)) {
		return; // a jet
	}
	torque *= _power_scale(self, air_density) * air_density / air_density_at(0);
	const float mass = aircraft_mass_total(self), speed = aircraft_airspeed(self) / stall_speed;
	const float not_trimmed = 1 - _ramp(speed, 1.2f, 1.5f);
	forces.propeller_pull = -not_trimmed * std::min(PULL * torque / (mass * GRAVITY * span) / std::max(speed * speed, 1.0f), PULL_MAX);
	if (self.steers_by_wheel) {
		forces.propeller_pull *= ON_WHEEL;
	}
	forces.propeller_roll = contact.normal_accel > 0 ? 0 : not_trimmed * ROLL * torque / (mass * self.landing_gear.roll_inertia);
}

static glm::vec3 _along_ground(const GroundContact& contact, const glm::vec3& v) {
	return v - glm::dot(v, contact.normal) * contact.normal;
}

// Wheels roll to the front and hold sideways. previous_velocity: before this step. Both velocities are over the ground
// that the wheels are on, which may be a ship.
static void _friction_apply(Aircraft& self, const GroundContact& contact, float brakes_hold, const glm::vec3& previous_velocity) {
	const auto front = self.orientation * glm::vec3{0, 0, 1};
	const auto along = normalize_or_zero(_along_ground(contact, front));
	const auto side = glm::cross(contact.normal, along);

	// friction stops, and holds what stands, but never pushes back
	const auto slow_down = [&](float v, float coeff) {
		const float max_change = coeff * contact.normal_accel * (float) SIM_DT;
		return v - clamp(v, -max_change, max_change);
	};
	// brakes hold the wheels of a standing aircraft better than they slow down moving ones, because these get hot
	const bool was_standing = glm::length(_along_ground(contact, previous_velocity)) < 0.001f;
	const float brakes = was_standing || self.brake_coeff <= 0 ? brakes_hold : self.brake_coeff;
	const float rolling = glm::mix(BELLY_FRICTION, self.friction_coeff + (self.controls.wheel_brake ? brakes : 0.0f),
		self.controls.gear.actual);
	self.velocity = along * slow_down(glm::dot(self.velocity, along), rolling)
		+ side * slow_down(glm::dot(self.velocity, side), WHEEL_SIDE_GRIP)
		+ contact.normal * glm::dot(self.velocity, contact.normal);
}

// The angles of attack {min, max} where the wings give the most g that the aircraft may have, see Aircraft::crash.
// Pilots don't pull more, but a key pulls the stick all the way in half a second.
static glm::vec2 _aoa_limits(const Aircraft& self) {
	const float lift_at_0 = aircraft_calc_lift_coeff(self, 0);
	const float force_per_degree = self.forces.dynamic * (aircraft_calc_lift_coeff(self, 1) - lift_at_0);
	if (!(force_per_degree > 0)) {
		return {-INFINITY, INFINITY};
	}
	const auto limits = glm::vec2{self.crash.load_min, self.crash.load_max} / LOAD_BREAKS;
	return (limits * self.forces.weight - self.forces.dynamic * lift_at_0) / force_per_degree;
}

AircraftTurning aircraft_turning(const Aircraft& self) {
	const auto& maneuver = self.maneuver;
	// shortcut: damped at least critically, else most jets swing for seconds, use only B when compared to YSFLIGHT.
	const auto critical = [](float spring, float damper) { return std::max(damper, 2 * std::sqrt(spring)); };
	AircraftTurning out {
		.pitch_spring = maneuver.pitch_spring, .pitch_damper = critical(maneuver.pitch_spring, maneuver.pitch_damper),
		.yaw_spring = maneuver.yaw_spring, .yaw_damper = critical(maneuver.yaw_spring, maneuver.yaw_damper),
		.roll_damper = maneuver.roll_damper, .roll_rate = glm::radians(maneuver.roll_input_max),
	};
	if (!self.is_realistic || self.rotor.exists) {
		return out;
	}

	// The keys are for the clean aircraft. What it carries has to turn with it, the more the farther away from the middle it is.
	// shortcut: fuel is where the rest of the aircraft is, so tanks at the tips of the wings count too little
	const auto inertia = [&self](float mass) { // around x, y and z, of what is spread evenly
		const float pitch = self.landing_gear.pitch_inertia, roll = self.landing_gear.roll_inertia;
		return mass * glm::vec3{pitch, pitch + roll, roll};
	};
	const auto clean = inertia(self.mass.clean);
	auto all = clean + inertia(self.mass.fuel + self.weapons.payload);
	for (const auto& hardpoint : self.weapons.hardpoints) {
		const float x2 = hardpoint.pos.x * hardpoint.pos.x, z2 = hardpoint.pos.z * hardpoint.pos.z;
		all += hardpoint_mass(hardpoint) * glm::vec3{z2, x2 + z2, x2};
	}
	auto share = clean / all;
	for (int i = 0; i < 3; i++) {
		share[i] = share[i] > 0 && share[i] < 1 ? share[i] : 1; // a file may have numbers that no aircraft has: without end, or less than nothing
	}
	out.pitch_spring *= share.x;
	out.pitch_damper = critical(out.pitch_spring, maneuver.pitch_damper * share.x);
	out.yaw_spring *= share.y;
	out.yaw_damper = critical(out.yaw_spring, maneuver.yaw_damper * share.y);
	out.roll_damper *= share.z; // the ailerons get weaker too, so the rate stays

	// A full aileron makes the same spiral through the air at any speed. MXIPTROL is what that gives where the wings reach the allowed g.
	const float lift_max = self.forces.dynamic * aircraft_calc_lift_coeff(self, std::min(self.cl_consts.aoa_crit_pos, maneuver.pitch_input_max));
	const float allowed = self.crash.load_max / LOAD_BREAKS * self.forces.weight;
	if (allowed > 0) { // the forces of the last step
		out.roll_rate *= std::sqrt(clamp(lift_max / allowed, 0.0f, 1.0f));
	}
	if (damage_broke(self.damage, AircraftPart::AILERONS)) {
		out.roll_rate *= DAMAGED_AILERONS;
	}
	return out;
}

// The stick asks for an angle of attack (MXIPTAOA) and a roll speed (MXIPTROL), the rudder for a sideslip (MXIPTSSA).
// "CPITMANE corresponds to Spring Constant K, CPITSTAB corresponds to Damper Constant B" say the files, and that
// "to be critically damped, B=2*sqrt(K)". aircraft_turning() has what of it counts.
// ground_velocity: m/s of the deck under it, or 0
static void _turn(Aircraft& self, const GroundContact& contact, const glm::vec3& ground_velocity, const WingHalves& halves) {
	constexpr float DT = SIM_DT;
	const auto& maneuver = self.maneuver;
	const auto& controls = self.controls;
	const auto air_velocity = self.velocity - self.wind;
	const float speed = glm::length(air_velocity);

	// 1 -> the wings have stalled, because air comes from below or above them
	const float aoa = aircraft_angle_of_attack(self), sideslip = glm::degrees(aircraft_sideslip(self));
	const auto& c = self.cl_consts;
	const float stalled = std::max(_ramp(aoa, c.aoa_crit_pos, c.aoa_crit_pos + c.flat_pos),
		_ramp(-aoa, -c.aoa_crit_neg, -c.aoa_crit_neg + c.flat_neg));
	// 1 -> and it stands on the thrust of its nozzles in place of them. Wings and tail must not turn the nose of a Harrier
	// to where it climbs.
	const auto up = self.orientation * glm::vec3{0, -1, 0};
	const float on_thrust = stalled * clamp(glm::dot(aircraft_thrust(self), up) / self.forces.weight, 0.0f, 1.0f);

	// 0 -> too slow for wings and tail to do anything. A helicopter has no input angles, it always hovers.
	const float wings = maneuver.pitch_input_max > 0 ? 1 - on_thrust : 0;
	const bool on_ground = contact.normal_accel > 0;
	const float from_front = _speed_from_front(self, on_ground);
	const float effect = wings * _ramp(from_front, maneuver.speed_min, maneuver.speed_full);
	// Even without control the tail doesn't let the nose go further away from the air than the stick can, or than a
	// stall, so whatever falls gets fast enough for the controls again.
	const float tail = wings * std::min(std::pow(from_front / std::max(maneuver.speed_full, 1.0f), 2.0f), 1.0f);

	constexpr float BUFFET_BEGINS = 0.8f; // of the critical angle
	constexpr float BUFFET_SPEED = 10;    // m/s
	const float crit = aoa < 0 ? -c.aoa_crit_neg : c.aoa_crit_pos;
	self.forces.buffet = self.rotor.exists ? self.rotor.ring : self.is_realistic && !on_ground && speed > BUFFET_SPEED
		? wings * _ramp(std::abs(aoa), BUFFET_BEGINS * crit, crit) : 0;

	// 1 -> thrust turns the aircraft, where the air is too slow
	float hover = 1 - effect;
	if (maneuver.hover_speeds[1] > 0) {
		// or after a stall, but not while it rolls
		hover = std::max(hover, stalled);
		hover *= (on_ground ? 0 : 1) * (1 - _ramp(speed, maneuver.hover_speeds[0], maneuver.hover_speeds[1]))
			* _ramp(self.engine.speed_percent, maneuver.hover_powers[0], maneuver.hover_powers[1]);
	}

	// the wheels hold the wings level as long as they touch the ground
	const float aileron = on_ground ? 0 : controls.aileron;
	const auto turning = aircraft_turning(self);
	const float rudder = clamp(controls.rudder + self.forces.propeller_pull, -1.0f, 1.0f);

	// the nose has to turn with the path of flight to keep its angles to the air
	glm::vec3 path_omega {};
	if (speed > 1) {
		path_omega = glm::inverse(self.orientation) * (glm::cross(air_velocity, self.acceleration) / (speed * speed));
	}

	const float stick_back = clamp(-(controls.elevator + controls.trim), -1.0f, 1.0f);
	// what holds the wings level would turn it forever where only the thrust does
	const float thrust_back = self.trims_itself && !self.rotor.exists && self.pilot.order.task == PilotTask::NONE ? -controls.elevator : stick_back;
	const auto aoa_limits = _aoa_limits(self);
	float aoa_target = clamp(aircraft_stick_aoa(self, stick_back), aoa_limits[0], aoa_limits[1]);
	if (self.is_realistic && !on_ground && aoa_target > 0 && maneuver.pitch_input_max < c.aoa_crit_pos) {
		// A limiter that knows only the angle lets one climb until no elevator works, and then he falls through it. This one lets go of the wings
		// while the tail still turns the nose, from the stall speed on down to 80% of it: slower than that nobody flies but on such a way,
		// or on nozzles, which carry a part.
		const float lift_max = self.forces.dynamic * aircraft_calc_lift_coeff(self, maneuver.pitch_input_max);
		const float needed = self.forces.weight - std::max(glm::dot(aircraft_thrust(self), up), 0.0f);
		aoa_target *= _ramp(lift_max, 0.8f * 0.8f * needed, needed); // shortcut: guessed, no source says what the real ones do there
	}
	// the wing that goes down has less drag, so a roll to the right pulls the nose to the left
	const float sideslip_target = (ADVERSE_YAW_COEFF * aileron - rudder) * maneuver.yaw_input_max;

	// shortcut: guessed, by CROLLMAN alone a fighter rolls on for half a turn after the pilot let go of the stick. Only right in the
	// middle, because pilot_steer() moves the stick as little as it takes, and counts on CROLLMAN for that.
	constexpr float ROLL_STOPS = 3; // times as quick
	const float roll_stops = aileron == 0 && !on_ground && !halves.stalled ? glm::mix(1.0f, ROLL_STOPS, effect) : 1;

	auto hover_omega = glm::vec3{thrust_back, controls.rudder, aileron} * maneuver.hover_omega;
	if (const float hovers = self.rotor.exists ? 1 : _hovers(self); hovers > 0 && !on_ground) {
		hover_omega = glm::mix(hover_omega, hover_steer(self, {-thrust_back, aileron}, controls.rudder, self.velocity - ground_velocity), hovers);
	} else if (self.rotor.exists) {
		hover_omega = {}; // on its wheels
	}
	const auto omega_target = hover * hover_omega
		+ effect * glm::vec3{path_omega.x, path_omega.y, aileron * turning.roll_rate};
	const float aoa_excess = aoa - clamp(aoa, std::min(c.aoa_crit_neg, -maneuver.pitch_input_max),
		std::max(c.aoa_crit_pos, maneuver.pitch_input_max));
	const float sideslip_excess = sideslip - clamp(sideslip, -maneuver.yaw_input_max, maneuver.yaw_input_max);
	auto& omega = self.angular_velocity;
	if (halves.stalled) {
		// The dampers below hold the nose where it is, but a stalled wing turns the aircraft around its way through the air. Not where thrust
		// turns it: without its damper that would get faster and faster, up to 4 turns in a second for an F-22.
		const auto way = glm::inverse(self.orientation) * air_velocity / std::max(speed, 1.0f);
		const auto around = (1 - hover) * glm::dot(omega, way) * way;
		// shortcut: all are guessed. What damps the roll without the wings, times CROLLMAN: with less who lets go of the stick stays in the spin.
		// And the part of CYAWSTAB that the fin has in the wake of the wing: with more jets hardly spin, and without it a Harrier doesn't get out.
		// Only who holds the rudder into the spin or the stick back takes so much of it. With 0.15 without that an A-6 doesn't get out when one lets go,
		// and with 0.5 while the stick is back no wing drops by the stick alone.
		// They don't ask where the stick is, because the mouse leaves that a little beside the middle. But where thrust rolls it they let it.
		constexpr float BODY = 2, FIN_FREE = 0.5f, FIN_HELD = 0.05f;
		const float held = std::max(around.y < 0 ? -controls.rudder : controls.rudder, -controls.elevator); // into the spin
		const float fin = glm::mix(FIN_FREE, FIN_HELD, clamp(held, 0.0f, 1.0f));
		// The nose and the tail are heavy and want away from the axis of the spin, so the nose rises until the stick and the tail hold it. That
		// is Euler's equation for the pitch of anything flat, which is as hard to turn around y as around x and z together.
		const float rises = omega.y * omega.z;
		omega += DT * wings * glm::vec3{turning.pitch_damper * around.x + rises, (1 - fin) * turning.yaw_damper * around.y + halves.yaw,
			halves.roll - BODY * turning.roll_damper * (omega.z - hover * hover_omega.z)};
	}
	omega += DT * (contact.angular_accel + glm::vec3 {
		turning.pitch_spring * glm::radians(effect * (aoa_target - aoa) - tail * aoa_excess)
			- turning.pitch_damper * (omega.x - omega_target.x),
		turning.yaw_spring * glm::radians(effect * (sideslip - sideslip_target) + tail * sideslip_excess)
			- turning.yaw_damper * (omega.y - omega_target.y),
		// The air and the propeller roll it as much with the stick in the middle as beside it, where a mouse leaves it.
		- turning.roll_damper * roll_stops * (omega.z - omega_target.z) + roll_stops * (wings * turning.roll_damper * halves.gust - self.forces.propeller_roll),
	});

	if (self.steers_by_wheel) {
		// steer, but not more than tyres can hold
		const float along = glm::dot(self.velocity - contact.velocity, self.orientation * glm::vec3{0, 0, 1});
		const float max_omega = WHEEL_SIDE_GRIP * GRAVITY / std::max(std::abs(along), 0.1f);
		omega.y = clamp(along * std::tan(rudder * MAX_WHEEL_STEER_ANGLE) / self.landing_gear.wheelbase, -max_omega, max_omega);
	}

	const float omega_mag = glm::length(omega);
	if (omega_mag > 0.0001f) {
		const auto mass_center = self.translation + self.orientation * self.landing_gear.mass_center;
		self.orientation = glm::normalize(self.orientation * glm::angleAxis(omega_mag * DT, omega / omega_mag));
		self.translation = mass_center - self.orientation * self.landing_gear.mass_center;
	}
}

// Files may have numbers that floats overflow with. Then it stands still, because NaN spreads to whatever is near it.
static void _stop_if_lost(Aircraft& self, const glm::vec3& previous_translation, const glm::quat& previous_orientation) {
	constexpr float SPEED_MAX = 1e5; // m/s, nothing gets near that
	if (glm::length(self.velocity) < SPEED_MAX && glm::length(self.translation) < INFINITY // false for NaN too
		&& glm::length(self.angular_velocity) < INFINITY && glm::length(self.orientation) < INFINITY) {
		return;
	}
	if (!self.is_lost) {
		mu::log_warning("nothing can fly with the numbers of '{}', it stands still", self.aircraft_template.dat);
		self.is_lost = true;
	}
	self.translation = previous_translation;
	self.orientation = previous_orientation;
	self.velocity = self.acceleration = self.angular_velocity = {};
	self.forces = {};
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
			if (aircraft.is_remote) {
				net_aircraft_advance(world, aircraft);
				continue;
			}

			const auto wind = wind_around(world, aircraft.translation, aircraft.is_realistic && !aircraft.rotor.exists
				? aircraft.orientation * glm::vec3{aircraft_wing_half_middle(aircraft), 0, 0} : glm::vec3{});
			aircraft.wind = wind.middle;
			if (aircraft.auto_variable_wing) {
				const auto speeds = aircraft.variable_wing_speeds;
				aircraft.controls.variable_wing.command = 1 - _ramp(aircraft_airspeed(aircraft), speeds[0], speeds[1]);
			}
			const float air_density = air_density_at(world.scenery.root_fld.base_elevation - aircraft.translation.y);
			_controls_advance(aircraft, air_density);
			_engine_advance(aircraft, air_density);

			const auto start = aircraft.translation;
			const auto start_orientation = aircraft.orientation;
			const auto contact = _ground_contact(aircraft, world);
			const auto surface = world_surface_at(world, aircraft.translation);
			const auto halves = _wing_halves(aircraft, wind, contact.normal_accel > 0, air_density);
			_forces_update(aircraft, surface.y, world.scenery.root_fld.base_elevation, halves, contact.normal_accel > 0);
			aircraft.forces.ground = contact.normal_accel * aircraft_mass_total(aircraft);
			aircraft.steers_by_wheel = contact.wheels[2] && aircraft.controls.gear.actual > 0.5f;
			_propeller_pull(aircraft, contact, air_density);

			aircraft.acceleration = aircraft_forces_total(aircraft) / aircraft_mass_total(aircraft)
				+ contact.normal_accel * contact.normal + carrier_pull(world, aircraft);
			const auto previous_velocity = aircraft.velocity;
			aircraft.velocity += aircraft.acceleration * (float) SIM_DT;
			aircraft.deck = contact.deck;
			aircraft.deck_velocity = contact.velocity; // ground_objs_update() moves the aircraft with it
			if (contact.normal_accel > 0) {
				aircraft.velocity -= contact.velocity;
				_friction_apply(aircraft, contact, world.settings.brake_coeff, previous_velocity - contact.velocity);
				aircraft.wheel_distance += glm::dot(aircraft.velocity, aircraft_angles(aircraft).front) * (float) SIM_DT;
				aircraft.velocity += contact.velocity;
				aircraft.acceleration = (aircraft.velocity - previous_velocity) / (float) SIM_DT;
			}

			const auto position = aircraft.translation;
			const auto orientation = aircraft.orientation;
			aircraft.translation += (float) SIM_DT * (aircraft.velocity - contact.velocity);
			_turn(aircraft, contact, surface.deck == -1 ? glm::vec3{}
				: ground_obj_velocity_at(world.ground_objs[surface.deck], aircraft.translation), halves);

			// friction holds it and the suspension came to rest: stand still, and don't tremble by rounding errors
			const auto rolling = aircraft.velocity - contact.velocity;
			if (contact.normal_accel > 0 && glm::length(_along_ground(contact, rolling)) < (contact.deck == -1 ? 1e-5f : 1e-3f)
				&& glm::length(rolling) < 0.01f && glm::length(aircraft.angular_velocity) < 0.01f
				&& glm::length(aircraft.acceleration) < 0.05f && glm::length(contact.angular_accel) < 0.05f) {
				aircraft.velocity = contact.velocity;
				aircraft.acceleration = aircraft.angular_velocity = {};
				aircraft.translation = position;
				aircraft.orientation = orientation;
			}
			_stop_if_lost(aircraft, start, start_orientation);

			aircraft.current_aabb = aabb_transform(aircraft.initial_aabb, aircraft_transformation(aircraft));
		}
	}

} // namespace sys
