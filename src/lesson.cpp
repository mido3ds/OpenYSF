#include "lesson.h"

#include "world.h"

constexpr float FEET = 0.3048f; // in metres

// shortcut: all of these and the limits in _text_of_flight() are tried with a CESSNA_172R and hands made up by tests. Change them when beginners get lost
constexpr float ALTITUDE = 150, RUNWAY_MIN = 1000; // m
constexpr float RING_RADIUS = 80; // m, to look at
constexpr float LEAN = 20; // degrees in a turn. More costs a beginner too much height
constexpr float LET_GO = 1.5f; // seconds until a roll ends after one reads that it shall. Quick hands need less, and get there in more steps
constexpr double SETTLE = 1.5; // seconds after the nose has moved, until the aircraft flies on as it does then
constexpr float FLARE = 0.35f, TOUCHDOWN_SLOPE = -0.025f; // m above the runway for each m/s, from there on it comes down like that
constexpr float CRUISE = 2, APPROACH = 1.45f, LIFT_OFF = 1.2f, SLOW = 1.15f; // times the stall speed with the flaps as they are

constexpr struct { const char *name, *title; LessonStep first, last; } LESSONS[] { // in the order of LessonKind
	{"first-flight", "FIRST FLIGHT", LessonStep::POWER, LessonStep::STOP},
	{"landing", "LANDING", LessonStep::LAND, LessonStep::STOP},
	{"stall", "STALL AND SPIN", LessonStep::SLOW_DOWN, LessonStep::PULL_OUT},
	{"dogfight", "DOGFIGHT", LessonStep::FIND, LessonStep::GUN},
};
static_assert(std::size(LESSONS) == (int) LessonKind::COUNT);

const char* lesson_name(LessonKind kind) {
	return LESSONS[(int) kind].name;
}

///////////////////////////// the way /////////////////////////////

// m along the runway from the touchdown, and to its right
static glm::vec2 _on_runway(const Runway& self, const glm::vec3& pos) {
	const auto way = pos - self.touchdown;
	return {glm::dot(way, self.dir), glm::dot(way, glm::vec3{self.dir.z, 0, -self.dir.x})};
}

bool lesson_prepare(const World& world, Lesson& self, LessonKind kind, const Aircraft& player, ObjectId enemy) {
	self = {.kind = kind, .step = LESSONS[(int) kind].first, .step_time = world.sim.time, .enemy = enemy, .roll_time = -INFINITY, .drag = player.forces.drag};
	if (kind == LessonKind::STALL || kind == LessonKind::DOGFIGHT) {
		return true;
	}
	const auto front = aircraft_angles(player).front;
	const auto& runways = world.airports.runways;
	const auto it = std::find_if(runways.begin(), runways.end(), [&](const Runway& runway) { // that it stands on
		if (kind == LessonKind::LANDING) {
			return runway.after >= RUNWAY_MIN && runway.touchdown == world.mode.base;
		}
		const auto place = _on_runway(runway, player.translation);
		return runway.after >= RUNWAY_MIN && glm::dot(runway.dir, front) > 0.9f && runway.touchdown.y - player.translation.y < 10
			&& std::abs(place.y) < runway.width && std::abs(place.x) < RUNWAY_MIN;
	});
	if (it == runways.end()) {
		return false;
	}
	self.runway = *it;
	if (kind == LessonKind::LANDING) { // who is slow to lift the nose comes down before the place that he flies to
		constexpr float FURTHER = 250; // m
		self.runway.touchdown += FURTHER * self.runway.dir;
		self.runway.before += FURTHER;
		self.runway.after -= FURTHER;
	}
	const auto& runway = self.runway;

	const float elevation = world.scenery.root_fld.base_elevation - runway.touchdown.y;
	self.altitude = std::ceil((elevation + ALTITUDE) / FEET / 100) * 100 * FEET - elevation; // what the player reads is a round number
	const float radius = pilot_turn_radius(CRUISE * aircraft_stall_speed(player, air_density_at(elevation)), glm::radians(LEAN));
	self.pass_radius = std::max(350.0f, radius / 2);
	const float down = self.altitude / std::tan(runway.glide), wide = 2.5f * radius;

	float best = INFINITY;
	for (const float side : {-1, 1}) { // where the ground is lower, HAWAII has mountains at the left and the sea at the right
		const auto at = [&](float ahead, float beside) {
			return runway.touchdown + ahead * runway.dir + side * beside * glm::vec3{runway.dir.z, 0, -runway.dir.x} - glm::vec3{0, self.altitude, 0};
		};
		const glm::vec3 way[] {at(runway.after + 2 * radius, 0), at(runway.after + 2 * radius, wide), at(0, wide), at(-down - radius, wide / 2), at(-down, 0)};
		float highest = 0;
		for (size_t i = 0; i + 1 < std::size(way); i++) {
			constexpr int SAMPLES = 20;
			for (int k = 0; k <= SAMPLES; k++) {
				const auto pos = glm::mix(way[i], way[i+1], (float) k / SAMPLES);
				highest = std::max(highest, -scenery_surface_at(world.scenery, pos.x, pos.z).y);
			}
		}
		if (highest < best) {
			best = highest;
			std::copy(way + 2, way + 5, self.rings);
		}
	}
	return true;
}

glm::vec3 lesson_target(const Lesson& self) {
	const int ring = (int) self.step - (int) LessonStep::BESIDE;
	return ring >= 0 && ring < (int) std::size(self.rings) ? self.rings[ring] : self.runway.touchdown;
}

static LessonStep _next_step(const Lesson& self, const Aircraft& player) {
	constexpr float IN_THE_AIR = 10; // m, a bounce isn't
	const float height = self.runway.touchdown.y - player.translation.y;
	const bool flies = !aircraft_on_ground(player) && height > IN_THE_AIR;
	const auto place = _on_runway(self.runway, player.translation);
	const float ahead = place.x;
	const auto to_target = lesson_target(self) - player.translation;
	const float distance = glm::length(glm::vec2{to_target.x, to_target.z});
	const float ahead_of_nose = to_target.x * player.velocity.x + to_target.z * player.velocity.z;
	const bool is_beside = ahead_of_nose < 0.35f * distance * glm::length(glm::vec2{player.velocity.x, player.velocity.z}); // or behind
	constexpr float LOW = 20, FAR = 200; // m
	const bool misses = self.kind == LessonKind::LANDING && flies && (height < LOW ? std::abs(place.y) > self.runway.width / 2 + height : ahead > FAR);
	const bool is_there = distance < self.pass_radius || (is_beside && distance < 3 * self.pass_radius); // or one circles around it forever

	switch (self.step) {
	case LessonStep::POWER:    return player.controls.throttle > 0.9f ? LessonStep::LIFT_OFF : self.step;
	case LessonStep::LIFT_OFF: return flies ? LessonStep::CLIMB : self.step;
	case LessonStep::CLIMB:    return height > 0.8f * self.altitude ? LessonStep::BESIDE : self.step;
	case LessonStep::BESIDE:   return is_there ? LessonStep::BEFORE : self.step;
	case LessonStep::BEFORE:   return is_there ? LessonStep::FINAL : self.step;
	case LessonStep::FINAL:
		if (ahead > _on_runway(self.runway, self.rings[2]).x / 2) {
			return LessonStep::BESIDE; // too near to come down, once more
		}
		return is_there && glm::dot(player.velocity, self.runway.dir) > 0 ? LessonStep::LAND : self.step;
	case LessonStep::LAND:     return aircraft_on_ground(player) ? LessonStep::STOP : ahead > self.runway.after || misses ? LessonStep::CLIMB : self.step;
	case LessonStep::STOP:     return flies ? LessonStep::LAND : self.step;
	default:                   return self.step;
	}
}

///////////////////////////// what to do /////////////////////////////

// How long to press a key. What a tap does is seen half a second later, who goes on tapping until then goes up and down in waves
enum class Press { HOLD, TAP, ONCE };

// " (HOLD Q)", or what a touch screen has for it. Empty if there is nothing.
static mu::Str _by(const World& world, mu::StrView function, const char* touch, Press press = Press::HOLD) {
	if (world.input.uses_touch) {
		return *touch == '\0' ? mu::Str() : mu::str_format(" ({}{})", touch, press == Press::ONCE ? ", BRIEFLY" : "");
	}
	for (const auto& button : world.input.assignment.buttons) {
		if (button.device != INPUT_KEYBOARD || function != button.function->name) {
			continue;
		}
		auto name = input_button_name(button.device, button.code);
		std::transform(name.begin(), name.end(), name.begin(), ::toupper);
		const bool is_arrow = button.code == SDLK_UP || button.code == SDLK_DOWN || button.code == SDLK_LEFT || button.code == SDLK_RIGHT;
		const bool is_level = button.function->kind == ButtonFunction::LEVEL;
		return mu::str_format(" ({}{}{}{})", !is_level ? "" : press == Press::HOLD ? "HOLD " : "TAP ", name, is_arrow ? " ARROW" : "",
			is_level && press == Press::ONCE ? " ONCE" : "");
	}
	return "";
}

// Where to fly to now: the ring, or the middle of the runway some way ahead
static glm::vec3 _way_ahead(const Lesson& self, const glm::vec3& pos) {
	if (self.step != LessonStep::LAND) {
		return lesson_target(self) - pos;
	}
	const float ahead = _on_runway(self.runway, pos).x;
	return self.runway.touchdown + (ahead + std::max(-ahead / 2, 400.0f)) * self.runway.dir - pos;
}

// throttle for that speed (m/s, in the air) on a way that climbs by slope
static float _throttle_for(const Aircraft& player, float drag, float air_density, float speed, float slope) {
	const float now = std::max(aircraft_airspeed(player), 1.0f);
	const float needed = drag * glm::length2(speed / now)
		+ aircraft_mass_total(player) * (GRAVITY * slope + glm::clamp(0.05f * (speed - now), -1.0f, 1.0f));
	float from = 0, to = 1;
	for (int i = 0; i < 7; i++) {
		const float middle = (from + to) / 2;
		(aircraft_calc_thrust(player, middle, false, now, air_density) < needed ? from : to) = middle;
	}
	return to;
}

static mu::Str _roll_text(const World& world, bool right, Press press) {
	return mu::str_format("ROLL {}{}{}", right ? "RIGHT" : "LEFT", press == Press::ONCE ? " A LITTLE" : "", _by(world, right ? "AILERONRIGHT" : "AILERONLEFT", "LEFT CIRCLE", press));
}

static mu::Str _nose_text(const World& world, bool up, Press press) {
	return mu::str_format("{} THE NOSE{}{}", up ? "LIFT" : "LOWER", press == Press::ONCE ? " A LITTLE" : "",
		_by(world, up ? "ELEVATORUP" : "ELEVATORDOWN", up ? "LEFT CIRCLE DOWN" : "LEFT CIRCLE UP", press));
}

static mu::Str _power_text(const World& world, bool more) {
	return _by(world, more ? "THROTTLEUP" : "THROTTLEDOWN", "RIGHT SLIDER");
}

// where to lean and climb to
struct Way {
	const char* target = "";
	float angle = 0;           // degrees to the right of where it flies to now
	float slope = 0;           // that it shall climb with
	// what is less is good enough
	float angle_min = 12;      // degrees
	float level = 12;          // degrees that the wings lean without a reason
	float slope_min = 0.04f;
	float bank_max = 40;       // degrees
	// Not 0: so many degrees shall it lean for each one that it has to turn, up to lean_max, and one tap at a time brings it there. A jet that is told
	// to roll until something is right turns over.
	float lean_each = 0, lean_max = LEAN;
	bool at_once = false;      // no time to wait for what the last tap did to the nose
	bool nose_first = false;   // before the direction, if it has to go up
	const char* height = "";   // why the nose has to move, "TOO LOW, "
};

// Roll for the direction, then the nose for the height. Empty when both are right. All of it begins to ask when it's off now and soon, and ends
// when it will be right soon: one needs a moment to let go of a key.
static mu::Str _steer(const World& world, Lesson& self, const Aircraft& player, const Way& way) {
	const float speed = std::max(aircraft_airspeed(player), 1.0f);
	const float bank = attitude_from_orientation(player.orientation).bank; // to the right
	const float bank_soon = bank + glm::degrees(LET_GO * player.angular_velocity.z);
	const float turning = glm::degrees(GRAVITY * std::tan(glm::radians(bank)) / speed); // degrees/s to the right
	if (std::abs(bank) > way.bank_max) {
		return mu::str_format("TOO STEEP, {}", _roll_text(world, bank < 0, way.lean_each > 0 ? Press::TAP : Press::HOLD)); // the outer wing pulls further, taps don't stop it
	}
	const float to_turn = way.angle - 3 * turning; // three seconds until the wings are level
	const float side = way.angle > 0 ? 1 : -1;
	const float lean = glm::clamp(std::abs(way.angle), 6.0f, LEAN), level = self.levels ? 2 : way.level;
	self.turns = std::abs(way.angle) > way.angle_min && to_turn * way.angle > 0;
	auto press = Press::TAP;
	if (way.lean_each > 0) {
		const bool asked = self.rolls || self.levels;
		const float off = glm::clamp(way.lean_each * way.angle, -way.lean_max, way.lean_max) - bank;
		const bool asks = std::abs(off) > (asked ? way.level / 2 : way.level) && (asked || world.sim.time > self.roll_time + 1);
		self.rolls = asks && off * way.angle > 0;
		self.levels = asks && !self.rolls;
		self.roll_time = asks ? world.sim.time : self.roll_time;
		press = Press::ONCE;
	} else {
		self.rolls = self.turns && side * bank_soon < (self.rolls ? lean : lean / 2) && (self.rolls || side * bank < lean / 2);
		self.levels = !self.turns && bank * bank_soon > 0 && std::min(std::abs(bank), std::abs(bank_soon)) > level;
	}

	const float slope = -player.velocity.y / speed;
	const float too_low = way.slope - slope, too_low_soon = too_low + 3 * player.acceleration.y / speed;
	if (self.nose != 0) {
		self.nose_time = world.sim.time;
		self.nose = self.nose * too_low_soon < way.slope_min / 4 ? 0 : self.nose;
	} else if (way.at_once || world.sim.time > self.nose_time + SETTLE) {
		self.nose = std::min(too_low, too_low_soon) > way.slope_min ? 1 : std::max(too_low, too_low_soon) < -way.slope_min ? -1 : 0;
	}
	const bool nose_first = self.nose > 0 && (too_low > 0.1f || way.nose_first);
	if (self.rolls && !nose_first) {
		return mu::str_format("{} TO {}", _roll_text(world, way.angle > 0, press), way.target);
	}
	if (self.levels && !nose_first) {
		return mu::str_format("WINGS LEVEL, {}", _roll_text(world, bank < 0, press));
	}
	return self.nose == 0 ? mu::Str() : mu::str_format("{}{}", way.height, _nose_text(world, self.nose > 0, Press::ONCE));
}

// the power that it needs, empty if it has that
static mu::Str _power_to(const World& world, Lesson& self, const Aircraft& player, float needed) {
	const float throttle = player.controls.throttle;
	if (self.power == 0 && std::abs(needed - throttle) > 0.12f) {
		self.power = needed > throttle ? 1 : -1;
		self.throttle = std::round(needed * 20) / 20;
	} else if (self.power * (self.throttle - throttle) < 0.02f) {
		self.power = 0;
	}
	return self.power == 0 ? mu::Str() : mu::str_format("{} POWER{} TO {:.0f}%, NOW {:.0f}%", self.power > 0 ? "MORE" : "LESS",
		_power_text(world, self.power > 0), 100 * self.throttle, 100 * throttle);
}

static float _air_density(const World& world, const Aircraft& player) {
	return air_density_at(world.scenery.root_fld.base_elevation - player.translation.y);
}

static mu::Str _text_of_flight(const World& world, Lesson& self, const Aircraft& player) {
	constexpr float KNOTS = 3600.0f / NAUTICAL_MILE; // in a m/s
	const auto more_power = _power_text(world, true), less_power = _power_text(world, false);
	const auto& controls = player.controls;
	const float height = self.runway.touchdown.y - player.translation.y;
	const float elevation = world.scenery.root_fld.base_elevation - self.runway.touchdown.y;
	const float air_density = air_density_at(elevation + height);
	const float stall = aircraft_stall_speed(player, air_density), speed = std::max(aircraft_airspeed(player), 1.0f);
	const float slope = -player.velocity.y / speed;
	const int feet = std::round((elevation + self.altitude) / FEET);

	if (aircraft_on_ground(player) && self.step <= LessonStep::LIFT_OFF && controls.wheel_brake) {
		return mu::str_format("BRAKE OFF{}", _by(world, "SPOILERBRAKE", "BRAKE"));
	}
	if (self.step == LessonStep::POWER) {
		return mu::str_format("FULL POWER{}", more_power);
	}
	if (self.step == LessonStep::LIFT_OFF) {
		if (speed < LIFT_OFF * stall) {
			return mu::str_format("KEEP STRAIGHT{}{}. AT {} KT LIFT THE NOSE", _by(world, "RUDDERLEFT", ""), _by(world, "RUDDERRIGHT", ""),
				(int) std::round(LIFT_OFF * stall * KNOTS / 5) * 5);
		}
		return slope < 0.03f ? mu::str_format("LIFT THE NOSE A LITTLE{}", _by(world, "ELEVATORUP", "LEFT CIRCLE DOWN", aircraft_on_ground(player) ? Press::HOLD : Press::ONCE))
			: mu::Str("LET GO, IT GOES ON CLIMBING");
	}
	if (self.step == LessonStep::STOP) {
		return controls.throttle > 0.05f ? mu::str_format("POWER OFF{}", less_power)
			: !controls.wheel_brake ? mu::str_format("BRAKE{}", _by(world, "SPOILERBRAKE", "BRAKE")) : mu::Str("WELL DONE, WAIT UNTIL YOU STAND");
	}
	const bool climbs = self.step == LessonStep::CLIMB, lands = self.step == LessonStep::LAND;
	if (climbs && controls.throttle < 0.5f) {
		return mu::str_format("ONCE MORE AROUND THE RUNWAY, FULL POWER{}", more_power);
	}
	const bool touches = lands && height < FLARE * speed;
	if (touches && controls.throttle > 0.05f) {
		return mu::str_format("POWER OFF{}", less_power);
	}
	if (speed < SLOW * stall && !touches) {
		return controls.throttle < 0.9f ? mu::str_format("TOO SLOW, FULL POWER{}", more_power) : mu::str_format("TOO SLOW, {}", _nose_text(world, false, Press::TAP));
	}

	// the height
	const float wanted = lands ? std::max(-_on_runway(self.runway, player.translation).x, 0.0f) * std::tan(self.runway.glide) : self.altitude;
	const float path = touches ? TOUCHDOWN_SLOPE : lands ? -std::tan(self.runway.glide) : 0;
	const float wanted_slope = touches ? path
		: climbs ? glm::clamp(slope, 0.04f, std::max(0.04f, 0.2f * (speed / stall - LIFT_OFF))) // the slower the less steep
		: path + glm::clamp((wanted - height) / (10 * speed), -0.05f, 0.05f);
	constexpr float LOW = 25, FAR = 50; // m
	const auto to_do = _steer(world, self, player, {
		.target = lands ? "THE RUNWAY" : "THE RING",
		.angle = climbs ? 0 : glm::degrees(std::remainder(heading_of(_way_ahead(self, player.translation)) - heading_of(player.velocity), RADIANS_MAX)),
		.slope = wanted_slope,
		.angle_min = lands ? 2.0f : 12.0f,
		.level = lands ? 5.0f : 12.0f,
		.slope_min = touches ? 0.015f : climbs ? 0.02f : lands ? 0.03f : 0.04f,
		.bank_max = lands ? 25.0f : 40.0f,
		.lean_each = touches ? 1.0f : 0.0f, // near the ground nobody shall lean much
		.lean_max = 8,
		.at_once = touches,
		.nose_first = height < wanted - (lands ? LOW / 2 : LOW),
		.height = height > wanted + FAR ? "TOO HIGH, " : height < wanted - FAR && !climbs ? "TOO LOW, " : "",
	});
	if (!to_do.empty()) {
		return to_do;
	}

	if (touches) {
		return "GOOD, WAIT FOR THE WHEELS TO TOUCH";
	}
	if (player.has.retractable_gear && (controls.gear.command > 0) == (self.step <= LessonStep::BESIDE)) {
		return mu::str_format("GEAR {}{}", controls.gear.command > 0 ? "UP" : "DOWN", _by(world, "LANDINGGEAR", "GEAR"));
	}
	const auto power = _power_to(world, self, player,
		climbs ? 1 : _throttle_for(player, self.drag, air_density, (self.step == LessonStep::BESIDE ? CRUISE : APPROACH) * stall, wanted_slope));
	if (!power.empty()) {
		return power;
	}
	if ((player.cl_consts.by_flap > 0 || player.cd_consts.by_flap > 0) && controls.flap.command == 0 && self.step > LessonStep::BESIDE) {
		const auto all = _by(world, "FLAP", "FLAPS"), step = _by(world, "FLAPDOWN", ""); // key files have one or the other
		return mu::str_format("FLAPS DOWN{}", all.empty() ? step : all);
	}
	return climbs ? mu::str_format("GOOD, CLIMB TO {} FT", feet)
		: lands ? mu::Str("GOOD, GO DOWN TO THE BEGINNING OF THE RUNWAY")
		: self.turns ? mu::Str("GOOD, TURN UNTIL YOU SEE THE RING AHEAD")
		: mu::Str("GOOD, FLY TO THE RING");
}

///////////////////////////// stall and spin /////////////////////////////

// shortcut: tried with a CESSNA_172R, which falls about 40 m/s in a spin. A jet needs more
constexpr float SPIN_HEIGHT = 1000, HEIGHT_MIN = 400; // m above the ground: what a new one begins with at least, and where the lesson ends
constexpr float SPINS = 0.8f, SPINS_NOT = 0.3f; // radians/s
constexpr double SPIN_SECONDS = 3;
constexpr float SLOW_ENOUGH = 1.3f; // times the stall speed. Who lifts the nose before that goes up like a rocket

static float _height(const World& world, const Aircraft& player) {
	return aircraft_altitude(player, world_surface_at(world, player.translation).y);
}

// radians/s around where it flies to, +ve -> right wing down
static float _spinning(const Aircraft& player) {
	return glm::dot(player.orientation * player.angular_velocity, normalize_or_zero(player.velocity - player.wind));
}

static bool _is_stalled(const Aircraft& player) {
	return aircraft_angle_of_attack(player) > player.cl_consts.aoa_crit_pos;
}

static bool _flies_level(const Aircraft& player) {
	return std::abs(attitude_from_orientation(player.orientation).bank) < 12 && -player.velocity.y > -0.05f * aircraft_airspeed(player);
}

static LessonStep _next_step_of_stall(const World& world, Lesson& self, const Aircraft& player) {
	const float height = _height(world, player), speed = aircraft_airspeed(player), stall = aircraft_stall_speed(player, _air_density(world, player));
	const bool is_level = _flies_level(player) && !_is_stalled(player) && speed > SLOW * stall;
	if (height < HEIGHT_MIN) {
		self.outcome = FlightOutcome::FAILURE;
		self.reason = self.step >= LessonStep::SPIN_BEGIN ? "TOO LOW. AS SOON AS IT SPINS: STICK TO THE MIDDLE, RUDDER AGAINST THE TURN"
			: "TOO LOW. AS SOON AS IT STALLS: NOSE DOWN, FULL POWER, THEN LEVEL";
		return self.step;
	}
	switch (self.step) {
	case LessonStep::SLOW_DOWN:  return player.controls.throttle < 0.05f && speed < SLOW_ENOUGH * stall ? LessonStep::STALL : self.step;
	case LessonStep::STALL:      return _is_stalled(player) ? LessonStep::RECOVER : self.step;
	case LessonStep::RECOVER:
		if (!is_level || player.controls.throttle < 0.9f) {
			return self.step;
		}
		if (!player.is_realistic) {
			self.outcome = FlightOutcome::SUCCESS;
			self.reason = "YOU GOT OUT OF THE STALL. ONLY A REALISTIC FLIGHT HAS SPINS, SEE THE OPTIONS";
			return self.step;
		}
		return LessonStep::SPIN_BEGIN;
	case LessonStep::SPIN_BEGIN: return _is_stalled(player) && std::abs(_spinning(player)) > SPINS ? LessonStep::SPIN : self.step;
	case LessonStep::SPIN:       return world.sim.time > self.step_time + SPIN_SECONDS || height < SPIN_HEIGHT ? LessonStep::SPIN_END : self.step;
	case LessonStep::SPIN_END:   return !_is_stalled(player) && std::abs(_spinning(player)) < SPINS_NOT ? LessonStep::PULL_OUT : self.step;
	default:
		if (_is_stalled(player) && std::abs(_spinning(player)) > SPINS) {
			return LessonStep::SPIN_END; // once more
		}
		if (is_level) {
			self.outcome = FlightOutcome::SUCCESS;
			self.reason = "YOU GOT OUT OF A STALL AND A SPIN";
		}
		return self.step;
	}
}

static mu::Str _text_of_stall(const World& world, Lesson& self, const Aircraft& player) {
	const auto& controls = player.controls;
	const auto hold_up = _nose_text(world, true, Press::HOLD);
	const float speed = aircraft_airspeed(player), stall = aircraft_stall_speed(player, _air_density(world, player));
	const char* signs = player.is_realistic ? "IT SHAKES AND THE HORN SOUNDS" : "THE HORN SOUNDS";
	const bool is_low = _height(world, player) < SPIN_HEIGHT;
	const char* low = is_low ? "TOO LOW, " : "";
	const auto rudder = [&](bool right) {
		return mu::str_format("RUDDER {}{}", right ? "RIGHT" : "LEFT", _by(world, right ? "RUDDERRIGHT" : "RUDDERLEFT", "RUDDER"));
	};
	const auto full_power = [&] { return mu::str_format("{}FULL POWER{}", low, _power_text(world, true)); };
	const auto power_off = [&] { return mu::str_format("{}POWER OFF{}", low, _power_text(world, false)); };

	switch (self.step) {
	case LessonStep::SLOW_DOWN: case LessonStep::STALL: case LessonStep::SPIN_BEGIN:
		if (is_low) {
			const auto climb = controls.throttle < 0.9f ? full_power() : _steer(world, self, player, {.slope = 0.05f, .height = low});
			return climb.empty() ? mu::Str("TOO LOW, GO ON CLIMBING") : climb;
		}
		if (controls.throttle > 0.05f) {
			return mu::str_format("{}{}", self.step == LessonStep::SPIN_BEGIN ? "NOW A SPIN. " : "", power_off());
		}
		if (self.step == LessonStep::SLOW_DOWN || (self.step == LessonStep::SPIN_BEGIN && speed > SLOW_ENOUGH * stall)) {
			const auto to_do = _steer(world, self, player, {});
			return to_do.empty() ? mu::Str("GOOD, WAIT, IT GETS SLOWER") : to_do;
		}
		if (self.step == LessonStep::SPIN_BEGIN && aircraft_is_near_stall(player)) {
			return mu::str_format("KEEP THE NOSE UP{}, FULL {}", _by(world, "ELEVATORUP", "LEFT CIRCLE DOWN"), rudder(false)); // where propellers pull it to
		}
		return aircraft_is_near_stall(player) ? mu::str_format("{}. GO ON, {}", signs, hold_up) : mu::str_format("{} UNTIL IT STALLS", hold_up);
	case LessonStep::RECOVER: {
		if (_is_stalled(player) || speed < SLOW * stall) {
			return mu::str_format("{}STALLED, THE WINGS DON'T CARRY IT. {}", low, _nose_text(world, false, Press::HOLD));
		}
		const auto to_do = controls.throttle < 0.9f ? mu::str_format("IT FLIES AGAIN. {}", full_power()) : _steer(world, self, player, {.height = low});
		return to_do.empty() ? mu::Str("GOOD, NOW FLY LEVEL") : to_do;
	}
	case LessonStep::SPIN:
		return "IT SPINS: ONE WING IS STALLED MORE THAN THE OTHER. HOLD IT FOR A MOMENT";
	case LessonStep::SPIN_END:
		return controls.throttle > 0.05f ? power_off() : mu::str_format("{}STICK TO THE MIDDLE, {} UNTIL IT STOPS TURNING", low, rudder(_spinning(player) < 0));
	default: {
		if (std::abs(controls.rudder) > 0.1f) {
			return "IT FLIES AGAIN. RUDDER TO THE MIDDLE";
		}
		const auto to_do = _steer(world, self, player, {.height = low});
		return to_do.empty() ? mu::Str("GOOD, IT COMES OUT OF THE DIVE") : to_do;
	}
	}
}

///////////////////////////// dogfight /////////////////////////////

struct Enemy {
	glm::vec3 pos, velocity;
	float distance;
	float ahead; // degrees between the nose and him
};

static bool _enemy_find(const World& world, const Lesson& self, const Aircraft& player, Enemy& enemy) {
	if (!world_target_at(world, self.enemy, enemy.pos, enemy.velocity)) {
		return false;
	}
	const auto way = enemy.pos - player.translation;
	enemy.distance = std::max(glm::length(way), 1.0f);
	enemy.ahead = glm::degrees(std::acos(glm::clamp(glm::dot(way, aircraft_angles(player).front) / enemy.distance, -1.0f, 1.0f)));
	return true;
}

static bool _missile_flies(const World& world, const Lesson& self) {
	return std::any_of(world.projectiles.begin(), world.projectiles.end(), [&](const auto& one) { return one.wanted == self.enemy; });
}

// that the player has, NONE without any
static WeaponKind _missile_kind(const Aircraft& player) {
	for (const auto kind : {WeaponKind::AIM9, WeaponKind::AIM9X, WeaponKind::AIM120}) {
		if (player.weapons.counts[(int) kind] > 0) {
			return kind;
		}
	}
	return WeaponKind::NONE;
}

static LessonStep _next_step_of_fight(const World& world, Lesson& self, const Aircraft& player) {
	Enemy enemy;
	if (!_enemy_find(world, self, player, enemy)) {
		self.outcome = FlightOutcome::SUCCESS;
		self.reason = "YOU SHOT HIM DOWN";
		return self.step;
	}
	const auto& damage = world.aircrafts[world_find_aircraft(world, self.enemy)].damage;
	const bool has_missile = _missile_kind(player) != WeaponKind::NONE;
	if (!has_missile && !_missile_flies(world, self) && player.weapons.gun_rounds == 0) {
		self.outcome = FlightOutcome::FAILURE;
		self.reason = "NOTHING LEFT TO SHOOT WITH. FIRE THE GUN ONLY WHEN THE CROSS IS IN THE CIRCLE";
		return self.step;
	}
	if (enemy.ahead > (self.step == LessonStep::FIND ? 10 : 60)) {
		return LessonStep::FIND;
	}
	return damage.taken == 0 && (has_missile || _missile_flies(world, self)) ? LessonStep::MISSILE : LessonStep::GUN;
}

static mu::Str _text_of_fight(const World& world, Lesson& self, const Aircraft& player) {
	Enemy enemy;
	if (!_enemy_find(world, self, player, enemy)) {
		return "";
	}
	const auto& weapons = player.weapons;
	const float air_density = _air_density(world, player);
	const float stall = aircraft_stall_speed(player, air_density), speed = std::max(aircraft_airspeed(player), 1.0f);
	if (speed < SLOW * stall) {
		return player.controls.throttle < 0.9f ? mu::str_format("TOO SLOW, FULL POWER{}", _power_text(world, true)) : mu::str_format("TOO SLOW, {}", _nose_text(world, false, Press::TAP));
	}
	const bool shoots = self.step == LessonStep::GUN;
	const auto kind = shoots ? WeaponKind::GUN : _missile_kind(player);
	const bool waits = self.step == LessonStep::MISSILE && _missile_flies(world, self);
	if (self.step != LessonStep::FIND && !waits && weapons.selected != kind) {
		return mu::str_format("CHOOSE THE {}{}", shoots ? "GUN" : "MISSILE, AAM", _by(world, "SELECTWEAPON", "WEAPON"));
	}
	constexpr float MISSILE_RANGE = 3500, GUN_RANGE = 740, NEAR = 400, TOO_NEAR = 200; // m
	const auto fire = _by(world, "FIREWEAPON", "FIRE");
	if (self.step == LessonStep::MISSILE && !waits && weapons.locked_target == self.enemy && enemy.ahead < 15 && enemy.distance < MISSILE_RANGE) {
		return mu::str_format("LOCKED, HE HAS A BOX AROUND HIM. FIRE{}", fire);
	}

	// the nose to where the rounds meet him, else the path to him
	glm::vec3 aim = enemy.pos;
	const bool aims = shoots && enemy.distance < GUN_RANGE && aircraft_gun_lead(world, player, self.enemy, aim);
	const auto to_aim = aim - player.translation;
	const auto from = aims ? aircraft_angles(player).front : player.velocity / speed;
	const auto slope_of = [](const glm::vec3& way) { return -way.y / std::max(glm::length(glm::vec2{way.x, way.z}), 0.01f); };
	const float too_low = slope_of(to_aim) - slope_of(from);
	constexpr float CIRCLE = 0.02f; // radians, a little more than the one of the HUD, because he needs a moment
	if (aims && std::abs(std::remainder(heading_of(to_aim) - heading_of(from), RADIANS_MAX)) < CIRCLE && std::abs(too_low) < CIRCLE) {
		return mu::str_format("THE CROSS IS IN THE CIRCLE, FIRE{}", fire);
	}
	if (enemy.distance < TOO_NEAR && player.controls.throttle > 0.05f) {
		return mu::str_format("TOO NEAR, POWER OFF{}", _power_text(world, false));
	}
	// Behind him and there where he flies to. Who always turns to him goes from side to side, more and more the nearer he is
	constexpr float BEFORE_HIM = 1000; // m
	const bool has_passed = enemy.ahead > 90 && enemy.distance < 2000;
	const auto way = has_passed ? enemy.velocity : enemy.pos + BEFORE_HIM * normalize_or_zero(enemy.velocity) - player.translation;
	const auto to_do = _steer(world, self, player, {
		.target = has_passed ? "FLY WHERE HE FLIES TO" : self.step == LessonStep::FIND ? "THE ENEMY, WHERE THE ARROW POINTS" : aims ? "THE CIRCLE" : "THE ENEMY",
		.angle = glm::degrees(std::remainder(heading_of(way) - heading_of(player.velocity), RADIANS_MAX)),
		.slope = slope_of(player.velocity) + glm::clamp(too_low, -0.1f, 0.1f),
		.level = aims ? 3.0f : 8.0f,
		.slope_min = aims ? 0.008f : 0.04f,
		.bank_max = 60,
		.lean_each = 2,
		.lean_max = self.step == LessonStep::FIND ? 45.0f : aims ? 15.0f : 30.0f,
		.nose_first = too_low > 0.1f, // he dives
	});
	if (!to_do.empty()) {
		return to_do;
	}
	const float closing = has_passed ? -40 : glm::clamp((enemy.distance - NEAR) / 30, -20.0f, 25.0f); // m/s, a jet needs long to slow down
	const float wanted_speed = std::max(glm::length(enemy.velocity) + closing, 1.3f * stall);
	const auto power = _power_to(world, self, player, _throttle_for(player, self.drag, air_density, wanted_speed, 0));
	if (!power.empty()) {
		return power;
	}
	return has_passed ? "TOO FAST, YOU ARE BEFORE HIM. LET HIM PASS"
		: self.step == LessonStep::FIND ? "GOOD, TURN UNTIL THE ARROW POINTS UP"
		: waits ? "WAIT, THE MISSILE FLIES TO HIM"
		: self.step == LessonStep::MISSILE ? "GOOD, STAY BEHIND HIM UNTIL HE HAS A BOX AROUND HIM"
		: aims ? "GOOD, THE CROSS COMES TO THE CIRCLE" : "GOOD, COME NEARER UNTIL HE IS 0.4 NM AWAY";
}

// The same message changes, all others stay. is_new: one hears that
static void _tell(World& world, Lesson& self, const mu::Str& text, bool is_new) {
	constexpr double FOREVER = 1e9;
	auto& messages = world.instruments.messages;
	std::erase_if(messages, [&self](const auto& message) { return message.text == self.text; });
	self.text = text;
	if (!text.empty()) {
		message_show(world, text, FOREVER);
		messages.back().is_heard = !is_new;
	}
}

void lesson_update(World& world, Lesson& self, const Aircraft& player) {
	const bool stalls = self.kind == LessonKind::STALL, fights = self.kind == LessonKind::DOGFIGHT;
	const auto step = stalls ? _next_step_of_stall(world, self, player) : fights ? _next_step_of_fight(world, self, player) : _next_step(self, player);
	const bool is_new = step != self.step;
	self.drag = glm::mix(self.drag, player.forces.drag, (float) SIM_DT / 3); // of some seconds, whoever pulls has more for a moment
	if (is_new) {
		self.step = step;
		self.step_time = world.sim.time;
		self.nose = self.power = 0;
	}
	const auto text = stalls ? _text_of_stall(world, self, player) : fights ? _text_of_fight(world, self, player) : _text_of_flight(world, self, player);
	if (text != self.text) {
		_tell(world, self, text, is_new);
	}
}

void lesson_end(World& world, Lesson& self) {
	_tell(world, self, "", false);
}

///////////////////////////// show it /////////////////////////////

int lesson_step_number(const Lesson& self) {
	return (int) self.step - (int) LESSONS[(int) self.kind].first + 1;
}

mu::Str lesson_status_text(const World& world, const Lesson& self) {
	const auto& lesson = LESSONS[(int) self.kind];
	const auto last = self.kind == LessonKind::STALL && !world.is_realistic ? LessonStep::RECOVER : lesson.last;
	const int step = lesson_step_number(self);
	return step < 1 ? mu::str_format("{}  ONCE MORE", lesson.title) // around the runway
		: mu::str_format("{}  STEP {}/{}", lesson.title, step, (int) last - (int) lesson.first + 1);
}

void lesson_draw(World& world, const Lesson& self, const HudPen& pen) {
	if (self.step < LessonStep::BESIDE || self.step > LessonStep::LAND) {
		return; // straight ahead
	}
	const auto target = lesson_target(self);
	if (self.step != LessonStep::LAND) {
		way_ring_draw(world, pen, target, RING_RADIUS);
	}
	way_arrow_draw(world, pen, target, mu::str_tmpf("{:.1f} KM", glm::distance(target, world.camera.position) / 1000));
}
