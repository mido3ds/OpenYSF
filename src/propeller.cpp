#include <cmath>

#include "propeller.h"

mu::Vec<Propeller> propellers_from_dat(const DATMap& dat) {
	mu::Vec<Propeller> out;

	// NREALPRP 2                            # Number of (realistic) propeller engines
	float count = 0;
	datmap_get_floats(dat, "NREALPRP", {&count});

	for (int i = 0; i < count; i++) {
		const auto get = [&](const char* key, mu::Vec<float*>&& values) {
			return datmap_get_floats(dat, mu::str_format("REALPROP {} {}", i, key), std::move(values));
		};

		Propeller self {};
		float blades = 0, blade_area = 0, rpm_max = 10'000;
		float aoa_0, cl_0, aoa_1, cl_1, cd_1;
		// REALPROP 0 NBLADE         4           # 1 argument.  Number of blades.
		// REALPROP 0 AREAPERBLADE   0.640m^2    # 1 argument.  Blade area.
		// REALPROP 0 LIFTCENTER     1.25m       # 1 argument.  Distance from the rotation axis
		// REALPROP 0 MINPITCH        9deg       # 1 argument.  Minimum propeller pitch.
		// REALPROP 0 MAXPITCH       60deg       # 1 argument.  Maximum propeller pitch.
		// REALPROP 0 IDLEPOWER      30HP        # 1 argument.  Idling horse power or J/s
		// REALPROP 0 MAXPOWER       3060HP      # 1 argument.  Maximum horse power or J/s
		bool ok = get("NBLADE", {&blades}) && get("AREAPERBLADE", {&blade_area}) && get("LIFTCENTER", {&self.radius})
			&& get("MINPITCH", {&self.pitch_min}) && get("MAXPITCH", {&self.pitch_max})
			&& get("IDLEPOWER", {&self.power_idle}) && get("MAXPOWER", {&self.power_max});

		// REALPROP 0 CL 0deg 0.2 15deg 1.2      # (Approximated by a linear function)
		ok = ok && get("CL", {&aoa_0, &cl_0, &aoa_1, &cl_1}) && aoa_1 > aoa_0;
		if (ok) {
			self.cl_slope = (cl_1 - cl_0) / (aoa_1 - aoa_0);
			self.cl_zero = cl_0 - self.cl_slope * aoa_0;
		}

		// REALPROP 0 CD -5deg 0.006 20deg 0.4   # (Approximated by a quadratic function)
		ok = ok && get("CD", {&self.cd_min_aoa, &self.cd_min, &aoa_1, &cd_1}) && aoa_1 > self.cd_min_aoa;
		if (ok) {
			self.cd_growth = (cd_1 - self.cd_min) / std::pow(aoa_1 - self.cd_min_aoa, 2.0f);
		}

		// REALPROP 0 RPMCTLRANGE    1000 3200   # 1 argument.  Range of RPM for prop-lever position.
		// shortcut: there is no such lever, see propeller_omega_max()
		float rpm_min;
		get("RPMCTLRANGE", {&rpm_min, &rpm_max});
		self.omega_max = rpm_max * RADIANS_MAX / 60;

		self.blades_area = blades * blade_area;
		if (!ok || !(self.radius > 0.2f) || !(self.blades_area > 0) || !(self.power_max > 0) || !(self.omega_max > 0)) {
			mu::log_warning("REALPROP {} is incomplete, use PROPELLR instead", i);
			return {};
		}
		out.push_back(self);
	}
	return out;
}

// The files say that blades start 0.25 m away from the axis, and LIFTCENTER is their middle.
static float _tip_radius(const Propeller& self) {
	return 2 * self.radius - 0.25f;
}

// The fastest that makes sense: blades with tips near to the speed of sound make drag instead of thrust, so pilots pull
// their prop-lever back when they fly fast.
float propeller_omega_max(const Propeller& self, float speed) {
	constexpr float TIP_SPEED = 0.9f * 340;
	const float side_speed = std::sqrt(std::max(TIP_SPEED * TIP_SPEED - speed * speed, TIP_SPEED * TIP_SPEED / 10));
	return std::min(self.omega_max, side_speed / _tip_radius(self));
}

struct BladesState {
	float thrust; // newtons
	float power;  // watts, that they take from the engine
};

// pitch: degrees, omega: radians/s
static BladesState _blades_at(const Propeller& self, float omega, float pitch, float speed, float air_density) {
	const float side_speed = omega * self.radius;

	const auto blades = [&](float front_speed) {
		const float inflow = std::atan2(front_speed, side_speed);
		const float aoa = pitch - glm::degrees(inflow);
		const float force = 0.5f * air_density * (front_speed * front_speed + side_speed * side_speed) * self.blades_area;
		const float lift = force * (self.cl_zero + self.cl_slope * aoa);
		const float drag = force * (self.cd_min + self.cd_growth * (aoa - self.cd_min_aoa) * (aoa - self.cd_min_aoa));
		return BladesState {
			.thrust = lift * std::cos(inflow) - drag * std::sin(inflow),
			.power = (lift * std::sin(inflow) + drag * std::cos(inflow)) * side_speed,
		};
	};

	// thrust comes from air that is accelerated, half of that happens before the air reaches the blades
	const float disk = 0.5f * RADIANS_MAX * _tip_radius(self) * _tip_radius(self);
	float low = 0, high = side_speed;
	for (int i = 0; i < 20; i++) {
		const float induced = (low + high) / 2;
		const float momentum = 2 * air_density * disk * (speed + induced) * induced;
		(blades(speed + induced).thrust > momentum ? low : high) = induced;
	}
	return blades(speed + low);
}

float propeller_calc_thrust(const Propeller& self, float throttle, float speed, float air_density, float power_scale) {
	const float power = (self.power_idle + throttle * (self.power_max - self.power_idle)) * air_density / air_density_at(0) * power_scale;

	const float omega_max = propeller_omega_max(self, speed);

	// the smallest pitch, and as fast as the engine can turn that
	if (_blades_at(self, omega_max, self.pitch_min, speed, air_density).power >= power) {
		float low = 0, high = omega_max;
		for (int i = 0; i < 20; i++) {
			const float omega = (low + high) / 2;
			(_blades_at(self, omega, self.pitch_min, speed, air_density).power < power ? low : high) = omega;
		}
		return _blades_at(self, low, self.pitch_min, speed, air_density).thrust;
	}

	// or the fastest, and as much pitch as the engine can turn then
	float low = self.pitch_min, high = self.pitch_max;
	for (int i = 0; i < 20; i++) {
		const float pitch = (low + high) / 2;
		(_blades_at(self, omega_max, pitch, speed, air_density).power < power ? low : high) = pitch;
	}
	return _blades_at(self, omega_max, low, speed, air_density).thrust;
}
