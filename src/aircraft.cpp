#include <algorithm>

#include "realism.h"
#include "world.h"

Aircraft aircraft_new(AircraftTemplate aircraft_template) {
	return Aircraft {
		.id = object_id_next(),
		.aircraft_template = aircraft_template,
		.should_be_loaded = true,
		.should_be_parked = true,
	};
}

static mu::Str _name(const Aircraft& self) {
	auto name = datmap_get_str(self.dat, "IDENTIFY");
	_str_unquote(name);
	return name;
}

// What is in no file and follows from other keys, for a realistic flight. The .dat must be there already
static EngineKind _engine_kind(const Aircraft& self) {
	const auto category = datmap_get_str(self.dat, "CATEGORY");
	float power = 0, speed_max = 0;
	datmap_get_floats(self.dat, "PROPELLR", {&power});
	if (!self.engine.propellers.empty()) {
		power = 0;
		for (const auto& propeller : self.engine.propellers) {
			power += propeller.power_max;
		}
	}
	if (power > 0) {
		// shortcut: guessed. The one that is no light aircraft and from no war has turbines
		constexpr float PISTONS_MAX = 500 * 745.7f; // watts
		return category.starts_with("WW2") || power <= PISTONS_MAX ? EngineKind::PISTON : EngineKind::TURBOPROP;
	}

	// Those whose real engine is of another class than their keys say, and who miss published numbers with the class of the keys. Other turbojets with an
	// afterburner, such as KFIR and MIG-23, do what is published as they are. BPR is the bypass ratio by
	// http://web.archive.org/web/2018/http://www.jet-engine.net/miltfspec.html
	constexpr std::pair<mu::StrView, EngineKind> KINDS[] {
		{"A-10A_THUNDERBOLT2", EngineKind::HIGH_BYPASS}, {"S-3_VIKING", EngineKind::HIGH_BYPASS}, // the fans of an airliner
		{"T-400", EngineKind::HIGH_BYPASS}, // JT15D of a business jet, BPR 2 to 3.3
		{"F-117A_NIGHTHAWK", EngineKind::LOW_BYPASS}, // F404 without its afterburner, BPR 0.34
		{"B-2_SPIRIT", EngineKind::LOW_BYPASS}, // F118. No BPR, but it makes 66 lbf of each lb/s of air as the F110 with BPR 0.87 does (63), and not 27 as a TF34
		{"F-100D_SUPERSABRE", EngineKind::TURBOJET}, // J57
		{"F-104_STARFIGHTER", EngineKind::TURBOJET}, {"F-4E_PHANTOM", EngineKind::TURBOJET}, {"F-4EJ_PHANTOM", EngineKind::TURBOJET}, // J79
		{"F-5_TIGER2", EngineKind::TURBOJET}, // J85
		{"MIG-21_FISHBED", EngineKind::TURBOJET}, // R-25
		{"CONCORDE", EngineKind::TURBOJET}, // Olympus 593, https://en.wikipedia.org/wiki/Rolls-Royce/Snecma_Olympus_593
	};
	const auto name = _name(self);
	for (const auto& [other, kind] : KINDS) {
		if (other == name) {
			return kind;
		}
	}
	datmap_get_floats(self.dat, "MAXSPEED", {&speed_max});
	if (datmap_get_bool(self.dat, "AFTBURNR", false) || speed_max > SPEED_OF_SOUND_AT_SEA) {
		return EngineKind::LOW_BYPASS;
	}
	return category == "NORMAL" || category == "UTILITY" || category == "HEAVYBOMBER" ? EngineKind::HIGH_BYPASS : EngineKind::TURBOJET;
}

// shortcut: one number for all of a kind, because no file has one
static float _full_power_altitude(const Aircraft& self) {
	if (self.engine.kind == EngineKind::TURBOPROP) {
		// The turbine could do more near the ground than its gearbox may take. Without that a C-130 with a real wing is 30 kt too slow.
		return 3000;
	}
	if (_name(self) == "B-29_SUPERFORTRESS") {
		// 31,400 ft. Its turbochargers give each engine 2,500 HP up to there, says page 1 of its Characteristics Summary of 9 March 1949,
		// https://archive.org/details/B29SuperfortressCS9March1949
		return 9570;
	}
	// superchargers: a P-51D has 1,630 HP at the sea and 1,410 at 26,000 ft, a Spitfire IX 1,720 HP at 5,750 ft and 1,595 at 16,000 ft
	return datmap_get_str(self.dat, "CATEGORY").starts_with("WW2") ? 5000 : 0;
}

// Drag near the speed of sound in a realistic flight, see Aircraft::cd_consts. Like _aircraft_fit_coeffs() without it, but by Mach number.
static void _aircraft_fit_waves(Aircraft& self, float weight, float cruise_speed, float cruise_altitude, float speed_crit, float speed_max) {
	// The Mach number where the air makes the most drag.
	// shortcut: guessed and the same for all, and so is that the coefficient falls by the root of the Mach number after it. If it grew until
	// MAXSPEED an F-16 would fly Mach 1.3 without its afterburner.
	constexpr float PEAK = 1.1f;

	auto& cd = self.cd_consts;
	const auto squared = [](float v) { return v * v; };
	const float cruise_sound = speed_of_sound_in(air_density_at(cruise_altitude));
	const float cruise = cruise_speed / cruise_sound;

	// "Mach 2" is published for 36,000 ft, wherever it cruises
	const float high = std::max(cruise_altitude, 11000.0f);
	const float altitude = speed_max > PEAK * speed_of_sound_in(air_density_at(high)) ? high : cruise_altitude;
	const float air_density = air_density_at(altitude), sound = speed_of_sound_in(air_density);
	const float end = std::max(speed_max / sound, cruise * 1.02f); // F-117A cruises at its maximum, but not at full power
	const float to = std::min(end, std::max(PEAK, cruise + 0.02f));

	// the drag coefficient that a part of all the thrust can overcome beside the drag by lift
	const auto can_overcome = [&](float mach, float air_density, float part) {
		const float speed = mach * speed_of_sound_in(air_density), dynamic_force = 0.5f * air_density * squared(speed) * self.wing_area;
		const float by_lift = self.cl_consts.slope > 0 ? cd.induced * squared(weight / dynamic_force / self.cl_consts.slope) : 0;
		return part * aircraft_calc_thrust(self, 1, self.engine.thrust_abrn > 0, speed, air_density) / dynamic_force - by_lift;
	};
	const float end_cd = std::max(can_overcome(end, air_density, 1), cd.zero); // or the engine is too weak for MAXSPEED
	// and at the peak so much that a weak one gets past it
	const auto most_at = [&](float mach, float air_density) {
		return std::min(end_cd * std::sqrt(end / mach), can_overcome(mach, air_density, 1 - std::min(end - mach, 0.1f)));
	};
	const float max_cd = most_at(to, air_density);

	const auto reaches = [&](float mach) { return mach < to && cd.zero * squared(mach) < max_cd * squared(to); };
	const float crit = speed_crit / cruise_sound;
	const float from = crit > cruise && reaches(crit) ? crit : cruise;
	if (reaches(from) && max_cd > cd.zero) {
		cd.wave_speed_from = from * SPEED_OF_SOUND_AT_SEA;
		cd.wave_speed_to = to * SPEED_OF_SOUND_AT_SEA;
		cd.wave_max = max_cd;
		cd.wave_speed_end = end * SPEED_OF_SOUND_AT_SEA;
		cd.wave_end = end_cd;
	}

	// The drag of CONCORDE and F-22 is that of a cruise faster than sound, so they have the peak before it. It's gone where the engine begins to be
	// made for the cruise. They get past it at 11 km and not where they cruise: up there a full CONCORDE can't fly as slowly as sound.
	const float cruise_from = 0.9f * cruise, peak_cd = most_at(PEAK, air_density_at(11'000));
	if (cruise_from > PEAK && peak_cd > cd.zero) {
		cd.barrier_speed_from = clamp(crit, 0.8f, 1.0f) * SPEED_OF_SOUND_AT_SEA; // or CRITSPED is missing, or of something else
		cd.barrier_speed_to = PEAK * SPEED_OF_SOUND_AT_SEA;
		cd.barrier_speed_end = cruise_from * SPEED_OF_SOUND_AT_SEA;
		cd.barrier_max = peak_cd;
	}
}

// Degrees of angle of attack in the cruise, only for a realistic flight. No key has it, and at 0 all that is faster or lower would fly with its
// nose far below its way. The landing has an angle (REFAOALD), and from there lift gets less by what a wing of that span makes of a degree.
static float _cruise_aoa(const Aircraft& self, float cruise_cl, float landing_cl, float landing_aoa) {
	// Helmbold's equation for a straight wing in slow air, as in equation 3.1 of https://arxiv.org/abs/2011.12336 (sAR is half of the aspect ratio).
	// shortcut: sweep makes it less and fast air makes it more, both are left out because no key has the sweep
	const float aspect_ratio = 4 * self.half_span * self.half_span / self.wing_area;
	const float by_degree = glm::radians(RADIANS_MAX * aspect_ratio / (2 + std::sqrt(aspect_ratio * aspect_ratio + 4))) / (1 + self.cl_consts.by_variable_wing);
	// Some original files have wings that nothing has, their angle would be anything. So it's between 0, as with the switch off, and this.
	constexpr float AOA_MAX = 5;
	const float aoa = landing_aoa - (landing_cl - cruise_cl) / by_degree;
	return aoa > 0 ? std::min({aoa, AOA_MAX, landing_aoa / 2}) : 0; // 0 for NaN too
}

// "ClZero,CdZero is fixed by Cruising condition" and "ClSlope,CdConst is fixed by Landing condition" say the files.
// At both, lift is the weight and drag is the thrust. Values that no wing can have for that are ignored.
// shortcut: a full tank, and swept wings at cruise, and wings, flaps and gear out at landing, change when compared to YSFLIGHT
static void _aircraft_fit_coeffs(Aircraft& self, float mass) {
	auto& cl = self.cl_consts;
	auto& cd = self.cd_consts;
	const float weight = mass * GRAVITY;

	// helicopters have about 50, because their WINGAREA is 1 m^2, and floats overflow with much more than this
	constexpr float CL_MAX = 1000;
	const auto can_carry = [&](float dynamic_force) {
		if (weight / dynamic_force < CL_MAX) { // false for NaN too
			return true;
		}
		mu::log_warning("'{}' can't fly at its reference speeds and altitudes, ignore them", self.aircraft_template.dat);
		return false;
	};

	// REFVCRUS 470km/h              #CRUISING SPEED
	// REFACRUS 18000ft              #CRUISING ALTITUDE
	// REFTCRUS 0.85                 #CRUISING THROTTLE SETTING
	float cruise_speed = 0, cruise_altitude = 0, cruise_throttle = 0;
	cl.zero = 0.2f;
	cd.zero = 0.03f;
	bool has_cruise = datmap_get_floats(self.dat, "REFVCRUS", {&cruise_speed}) && cruise_speed > 0
		&& datmap_get_floats(self.dat, "REFACRUS", {&cruise_altitude})
		&& datmap_get_floats(self.dat, "REFTCRUS", {&cruise_throttle}) && cruise_throttle > 0;
	const float air_density = air_density_at(cruise_altitude);
	const float dynamic_force = 0.5f * air_density * cruise_speed * cruise_speed * self.wing_area;
	has_cruise = has_cruise && can_carry(dynamic_force);
	self.engine.throttle_ratio = 0;
	if (has_cruise) {
		// The engine is made for that cruise. It begins to lose thrust a bit below it, because in front of a fast inlet the air gets denser quicker
		// than the drag grows: until there who is too slow for CONCORDE's cruise gets even slower.
		const float mach = 0.9f * cruise_speed / speed_of_sound_in(air_density);
		self.engine.throttle_ratio = air_temperature_ratio(air_density) * (1 + 0.2f * mach * mach);
		cl.zero = weight / dynamic_force;
		cd.zero = aircraft_calc_thrust(self, cruise_throttle, false, cruise_speed, air_density) / dynamic_force;
	}

	// REFVLAND 100kt                #LANDING SPEED
	// REFAOALD 5deg                 #LANDING AOA
	// REFTHRLD 0.8                  #LANDING THROTTLE SETTING
	float landing_speed = 0, landing_aoa = 0, landing_throttle = 0;
	float cruise_aoa = 0;
	cl.slope = 0.08f;
	cd.induced = 0.0004f;
	if (datmap_get_floats(self.dat, "REFVLAND", {&landing_speed})
		&& datmap_get_floats(self.dat, "REFAOALD", {&landing_aoa})
		&& datmap_get_floats(self.dat, "REFTHRLD", {&landing_throttle})) {
		if (landing_speed <= 0 || landing_aoa <= 0) {
			// a helicopter, its thrust carries it. If it's one by AIRCLASS too it has a rotor, see helicopter_load().
			// shortcut: PROPELLR at PROPVMIN is often too weak for the others, so take what carries them at cruise throttle
			cl.zero = cl.slope = cd.induced = 0;
			if (has_cruise) {
				self.engine.propellers.clear();
				self.engine.propeller_power = 0;
				self.engine.thrust_mili = weight / cruise_throttle;
			}
			return;
		}
		const float air_density = air_density_at(0);
		const float dynamic_force = 0.5f * air_density * landing_speed * landing_speed * self.wing_area;
		if (!can_carry(dynamic_force)) {
			return;
		}
		const float landing_cl = weight / dynamic_force / (1 + cl.by_flap + cl.by_variable_wing);
		const float landing_cd = aircraft_calc_thrust(self, landing_throttle, false, landing_speed, air_density)
			/ dynamic_force / (1 + cd.by_flap + cd.by_gear + cd.by_variable_wing);
		if (self.is_realistic) {
			landing_aoa = std::min(landing_aoa, 90.0f); // or the squares below overflow
			cruise_aoa = _cruise_aoa(self, cl.zero, landing_cl, landing_aoa);
			// the engine pulls where the nose points to, a bit up. Without that who is as fast as in the cruise gets slowly faster.
			cl.zero -= cd.zero * std::sin(glm::radians(cruise_aoa));
			cd.zero *= std::cos(glm::radians(cruise_aoa));
		}
		cl.slope = std::max((landing_cl - cl.zero) / (landing_aoa - cruise_aoa), 0.0f);
		float drag_from = 0;
		if (self.is_realistic) {
			cl.zero -= cl.slope * cruise_aoa;
			drag_from = aircraft_no_lift_aoa(self);
		}
		// (aoa - drag_from)^2, less the same in the cruise
		cd.induced = std::max((landing_cd - cd.zero) / ((landing_aoa - cruise_aoa) * (landing_aoa + cruise_aoa - 2 * drag_from)), 0.0f);
	}
	if (self.is_realistic && aircraft_no_lift_aoa(self) < cruise_aoa) {
		// The same drag in the cruise, but a part of it comes from lift. With half of it that is the speed of the best glide, and nobody
		// cruises slower than that.
		constexpr float PART_MAX = 0.5f;
		const float squared = std::pow(cruise_aoa - aircraft_no_lift_aoa(self), 2.0f);
		cd.induced = std::min(cd.induced, PART_MAX * std::max(cd.zero, 0.0f) / squared);
		cd.zero -= cd.induced * squared;
	}

	// CRITSPED 400km/h              #CRITICAL SPEED
	// MAXSPEED 480km/h              #MAXIMUM SPEED
	// Where the engine at full power would be able to go faster than MAXSPEED, or not reach it, waves of shocked air
	// make the difference. They start at CRITSPED, or after the cruise if the engine is too weak to get there.
	cd.wave_speed_from = cd.wave_speed_to = 0;
	cd.barrier_speed_from = cd.barrier_speed_to = cd.barrier_speed_end = cd.barrier_max = 0;
	float speed_crit = 0, speed_max = 0;
	datmap_get_floats(self.dat, "CRITSPED", {&speed_crit});
	if (has_cruise && datmap_get_floats(self.dat, "MAXSPEED", {&speed_max}) && speed_max > 0) {
		if (self.is_realistic) {
			_aircraft_fit_waves(self, weight, cruise_speed, cruise_altitude, speed_crit, speed_max);
			return;
		}
		const float to = std::max(speed_max, cruise_speed * 1.02f); // F-117A cruises at its maximum, but not at full power
		const float dynamic_force = 0.5f * air_density_at(cruise_altitude) * to * to * self.wing_area;
		const float max_cd = aircraft_calc_thrust(self, 1, self.engine.thrust_abrn > 0, to, air_density_at(cruise_altitude))
			/ dynamic_force;
		const auto reaches = [&](float speed) { return speed < to && cd.zero * speed * speed < max_cd * to * to; };
		const float from = speed_crit > cruise_speed && reaches(speed_crit) ? speed_crit : cruise_speed;
		// shortcut: the engines of B-29, G4M, CESSNA172R, ECLIPSE and ARCHER are too weak for their MAXSPEED, so they
		// never get there
		if (reaches(from)) {
			cd.wave_speed_from = from;
			cd.wave_speed_to = to;
			cd.wave_max = max_cd;
		}
	}
}

// Where the wheels are, and how an aircraft stands on them.
static void _aircraft_load_gear(Aircraft& self) {
	auto& gear = self.landing_gear;

	// LEFTGEAR -4.5m -1.90m -0.82m  #LEFT LANDING GEAR POSITION
	// RIGHGEAR  4.5m -1.90m -0.82m  #RIGHT LANDING GEAR POSITION
	// WHELGEAR  0.0m -1.87m  8.67m  #WHEEL POSITION
	auto& [left, right, third, end, middle] = gear.wheels;
	bool ok = true;
	for (const auto& [key, wheel] : {std::pair{"LEFTGEAR", &left}, {"RIGHGEAR", &right}, {"WHELGEAR", &third}}) {
		ok = datmap_get_floats(self.dat, key, {&wheel->x, &wheel->y, &wheel->z}) && ok;
		wheel->y = -wheel->y; // files have +y up
	}
	const float wheels_distance = std::abs(third.z - (left.z + right.z) / 2);
	const float size = std::max({glm::length(left), glm::length(right), glm::length(third)});
	if (!ok || right.x - left.x < 0.2f || wheels_distance < 0.2f || size > 100
		|| std::abs(third.y - (left.y + right.y) / 2) > wheels_distance) {
		mu::log_warning("'{}' has no wheels that it could stand on, use others", self.aircraft_template.dat);
		left  = {-2, 1, -1};
		right = { 2, 1, -1};
		third = { 0, 1,  4};
	}
	const auto main = (left + right) / 2.0f;
	gear.wheelbase = std::abs(third.z - main.z);

	// All wheels touch the ground. A long nose wheel or a short tail wheel lifts the nose.
	gear.rest_pitch = std::atan((third.y - main.y) / (third.z - main.z));
	const float sin = std::sin(gear.rest_pitch), cos = std::cos(gear.rest_pitch);
	gear.rest_height = main.y * cos - main.z * sin;
	const auto ahead = [&](const glm::vec3& pos) { return pos.z * cos + pos.y * sin; }; // along the ground

	// shortcut: the end without a wheel touches the ground by a guessed angle, use the collision model when it matters.
	// An aircraft with a nose wheel has to be able to land by REFAOALD, one with a tail wheel rolls level.
	float landing_aoa = 0;
	datmap_get_floats(self.dat, "REFAOALD", {&landing_aoa});
	const bool has_nose_wheel = third.z > main.z;
	const float end_angle = has_nose_wheel ? glm::radians(clamp(landing_aoa, 10.0f, 20.0f) + 3)
		: gear.rest_pitch + glm::radians(10.0f);
	const float to_end = has_nose_wheel ? -gear.wheelbase : gear.wheelbase;
	end = main + glm::vec3{0, to_end * std::tan(gear.rest_pitch + (has_nose_wheel ? end_angle : -end_angle)), to_end};

	// If the mass center was in {0,0,0} A300 would fall on its tail, and F-16 would be too heavy on its nose to take off.
	// The third wheel usually carries 8% to 15% (Raymer, Aircraft Design), so move the mass center to where it does, and
	// so far to the front that the aircraft doesn't fall on its tail when it lands.
	float third_load = clamp((0 - ahead(main)) / (ahead(third) - ahead(main)), 0.08f, 0.15f);
	if (has_nose_wheel) {
		third_load = std::max(third_load, std::min(gear.rest_height * std::tan(end_angle) / gear.wheelbase, 0.3f));
	}
	gear.mass_center = {0, 0, glm::mix(ahead(main), ahead(third), third_load) / cos};
	const float right_load = (-third_load * third.x - (1 - third_load) * left.x) / (right.x - left.x);
	gear.loads[0] = clamp(1 - third_load - right_load, 0.0f, 1.0f);
	gear.loads[1] = clamp(right_load, 0.0f, 1.0f);
	gear.loads[2] = gear.loads[3] = third_load;
	middle = gear.mass_center;
	gear.loads[4] = 1;

	// Usual radii of gyration are 0.38 of half of the length, and 0.25 of half of the span (Raymer, Aircraft Design).
	// Not less than what lets the suspension swing at the same speed in all directions, that is stable by SIM_DT.
	// HTRADIUS 16.0m                #OUTSIDE SPHERE RADIUS
	float radius = 2 * gear.wheelbase; // about what the files have
	datmap_get_floats(self.dat, "HTRADIUS", {&radius});
	gear.pitch_inertia = std::pow(0.38f * radius, 2.0f);
	gear.roll_inertia = std::pow(0.25f * radius, 2.0f);
	float pitch_min = 0, roll_min = 0;
	for (int i = 0; i < 4; i++) {
		pitch_min += gear.loads[i] * std::pow(gear.wheels[i].z - gear.mass_center.z, 2.0f);
		roll_min += gear.loads[i] * std::pow(gear.wheels[i].x, 2.0f);
	}
	gear.pitch_inertia = std::max(gear.pitch_inertia, pitch_min);
	gear.roll_inertia = std::max(gear.roll_inertia, roll_min);

	// TIREFRIC 0.09                 #TIRE FRICTION COEFFICIENT
	self.friction_coeff = 0.032f;
	datmap_get_floats(self.dat, "TIREFRIC", {&self.friction_coeff});

	// REFLNRWY 1500m                #RUNWAY REQUIRED TO STOP
	// Brakes that stop from the landing speed in that distance, without the help of anything else: v^2 = 2*a*s
	float runway = 0, landing_speed = 0;
	self.brake_coeff = 0;
	if (datmap_get_floats(self.dat, "REFLNRWY", {&runway}) && datmap_get_floats(self.dat, "REFVLAND", {&landing_speed})
		&& runway > 1 && landing_speed > 0) {
		self.brake_coeff = landing_speed * landing_speed / (2 * runway * GRAVITY);
	}
}

// NMTURRET 1                    #NUMBER OF TURRETS
// TURRETPO 0 0m -0.7m 2.8m 0deg 0deg 0deg  #TURRET POSITION, same as POS of its mesh
// TURRETPT 0 -40deg 0deg 0deg   #TURRET PITCH MIN MAX NEUTRAL
// TURRETHD 0 -80deg 80deg 0deg  #TURRET HEADING MIN MAX NEUTRAL
// TURRETNM 0 GUN                #MESH THAT TURNS, or two of them: TURRETNH for heading and TURRETNP for pitch
// TURRETCT 0 PILOT              #WHO CONTROLS IT, PILOT or GUNNER
// TURRETAM 0 3000               #AMMO
// TURRETIV 0 0.05sec            #SHOOTING INTERVAL
// TURRETPW 0 2                  #POWER OF EACH ROUND
// TURRETRG 0 1500m              #RANGE
// TURRETWP 0 AIM120             #WHAT IT FIRES, a gun without it
// TURRETAR 0                    #ANTI AIR CAPABLE
// TURRETGD 0                    #ANTI GROUND CAPABLE
mu::Vec<Turret> turrets_from_dat(const DATMap& dat) {
	mu::Vec<Turret> self;

	float count = 0;
	datmap_get_floats(dat, "NMTURRET", {&count});
	constexpr int MAX = 64;
	if (count >= 0 && count <= MAX) {
		self.resize((size_t) count);
	} else {
		mu::log_warning("ignore {} turrets", count);
	}

	for (const auto& line : dat.lines) {
		if (!line.key.starts_with("TURRET")) {
			continue;
		}
		char* rest;
		const long index = strtol(line.value.c_str(), &rest, 10);
		while (*rest == ' ') {
			rest++;
		}
		if (rest == line.value.c_str() || index < 0 || index >= (long) self.size()) {
			mu::log_warning("no turret for '{} {}', ignore it", line.key, line.value);
			continue;
		}

		auto& turret = self[index];
		if (line.key == "TURRETHD" || line.key == "TURRETPT") {
			const int axis = line.key == "TURRETHD" ? 0 : 1;
			glm::vec3 degrees {};
			if (dat_parse_floats(rest, line.key, {&degrees[0], &degrees[1], &degrees[2]}) && degrees[0] <= degrees[1]) {
				turret.min[axis] = glm::radians(degrees[0]);
				turret.max[axis] = glm::radians(degrees[1]);
				turret.neutral[axis] = turret.command[axis] = turret.actual[axis] = glm::radians(clamp(degrees[2], degrees[0], degrees[1]));
			} else {
				mu::log_warning("ignore '{} {}'", line.key, line.value);
			}
		} else if (line.key == "TURRETNM") {
			turret.heading_mesh = turret.pitch_mesh = rest;
		} else if (line.key == "TURRETNH") {
			turret.heading_mesh = rest;
		} else if (line.key == "TURRETNP") {
			turret.pitch_mesh = rest;
		} else if (line.key == "TURRETCT") {
			turret.by_pilot = mu::StrView(rest) == "PILOT";
		} else {
			turret_weapon_parse(turret.weapon, line.key, rest);
		}
	}
	return self;
}

// what the aircraft has, and how its controls are before the pilot touches them
static void _aircraft_load_controls(Aircraft& self) {
	const auto& dat = self.dat;
	auto& controls = self.controls;
	const auto get = [&dat](const char* key, float fallback) {
		datmap_get_floats(dat, key, {&fallback});
		return clamp(fallback, 0.0f, 1.0f);
	};
	const auto set_device = [](ControlDevice& device, float value) { device = {value, value}; };

	// RETRGEAR TRUE                 #RETRACTABLE GEAR
	self.has.retractable_gear = datmap_get_bool(dat, "RETRGEAR", true);
	// HASSPOIL TRUE                 #HAS SPOILER
	self.has.spoiler = datmap_get_bool(dat, "HASSPOIL", true);
	// VARGEOMW FALSE                #HAS VARIABLE GEOMETRY WING, few files without it move wings by CTLATVGW
	self.has.variable_wing = datmap_get_bool(dat, "VARGEOMW", false);
	// TRSTVCTR TRUE                 #THRUST VECTORING
	// VRGMNOSE TRUE                 #VARIABLE GEOMETRY NOSE, the same keys move it
	self.has.nozzle = datmap_get_bool(dat, "TRSTVCTR", false) || datmap_get_bool(dat, "VRGMNOSE", false);
	// THRSTREV 0.2                  #EFFICIENCY OF THRUST REVERSER
	self.has.reverser = dat.map.contains("THRSTREV");
	// BOMINBAY TRUE                 #BOMBS ARE IN A BAY
	self.has.bomb_bay = datmap_get_bool(dat, "BOMINBAY", false);

	// CTLLDGEA TRUE                 #LANDING GEAR IS OUT
	// CTLTHROT 0.0                  #THROTTLE
	if (!self.has_start) {
		if (dat.map.contains("CTLLDGEA")) {
			set_device(controls.gear, datmap_get_bool(dat, "CTLLDGEA", true));
		}
		if (dat.map.contains("CTLTHROT")) {
			controls.throttle = self.engine.speed_percent = get("CTLTHROT", 0);
		}
	}
	if (!self.has.retractable_gear) {
		set_device(controls.gear, 1);
	}
	// CTLABRNR FALSE                #AFTERBURNER
	controls.afterburner = datmap_get_bool(dat, "CTLABRNR", controls.afterburner);
	// CTLBRAKE FALSE                #BRAKE
	controls.wheel_brake = datmap_get_bool(dat, "CTLBRAKE", controls.wheel_brake);
	// CTLSPOIL 0.0                  #SPOILER
	set_device(controls.spoiler, get("CTLSPOIL", controls.spoiler.command));
	// CTLIFLAP 0.0                  #FLAPS
	set_device(controls.flap, get("CTLIFLAP", controls.flap.command));
	// CTLINVGW 1.0                  #VARIABLE GEOMETRY WING
	set_device(controls.variable_wing, get("CTLINVGW", 0));
	// CTLATVGW TRUE                 #AUTO VARIABLE GEOMETRY WING
	self.auto_variable_wing = datmap_get_bool(dat, "CTLATVGW", false);

	// FLAPPOSI 0.4                  #FLAP POSITION 2
	// shortcut: guessed steps for the files without it, all but one, change when compared to YSFLIGHT
	self.flap_positions.clear();
	for (const auto& value : datmap_get_all(dat, "FLAPPOSI")) {
		float position;
		if (dat_parse_floats(value, "FLAPPOSI", {&position})) {
			self.flap_positions.push_back(clamp(position, 0.0f, 1.0f));
		}
	}
	if (self.flap_positions.empty()) {
		self.flap_positions = {0, 0.25f, 0.5f, 0.75f, 1};
	}
	std::sort(self.flap_positions.begin(), self.flap_positions.end());

	self.turrets = turrets_from_dat(dat);
}

void aircraft_load(Aircraft& self, bool is_realistic) {
	self.is_realistic = is_realistic;
	self.model = model_from_dnm_file(self.aircraft_template.dnm);
	meshes_correct_glass(self.model.meshes, self.aircraft_template.short_name);

	for (auto& mesh : self.model.meshes) {
		mesh_load_to_gpu(mesh);
	}

	const auto& cockpit = self.aircraft_template.cockpit;
	self.cockpit_model = cockpit.empty() ? Model {} : model_from_srf_file(cockpit);
	for (auto& mesh : self.cockpit_model.meshes) {
		mesh_load_to_gpu(mesh);
	}

	self.coarse_model = {}; // the aircraft may have been another one with it
	if (!self.aircraft_template.coarse.empty()) {
		const auto& coarse = self.aircraft_template.coarse;
		self.coarse_model = coarse.ends_with(".srf") ? model_from_srf_file(coarse) : model_from_dnm_file(coarse);
		meshes_correct_glass(self.coarse_model.meshes, self.aircraft_template.short_name);
		for (auto& mesh : self.coarse_model.meshes) {
			mesh_load_to_gpu(mesh);
		}
	}

	self.has_propellers = self.has_afterburner = self.has_low_throttle_mesh = self.has_high_throttle_mesh = false;
	meshes_foreach(self.model.meshes, [&self](Mesh& mesh) {
		switch (mesh.animation_type) {
		case AnimationClass::AIRCRAFT_SPINNER_PROPELLER:
		case AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z:
			self.has_propellers = true;
			break;
		case AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT:
			self.has_afterburner = true;
			break;
		case AnimationClass::AIRCRAFT_HIGH_THROTTLE:
			self.has_high_throttle_mesh = true;
			break;
		case AnimationClass::AIRCRAFT_LOW_THROTTLE:
			self.has_low_throttle_mesh = true;
			break;
		default:
			break;
		}

		return true;
	});

	self.initial_aabb = aabb_from_meshes(self.model.meshes);
	if (self.initial_aabb.min.x > self.initial_aabb.max.x) { // no model, but there is something that cameras look at and rounds hit
		self.initial_aabb = AABB { .min = {-1, -1, -1}, .max = {1, 1, 1} };
	}
	self.current_aabb = self.initial_aabb;

	self.dat = aircraft_dat(self.aircraft_template, is_realistic);

	const auto get = [&self](const char* key, float fallback) {
		datmap_get_floats(self.dat, key, {&fallback});
		return fallback;
	};

	// mass
	// WEIGHCLN 19.0t                #WEIGHT CLEAN
	self.mass.clean = std::max(get("WEIGHCLN", 15000), 1.0f);
	// WEIGFUEL  5.0t                #WEIGHT OF FUEL
	// INITFUEL 75%                  #INITIAL FUEL
	const float fuel_max = get("WEIGFUEL", 5000);
	self.mass.fuel = fuel_max * get("INITFUEL", 1);
	// see aircraft_load_weapons() for the load

	// engine
	// THRMILIT  7.4t                #THRUST AT MILITARY POWER
	self.engine.thrust_mili = get("THRMILIT", 5000) * GRAVITY;
	// AFTBURNR TRUE                 #HAVE AFTERBURNER?
	// THRAFTBN  12.0t               #THRUST WITH AFTERBURNER
	self.engine.thrust_abrn = datmap_get_bool(self.dat, "AFTBURNR", false) ? get("THRAFTBN", 0) * GRAVITY : 0;
	// PROPELLR 6120HP               #PROPELLER ENGINE
	// PROPEFCY 0.65
	self.engine.propeller_power = get("PROPELLR", 0) * get("PROPEFCY", 1);
	// PROPVMIN 20m/s                #Minimum speed that T=P/V becomes valid
	self.engine.propeller_min_speed = std::max(get("PROPVMIN", 60), 1.0f);
	self.engine.propeller_landing_speed = get("REFVLAND", 0);
	self.engine.propellers = propellers_from_dat(self.dat);
	self.engine.kind = _engine_kind(self);
	self.engine.full_power_altitude = is_realistic ? _full_power_altitude(self) : 0;
	// THRSTREV 0.2                  #EFFICIENCY OF THRUST REVERSER
	self.engine.reverser_efficiency = get("THRSTREV", 0);
	// TRSTDIR0 0.0m 0.0m 1.0m       #Thrust vector 0
	// TRSTDIR1 0.0m 1.0m 0.0m       #Thrust vector 1
	for (int i = 0; i < 2; i++) {
		auto& dir = self.engine.nozzle_dirs[i] = {0, 0, 1};
		datmap_get_floats(self.dat, i == 0 ? "TRSTDIR0" : "TRSTDIR1", {&dir.x, &dir.y, &dir.z});
		dir.y = -dir.y; // files have +y up
	}

	// FUELMILI  0.45kg               # FUEL CONSUMPTION at military power
	self.engine.fuel_mili = get("FUELMILI", 0.45f);
	// FUELABRN  6.5kg                # FUEL CONSUMPTION additional with afterburner
	self.engine.fuel_abrn = get("FUELABRN", 0);

	// WINGAREA 91m^2                #WING AREA
	self.wing_area = std::max(get("WINGAREA", 91), 0.1f);
	// VAPORPO1 15.9m  0.43m -1.72m  #VAPOR POSITION (Wings Spread)
	// It comes from the tips of the wings, except in CESSNA172R.
	glm::vec3 vapor {};
	datmap_get_floats(self.dat, "VAPORPO1", {&vapor.x, &vapor.y, &vapor.z});
	self.half_span = std::abs(vapor.x) > 0.5f * std::sqrt(self.wing_area) ? std::abs(vapor.x) : get("HTRADIUS", 0);

	// CRITAOAP  20deg               #CRITICAL AOA POSITIVE
	self.cl_consts.aoa_crit_pos = get("CRITAOAP", 20);
	// CRITAOAM -15deg               #CRITICAL AOA NEGATIVE
	self.cl_consts.aoa_crit_neg = get("CRITAOAM", -15);
	// MAXCDAOA 40deg                #AOA at which Cd becomes the largest
	// FLATCLR1 3deg                 #Cl stays the same this angle beyond critical AOA (plus side)
	// FLATCLR2 3deg                 #Cl stays the same this angle beyond critical AOA (minus side)
	// CLDECAY1 15deg                #After flat Cl range, Cl decays to zero in this range of angle (plus side)
	// CLDECAY2 10deg                #After flat Cl range, Cl decays to zero in this range of angle (minus side)
	// Only F-22A has them, the others get the same.
	self.cd_consts.aoa_max = get("MAXCDAOA", 40);
	self.cl_consts.flat_pos = get("FLATCLR1", 3);
	self.cl_consts.flat_neg = get("FLATCLR2", 3);
	self.cl_consts.decay_pos = get("CLDECAY1", 15);
	self.cl_consts.decay_neg = get("CLDECAY2", 10);
	// CLVARGEO 0.0                  #EFFECT OF VARIABLE GEOMETRY WING FOR Cl
	self.cl_consts.by_variable_wing = get("CLVARGEO", 0);
	// CDVARGEO 0.0                  #EFFECT OF VARIABLE GEOMETRY WING FOR Cd
	self.cd_consts.by_variable_wing = get("CDVARGEO", 0);
	// CLBYFLAP 0.1                  #EFFECT OF FLAP FOR Cl
	self.cl_consts.by_flap = get("CLBYFLAP", 0);
	// CDBYFLAP 0.2                  #EFFECT OF FLAP FOR Cd
	self.cd_consts.by_flap = get("CDBYFLAP", 0);
	// CDBYGEAR 0.5                  #EFFECT OF GEAR FOR Cd
	self.cd_consts.by_gear = get("CDBYGEAR", 0);
	// CDSPOILR 2.0                  #EFFECT OF SPOILER FOR Cd
	self.cd_consts.by_spoiler = get("CDSPOILR", 0);
	_aircraft_fit_coeffs(self, self.mass.clean + fuel_max);

	_aircraft_load_controls(self);
	// VGWSPED1 40kt
	// VGWSPED2 150kt
	// shortcut: guessed speeds, only 4 files have them, change when compared to YSFLIGHT
	self.variable_wing_speeds = {get("VGWSPED1", 150), get("VGWSPED2", 250)};

	// MXIPTAOA 20.0deg              #MAX INPUT AOA
	self.maneuver.pitch_input_max = get("MXIPTAOA", 20);
	// MXIPTSSA 5.0deg               #MAX INPUT SSA
	self.maneuver.yaw_input_max = get("MXIPTSSA", 5);
	// MXIPTROL 60.0deg              #MAX INPUT ROLL
	self.maneuver.roll_input_max = get("MXIPTROL", 60);
	// MANESPD1 40kt                 #MINIMUM MANEUVABLE SPEED
	self.maneuver.speed_min = get("MANESPD1", 30);
	// MANESPD2 80kt                 #FULLY MANEUVABLE SPEED
	self.maneuver.speed_full = get("MANESPD2", 40);
	// CPITMANE 4.0                  #PITCH MANEUVERBILITY CONSTANT
	self.maneuver.pitch_spring = std::max(get("CPITMANE", 5), 0.0f);
	// CPITSTAB 12.0                 #PITCH STABILITY CONSTANT
	self.maneuver.pitch_damper = get("CPITSTAB", 3);
	// CYAWMANE 5.0                  #YAW MANEUVABILITY CONSTANT
	self.maneuver.yaw_spring = std::max(get("CYAWMANE", 5), 0.0f);
	// CYAWSTAB 3.0                  #YAW STABILITY CONSTANT
	self.maneuver.yaw_damper = get("CYAWSTAB", 3);
	// CROLLMAN 1.5                  #ROLL MANEUVABILITY CONSTANT
	self.maneuver.roll_damper = get("CROLLMAN", 3);
	// PSTMPTCH 40deg                #Post-Stall Maneuver VPitch
	// PSTMYAW_ 30deg                #Post-Stall Maneuver VYaw
	// PSTMROLL 80deg                #Post-Stall Maneuver VRoll
	self.maneuver.hover_omega = glm::radians(glm::vec3{get("PSTMPTCH", 0), get("PSTMYAW_", 0), get("PSTMROLL", 0)});

	// PSTMSPD1 100kt                #MAXIMUM SPEED POST-STALL ATTITUDE CONTROL IS FULLY EFFECTIVE
	// PSTMSPD2 180kt                #SPEED AT WHICH POST-STALL ATTITUDE CONTROL IS INEFFECTIVE
	self.maneuver.hover_speeds = {get("PSTMSPD1", 0), get("PSTMSPD2", 0)};
	// PSTMPWR1 0.2                  #MINIMUM REQUIRED POWER SETTING FOR DIRECT ATTITUDE CONTROL
	// PSTMPWR2 0.8                  #POWER SETTING AT WHICH DIRECT ATTITUDE CONTROL IS FULLY EFFECTIVE
	self.maneuver.hover_powers = {get("PSTMPWR1", 0), get("PSTMPWR2", 0)};

	helicopter_load(self);

	// ARRESTER 0.0m -1.88m -8.71m   #ARRESTER POSITION
	self.hook = {};
	datmap_get_floats(self.dat, "ARRESTER", {&self.hook.x, &self.hook.y, &self.hook.z});
	self.hook.y = -self.hook.y; // files have +y up

	_aircraft_load_gear(self);

	// COCKPITP  0.0m  1.15m  3.80m  #COCKPIT POSITION
	self.cockpit_pos = {0, 1, 1};
	datmap_get_floats(self.dat, "COCKPITP", {&self.cockpit_pos.x, &self.cockpit_pos.y, &self.cockpit_pos.z});
	self.cockpit_pos.y = -self.cockpit_pos.y; // files have +y up

	// COCKPITA 0deg -3deg 0deg    #COCKPIT NEUTRAL VIEW DIRECTION
	self.cockpit_angles = {0, 0, 0};
	datmap_get_floats(self.dat, "COCKPITA", {&self.cockpit_angles.x, &self.cockpit_angles.y, &self.cockpit_angles.z});
	self.cockpit_angles = glm::radians(self.cockpit_angles);

	// SCRNCNTR 0.0 0.3, only aircraft with much to see below the horizon have it
	self.screen_center = {0, 0};
	datmap_get_floats(self.dat, "SCRNCNTR", {&self.screen_center.x, &self.screen_center.y});
	self.screen_center = glm::clamp(self.screen_center, -1.0f, 1.0f);

	// INITZOOM 1.7, only cessna172r.dat has it
	self.initial_zoom = 1;
	datmap_get_floats(self.dat, "INITZOOM", {&self.initial_zoom});
	self.initial_zoom = glm::clamp(self.initial_zoom, 0.1f, 10.0f);

	self.excameras = datmap_get_excameras(self.dat);
	self.panel = instrument_panel_from_dat(self.dat);
	instrument_panel_board_load(self.panel, self.cockpit_model);

	// STALHORN TRUE                 #STALL WARNING HORN
	self.horns.stall = datmap_get_bool(self.dat, "STALHORN", true);
	// GEARHORN FALSE                #NO LANDING-GEAR WARNING HORN (for low-altitude aerobatics)
	self.horns.gear = datmap_get_bool(self.dat, "GEARHORN", true);
	self.horns.landing_speed = get("REFVLAND", 0);

	aircraft_load_weapons(self);

	aircraft_load_crash(self);
	aircraft_load_effects(self);
	aircraft_load_paint(self);

	self.should_be_loaded = false;
}

LocalEulerAngles aircraft_angles(const Aircraft& self) {
	return local_euler_angles_from_quat(self.orientation);
}

glm::mat4 aircraft_transformation(const Aircraft& self) {
	return local_euler_angles_matrix(aircraft_angles(self), self.translation);
}

void aircraft_unload(Aircraft& self) {
	for (auto& mesh : self.model.meshes) {
		mesh_unload_from_gpu(mesh);
	}
	for (auto& mesh : self.cockpit_model.meshes) {
		mesh_unload_from_gpu(mesh);
	}
	for (auto& mesh : self.coarse_model.meshes) {
		mesh_unload_from_gpu(mesh);
	}
	mesh_unload_from_gpu(self.panel.board);
	cockpit_free(self.cockpit);
}

void aircraft_set_start(Aircraft& self, const StartInfo& start_info) {
	if (self.has_start && self.start.iff != -1 && self.start.iff == self.iff) {
		self.iff = self.own_iff; // it was only the team of the last start
	}
	if (start_info.iff != -1) {
		self.own_iff = self.iff;
		self.iff = start_info.iff;
	}
	self.start = start_info;
	pilot_restart(self.pilot);
	self.deck = -1;
	self.deck_velocity = {};
	self.carrier_pull = {};
	self.has_start = true;
	self.damage = {.strength = self.damage.strength};
	self.crash.wreck = Wreck::FLIES;

	self.translation = start_info.position;
	self.orientation = glm::quat_cast(transformation_matrix({}, start_info.attitude));
	const bool gear_is_out = start_info.landing_gear_is_out || !self.has.retractable_gear;
	self.controls.gear.command = self.controls.gear.actual = gear_is_out ? 1.0f : 0.0f;
	self.controls.throttle = start_info.throttle;
	self.engine.speed_percent = start_info.throttle;
	self.engine.burner = 0;
	self.rotor.speed = 1;
	self.rotor.ring = 0;
	self.velocity = aircraft_angles(self).front * start_info.speed;
	self.step_start = {self.translation, self.velocity, self.orientation}; // nobody sees it on the way there
	self.angular_velocity = {};
	self.forces.ground = 0;
	self.heard = {};
	self.should_be_parked = start_info.landing_gear_is_out && start_info.speed == 0;
	self.should_be_trimmed = !self.should_be_parked;
	self.controls.trim = 0;
	self.trims_itself = true;
}

void aircraft_park(Aircraft& self, const GroundSurface& ground) {
	const auto front = aircraft_angles(self).front;
	const auto level_front = normalize_or_zero(front - ground.normal * glm::dot(front, ground.normal));
	if (level_front == glm::vec3{0, 0, 0}) {
		return; // stands on its nose
	}
	const auto level = local_euler_angles_matrix(LocalEulerAngles { .up = ground.normal, .front = level_front }, {});
	self.orientation = glm::normalize(glm::quat_cast(level) * glm::angleAxis(self.landing_gear.rest_pitch, glm::vec3{1, 0, 0}));
	self.translation.y = ground.y + self.landing_gear.rest_height / ground.normal.y; // normal.y is negative
	self.velocity = self.angular_velocity = {};
	self.forces.ground = aircraft_mass_total(self) * GRAVITY;
}

Aircraft& aircraft_add(World& world, const AircraftTemplate& aircraft_template) {
	const int tracked_index = player_index(world);
	world.aircrafts.push_back(aircraft_new(aircraft_template)); // may move all of them
	if (tracked_index != -1) {
		world.camera.aircraft = &world.aircrafts[tracked_index];
	}
	return world.aircrafts.back();
}

int player_index(const World& world) {
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		if (world.camera.aircraft == &world.aircrafts[i]) {
			return i;
		}
	}
	return -1;
}

namespace sys {

	void _aircrafts_reload(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			auto& self = world.aircrafts[i];
			const bool is_of_other_flight = self.is_realistic != world.is_realistic && !self.should_be_removed;
			if (self.should_be_loaded || is_of_other_flight) {
				const bool goes_on = !self.should_be_loaded; // it only gets other numbers
				const auto damage = self.damage;
				const auto wreck = self.crash.wreck;
				aircraft_unload(self);
				aircraft_load(self, world.is_realistic);
				if (goes_on) {
					self.damage.taken = damage.taken;
					self.damage.destroyed = damage.destroyed;
					self.damage.broken = self.is_realistic ? damage.broken : 0;
					self.damage.cause = damage.cause;
					self.crash.wreck = wreck;
					self.pilot.fuel_capacity = 0; // he reads the numbers again
				}
				mu::log_debug("loaded '{}'", self.aircraft_template.short_name);
			}
		}
	}

	void _aircrafts_remove(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			if (world.aircrafts[i].should_be_removed) {
				const int tracked_model_index = player_index(world);
				camera_aircraft_removed(world, i);

				aircraft_unload(world.aircrafts[i]);
				world.aircrafts.erase(world.aircrafts.begin()+i);

				if (tracked_model_index > 0 && tracked_model_index >= i) {
					world.camera.aircraft = &world.aircrafts[tracked_model_index-1];
				} else if (tracked_model_index == 0 && i == 0) {
					world.camera.aircraft = world.aircrafts.empty()? nullptr : &world.aircrafts[0];
				}

				i--;
			}
		}
	}

	void aircrafts_init(World& world) {
		DEF_SYSTEM

		signal_listen(world.signals.scenery_loaded);

		world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));

		if (const auto* aircraft_template = templates_default(world.aircraft_templates, world.settings.default_aircraft)) {
			world.camera.aircraft = &aircraft_add(world, *aircraft_template);
		} else {
			mu::log_error("no aircraft in '{}'", assets_path("aircraft"));
		}
	}

	void aircrafts_free(World& world) {
		DEF_SYSTEM

		for (auto& aircraft : world.aircrafts) {
			aircraft_unload(aircraft);
		}
	}

	void aircrafts_load(World& world) {
		DEF_SYSTEM

		if (const int player = player_index(world); world.events.respawn && mission_may_respawn(world) && player != -1 && world.aircrafts[player].damage.destroyed) {
			world.events.respawn = false;
			world.events.radio_menu = false; // it has the same key
			aircraft_respawn(world, player);
		}

		if (signal_handle(world.signals.scenery_loaded)) {
			for (int i = 0; i < (int) world.aircrafts.size(); i++) {
				if (world.aircrafts[i].is_traffic) {
					continue; // airports_load() removes it
				}
				if (i < (int) world.scenery.start_infos.size()) {
					aircraft_set_start(world.aircrafts[i], world.scenery.start_infos[i]);
				} else {
					mu::log_warning("'{}' has no start position for aircraft {}, leave it where it is", world.scenery.scenery_template.name, i);
				}
			}
		}

		_aircrafts_reload(world);
		_aircrafts_remove(world);
	}

	// A start on a ship is where the ship is now.
	// P CARRIER "CARRIER_01" -4.22m 31.50m 15.71m -137.00deg 0.00deg 0.00deg
	// Its heading isn't what the aircraft is turned to on the ship: all files have the sum of both headings, of the ship as the
	// scenery places it and of the aircraft. C ATTITUDE and the places on the deck tell that.
	static void _go_to_carrier(const World& world, Aircraft& self) {
		if (!self.has_start || self.start.carrier.empty()) {
			return;
		}
		for (const auto& ground_obj : world.ground_objs) {
			if (ground_obj.spawn.tag == self.start.carrier) {
				const auto attitude = self.start.carrier_attitude + glm::vec3{2 * ground_obj.first_heading, 0, 0};
				const auto pose = local_euler_angles_matrix(ground_obj.angles, ground_obj.translation)
					* transformation_matrix(self.start.carrier_position, attitude);
				self.translation = glm::vec3(pose[3]);
				self.orientation = glm::quat_cast(glm::mat3(pose));
				return;
			}
		}
	}

	void aircrafts_park(World& world) {
		DEF_SYSTEM

		// files put starts somewhere near the ground, whatever the size of the aircraft
		constexpr float NEAR = 1;
		for (auto& aircraft : world.aircrafts) {
			if (aircraft.should_be_parked) {
				aircraft.should_be_parked = false;
				_go_to_carrier(world, aircraft);
				const auto ground = world_surface_at(world, aircraft.translation);
				if (aircraft_altitude(aircraft, ground.y) < aircraft.landing_gear.rest_height + NEAR) {
					aircraft_park(aircraft, ground);
					aircraft.rotor.speed = aircraft.controls.throttle > 0 ? 1 : 0; // helicopter_load() doesn't know where it is
					aircraft.deck = ground.deck;
					if (ground.deck != -1) {
						aircraft.controls.wheel_brake = true; // else the wind blows it off as soon as the ship is fast
						aircraft.velocity = aircraft.deck_velocity
							= ground_obj_velocity_at(world.ground_objs[ground.deck], aircraft.translation);
					} else if (ground.region == FieldID::NONE && !aircraft.is_remote) { // whoever flies that one does it
						// a mission has put it somewhere, and it takes off to the front, maybe into the woods
						constexpr float FAR = 1500;
						const auto pos = aircraft.translation, front = pos + glm::vec3(aircraft_transformation(aircraft)[2]) * FAR;
						nature_clear(world.scenery.nature, {pos.x, pos.z}, {front.x, front.z}, aircraft.collision_model.radius + 40);
					}
				} else {
					aircraft.should_be_trimmed = aircraft.has_start;
				}
			}
			if (aircraft.should_be_trimmed) {
				aircraft.should_be_trimmed = false;
				aircraft.wind = wind_steady_at(world, aircraft.translation); // without the gusts, they are over soon
				aircraft_begin_in_the_air(aircraft, air_density_at(world.scenery.root_fld.base_elevation - aircraft.translation.y));
			}
		}
	}

	void aircrafts_update(World& world) {
		DEF_SYSTEM

		_aircrafts_apply_user_controls(world);
		pilot_menu_update(world);
		pilots_update(world);
		gunners_update(world);
		_aircrafts_update_systems(world);
		_aircrafts_apply_physics(world);
		_aircrafts_animate(world);
	}

} // namespace sys
