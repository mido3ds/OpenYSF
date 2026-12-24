#pragma once

#include <mu/utils.h>

#include "dat.h"

// A REALPROP block of .dat: an engine that turns blades, which are wings.
struct Propeller {
	float blades_area;       // m^2, of all of them
	float radius;            // m, where the lift of a blade is
	float cl_zero, cl_slope; // by degrees of angle of attack of the blade
	float cd_min, cd_min_aoa, cd_growth; // cd_growth: for each squared degree away from cd_min_aoa
	float pitch_min, pitch_max; // degrees
	float power_idle, power_max; // watts
	float omega_max;         // radians/s, the blades turn to a higher pitch to not be faster
};

// radians/s, how fast its blades turn at most at an airspeed in m/s
float propeller_omega_max(const Propeller& self, float speed);

// empty if the aircraft has none
mu::Vec<Propeller> propellers_from_dat(const DATMap& dat);

// Newtons at throttle 0..1 and airspeed in m/s, negative if the air turns the blades instead of the engine.
// shortcut: how it is when the engine has settled, so PITCHCHGRATE, KGOVERNER, WEIGHTPERBLADE and GRAVITYCENTER, which
// only say how fast that happens, aren't used, neither is ENGBRK* of one file. Keep the speed of the blades in Propeller
// if somebody misses them.
// power_scale: times the power that an engine without a supercharger has in this air
float propeller_calc_thrust(const Propeller& self, float throttle, float speed, float air_density, float power_scale = 1);
