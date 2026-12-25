// Flies every aircraft of the user's own YSFLIGHT files, and compares it to the reference values in its .dat file.
#include <algorithm>

#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

// Reference values of a .dat file, in SI units and degrees.
struct Reference {
	float cruise_speed, cruise_altitude, cruise_throttle;
	float landing_speed, landing_aoa, landing_throttle, landing_runway;
	float max_speed;
};

static Reference _reference(const Aircraft& self) {
	Reference ref {};
	const auto get = [&](const char* key, float& out) { mu_test(datmap_get_floats(self.dat, key, {&out})); };
	get("REFVCRUS", ref.cruise_speed);
	get("REFACRUS", ref.cruise_altitude);
	get("REFTCRUS", ref.cruise_throttle);
	get("REFVLAND", ref.landing_speed);
	get("REFAOALD", ref.landing_aoa);
	get("REFTHRLD", ref.landing_throttle);
	get("REFLNRWY", ref.landing_runway);
	get("MAXSPEED", ref.max_speed);
	return ref;
}

// fly(world, aircraft, reference) for each aircraft but helicopters, it's parked
template<typename Function>
static void _for_each_aircraft(Function fly) {
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr; // nobody holds the stick, so it stays where a test puts it
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));

	mu::Vec<mu::Str> names;
	for (const auto& [name, _] : world.aircraft_templates) {
		names.push_back(name);
	}
	std::sort(names.begin(), names.end());

	int count = 0;
	for (const auto& name : names) {
		world.aircrafts = {aircraft_new(world.aircraft_templates[name])};
		sim_advance(world, SIM_DT);
		auto& aircraft = world.aircrafts[0];
		if (datmap_get_str(aircraft.dat, "AIRCLASS") == "HELICOPTER") {
			continue;
		}
		aircraft_unload_weapons(aircraft); // the reference values are of a clean aircraft
		fly(world, aircraft, _reference(aircraft));
		mu_test(std::isfinite(glm::length(aircraft.translation) + glm::length(aircraft.velocity) + aircraft.orientation.w));
		count++;
		memory_reset_tmp();
	}
	mu_test(count > 50);
}

static float _aoa_to_stick(const Aircraft& self, float degrees) {
	return clamp(-degrees / std::abs(aircraft_stick_aoa(self, degrees > 0 ? 1 : -1)), -1.0f, 1.0f);
}

// only the physics, it's a lot faster than the whole world
static void _advance(World& world, float seconds) {
	for (int i = 0; i < std::round(seconds / SIM_DT); i++) {
		sys::_aircrafts_apply_physics(world);
	}
}

// The reference values are for full tanks.
static void _fill_tank(Aircraft& self) {
	mu_test(datmap_get_floats(self.dat, "WEIGFUEL", {&self.mass.fuel}));
}

// a pilot that holds the climb rate (m/s)
static void _fly_level(World& world, float climb, float seconds) {
	auto& self = world.aircrafts[0];
	for (int i = 0; i < std::round(seconds * 10); i++) {
		_fill_tank(self);
		const float accel = GRAVITY + clamp(0.5f * (climb + self.velocity.y), -3.0f, 3.0f);
		const float dynamic_force = 0.5f * air_density_at(-self.translation.y) * glm::length2(self.velocity) * self.wing_area;
		const float at_0 = aircraft_calc_lift_coeff(self, 0), at_1 = aircraft_calc_lift_coeff(self, 1);
		// thrust carries a part of the weight
		const float lift = accel * aircraft_mass_total(self) + aircraft_thrust(self).y;
		const float aoa = (lift / dynamic_force - at_0) / std::max(at_1 - at_0, 0.001f);
		// and pushes back what the nozzles of F-22A add
		self.controls.elevator = _aoa_to_stick(self, clamp(2 * aoa - aircraft_angle_of_attack(self),
			self.cl_consts.aoa_crit_neg, self.cl_consts.aoa_crit_pos));
		_advance(world, 0.1f);
	}
}

static void _put_in_air(Aircraft& self, float altitude, float speed) {
	self.translation = {0, -altitude, 0};
	self.velocity = {0, 0, speed};
	self.orientation = {1, 0, 0, 0};
	self.angular_velocity = {};
	self.controls.wheel_brake = false;
	_fill_tank(self);
}

static float _error_percent(float value, float reference) {
	return (value / reference - 1) * 100;
}

// Degrees of angle of attack in the cruise. No file has it. The wing lifts the weight in both reference flights, and in a realistic one it's as much
// less than REFAOALD as a wing of that span needs for the difference, see _cruise_aoa() of the loader. The wings of some files would need any angle.
static float _cruise_aoa(const Aircraft& self, const Reference& ref) {
	if (!self.is_realistic) {
		return 0;
	}
	const auto& cl = self.cl_consts;
	float fuel = 0;
	mu_test(datmap_get_floats(self.dat, "WEIGFUEL", {&fuel}));
	const auto lift_coeff = [&](float speed, float altitude) {
		return (self.mass.clean + fuel) * GRAVITY / (0.5f * air_density_at(altitude) * speed * speed * self.wing_area);
	};
	const float landing = lift_coeff(ref.landing_speed, 0) / (1 + cl.by_flap + cl.by_variable_wing);
	const float aspect_ratio = 4 * self.half_span * self.half_span / self.wing_area;
	const float slope = glm::radians(6.2832f / (2 / aspect_ratio + std::sqrt(1 + 4 / (aspect_ratio * aspect_ratio)))) / (1 + cl.by_variable_wing);
	const float aoa = ref.landing_aoa - (landing - lift_coeff(ref.cruise_speed, ref.cruise_altitude)) / slope;
	return clamp(aoa, 0.0f, std::min(5.0f, ref.landing_aoa / 2));
}

// Part of the drag in the cruise that comes from lift, in a realistic flight
static float _part_by_lift(const Aircraft& self) {
	const float by_lift = self.cd_consts.induced * std::pow(_cruise_aoa(self, _reference(self)) - aircraft_no_lift_aoa(self), 2.0f);
	return self.is_realistic ? by_lift / (by_lift + self.cd_consts.zero) : 0;
}

// still: m/s that it gets faster in 20 s when it has nearly arrived
static void _cruise(float still, int tries) {
	_for_each_aircraft([still, tries](World& world, Aircraft& self, const Reference& ref) {
		// The thrust of a jet grows with its speed, and who is slower has more drag by lift. So who has much of that needs his throttle to get
		// back to the speed of the cruise, real ones too. He only has to keep it.
		const bool returns = _part_by_lift(self) < 0.3f;
		_put_in_air(self, ref.cruise_altitude, ref.cruise_speed * (returns ? 0.9f : 1.0f));
		self.orientation = glm::angleAxis(glm::radians(_cruise_aoa(self, ref)), glm::vec3{1, 0, 0});
		self.controls.gear = {0, 0};
		self.controls.throttle = self.engine.speed_percent = ref.cruise_throttle;
		self.controls.variable_wing = {0, 0};

		// until it doesn't get faster anymore
		float speed = 0;
		for (int i = 0; i < tries && (std::abs(aircraft_airspeed(self) - speed) > still || (!returns && i < 15)); i++) {
			speed = aircraft_airspeed(self);
			_fly_level(world, clamp(0.02f * (ref.cruise_altitude + self.translation.y), -5.0f, 5.0f), 20);
		}

		const float speed_error = _error_percent(aircraft_airspeed(self), ref.cruise_speed);
		const float aoa = aircraft_angle_of_attack(self);
		const float climbed = -self.translation.y - ref.cruise_altitude;
		fmt::print(stderr, "cruise {:24} speed {:+5.1f}% aoa {:+5.2f} not {:+5.2f} climbed {:+4.0f} m\n",
			self.aircraft_template.short_name, speed_error, aoa, _cruise_aoa(self, ref), climbed);
		mu_test(std::abs(speed_error) < 2);
		mu_test(std::abs(aoa - _cruise_aoa(self, ref)) < 0.5f);
		mu_test(std::abs(climbed) < 100);
	});
}

TEST_SUITE(test_assets_flight_cruise) {
	TEST_NEEDS_ASSETS();
	_cruise(0.05f, 100);
}

TEST_SUITE_REALISTIC(test_assets_flight_cruise_realistic) {
	TEST_NEEDS_ASSETS();
	_cruise(0.005f, 300); // some arrive slowly
}

TEST_SUITE(test_assets_flight_top_speed) {
	TEST_NEEDS_ASSETS();
	_for_each_aircraft([](World& world, Aircraft& self, const Reference& ref) {
		_put_in_air(self, ref.cruise_altitude, ref.max_speed * 0.9f);
		self.controls.gear = {0, 0};
		self.controls.throttle = self.engine.speed_percent = 1;
		self.controls.afterburner = self.engine.thrust_abrn > 0;
		self.controls.variable_wing = {0, 0};
		_fly_level(world, 0, 400);

		const float speed_error = _error_percent(aircraft_airspeed(self), ref.max_speed);
		const bool can_reach_it = self.cd_consts.wave_speed_to > 0;
		fmt::print(stderr, "top {:24} speed {:+5.1f}% aoa {:+5.2f}{}\n", self.aircraft_template.short_name,
			speed_error, aircraft_angle_of_attack(self), can_reach_it ? "" : ", engine is too weak");
		mu_test(speed_error < 2.5f);
		mu_test(speed_error > -5 || !can_reach_it);
	});
}

// The top speed of those that fly faster than sound is for 11 km
TEST_SUITE_REALISTIC(test_assets_flight_top_speed_realistic) {
	TEST_NEEDS_ASSETS();
	int reached = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference& ref) {
		const float high = std::max(ref.cruise_altitude, 11000.0f);
		_put_in_air(self, ref.max_speed > 1.1f * speed_of_sound_in(air_density_at(high)) ? high : ref.cruise_altitude, ref.max_speed * 0.9f);
		self.controls.gear = {0, 0};
		self.controls.throttle = self.engine.speed_percent = 1;
		self.controls.afterburner = self.engine.thrust_abrn > 0;
		self.controls.variable_wing = {0, 0};
		_fly_level(world, 0, 400);

		const float speed_error = _error_percent(aircraft_airspeed(self), ref.max_speed);
		// the drag without waves is already all that the engine can do there
		const auto& cd = self.cd_consts;
		const bool can_reach_it = cd.wave_speed_to > 0 && cd.wave_end > cd.zero;
		fmt::print(stderr, "top {:24} speed {:+5.1f}% aoa {:+5.2f}{}\n", self.aircraft_template.short_name,
			speed_error, aircraft_angle_of_attack(self), can_reach_it ? "" : ", engine is too weak");
		mu_test(speed_error < 2.5f);
		mu_test(speed_error > -5 || !can_reach_it);
		reached += can_reach_it;
	});
	mu_test(reached > 20);
}

// in level flight at full power
static bool _gets_faster(const Aircraft& self, float weight, float speed, float air_density, bool afterburner) {
	const float dynamic_force = 0.5f * air_density * speed * speed * self.wing_area;
	const float at_0 = aircraft_calc_lift_coeff(self, 0), at_1 = aircraft_calc_lift_coeff(self, 1);
	const float aoa = (weight / dynamic_force - at_0) / (at_1 - at_0);
	return aircraft_calc_thrust(self, 1, afterburner, speed, air_density) > dynamic_force * aircraft_calc_drag_coeff(self, aoa, speed, air_density, 1e6);
}

// The air near the speed of sound stops all without their afterburner near the sea, also who cruises faster than sound high up. Of a CONCORDE it takes less,
// because its engines are made for Mach 2 and its drag there is small.
TEST_SUITE_REALISTIC(test_assets_flight_dry_near_the_sea) {
	TEST_NEEDS_ASSETS();
	int tried = 0;
	_for_each_aircraft([&](World&, Aircraft& self, const Reference&) {
		if (self.engine.thrust_abrn <= 0) {
			return;
		}
		self.controls.gear = self.controls.flap = self.controls.variable_wing = {0, 0};
		const float weight = (self.mass.clean + 0.5f * self.mass.fuel) * GRAVITY;
		const auto top = [&](float altitude, bool afterburner) { // Mach number, from 0.9 on
			const float air_density = air_density_at(altitude), sound = speed_of_sound_in(air_density);
			float mach = 0.9f;
			while (mach < 3 && _gets_faster(self, weight, mach * sound, air_density, afterburner)) {
				mach += 0.005f;
			}
			return mach;
		};
		const float low = top(300, false), high = top(11'000, false), high_burning = top(11'000, true);
		fmt::print(stderr, "dry {:24} Mach {:.2f} at 300 m, {:.2f} at 11 km, with afterburner {:.2f}\n", self.aircraft_template.short_name, low, high, high_burning);
		const std::string_view name(self.aircraft_template.short_name.data(), self.aircraft_template.short_name.size());
		mu_test(low < (name == "CONCORDE" ? 1.4f : 1.15f));
		// and that doesn't keep them from their cruise
		mu_test(high > 1.5f || name != "F-22_RAPTOR");
		mu_test(high_burning > 1.9f || (name != "F-22_RAPTOR" && name != "CONCORDE"));
		tried++;
	});
	mu_test(tried > 30);
}

// Engines are stronger in the thick air below the cruise, but not so strong that somebody breaks in level flight at any altitude
TEST_SUITE_REALISTIC(test_assets_flight_level_flight_breaks_nobody) {
	TEST_NEEDS_ASSETS();
	int broken = 0;
	_for_each_aircraft([&](World&, Aircraft& self, const Reference& ref) {
		self.controls.gear = self.controls.flap = self.controls.variable_wing = {0, 0};
		const float weight = (self.mass.clean + 0.2f * self.mass.fuel) * GRAVITY;
		float highest = 0, highest_at = 0, part = 0;
		for (float altitude = 0; altitude <= 14'000; altitude += 1000) {
			const float air_density = air_density_at(altitude);
			for (float speed = ref.landing_speed; speed < 2 * self.crash.speed_max; speed += 1) {
				const float part_there = speed / aircraft_breaking_speed(self, air_density);
				if (part_there > part && _gets_faster(self, weight, speed, air_density, self.engine.thrust_abrn > 0)) {
					highest = speed;
					highest_at = altitude;
					part = part_there;
				}
			}
		}
		fmt::print(stderr, "fastest {:24} {:4.0f} m/s at {:5.0f} m, {:.2f} of MAXSPEED, {:.2f} of what breaks it\n",
			self.aircraft_template.short_name, highest, highest_at, highest / ref.max_speed, part);
		mu_test(part > 0);
		broken += part > 0.98f;
	});
	mu_test(broken == 0);
}

static void _approach() {
	int limited = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference& ref) {
		_put_in_air(self, 300, ref.landing_speed);
		self.orientation = glm::angleAxis(glm::radians(ref.landing_aoa), glm::vec3{1, 0, 0});
		self.controls.flap = {1, 1};
		// level flight that slow isn't stable, somebody has to hold the speed
		float throttle = ref.landing_throttle;
		for (int i = 0; i < 600; i++) {
			const float error = ref.landing_speed - aircraft_airspeed(self);
			throttle = clamp(throttle + 0.002f * error, 0.0f, 1.0f);
			self.controls.throttle = self.engine.speed_percent = clamp(throttle + 0.1f * error, 0.0f, 1.0f);
			fixture_hold_pedals(self);
			if (self.is_realistic) { // and ailerons against the torque
				self.controls.aileron = clamp(-3 * ((self.orientation * glm::vec3{1, 0, 0}).y + self.angular_velocity.z), -1.0f, 1.0f);
			}
			_fly_level(world, std::min(-2 * error, 0.0f), 0.1f);
		}

		const float speed_error = _error_percent(aircraft_airspeed(self), ref.landing_speed);
		const float aoa = aircraft_angle_of_attack(self);
		fmt::print(stderr, "approach {:24} speed {:+5.1f}% aoa {:5.2f} not {:5.2f}, throttle {:4.2f} not {:4.2f}, altitude {:4.0f} m\n",
			self.aircraft_template.short_name, speed_error, aoa, ref.landing_aoa, throttle, ref.landing_throttle, -self.translation.y);
		mu_test(std::abs(speed_error) < 1);
		mu_test(std::abs(aoa - ref.landing_aoa) < 1);
		// in a realistic flight no more than half of the drag in the cruise is by lift, see _aircraft_fit_coeffs(). Who has that needs less here.
		const bool is_limited = _part_by_lift(self) > 0.499f;
		limited += is_limited;
		mu_test(std::abs(throttle - ref.landing_throttle) < 0.1f || (is_limited && throttle < ref.landing_throttle));
	});
	mu_test(limited < 10);
}

TEST_SUITE_TWICE(test_assets_flight_approach) {
	TEST_NEEDS_ASSETS();
	_approach();
}

// late: seconds until the brakes hold as REFLNRWY says. longest: times REFLNRWY
static void _land(float late, float longest) {
	_for_each_aircraft([=](World& world, Aircraft& self, const Reference& ref) {
		// sinks by 1 m/s, main wheels are 0.5 m above the ground
		_put_in_air(self, 0, ref.landing_speed);
		self.velocity.y = 1;
		self.orientation = glm::angleAxis(glm::radians(ref.landing_aoa), glm::vec3{1, 0, 0});
		self.translation.y = -0.5f - (self.orientation * self.landing_gear.wheels[0]).y;
		self.controls.flap = {1, 1};
		self.controls.throttle = self.engine.speed_percent = 0;
		self.controls.elevator = _aoa_to_stick(self, ref.landing_aoa);

		float touch_down = 0, bounce = 0, max_g = 0, seconds = 0;
		for (; seconds < 200 && glm::length(self.velocity) > 0; seconds += 0.1f) {
			if (aircraft_on_ground(self) && touch_down == 0) {
				touch_down = self.translation.z;
			}
			if (touch_down > 0) {
				self.controls.wheel_brake = true;
				self.controls.elevator *= 0.95f; // puts the nose down
				float lowest_wheel = -100;
				for (const auto& wheel : self.landing_gear.wheels) {
					lowest_wheel = std::max(lowest_wheel, self.translation.y + (self.orientation * wheel).y);
				}
				bounce = std::max(bounce, -lowest_wheel);
			}
			_advance(world, 0.1f);
			max_g = std::max(max_g, aircraft_load_factor(self));
		}

		const float distance = self.translation.z - touch_down;
		fmt::print(stderr, "landing {:24} {:4.0f} m of {:4.0f}, {:3.0f} s, bounce {:4.2f} m, {:3.1f} g\n",
			self.aircraft_template.short_name, distance, ref.landing_runway, seconds, bounce, max_g);
		mu_test(distance < longest * ref.landing_runway + late * ref.landing_speed);
		mu_test(bounce < 0.5f);
		mu_test(max_g < 3);
		mu_test(self.velocity == glm::vec3{});
		mu_test(std::abs(-self.translation.y - self.landing_gear.rest_height) < 0.05f);
	});
}

TEST_SUITE(test_assets_flight_landing) {
	TEST_NEEDS_ASSETS();
	_land(0, 1);
}

// The brakes alone stop it in REFLNRWY, once its weight is on the wheels. Until the nose is down it's the drag by lift that brakes, and some have
// less of that, see _approach(). Real brakes stop an A-10 so soon that these seconds count, and the wings of a B747 carry half of it for long.
TEST_SUITE_REALISTIC(test_assets_flight_landing_realistic) {
	TEST_NEEDS_ASSETS();
	_land(2, 1.15f);
}

static void _take_off(float longest) {
	_for_each_aircraft([longest](World& world, Aircraft& self, const Reference& ref) {
		// stands still without brakes and with idle engine
		self.controls.wheel_brake = false;
		const auto parked = self.translation;
		_advance(world, 10);
		mu_test(glm::distance(self.translation, parked) < 0.001f);
		mu_test(self.velocity == glm::vec3{});

		self.controls.flap = {1, 1};
		self.controls.throttle = 1;
		self.controls.afterburner = self.engine.thrust_abrn > 0;
		const auto wheels_height = [&] { return -self.translation.y - self.landing_gear.rest_height; };
		float seconds = 0;
		for (; seconds < 120 && wheels_height() < 10; seconds += 0.1f) {
			// pull more until the nose comes up
			const float aoa = ref.landing_aoa + 2 * std::max(ref.landing_aoa - aircraft_angle_of_attack(self), 0.0f);
			self.controls.elevator = aircraft_airspeed(self) > ref.landing_speed ? _aoa_to_stick(self, aoa) : 0;
			_advance(world, 0.1f);
		}

		const float speed_error = _error_percent(aircraft_airspeed(self), ref.landing_speed);
		fmt::print(stderr, "takeoff {:24} 10 m high after {:4.0f} m, {:4.1f} s, landing speed {:+5.1f}%\n",
			self.aircraft_template.short_name, self.translation.z, seconds, speed_error);
		mu_test(wheels_height() >= 10);
		mu_test(self.translation.z > 100 && self.translation.z < longest);
		mu_test(speed_error < 50);
	});
}

TEST_SUITE(test_assets_flight_take_off) {
	TEST_NEEDS_ASSETS();
	_take_off(2000);
}

// a real B747 with full tanks needs more
TEST_SUITE_REALISTIC(test_assets_flight_take_off_realistic) {
	TEST_NEEDS_ASSETS();
	_take_off(2500);
}

// A key is always the whole stick. Who holds it may stall in the air, but not so deep that he never gets off the runway.
TEST_SUITE_REALISTIC(test_assets_flight_take_off_by_key) {
	TEST_NEEDS_ASSETS();
	int stay = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference& ref) {
		self.controls.wheel_brake = false;
		self.controls.flap = {0, 0};
		self.controls.throttle = 1;
		const auto wheels_height = [&] { return -self.translation.y - self.landing_gear.rest_height; };
		float seconds = 0;
		for (; seconds < 120 && wheels_height() < 15; seconds += 0.1f) {
			self.controls.elevator = aircraft_airspeed(self) > 0.6f * ref.landing_speed ? -1 : 0;
			fixture_hold_pedals(self);
			_advance(world, 0.1f);
		}
		fmt::print(stderr, "key {:24} {:3.0f} m high after {:4.0f} m, {:4.1f} s, landing speed {:+5.1f}%\n", self.aircraft_template.short_name,
			wheels_height(), self.translation.z, seconds, _error_percent(aircraft_airspeed(self), ref.landing_speed));
		stay += wheels_height() < 15;
	});
	mu_test(stay == 0);
}

// The stick is held half back from the beginning. With a tail wheel that keeps the tail down, and the wings of SPITFIRE
// and HURRICANE make too much drag then, so pilots push the stick first.
TEST_SUITE_TWICE(test_assets_flight_take_off_by_trim) {
	TEST_NEEDS_ASSETS();
	_for_each_aircraft([](World& world, Aircraft& self, const Reference& ref) {
		if (self.landing_gear.wheels[2].z < self.landing_gear.wheels[0].z) {
			return;
		}
		self.controls.wheel_brake = false;
		self.controls.trim = -0.5f;
		self.controls.throttle = 1;
		self.controls.afterburner = self.engine.thrust_abrn > 0;
		const auto wheels_height = [&] { return -self.translation.y - self.landing_gear.rest_height; };
		float seconds = 0;
		for (; seconds < 120 && wheels_height() < 10; seconds += 0.1f) {
			_advance(world, 0.1f);
		}
		fmt::print(stderr, "trim {:24} 10 m high after {:4.0f} m, {:4.1f} s, landing speed {:+5.1f}%\n",
			self.aircraft_template.short_name, self.translation.z, seconds,
			_error_percent(aircraft_airspeed(self), ref.landing_speed));
		mu_test(wheels_height() >= 10);
	});
}

static void _stall(float altitude) {
	_for_each_aircraft([altitude](World& world, Aircraft& self, const Reference& ref) {
		const float crit = self.cl_consts.aoa_crit_pos;
		mu_test(aircraft_calc_lift_coeff(self, crit) > aircraft_calc_lift_coeff(self, crit - 5));
		mu_test(aircraft_calc_lift_coeff(self, crit) > 2 * std::abs(aircraft_calc_lift_coeff(self, crit + 15)));

		// no engine, the stick is pulled to the end, until it falls
		_put_in_air(self, altitude, ref.landing_speed * 1.5f);
		self.controls.gear = {0, 0};
		self.controls.elevator = -1;
		self.mass.fuel = 0;
		float max_aoa = 0, max_sink = 0;
		for (int i = 0; i < 600; i++) {
			_advance(world, 0.1f);
			max_aoa = std::max(max_aoa, aircraft_angle_of_attack(self));
			max_sink = std::max(max_sink, self.velocity.y);
		}
		// then the pilot lets it go, and who dives doesn't pull out before the ground
		self.controls.elevator = 0;
		float seconds = 0;
		for (; seconds < 30 && (!self.is_realistic || -self.translation.y > 500); seconds += 1) {
			_advance(world, 1);
		}

		const float aoa = aircraft_angle_of_attack(self);
		fmt::print(stderr, "stall {:24} aoa {:5.1f}, critical {:4.1f}, sinks {:4.1f} m/s, {:.0f} s later aoa {:+4.1f} speed {:5.1f} m/s\n",
			self.aircraft_template.short_name, max_aoa, crit, max_sink, seconds, aoa, aircraft_airspeed(self));
		if (self.is_realistic && self.maneuver.pitch_input_max < crit) {
			mu_test(max_aoa < crit); // the computer of an F-16 doesn't let its pilot stall, and the stick of an A6M5 doesn't go that far
		} else {
			mu_test(max_aoa > crit);
		}
		mu_test(max_sink > 5);
		mu_test(seconds > 10);
		mu_test(std::abs(aoa) < 10);
		mu_test(aircraft_airspeed(self) > ref.landing_speed);
	});
}

TEST_SUITE(test_assets_flight_stall) {
	TEST_NEEDS_ASSETS();
	_stall(5000);
}

// Some fall faster now, most of all in a spin, and would be on the ground after 90 s.
TEST_SUITE_REALISTIC(test_assets_flight_stall_realistic) {
	TEST_NEEDS_ASSETS();
	_stall(12000);
}

// Slow and heavy, with flaps and gear out, the stick alone doesn't stall who has a limiter either.
TEST_SUITE_REALISTIC(test_assets_flight_limiter_holds) {
	TEST_NEEDS_ASSETS();
	mu::Vec<mu::Str> limited;
	int stalls = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference& ref) {
		const float crit = self.cl_consts.aoa_crit_pos;
		if (self.maneuver.pitch_input_max >= crit) {
			return;
		}
		limited.push_back(self.aircraft_template.short_name);
		for (const float throttle : {0.0f, 0.4f}) {
			_put_in_air(self, 3000, 1.1f * ref.landing_speed);
			self.controls.flap = self.controls.gear = {1, 1};
			self.controls.elevator = -1;
			self.controls.throttle = self.engine.speed_percent = throttle;
			float max_aoa = 0;
			for (int i = 0; i < 450; i++) {
				_advance(world, 0.1f);
				max_aoa = std::max(max_aoa, aircraft_angle_of_attack(self));
			}
			fmt::print(stderr, "limiter {:24} throttle {:.1f} aoa {:5.1f}, critical {:4.1f}, {:5.1f} m/s\n", self.aircraft_template.short_name, throttle, max_aoa,
				crit, aircraft_airspeed(self));
			stalls += max_aoa >= crit;
		}
	});
	mu_test(stalls == 0);
	// the sources of their files say that the computers don't let them stall
	for (const auto* name : {"AIRBUS320", "B-2_SPIRIT", "EUROFIGHTER_TYPHOON", "F-16C_FIGHTINGFALCON", "TORNADO"}) {
		mu_test(std::find(limited.begin(), limited.end(), name) != limited.end());
	}
}

// Who pulls the whole stick with speed to spare goes up until he has none, and no elevator works then. Whoever falls from there has the air from below,
// whatever a limiter says: NASA TP-1538, page 25, for an F-16. So it has to lower the nose before. A few still fall with full throttle, and an A320
// is too heavy for it, but no wing drops and they come back by themselves.
TEST_SUITE_REALISTIC(test_assets_flight_limiter_in_a_zoom) {
	TEST_NEEDS_ASSETS();
	int flown = 0, fell = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference&) {
		const float crit = self.cl_consts.aoa_crit_pos;
		if (self.maneuver.pitch_input_max >= crit) {
			return;
		}
		for (const float speed : {90, 120}) {
			for (const float throttle : {0.0f, 0.4f, 1.0f}) {
				_put_in_air(self, 3000, speed);
				self.controls.flap = self.controls.gear = {1, 1};
				self.controls.elevator = -1;
				self.controls.throttle = self.engine.speed_percent = throttle;
				float beyond = 0, longest = 0, all = 0, turned = 0, fastest = 0, slowest = INFINITY;
				for (int i = 0; i < 60 * 60; i++) {
					_advance(world, SIM_DT);
					const bool stalled = aircraft_angle_of_attack(self) >= crit;
					beyond = stalled ? beyond + (float) SIM_DT : 0;
					longest = std::max(longest, beyond);
					all += stalled ? (float) SIM_DT : 0;
					turned += glm::degrees(self.angular_velocity.y) * (float) SIM_DT;
					slowest = std::min(slowest, aircraft_airspeed(self));
					fastest = stalled ? std::max(fastest, aircraft_airspeed(self)) : fastest;
				}
				flown++;
				fmt::print(stderr, "zoom {:24} {:3.0f} m/s throttle {:.1f}: beyond the critical angle {:4.1f} s at once, {:4.1f} in all, up to {:4.1f} m/s, slowest {:4.1f} m/s, turned {:4.0f} degrees\n",
					self.aircraft_template.short_name, speed, throttle, longest, all, fastest, slowest, turned);
				fell += longest > 0.5f;
				mu_test(longest < 10 && beyond == 0 && std::abs(turned) < 45);
			}
		}
	});
	mu_test(flown >= 16 * 6 && fell <= 8);
}

// aircraft_load() ignores the ones that nothing can fly with, but these fly, helicopters too
TEST_SUITE_TWICE(test_assets_flight_reference_values_are_used) {
	TEST_NEEDS_ASSETS();
	struct Log : LogCounter {
		int ignored = 0;
		void log_warning(mu::StrView str) override {
			ignored += str.find("reference speeds") != mu::StrView::npos;
			LogCounter::log_warning(str);
		}
	} log;
	World world {};
	fixture_world_init(world);
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
	mu_test(world.aircraft_templates.size() > 50);
	for (const auto& [_, aircraft_template] : world.aircraft_templates) {
		world.aircrafts = {aircraft_new(aircraft_template)};
		sim_load(world);
		memory_reset_tmp();
	}
	mu_test(log.ignored == 0);
}

// CATEGORY says how many g the wings hold, and the stick alone can't ask for more
TEST_SUITE_TWICE(test_assets_flight_g_limit) {
	TEST_NEEDS_ASSETS();
	_for_each_aircraft([](World& world, Aircraft& self, const Reference& ref) {
		const float allowed = self.crash.load_max / LOAD_BREAKS;
		float highest = 0;
		for (const float speed : {ref.cruise_speed, ref.max_speed}) {
			_put_in_air(self, 1000, speed);
			self.controls.gear = {0, 0};
			self.controls.throttle = self.engine.speed_percent = 1;
			_advance(world, SIM_DT);
			// from level flight, which is with the nose down when it's faster than at its cruising altitude
			const float at_0 = aircraft_calc_lift_coeff(self, 0), at_1 = aircraft_calc_lift_coeff(self, 1);
			const float aoa = (self.forces.weight / self.forces.dynamic - at_0) / (at_1 - at_0);
			self.orientation = glm::angleAxis(glm::radians(aoa), glm::vec3{1, 0, 0});
			self.controls.elevator = -1;
			for (int i = 0; i < 50; i++) {
				_advance(world, 0.1f);
				highest = std::max(highest, aircraft_load_factor(self));
			}
		}
		fmt::print(stderr, "g {:24} {:4.1f} of {:4.1f}\n", self.aircraft_template.short_name, highest, allowed);
		mu_test(highest < 1.1f * allowed);
	});
}

// Straight up with the nozzles down and nobody at the stick.
static void _take_off_vertically(float fuel) {
	int count = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference&) {
		self.mass.fuel *= fuel;
		if (!self.has.nozzle || self.engine.nozzle_dirs[1].y > -0.9f) {
			return;
		}
		self.controls.nozzle = {1, 1};
		self.controls.throttle = self.engine.speed_percent = 1;
		self.controls.wheel_brake = false;
		_advance(world, SIM_DT);
		if (-aircraft_thrust(self).y < 1.05f * self.forces.weight) {
			return; // too heavy with this fuel
		}
		count++;
		const float pitch = glm::degrees(std::asin(-aircraft_angles(self).front.y));
		for (int i = 0; i < 30; i++) {
			_advance(world, 1);
			// it stands with its nose up, and levels to hover on the spot
			const float now = glm::degrees(std::asin(-aircraft_angles(self).front.y));
			mu_test(now > std::min(pitch, 0.0f) - 3 && now < std::max(pitch, 0.0f) + 3);
		}
		fmt::print(stderr, "vertical {:24} {:4.0f} m high after 30 s\n", self.aircraft_template.short_name, -self.translation.y);
		mu_test(self.translation.y < -50);
		mu_test(glm::length(glm::vec2(self.velocity.x, self.velocity.z)) < 1);
	});
	mu_test(count > 0);
}

TEST_SUITE(test_assets_flight_vertical_take_off) {
	TEST_NEEDS_ASSETS();
	_take_off_vertically(1);
}

// a real one is too heavy for that with more fuel
TEST_SUITE_REALISTIC(test_assets_flight_vertical_take_off_realistic) {
	TEST_NEEDS_ASSETS();
	_take_off_vertically(0.3f);
}

// One that begins in the air without speed has burnt so much fuel that it can hover, and does that with the throttle where it is.
TEST_SUITE_REALISTIC(test_assets_flight_harrier_begins_in_a_hover) {
	TEST_NEEDS_ASSETS();
	int count = 0;
	_for_each_aircraft([&](World& world, Aircraft& self, const Reference&) {
		if (!self.has.nozzle || self.engine.nozzle_dirs[1].y > -0.9f) {
			return;
		}
		count++;
		const float fuel = self.mass.fuel;
		aircraft_set_start(self, {.position = {0, -100, 0}, .speed = 0, .landing_gear_is_out = false});
		sim_load(world);
		mu_test(self.mass.fuel < fuel && self.mass.fuel > 60 * self.engine.fuel_mili);
		sim_advance(world, 15);
		fmt::print(stderr, "hovers {:24} {:4.0f} of {:4.0f} kg of fuel, {:4.0f} m high after 15 s\n", self.aircraft_template.short_name, self.mass.fuel, fuel, -self.translation.y);
		mu_test(self.translation.y < -80 && self.translation.y > -120 && glm::length(self.velocity) < 2);
	});
	mu_test(count > 0);
}

// The starts in the air of the shipped sceneries, and the player doesn't touch the stick
TEST_SUITE_TWICE(test_assets_flight_hands_off) {
	TEST_NEEDS_ASSETS();
	_for_each_aircraft([](World& world, Aircraft& self, const Reference& ref) {
		constexpr float ALTITUDE = 3300;
		world.camera.aircraft = &self;
		aircraft_set_start(self, { .position = {0, -ALTITUDE, 0}, .speed = 136, .throttle = 0.8f, .landing_gear_is_out = false });
		float lowest = ALTITUDE, highest = ALTITUDE, bank = 0;
		for (int i = 0; i < 60; i++) {
			sim_advance(world, 1);
			lowest = std::min(lowest, -self.translation.y);
			highest = std::max(highest, -self.translation.y);
			bank = std::max(bank, std::abs(attitude_from_orientation(self.orientation).bank));
			mu_test(i > 0 || aircraft_airspeed(self) < ref.max_speed * 1.02f);
		}
		fmt::print(stderr, "hands off {:24} lowest {:+5.0f} m, highest {:+5.0f} m, bank {:.1f}\n",
			self.aircraft_template.short_name, lowest - ALTITUDE, highest - ALTITUDE, bank);
		mu_test(!self.damage.destroyed);
		mu_test(lowest > ALTITUDE - 200 && highest < ALTITUDE + 500);
		mu_test(bank < 1);
	});
}
