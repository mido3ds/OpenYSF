#include "helicopter.h"

#include <float.h>

#include <algorithm>

#include "world.h"

// shortcut: guessed and the same for all, as a careful pilot flies. No .dat file has such numbers.
constexpr float LEAN_MAX  = 25 * RADIANS_MAX / DEGREES_MAX; // of the nose, at MAXSPEED the air holds the whole weight that it makes
constexpr float BANK_MAX  = 40 * RADIANS_MAX / DEGREES_MAX;
constexpr float CLIMB_MAX = 10, SINK_MAX = 12; // m/s, at both ends of the throttle
constexpr float THROTTLE_MIDDLE = 0.07f;       // so far from hover_throttle it neither climbs nor sinks, a tap of a key can't jump over that
constexpr float CLIMB_SECONDS = 0.7f;          // until it climbs as the throttle says
constexpr float LIFT_MAX = 1.7f;               // times the weight at the sea, so it can't climb forever. In a realistic flight at any height, the power ends the climb there

// Realistic flight. The power for what lifts is that of momentum theory, see Leishman, Principles of Helicopter Aerodynamics.
constexpr float BLADES = 0.2f;     // of the power to hover turns the blades through the air, the rest lifts. shortcut: fitted to all four types
constexpr float GEARS = 0.8f;      // of any more power arrives, the tail rotor and the gears take the rest. The climb charts of the manuals of AH-1, AH-64 and UH-60 have 0.75 to 0.77
// m/s of the blades, by the diameter and the speed of the rotor:
//   AH-1  227, 44 ft and 324 rpm: USAAEFA, AH-1S (Prod) with K747 blades, AD-A128532, Appendix B, https://archive.org/details/DTIC_ADA128532
//   AH-64 222, 48 ft and 289.3 rpm: USAAEFA Project 84-10, AD-A170594, Appendix B (pdf page 64), https://archive.org/details/DTIC_ADA170594
//   UH-60 221, 53 ft 8 in and 257.9 rpm: USAAEFA Project 83-24, AD-A180181, pdf pages 20 to 22, https://archive.org/details/DTIC_ADA180181
//   V-107 210, 50 ft: Jane's All the World's Aircraft 1977-78, page 131, https://archive.org/details/janes-all-the-worlds-aircraft-1977-78,
//         and 264 rpm of a CH-46E, whose 94% are 248: AD-A134320, chapter 2.3.2, https://archive.org/details/DTIC_ADA134320
constexpr float TIP_SPEED = 220;
constexpr float ENERGY = 2.5f;     // seconds that the rotor could hover by its own speed. shortcut: guessed
constexpr float CLIMB_ALL = 40;    // m/s that full throttle asks for, more than any has power for
constexpr float HOLD_MAX = 1.2f;   // times the weight, what the pilot asks for without the power for it. shortcut: guessed, the rotor stays at 1 / sqrt(1.2) of its speed then
constexpr float MASS_MIN = 100;    // kg, a file may have numbers that make it less than nothing
constexpr float RING_BEGINS = 0.45f, RING_FALLS = 1.5f, RING_ENDS = 2, RING_ACROSS = 0.95f; // times the speed of the air through it in a hover
constexpr float RING_FULL = 1.1f;  // the same. shortcut: guessed

// metres from the axis to the end of the longest blade
static float _reach(const Mesh& mesh, const glm::mat4& to_hub) {
	float out = 0;
	for (const auto& vertex : mesh.vertices) {
		const auto at = to_hub * glm::vec4(vertex, 1);
		out = std::max(out, std::hypot(at.x, at.z));
	}
	for (const auto& child : mesh.children) {
		out = std::max(out, _reach(child, to_hub * transformation_matrix(child.initial_state.translation, child.initial_state.rotation)));
	}
	return out;
}

// out: reach of each one and its height above the origin
static void _find_rotors(const mu::Vec<Mesh>& meshes, const glm::mat4& to_aircraft, mu::Vec<glm::vec2>& out) {
	for (const auto& mesh : meshes) {
		const auto transformation = to_aircraft * transformation_matrix(mesh.initial_state.translation, mesh.initial_state.rotation);
		if (mesh.animation_type == AnimationClass::AIRCRAFT_SPINNER_PROPELLER) {
			out.push_back({_reach(mesh, glm::mat4{1}), -transformation[3].y});
		} else {
			_find_rotors(mesh.children, transformation, out);
		}
	}
}

// m/s of the air that goes down through the rotor in a hover
static float _hover_inflow(const Rotor& self, float thrust, float air_density) {
	const float area = RADIANS_MAX / 2 * self.radius * self.radius * (self.is_tandem ? 2 : 1);
	return std::sqrt(thrust / (2 * std::max(air_density, 0.001f) * area)); // above 40 km nothing flies
}

static void _load_realistic(Aircraft& self) {
	auto& rotor = self.rotor;
	mu::Vec<glm::vec2> rotors(mu::memory::tmp());
	_find_rotors(self.model.meshes, glm::mat4{1}, rotors);
	std::sort(rotors.begin(), rotors.end(), [](const auto& a, const auto& b) { return a.x > b.x; });
	// HTRADIUS 12.0m                #RADIUS
	float size = 10;
	datmap_get_floats(self.dat, "HTRADIUS", {&size});
	size = clamp(size, 1.0f, 50.0f);
	rotor.radius = rotors.empty() ? 0 : rotors[0].x;
	rotor.height = rotors.empty() ? -self.initial_aabb.min.y : rotors[0].y;
	rotor.is_tandem = rotors.size() > 1 && rotors[1].x > rotor.radius / 2;
	if (rotor.is_tandem) {
		rotor.radius = (rotors[0].x + rotors[1].x) / 2;
		rotor.height = (rotors[0].y + rotors[1].y) / 2;
	}
	if (!(rotor.radius > 0.4f * size && rotor.radius < size)) {
		rotor.radius = 0.65f * size; // no model of a rotor, or it isn't one
	}

	const float sea = air_density_at(0);
	float fuel_max = 5000; // as in aircraft_load()
	datmap_get_floats(self.dat, "WEIGFUEL", {&fuel_max});
	rotor.weight = std::max(self.mass.clean + fuel_max, MASS_MIN) * GRAVITY;
	// PROPEFCY 0.65                 #PROPELLER EFFICIENCY. Of a rotor that is the ideal power to hover by the real one
	float efficiency = 0.65f;
	datmap_get_floats(self.dat, "PROPEFCY", {&efficiency});
	rotor.power_hover = rotor.weight * _hover_inflow(rotor, rotor.weight, sea) / clamp(efficiency, 0.3f, 0.8f);
	// PROPELLR 3400HP               #PROPELLER
	rotor.power_max = 0;
	datmap_get_floats(self.dat, "PROPELLR", {&rotor.power_max});
	rotor.power_max = std::max(rotor.power_max, 1.2f * rotor.power_hover); // it always was able to fly
	// REFACRUS 3000ft               #CRUISING ALTITUDE, up to there the engine has all of PROPELLR
	float altitude = 0;
	datmap_get_floats(self.dat, "REFACRUS", {&altitude});
	rotor.density_full = air_density_at(clamp(altitude, 0.0f, 5000.0f));

	// at MAXSPEED the drag of the body takes what the rotor leaves
	const float pressure = 0.5f * sea * rotor.speed_max * rotor.speed_max;
	float drag = 0;
	for (int i = 0; i < 4; i++) { // the more drag the more it has to push
		const float left = rotor.power_max - helicopter_power_needed(self, std::hypot(rotor.weight, drag), rotor.speed_max, 0, FLT_MAX, sea);
		drag = clamp(GEARS * left / rotor.speed_max, 0.02f * rotor.weight, std::tan(LEAN_MAX) * rotor.weight);
	}
	rotor.drag_area = drag / pressure;
}

void helicopter_load(Aircraft& self) {
	auto& rotor = self.rotor = {};
	// AIRCLASS HELICOPTER
	rotor.exists = datmap_get_str(self.dat, "AIRCLASS") == "HELICOPTER";
	if (!rotor.exists) {
		return;
	}
	// REFTCRUS 0.8                  #CRUISING THROTTLE SETTING
	rotor.hover_throttle = 0.8f;
	datmap_get_floats(self.dat, "REFTCRUS", {&rotor.hover_throttle});
	rotor.hover_throttle = clamp(rotor.hover_throttle, 0.3f, 0.9f);
	// MAXSPEED 250km/h              #MAXIMUM SPEED
	rotor.speed_max = 250 / 3.6f;
	datmap_get_floats(self.dat, "MAXSPEED", {&rotor.speed_max});
	rotor.speed_max = std::max(rotor.speed_max, 10.0f);
	// PSTMPTCH, PSTMYAW_ and PSTMROLL are how fast it turns
	auto& omega = self.maneuver.hover_omega;
	omega = {omega.x > 0 ? omega.x : 0.7f, omega.y > 0 ? omega.y : 0.5f, omega.z > 0 ? omega.z : 1.4f};
	rotor.speed = 1;
	if (self.is_realistic) {
		_load_realistic(self);
	}
}

// unit, where the thrust pushes to, in the aircraft
static glm::vec3 _thrust_dir(const Aircraft& self) {
	const auto dir = normalize_or_zero(glm::mix(self.engine.nozzle_dirs[0], self.engine.nozzle_dirs[1], self.controls.nozzle.actual));
	return dir == glm::vec3{} ? glm::vec3{0, -1, 0} : dir;
}

// m/s that the throttle asks for, height: of the wheels above the ground
static float _climb_target(const Aircraft& self, float height) {
	const auto& rotor = self.rotor;
	const float throttle = self.engine.cutoff ? 0.0f : self.engine.speed_percent;
	const float more = throttle - rotor.hover_throttle - THROTTLE_MIDDLE, less = rotor.hover_throttle - THROTTLE_MIDDLE - throttle;
	if (more > 0) {
		return CLIMB_MAX * more / (1 - rotor.hover_throttle - THROTTLE_MIDDLE);
	}
	// the air under the rotor can't get away near the ground, so it comes down softly
	return less > 0 ? -std::min(SINK_MAX * less / (rotor.hover_throttle - THROTTLE_MIDDLE), 1 + 0.4f * std::max(height, 0.0f)) : 0;
}

// Times the air of a hover that goes down through a rotor, which itself moves so many times as fast: along to where it pushes, across in
// its plane.
static float _inflow(float across, float along) {
	const float half = across * across / 2;
	const float in_plane = 1 / std::sqrt(std::sqrt(half * half + 1) + half); // Glauert. Not as a difference, which floats round to less than 0
	float in_axis;
	if (along >= 0) {
		in_axis = 1 / (std::sqrt(along * along / 4 + 1) + along / 2);
	} else if (along > -2) { // Momentum theory doesn't hold there, this goes through what others have measured: Leishman, in equation 16 of Hoffmann and others,
		// Quadrotor helicopter flight dynamics and control, AIAA Guidance, Navigation and Control Conference 2007
		in_axis = 1 + along * (-1.125f + along * (-1.372f + along * (-1.718f - 0.655f * along)));
	} else {
		in_axis = 1 / (std::sqrt(along * along / 4 - 1) - along / 2);
	}
	return in_plane * (1 + (in_axis - 1) / (1 + across * across)); // shortcut: nobody has a formula for all in between, this is right at both ends
}

float helicopter_power_needed(const Aircraft& self, float thrust, float across, float along, float height, float air_density) {
	const auto& rotor = self.rotor;
	thrust = std::max(thrust, 0.01f * rotor.weight);
	const float hover = _hover_inflow(rotor, thrust, air_density);
	float inflow = hover * _inflow(across / hover, along / hover);
	if (rotor.is_tandem) {
		// Fast ones fly one in the air that the other has pushed down, as two wings of the same span. shortcut: how that begins is guessed, so
		// that it never takes more than a hover
		inflow *= 2 - _inflow(across / hover, 0);
	}
	// Cheeseman and Bennett, The effect of the ground on a helicopter rotor in forward flight, ARC R&M 3021, in equation 1.2 of Khromov and Rand, ICAS 2008.
	// That is the thrust for the same power, which grows with thrust^1.5.
	const float near = rotor.radius / (4 * std::max(height, rotor.radius / 2));
	const float ground = 1 - near * near * inflow * inflow / (inflow * inflow + across * across);
	inflow *= ground * std::sqrt(ground);

	const float sea = air_density_at(0);
	const float lifts = thrust * inflow / (rotor.weight * _hover_inflow(rotor, rotor.weight, sea));
	const float mu = across / TIP_SPEED;
	const float blades = air_density / sea * rotor.speed * rotor.speed * rotor.speed * (1 + 4.65f * mu * mu); // Bennett's formula for the drag of blades that move
	return rotor.power_hover * ((1 - BLADES) * lifts + BLADES * blades) + thrust * along / GEARS;
}

float helicopter_power_max(const Aircraft& self, float air_density) {
	return self.engine.cutoff ? 0 : self.rotor.power_max * std::min(air_density / self.rotor.density_full, 1.0f);
}

// m/s, so fast it has to sink that the air alone turns the rotor
static float _autorotation(const Aircraft& self, float weight, float across, float air_density) {
	const float drag = self.forces.drag * across / weight;
	float least = 0, most = 60;
	for (int i = 0; i < 10; i++) {
		const float sink = (least + most) / 2;
		(helicopter_power_needed(self, weight, across, drag - sink, FLT_MAX, air_density) > 0 ? least : most) = sink;
	}
	return least;
}

static void _forces_update_realistic(Aircraft& self, float ground_y, float air_density) {
	constexpr float DT = SIM_DT;
	auto& rotor = self.rotor;
	auto& forces = self.forces;
	const auto& engine = self.engine;
	forces.weight = aircraft_mass_total(self) * GRAVITY;
	const float weight = std::max(forces.weight, MASS_MIN * GRAVITY);
	const auto air = self.velocity - self.wind;
	forces.airlift = forces.side = forces.dynamic = 0;
	forces.drag = 0.5f * air_density * glm::dot(air, air) * rotor.drag_area;

	const auto axis = self.orientation * _thrust_dir(self);
	const float up = std::max(-axis.y, 0.6f); // 1 -> it lifts, 0 -> it only pushes
	const float along = glm::dot(air, axis);
	const float across = glm::length(air - along * axis);
	const float above_ground = aircraft_altitude(self, ground_y);
	const float above_wheels = above_ground - self.landing_gear.rest_height;
	const float power_max = helicopter_power_max(self, air_density);
	const float inflow = _hover_inflow(rotor, weight, air_density);
	const auto power_for = [&](float thrust) { return helicopter_power_needed(self, thrust, across, along, above_ground + rotor.height, air_density); };

	// without an engine it's still a lever for the angle of the blades
	const float lever = engine.cutoff ? self.controls.throttle : engine.speed_percent;
	const float more = lever - rotor.hover_throttle - THROTTLE_MIDDLE, less = rotor.hover_throttle - THROTTLE_MIDDLE - lever;
	const bool stands = aircraft_on_ground(self) && lever < rotor.hover_throttle;
	float thrust = 0.9f * weight * lever / rotor.hover_throttle;
	if (!stands) {
		float climb = 0; // m/s, what the throttle asks for
		if (more > 0 && !engine.cutoff) {
			climb = CLIMB_ALL * more / (1 - rotor.hover_throttle - THROTTLE_MIDDLE);
		} else if (less > 0) {
			const float part = less / (rotor.hover_throttle - THROTTLE_MIDDLE);
			float sink = std::min(SINK_MAX, 1.1f * inflow) * part;
			// He sinks through the air: where that rises he would fall into a vortex ring if he sank as fast over the ground. But somewhat over the
			// ground too, or nobody would land there.
			sink = clamp(sink + self.wind.y, std::min(sink, 1.0f), sink);
			constexpr float SPEEDS_UP = 40; // m/s, more sinking for a rotor that stands still
			climb = engine.cutoff ? -part * std::max(_autorotation(self, weight, across, air_density) + SPEEDS_UP * (1 - rotor.speed), 0.0f)
				: -std::min(sink, 1 + 0.1f * std::max(above_wheels, 0.0f)); // softly near the ground, with the 0.4 of _climb_target() it would end in a vortex ring from 40 m on
		}
		const auto thrust_for = [&](float climb, float most) {
			const float lift = 1 + (climb + self.velocity.y) / (CLIMB_SECONDS * GRAVITY);
			return weight * clamp(lift / up, 0.0f, most);
		};
		thrust = thrust_for(climb, LIFT_MAX);
		// The pilot asks for no more climb than the engine has power for. But he holds the height at any price, and the rotor pays it: not
		// more than HOLD_MAX, or it gets so slow that he can't fly away.
		if (!engine.cutoff && power_for(thrust) > power_max) {
			float least = std::min(thrust, thrust_for(std::min(climb, 0.0f), HOLD_MAX));
			for (int i = 0; i < 8; i++) {
				const float middle = (least + thrust) / 2;
				(power_for(middle) > power_max ? thrust : least) = middle;
			}
			thrust = least;
		}
	}
	thrust *= rotor.speed * rotor.speed;

	// Who sinks through the air that the rotor has pushed down pushes the same air again. Johnson, Model for vortex ring state influence on
	// rotorcraft flight dynamics, NASA/TP-2005-213477, table 4: from 0.45 to 1.5 times the inflow of a hover, if it flies slower than 0.95 times.
	const float sink = -along / inflow;
	const float grows = stands ? 0 : glm::smoothstep(RING_BEGINS, RING_FULL, sink) * (1 - glm::smoothstep(RING_FALLS, RING_ENDS, sink))
		* (1 - glm::smoothstep(RING_ACROSS / 2, RING_ACROSS, across / inflow));
	rotor.ring += (grows - rotor.ring) * std::min(DT * inflow / (4.4f * rotor.radius), 1.0f); // his time constant, page 20
	if (sink > 0) {
		// whatever the throttle does, it falls until the air from below carries it
		thrust = glm::mix(thrust, std::min(thrust, weight * (sink / RING_FALLS) * (sink / RING_FALLS)), rotor.ring);
	}
	forces.thrust = thrust;

	const float needed = power_for(thrust);
	constexpr float GOVERNOR = 5; // times the power to hover, for a rotor that stands still
	const float wanted = stands ? std::min(2 * lever / rotor.hover_throttle, 1.0f) : 1; // who parks it with the throttle down lets it run out
	rotor.power = clamp(needed + GOVERNOR * (wanted - rotor.speed) * rotor.power_hover, 0.0f, power_max);
	rotor.speed += DT * (rotor.power - needed) / (2 * ENERGY * rotor.power_hover * std::max(rotor.speed, 0.2f));
	constexpr float STOPS = 0.01f; // 1/s, by the friction of the gears within a minute, the air alone never stops it. shortcut: guessed
	rotor.speed = clamp(rotor.speed - (stands && rotor.speed > wanted ? DT * STOPS : 0), 0.0f, 1.05f);

	// The rotor turns to the left, so the body wants to the right, and the tail rotor that holds it gets slower with it. The two rotors of a
	// tandem hold each other. Thin air alone doesn't turn it.
	constexpr float SPARE = 1.25f, FULL_PEDAL = 0.4f; // times what full power takes at that height. shortcut: guessed
	const float lacks = rotor.power / (std::max(power_max, 1.0f) * std::max(rotor.speed, 0.2f)) - SPARE * rotor.speed * rotor.speed;
	rotor.swings = rotor.is_tandem ? 0 : std::max(lacks / FULL_PEDAL, 0.0f);
}

void helicopter_forces_update(Aircraft& self, float ground_y, float air_density) {
	if (self.is_realistic) {
		_forces_update_realistic(self, ground_y, air_density);
		return;
	}
	const float weight = aircraft_mass_total(self) * GRAVITY;
	const float speed = aircraft_airspeed(self) / self.rotor.speed_max;
	auto& forces = self.forces;
	forces.weight = weight;
	forces.airlift = forces.side = forces.dynamic = 0;
	forces.drag = weight * std::tan(LEAN_MAX) * speed * (0.4f + 0.6f * speed);

	const float up = -(self.orientation * _thrust_dir(self)).y; // 1 -> it lifts, 0 -> it only pushes
	if (aircraft_on_ground(self) && self.engine.speed_percent < self.rotor.hover_throttle) {
		forces.thrust = 0.9f * weight * self.engine.speed_percent / self.rotor.hover_throttle; // stands on its wheels
		return;
	}
	const float height = aircraft_altitude(self, ground_y) - self.landing_gear.rest_height;
	const float climb = -self.velocity.y;
	const float lift = 1 + (_climb_target(self, height) - climb) / (CLIMB_SECONDS * GRAVITY);
	forces.thrust = weight * clamp(lift / std::max(up, 0.6f), 0.0f, LIFT_MAX * air_density / air_density_at(0));
}

float hover_pitch(const Aircraft& self) {
	const auto dir = _thrust_dir(self);
	return std::atan2(dir.z, -dir.y);
}

// m/s over the ground, to the front and to the right
static glm::vec2 _level_speed(const Aircraft& self, const glm::vec3& velocity) {
	const auto along = heading_dir(heading_of(self.orientation * glm::vec3{0, 0, 1}));
	return {glm::dot(velocity, along), glm::dot(velocity, glm::vec3{along.z, 0, -along.x})};
}

// The pitch and the bank that the stick asks for, radians. Parameters as those of hover_steer().
static glm::vec2 _attitude_for(const Aircraft& self, glm::vec2 stick, const glm::vec3& velocity) {
	const auto along = heading_dir(heading_of(self.orientation * glm::vec3{0, 0, 1}));
	const auto speed = _level_speed(self, velocity);

	// nobody pushes the stick: lean back until it stands still, when it's slow enough for that
	constexpr float BRAKE = 0.07f, BRAKE_MAX = 0.3f; // radians for each m/s, radians
	const float slow = 1 - glm::smoothstep(12.0f, 25.0f, glm::length(speed));
	const auto hold = [&](float stick, float speed) {
		return slow * (1 - glm::smoothstep(0.02f, 0.2f, std::abs(stick))) * clamp(-BRAKE * speed, -BRAKE_MAX, BRAKE_MAX);
	};
	if (self.is_realistic && self.rotor.exists) {
		stick *= glm::smoothstep(0.85f, 1.0f, self.rotor.speed); // to lean takes power, and a careful pilot sees when there is none left
	}
	float pitch_target = hover_pitch(self) - LEAN_MAX * stick.x - hold(stick.x, speed.x);
	float bank_target = BANK_MAX * stick.y + hold(stick.y, speed.y);
	if (self.is_realistic && self.rotor.exists) {
		// A rotor leans back the faster it flies, so the stick asks for a speed. The drag of the body alone would stop nobody.
		const auto air = self.velocity - self.wind;
		const float part = glm::length(air) / self.rotor.speed_max;
		const float back = std::tan(LEAN_MAX) * (0.4f + 0.6f * part) / self.rotor.speed_max
			- self.forces.drag / std::max(self.forces.weight * glm::length(air), 1.0f); // for each m/s
		pitch_target += std::atan(back * glm::dot(air, along));
		bank_target -= std::atan(back * glm::dot(air, glm::vec3{along.z, 0, -along.x}));
	}
	return {pitch_target, bank_target};
}

glm::vec2 helicopter_stick_for(const Aircraft& self, const glm::vec2& attitude, const glm::vec3& velocity) {
	glm::vec2 least {-1, -1}, most {1, 1};
	for (int i = 0; i < 10; i++) {
		const auto stick = (least + most) / 2.0f;
		const auto by_stick = _attitude_for(self, stick, velocity);
		(by_stick.x > attitude.x ? least : most).x = stick.x;
		(by_stick.y < attitude.y ? least : most).y = stick.y;
	}
	return (least + most) / 2.0f;
}

float helicopter_throttle_for(const Aircraft& self, float climb) {
	const float hover = self.rotor.hover_throttle;
	const float up = climb / (self.is_realistic ? CLIMB_ALL : CLIMB_MAX), down = -climb / SINK_MAX;
	return clamp(climb > 0 ? hover + THROTTLE_MIDDLE + up * (1 - hover - THROTTLE_MIDDLE)
		: climb < 0 ? hover - THROTTLE_MIDDLE - down * (hover - THROTTLE_MIDDLE) : hover, 0.0f, 1.0f);
}

glm::vec3 hover_steer(const Aircraft& self, glm::vec2 stick, float rudder, const glm::vec3& velocity) {
	const auto front = self.orientation * glm::vec3{0, 0, 1};
	const auto right = self.orientation * glm::vec3{1, 0, 0};
	const auto up = self.orientation * glm::vec3{0, -1, 0};
	const float pitch = std::asin(clamp(-front.y, -1.0f, 1.0f));
	const float bank = std::atan2(right.y, -up.y);
	const auto speed = _level_speed(self, velocity);

	const auto target = _attitude_for(self, stick, velocity);

	const auto& omega_max = self.maneuver.hover_omega;
	constexpr float SPRING = 3; // 1/s
	const float pitch_rate = clamp(SPRING * (target.x - pitch), -omega_max.x, omega_max.x);
	const float bank_rate = clamp(SPRING * std::remainder(target.y - bank, RADIANS_MAX), -omega_max.z, omega_max.z);

	// the pedals turn it, and where it's fast the tail follows the way that it leans to
	const float fast = glm::smoothstep(5.0f, 20.0f, speed.x);
	float turn = rudder * omega_max.y;
	if (fast > 0) {
		turn += fast * (GRAVITY * std::tan(clamp(bank, -1.0f, 1.0f)) / std::max(speed.x, 5.0f) + std::atan2(speed.y, speed.x));
	}

	turn += (1 - fast) * self.rotor.swings * omega_max.y; // the fin holds it when it's fast

	// from heading, pitch and bank to the axes of the aircraft
	return {
		pitch_rate * std::cos(bank) + turn * std::sin(bank) * std::cos(pitch),
		turn * std::cos(bank) * std::cos(pitch) - pitch_rate * std::sin(bank),
		bank_rate - turn * std::sin(pitch),
	};
}
