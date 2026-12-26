#include "lesson.h"

#include "world.h"

constexpr float FEET = 0.3048f; // in metres

// shortcut: all of these and the limits in _text() are tried with a CESSNA_172R and hands made up by tests. Change them when beginners get lost
constexpr float ALTITUDE = 150, RUNWAY_MIN = 1000; // m
constexpr float RING_RADIUS = 80; // m, to look at
constexpr float LEAN = 20; // degrees in a turn. More costs a beginner too much height
constexpr double SETTLE = 1.5; // seconds after the nose has moved, until the aircraft flies on as it does then
constexpr float FLARE = 0.35f, TOUCHDOWN_SLOPE = -0.025f; // m above the runway for each m/s, from there on it comes down like that
constexpr float CRUISE = 2, APPROACH = 1.45f, LIFT_OFF = 1.2f, SLOW = 1.15f; // times the stall speed with the flaps as they are

///////////////////////////// the way /////////////////////////////

// m along the runway from the touchdown, and to its right
static glm::vec2 _on_runway(const Runway& self, const glm::vec3& pos) {
	const auto way = pos - self.touchdown;
	return {glm::dot(way, self.dir), glm::dot(way, glm::vec3{self.dir.z, 0, -self.dir.x})};
}

bool lesson_prepare(const World& world, Lesson& self, const Aircraft& player) {
	self = {};
	const auto front = aircraft_angles(player).front;
	const auto& runways = world.airports.runways;
	const auto it = std::find_if(runways.begin(), runways.end(), [&](const Runway& runway) { // that it stands on
		const auto place = _on_runway(runway, player.translation);
		return runway.after >= RUNWAY_MIN && glm::dot(runway.dir, front) > 0.9f && runway.touchdown.y - player.translation.y < 10
			&& std::abs(place.y) < runway.width && std::abs(place.x) < RUNWAY_MIN;
	});
	if (it == runways.end()) {
		return false;
	}
	self.runway = *it;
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
	const float ahead = _on_runway(self.runway, player.translation).x;
	const auto to_target = lesson_target(self) - player.translation;
	const float distance = glm::length(glm::vec2{to_target.x, to_target.z});
	const float ahead_of_nose = to_target.x * player.velocity.x + to_target.z * player.velocity.z;
	const bool is_beside = ahead_of_nose < 0.35f * distance * glm::length(glm::vec2{player.velocity.x, player.velocity.z}); // or behind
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
	case LessonStep::LAND:     return aircraft_on_ground(player) ? LessonStep::STOP : ahead > self.runway.after ? LessonStep::CLIMB : self.step;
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
	return self.runway.touchdown + (ahead + std::max(-ahead / 2, 300.0f)) * self.runway.dir - pos;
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

static mu::Str _text(const World& world, Lesson& self, const Aircraft& player) {
	constexpr float KNOTS = 3600.0f / NAUTICAL_MILE; // in a m/s
	const auto more_power = _by(world, "THROTTLEUP", "RIGHT SLIDER"), less_power = _by(world, "THROTTLEDOWN", "RIGHT SLIDER");
	const auto nose_how = aircraft_on_ground(player) ? Press::HOLD : Press::ONCE;
	const auto nose_up = _by(world, "ELEVATORUP", "LEFT CIRCLE DOWN", nose_how), nose_down = _by(world, "ELEVATORDOWN", "LEFT CIRCLE UP", nose_how);
	const auto roll = [&](bool right, Press press = Press::TAP) {
		return mu::str_format("ROLL {}{}", right ? "RIGHT" : "LEFT", _by(world, right ? "AILERONRIGHT" : "AILERONLEFT", "LEFT CIRCLE", press));
	};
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
		return slope < 0.03f ? mu::str_format("LIFT THE NOSE A LITTLE{}", nose_up) : mu::Str("LET GO, IT GOES ON CLIMBING");
	}
	if (self.step == LessonStep::STOP) {
		return controls.throttle > 0.05f ? mu::str_format("POWER OFF{}", less_power)
			: !controls.wheel_brake ? mu::str_format("BRAKE{}", _by(world, "SPOILERBRAKE", "BRAKE")) : mu::Str("WELL DONE, WAIT UNTIL YOU STAND");
	}
	const bool climbs = self.step == LessonStep::CLIMB, lands = self.step == LessonStep::LAND;
	const bool touches = lands && height < FLARE * speed;
	if (touches && controls.throttle > 0.05f) {
		return mu::str_format("POWER OFF{}", less_power);
	}
	if (speed < SLOW * stall && !touches) {
		return controls.throttle < 0.9f ? mu::str_format("TOO SLOW, FULL POWER{}", more_power) : mu::str_format("TOO SLOW, LOWER THE NOSE{}", _by(world, "ELEVATORDOWN", "LEFT CIRCLE UP", Press::TAP));
	}

	const auto gear = _by(world, "LANDINGGEAR", "GEAR");
	const char* target = lands ? "RUNWAY" : "RING";

	// roll for the direction. All of these begin to ask when it's off now and soon, and end when it will be right soon: one needs a moment
	// to let go of a key
	const float bank = attitude_from_orientation(player.orientation).bank; // to the right
	const float bank_soon = bank + glm::degrees(0.5f * player.angular_velocity.z);
	const float angle = climbs || touches ? 0 : glm::degrees(std::remainder(heading_of(_way_ahead(self, player.translation)) - heading_of(player.velocity), RADIANS_MAX));
	const float turning = glm::degrees(GRAVITY * std::tan(glm::radians(bank)) / speed); // degrees/s to the right
	if (std::abs(bank) > (lands ? 25 : 40)) {
		return mu::str_format("TOO STEEP, {}", roll(bank < 0, Press::HOLD)); // the outer wing pulls further, taps don't stop it
	}
	const float to_turn = angle - 3 * turning; // three seconds until the wings are level
	const float side = angle > 0 ? 1 : -1;
	const bool is_far = std::abs(angle) > (lands ? 4 : 12) && to_turn * angle > 0;
	const float lean = glm::clamp(std::abs(angle), 6.0f, LEAN), level = self.levels ? 2 : lands ? 5 : 12;
	self.rolls = is_far && side * bank_soon < (self.rolls ? lean : lean / 2) && (self.rolls || side * bank < lean / 2);
	self.levels = !is_far && bank * bank_soon > 0 && std::min(std::abs(bank), std::abs(bank_soon)) > level;
	// the nose for the height
	const float wanted = lands ? std::max(-_on_runway(self.runway, player.translation).x, 0.0f) * std::tan(self.runway.glide) : self.altitude;
	const float path = touches ? TOUCHDOWN_SLOPE : lands ? -std::tan(self.runway.glide) : 0;
	const float wanted_slope = touches ? path
		: climbs ? glm::clamp(slope, 0.04f, std::max(0.04f, 0.2f * (speed / stall - LIFT_OFF))) // the slower the less steep
		: path + glm::clamp((wanted - height) / (10 * speed), -0.05f, 0.05f);
	const float too_low = wanted_slope - slope, too_low_soon = too_low + 3 * player.acceleration.y / speed;
	const float too_much = touches ? 0.015f : lands ? 0.03f : 0.04f;
	if (self.nose != 0) {
		self.nose_time = world.sim.time;
		self.nose = self.nose * too_low_soon < too_much / 4 ? 0 : self.nose;
	} else if (touches || world.sim.time > self.nose_time + SETTLE) {
		self.nose = std::min(too_low, too_low_soon) > too_much ? 1 : std::max(too_low, too_low_soon) < -too_much ? -1 : 0;
	}
	constexpr float LOW = 25; // m
	const bool is_low = !climbs && !lands && height < wanted - LOW;
	const bool nose_first = self.nose > 0 && (too_low > 0.1f || is_low); // before the direction
	if (self.rolls && !nose_first) {
		return mu::str_format("{} TO THE {}", roll(angle > 0), target);
	}
	if (self.levels && !nose_first) {
		return mu::str_format("WINGS LEVEL, {}", roll(bank < 0));
	}
	if (self.nose != 0) {
		constexpr float FAR = 50; // m
		return mu::str_format("{}{} THE NOSE A LITTLE{}", height > wanted + FAR ? "TOO HIGH, " : height < wanted - FAR && !climbs ? "TOO LOW, " : "",
			self.nose > 0 ? "LIFT" : "LOWER", self.nose > 0 ? nose_up : nose_down);
	}

	if (touches) {
		return "GOOD, WAIT FOR THE WHEELS TO TOUCH";
	}
	if (player.has.retractable_gear && (controls.gear.command > 0) == (self.step <= LessonStep::BESIDE)) {
		return mu::str_format("GEAR {}{}", controls.gear.command > 0 ? "UP" : "DOWN", gear);
	}

	// the power for the speed
	const float needed = climbs ? 1 : _throttle_for(player, self.drag, air_density, (self.step == LessonStep::BESIDE ? CRUISE : APPROACH) * stall, wanted_slope);
	if (self.power == 0 && std::abs(needed - controls.throttle) > 0.12f) {
		self.power = needed > controls.throttle ? 1 : -1;
		self.throttle = std::round(needed * 20) / 20;
	} else if (self.power * (self.throttle - controls.throttle) < 0.02f) {
		self.power = 0;
	}
	if (self.power != 0) {
		return mu::str_format("{} POWER{} TO {:.0f}%, NOW {:.0f}%", self.power > 0 ? "MORE" : "LESS", self.power > 0 ? more_power : less_power,
			100 * self.throttle, 100 * controls.throttle);
	}
	if ((player.cl_consts.by_flap > 0 || player.cd_consts.by_flap > 0) && controls.flap.command == 0 && self.step > LessonStep::BESIDE) {
		const auto all = _by(world, "FLAP", "FLAPS"), step = _by(world, "FLAPDOWN", ""); // key files have one or the other
		return mu::str_format("FLAPS DOWN{}", all.empty() ? step : all);
	}
	return climbs ? mu::str_format("GOOD, CLIMB TO {} FT", feet)
		: lands ? mu::Str("GOOD, GO DOWN TO THE BEGINNING OF THE RUNWAY")
		: is_far ? mu::Str("GOOD, TURN UNTIL YOU SEE THE RING AHEAD")
		: mu::Str("GOOD, FLY TO THE RING");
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
	const auto step = _next_step(self, player);
	const bool is_new = step != self.step;
	self.drag = glm::mix(self.drag, player.forces.drag, (float) SIM_DT / 3); // of some seconds, whoever pulls has more for a moment
	if (is_new) {
		self.step = step;
		self.nose = self.power = 0;
	}
	if (const auto text = _text(world, self, player); text != self.text) {
		_tell(world, self, text, is_new);
	}
}

void lesson_end(World& world, Lesson& self) {
	_tell(world, self, "", false);
}

///////////////////////////// show it /////////////////////////////

mu::Str lesson_status_text(const Lesson& self) {
	return mu::str_format("FIRST FLIGHT  STEP {}/{}", (int) self.step + 1, (int) LessonStep::COUNT);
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
