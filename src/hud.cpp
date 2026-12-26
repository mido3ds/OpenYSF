#include "hud.h"

#include "hud_pen.h"
#include "radar.h"
#include "world.h"

bool hud_panel_in_view(const World& world) {
	const auto& camera = world.camera;
	if (camera.aircraft == nullptr || !camera.aircraft->panel.exists || !world.settings.hud.panel) {
		return false;
	}
	return camera_eye_in_cockpit(camera) && (camera.mode != CameraMode::Cockpit || camera.aircraft->panel.in_cockpit);
}

float hud_panel_fovy(const World& world) {
	const auto& aircraft = *world.camera.aircraft;
	const auto& panel = aircraft.panel;
	const float normal = std::tan(world.projection.fovy / 2);
	if (!panel.in_aircraft) {
		return world.projection.fovy;
	}

	glm::vec3 pos = aircraft.cockpit_pos, angles = aircraft.cockpit_angles;
	if (world.camera.mode == CameraMode::EXCAMERA) {
		const auto& excamera = aircraft.excameras[world.camera.camera_index];
		pos = excamera.pos;
		angles = excamera.angles;
	}
	const auto to_eye = glm::inverse(transformation_matrix(pos, angles)) * panel.transformation;

	// ISPNLPOS, ISPNLSCL and SCRNCNTR of most aircraft put the lowest gauge to the bottom of a picture that is 90 degrees high
	constexpr float TAN_MAX = 1;
	float tangent = normal;
	const auto& center = world.projection.center;
	for (const auto& gauge : panel.gauges) {
		for (const auto& corner : {gauge.min, gauge.max}) {
			const glm::vec3 eye = to_eye * glm::vec4{corner, 0, 1};
			if (eye.z < 0.01f) {
				continue;
			}
			const float x = eye.x / eye.z / world.projection.aspect, y = -eye.y / eye.z;
			tangent = std::max({tangent, x > 0 ? x / (1 - center.x) : -x / (1 + center.x), y > 0 ? y / (1 - center.y) : -y / (1 + center.y)});
		}
	}
	return 2 * std::atan(std::isfinite(tangent) ? std::min(tangent, std::max(TAN_MAX, normal)) : TAN_MAX);
}

HudShown hud_shown(const World& world) {
	const auto& settings = world.settings.hud;
	const auto& camera = world.camera;
	if (camera.aircraft == nullptr || !camera.aircraft->visible || !settings.enabled) {
		return {};
	}
	const auto& aircraft = *camera.aircraft;
	const bool panel = hud_panel_in_view(world);

	if (camera.mode == CameraMode::Cockpit) {
		// CKPITHUD TRUE  #HUD in the cockpit, although there is a panel
		const bool hud = !panel || aircraft.panel.with_hud || datmap_get_bool(aircraft.dat, "CKPITHUD", false);
		return HudShown { .hud = hud, .panel = panel, .on_glass = true };
	}
	if (camera_eye_in_cockpit(camera)) {
		return HudShown { .hud = camera_shows_hud(camera) && (!panel || aircraft.panel.with_hud), .panel = panel };
	}
	// "Always show HUD", "even when you are looking at your airplane from the outside"
	const bool is_lesson = world.mode.is_running && world.mode.settings.kind == ModeKind::LESSON; // it speaks of speed, height and power
	return HudShown { .hud = (settings.always || is_lesson) && camera_shows_hud(camera) };
}

///////////////////////////// parts /////////////////////////////

// red, and as visible as the rest
static HudPen _warning(const HudPen& pen) {
	return pen_with(pen, {1, 0.2f, 0.2f, pen.color.a});
}

// The HUD of one frame. All places are in halves of the height of the picture, from where the nose points to.
struct Hud {
	HudPen pen;
	const World& world;
	const Aircraft& aircraft;
	const FlightData& data;
	glm::mat3 to_eye; // from directions in the aircraft to {right, down, front} of the pilot who looks straight ahead
	float focus;      // that far away is the plane of the HUD
	bool has_panel;   // below it, with a compass
};

// where the pilot sees what is in that direction of the aircraft, empty if it's behind
static std::optional<glm::vec2> _direction_on_hud(const Hud& self, const glm::vec3& direction) {
	const auto eye = self.to_eye * direction;
	if (eye.z < 0.01f * glm::length(eye)) {
		return {};
	}
	return glm::vec2{eye.x, -eye.y} / eye.z * self.focus;
}

// a direction of the world from degrees, in the aircraft as it is drawn
static std::optional<glm::vec2> _angles_on_hud(const Hud& self, const glm::mat3& to_aircraft, float heading, float pitch) {
	const float h = glm::radians(heading), p = glm::radians(pitch);
	return _direction_on_hud(self, to_aircraft * glm::vec3{std::sin(h) * std::cos(p), -std::sin(p), std::cos(h) * std::cos(p)});
}

// The part of the HUD around the nose. Tapes and lists are around it.
constexpr float LADDER_RADIUS = 0.5f;

// how much of the way from a, which is inside, to b is inside of the ladder
static float _part_inside_ladder(glm::vec2 a, glm::vec2 b) {
	const auto along = b - a;
	const float aa = glm::dot(along, along), half_b = glm::dot(a, along), c = glm::dot(a, a) - LADDER_RADIUS * LADDER_RADIUS;
	return aa > 0 ? std::min((-half_b + std::sqrt(half_b * half_b - aa * c)) / aa, 1.0f) : 1;
}

static void _pitch_ladder(const Hud& self, float text) {
	const auto pose = aircraft_pose_shown(self.world, self.aircraft);
	const auto to_aircraft = glm::transpose(glm::mat3_cast(pose.orientation));
	const float heading = attitude_from_orientation(pose.orientation).heading;

	for (int pitch = -85; pitch <= 85; pitch += 5) {
		const float half_width = (pitch == 0 ? 12 : 6) / std::cos(glm::radians((float) pitch)); // degrees of heading
		const float gap = half_width * 0.3f;
		for (const float side : {-1, 1}) {
			const auto inner = _angles_on_hud(self, to_aircraft, heading + side * gap, pitch);
			auto outer = _angles_on_hud(self, to_aircraft, heading + side * std::min(half_width, 80.0f), pitch);
			if (!inner || !outer || glm::length(*inner) > LADDER_RADIUS) {
				continue;
			}
			outer = glm::mix(*inner, *outer, _part_inside_ladder(*inner, *outer));
			if (pitch < 0) { // dashed below the horizon
				for (int i = 0; i < 3; i++) {
					pen_line(self.pen, glm::mix(*inner, *outer, i * 0.4f), glm::mix(*inner, *outer, i * 0.4f + 0.2f));
				}
			} else {
				pen_line(self.pen, *inner, *outer);
			}
			pen_text(self.pen, mu::str_tmpf("{}", pitch), *outer + glm::vec2{side * text * 0.4f, -text / 2}, text,
				side < 0 ? PenAlign::RIGHT : PenAlign::LEFT);
		}
	}
}

static void _velocity_vector(const Hud& self) {
	const auto p = _direction_on_hud(self, self.data.direction);
	if (!self.world.instruments.velocity_vector || !p || glm::length(*p) > LADDER_RADIUS) {
		return;
	}
	constexpr float R = 0.022f;
	pen_arc(self.pen, *p, R);
	pen_line(self.pen, *p - glm::vec2{R, 0}, *p - glm::vec2{3 * R, 0});
	pen_line(self.pen, *p + glm::vec2{R, 0}, *p + glm::vec2{3 * R, 0});
	pen_line(self.pen, *p + glm::vec2{0, R}, *p + glm::vec2{0, 2 * R});
}

static void _bank_scale(const Hud& self, glm::vec2 center, float radius) {
	for (const float degrees : {-60, -45, -30, -20, -10, 0, 10, 20, 30, 45, 60}) {
		const float length = degrees == 0 || std::abs(degrees) == 30 || std::abs(degrees) == 60 ? 0.05f : 0.03f;
		pen_line(self.pen, on_dial(center, radius, glm::radians(degrees)), on_dial(center, radius + length, glm::radians(degrees)));
	}
	const float bank = glm::radians(clamp(self.data.bank, -65.0f, 65.0f));
	const auto tip = on_dial(center, radius - 0.005f, bank);
	const auto left = on_dial(center, radius - 0.04f, bank - 0.03f), right = on_dial(center, radius - 0.04f, bank + 0.03f);
	pen_line(self.pen, tip, left);
	pen_line(self.pen, left, right);
	pen_line(self.pen, right, tip);
}

struct Tape {
	float x, y_min, y_max;
	float side;       // -1: ticks and numbers are left of the line, 1: right
	float scale;      // of the value for a unit of height
	float tick;       // of the value
	int label_every;  // so many ticks
	float text;
	int digits;       // that have a place in the box
	bool below_zero;
};

static void _tape(const HudPen& pen, const Tape& self, float value) {
	if (!(std::abs(value) < 1e6f)) { // or NaN. Floats have no room for the ticks of bigger ones.
		return;
	}
	const float middle = (self.y_min + self.y_max) / 2, half = (self.y_max - self.y_min) / 2;
	const auto align = self.side < 0 ? PenAlign::RIGHT : PenAlign::LEFT;
	const float box = self.text * 0.85f;
	pen_line(pen, {self.x, self.y_min}, {self.x, self.y_max});

	const int64_t first = std::ceil((value - half * self.scale) / self.tick);
	for (int64_t i = first; i * self.tick <= value + half * self.scale; i++) {
		const float y = middle + (i * self.tick - value) / self.scale;
		if ((i < 0 && !self.below_zero) || std::abs(y - middle) < box) {
			continue;
		}
		const bool labelled = i % self.label_every == 0;
		pen_line(pen, {self.x, y}, {self.x + self.side * (labelled ? 0.04f : 0.02f), y});
		if (labelled && std::abs(y - middle) > box + self.text * 0.6f && std::abs(y - middle) < half - self.text * 0.4f) {
			pen_text(pen, mu::str_tmpf("{:.0f}", i * self.tick), {self.x + self.side * 0.055f, y - self.text / 2}, self.text, align);
		}
	}

	// the value itself, in a box with an arrow
	const float x = self.x + self.side * 0.03f, width = self.side * (self.digits * self.text * 0.92f + 0.02f);
	const glm::vec2 corners[] {{self.x, middle}, {x, middle + box}, {x + width, middle + box}, {x + width, middle - box}, {x, middle - box}};
	for (int i = 0; i < 5; i++) {
		pen_line(pen, corners[i], corners[(i+1) % 5]);
	}
	pen_text(pen, mu::str_tmpf("{:.0f}", value), {x + self.side * 0.015f, middle - self.text / 2}, self.text, align);
}

// thousands or hundreds of ft/min
static void _climb_scale(const HudPen& pen, float x, float y_min, float y_max, float range, float unit, float text, float value) {
	const float middle = (y_min + y_max) / 2, half = (y_max - y_min) / 2;
	pen_line(pen, {x, y_min}, {x, y_max});
	constexpr int TICKS = 5;
	for (int i = -TICKS; i <= TICKS; i++) {
		const float y = middle + half * i / TICKS;
		pen_line(pen, {x, y}, {x + 0.025f, y});
		if (i == 0 || std::abs(i) == TICKS) {
			pen_text(pen, mu::str_tmpf("{:.0f}", range * std::abs(i) / TICKS / unit), {x + 0.04f, y - text / 2}, text);
		}
	}
	const float y = middle + half * clamp(value / range, -1.0f, 1.0f);
	pen_line(pen, {x, y}, {x - 0.035f, y + 0.02f});
	pen_line(pen, {x - 0.035f, y + 0.02f}, {x - 0.035f, y - 0.02f});
	pen_line(pen, {x - 0.035f, y - 0.02f}, {x, y});
}

static void _bar(const HudPen& pen, glm::vec2 min, glm::vec2 max, float value, mu::StrView name, float text) {
	pen_rect(pen, min, max);
	pen_fill_rect(pen, min, {max.x, glm::mix(min.y, max.y, clamp(value, 0.0f, 1.0f))});
	pen_text(pen, name, {(min.x + max.x) / 2, min.y - text * 1.4f}, text, PenAlign::CENTER);
}

// the stick is a cross in the square, and pedals move the line below it
static void _control_positions(const Hud& self, glm::vec2 min, glm::vec2 max) {
	const auto& controls = self.aircraft.controls;
	const auto& pen = self.pen;
	const auto middle = (min + max) / 2.0f, half = (max - min) / 2.0f;
	pen_rect(pen, min, max);
	pen_line(pen, {middle.x, min.y}, {middle.x, max.y});
	pen_line(pen, {min.x, middle.y}, {max.x, middle.y});
	const auto stick = middle + half * glm::vec2{controls.aileron, controls.elevator}; // forward is up
	pen_arc(pen, stick, 0.015f);
	const float trim = middle.y + half.y * controls.trim;
	pen_line(pen, {max.x, trim}, {max.x + 0.03f, trim});
	const float y = min.y - 0.03f, rudder = middle.x + half.x * controls.rudder;
	pen_line(pen, {min.x, y}, {max.x, y});
	pen_line(pen, {rudder, y - 0.018f}, {rudder, y + 0.018f});
}

// returns how far to the right it goes
static float _ammunition(const Hud& self, const WeaponsShown& weapons, glm::vec2 p, float text) {
	float right = p.x;
	for (const auto& item : weapons.items) {
		// the names stay in a column
		const auto line = item.selected ? mu::str_tmpf(">>{}:{}<<", item.name, item.count) : mu::str_tmpf("  {}:{}", item.name, item.count);
		pen_text(self.pen, line, p, text);
		right = std::max(right, p.x + pen_text_width(line, text));
		p.y -= text * 1.35f;
	}
	return right;
}

// what NAV1, or NAV2 if that isn't one, receives of an ILS
static void _ils_needles(const Hud& self, float text) {
	for (const auto source : {NavSource::NAV1, NavSource::NAV2}) {
		const auto station = nav_station_tuned(self.world, source);
		const auto reading = nav_reading_tuned(self.world, source);
		if (!station || station->kind != NavKind::ILS || !reading.received) {
			continue;
		}
		constexpr float SIZE = 0.3f; // of the whole scale to one side
		const float x = reading.deviation * SIZE;
		pen_line(self.pen, {x, -SIZE}, {x, SIZE});
		pen_label(self.pen, mu::str_tmpf("LOC[{:03}DEG]", nav_compass_degrees(self.world, reading.course)), {x, SIZE + text * 0.4f}, text, PenAlign::CENTER);
		if (reading.glide_slope) {
			const float y = *reading.glide_slope * SIZE;
			pen_line(self.pen, {-SIZE, y}, {SIZE, y});
			pen_label(self.pen, "GS", {-SIZE - text * 0.4f, y - text / 2}, text, PenAlign::RIGHT);
		}
		if (reading.distance) {
			pen_label(self.pen, mu::str_tmpf("DME {:.1f}", *reading.distance), {x, SIZE + text * 1.8f}, text, PenAlign::CENTER);
		}
		return;
	}
}

static void _target_and_gunsight(const Hud& self, const WeaponsShown& weapons, float text) {
	constexpr float CROSS = 0.02f;
	if (const auto nose = _direction_on_hud(self, {0, 0, 1})) {
		pen_line(self.pen, *nose - glm::vec2{CROSS, 0}, *nose + glm::vec2{CROSS, 0});
		pen_line(self.pen, *nose - glm::vec2{0, CROSS}, *nose + glm::vec2{0, CROSS});
	}
	if (!weapons.target) {
		return;
	}

	const auto pose = aircraft_pose_shown(self.world, self.aircraft);
	const auto to_aircraft = glm::inverse(pose.orientation);
	const auto eye = pose.translation + pose.orientation * self.aircraft.cockpit_pos;
	const float distance = glm::distance(weapons.target->pos, eye);
	const auto p = _direction_on_hud(self, to_aircraft * (weapons.target->pos - eye));
	if (p && glm::length(*p) < 0.9f) { // target designator box
		constexpr float HALF = 0.045f;
		pen_rect(self.pen, *p - HALF, *p + HALF);
		pen_label(self.pen, weapons.target->name, {p->x, p->y - HALF - text * 1.4f}, text, PenAlign::CENTER);
		pen_label(self.pen, mu::str_tmpf("{:.1f}NM", distance / NAUTICAL_MILE), {p->x, p->y - HALF - text * 3.0f}, text, PenAlign::CENTER);
	} else { // which way to turn
		const auto to = to_aircraft * (weapons.target->pos - eye);
		const float angle = std::atan2(to.x, -to.y);
		pen_line(self.pen, on_dial({}, 0.06f, angle), on_dial({}, 0.2f, angle));
	}

	constexpr float GUN_RANGE = 3000; // metres
	if (self.world.settings.hud.gunsight && weapons.bullet_speed > 0 && distance < GUN_RANGE) {
		// seen from the aircraft, because rounds have its speed too
		if (glm::vec3 lead; intercept_point(eye, weapons.bullet_speed, weapons.target->pos, weapons.target->velocity - self.aircraft.velocity, lead)) {
			const auto aim = _direction_on_hud(self, to_aircraft * (lead - eye));
			if (aim && glm::length(*aim) < 0.9f) {
				pen_arc(self.pen, *aim, 0.04f);
				pen_fill_arc(self.pen, *aim, 0.006f);
			}
		}
	}
}

// For a moment around p, where the user aims at: four lines for a hit, an X for what is destroyed.
static void _hit_marker(const HudPen& pen, const World& world, glm::vec2 p) {
	const auto& instruments = world.instruments;
	const bool is_kill = instruments.kill_steps > 0;
	if ((!is_kill && instruments.hit_steps == 0) || world.replay.is_on) {
		return;
	}
	const auto mark = is_kill ? _warning(pen) : pen_with(pen, {1, 1, 1, pen.color.a});
	const float from = is_kill ? 0.015f : 0.05f, to = is_kill ? 0.1f : 0.085f;
	for (const auto corner : {glm::vec2{1, 1}, glm::vec2{1, -1}, glm::vec2{-1, 1}, glm::vec2{-1, -1}}) {
		pen_line(mark, p + from * corner, p + to * corner);
	}
}

// the heading, and below it what is around
static void _rose(const HudPen& pen, const World& world, const FlightData& data, glm::vec2 center, float radius, float text) {
	constexpr const char* NAMES[] {"N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33"};
	pen_arc(pen, center, radius);
	for (int i = 0; i < 36; i++) {
		const float angle = glm::radians(i * 10 - data.heading);
		pen_line(pen, on_dial(center, radius, angle), on_dial(center, radius * (i % 3 ? 0.93f : 0.86f), angle));
		if (i % 3 == 0) {
			pen_text(pen, NAMES[i / 3], on_dial(center, radius * 0.7f, angle) - glm::vec2{0, text * 0.4f}, text * 0.8f, PenAlign::CENTER);
		}
	}
	const float bug = glm::radians(world.instruments.heading_bug - data.heading);
	pen_fill_triangle(pen, on_dial(center, radius, bug), on_dial(center, radius * 1.12f, bug - 0.08f), on_dial(center, radius * 1.12f, bug + 0.08f));
	const int heading = mod((int) std::lround(data.heading), 360);
	pen_text(pen, mu::str_tmpf("{:03}", heading ? heading : 360), {0, center.y + radius * 1.2f}, text, PenAlign::CENTER);
}

// letters of the HUD would cover the gauge
static bool _is_on_panel(const Hud& self, GaugeKind kind) {
	return self.has_panel && instrument_panel_has(self.aircraft.panel, kind);
}

static mu::StrView _device_state(const ControlDevice& device, mu::StrView on, mu::StrView off) {
	return device.actual >= 1 ? on : device.actual <= 0 ? off : "MOVE";
}

///////////////////////////// layouts /////////////////////////////

// Both return where the list of weapons ends.
static float _standard_hud(const Hud& self, const WeaponsShown& weapons) {
	const auto& [pen, world, aircraft, data, _to_eye, _focus, has_panel] = self;
	const auto& controls = aircraft.controls;
	constexpr float TEXT = 0.045f;

	const float weapons_right = _ammunition(self, weapons, {-1.22f, 0.90f}, TEXT);
	_bank_scale(self, {0, -0.1f}, 0.66f);
	_pitch_ladder(self, TEXT * 0.85f);

	const Tape airspeed { .x = -0.70f, .y_min = -0.35f, .y_max = 0.45f, .side = -1, .scale = 100, .tick = 5, .label_every = 2, .text = TEXT, .digits = 4 };
	_tape(pen, airspeed, data.airspeed);
	const Tape altitude { .x = 0.70f, .y_min = -0.35f, .y_max = 0.45f, .side = 1, .scale = 1000, .tick = 50, .label_every = 2, .text = TEXT, .digits = 5, .below_zero = true };
	_tape(pen, altitude, data.altitude);
	_climb_scale(pen, 1.10f, -0.35f, 0.45f, 5000, 1000, TEXT, data.vertical_speed);
	pen_text(pen, mu::str_tmpf("{:+.0f}", std::round(data.vertical_speed) + 0.0f), {1.24f, -0.44f}, TEXT, PenAlign::RIGHT);

	pen_text(pen, mu::str_tmpf("{:.2f}M", data.mach), {-1.22f, 0.12f}, TEXT);
	pen_text(pen, mu::str_tmpf("{:.1f}G", data.load), {-1.22f, 0.05f}, TEXT);

	_bar(pen, {-1.16f, -0.80f}, {-1.10f, -0.42f}, data.throttle, "THR", TEXT * 0.8f);
	_bar(pen, {-1.00f, -0.80f}, {-0.94f, -0.42f}, data.fuel, "FUEL", TEXT * 0.8f);
	pen_text(pen, mu::str_tmpf("{:.0f}%", 100 * data.fuel), {-0.97f, -0.42f + TEXT * 0.4f}, TEXT * 0.8f, PenAlign::CENTER);
	pen_text(pen, aircraft_burner_is_lit(aircraft) ? "AB" : mu::str_tmpf("{:.0f}%", 100 * data.throttle), {-1.13f, -0.42f + TEXT * 0.4f}, TEXT * 0.8f, PenAlign::CENTER);
	_control_positions(self, {-0.89f, -0.79f}, {-0.65f, -0.55f}); // left of panels

	if (!has_panel) {
		_rose(pen, world, data, {0, -0.72f}, 0.2f, TEXT);
	}

	// devices
	constexpr float RADIO_ALTITUDE_MAX = 2500; // ft, radio altimeters don't measure more
	if (data.radio_altitude < RADIO_ALTITUDE_MAX) {
		pen_text(pen, mu::str_tmpf("RA {:.0f}", data.radio_altitude), {1.24f, 0.49f}, TEXT, PenAlign::RIGHT); // panels are below the tape, the radar above it
	}
	if (!_is_on_panel(self, GaugeKind::GEAR)) {
		pen_text(pen, mu::str_tmpf("GEAR {}", _device_state(controls.gear, "DOWN", "UP")), {0.54f, -0.52f}, TEXT);
	}
	if (!_is_on_panel(self, GaugeKind::BRAKE)) {
		pen_text(controls.wheel_brake ? _warning(pen) : pen, controls.wheel_brake ? "BRK ON" : "BRK OFF", {0.54f, -0.60f}, TEXT);
	}
	_bar(pen, {1.02f, -0.64f}, {1.07f, -0.49f}, controls.flap.actual, "FLP", TEXT * 0.8f);
	_bar(pen, {1.16f, -0.64f}, {1.21f, -0.49f}, controls.spoiler.actual, "SPL", TEXT * 0.8f);
	return weapons_right;
}

static float _simple_hud(const Hud& self, const WeaponsShown& weapons) {
	const auto& [pen, world, aircraft, data, _to_eye, _focus, has_panel] = self;
	const auto& controls = aircraft.controls;
	constexpr float TEXT = 0.07f;

	const float weapons_right = _ammunition(self, weapons, {-1.22f, 0.90f}, 0.045f); // longer ones would touch the heading and messages
	_bank_scale(self, {0, -0.1f}, 0.66f);
	_pitch_ladder(self, TEXT * 0.8f);

	// heading, as "09" for 90 degrees
	constexpr float HALF = 0.34f, DEGREE = HALF / 15, Y = 0.64f;
	pen_line(pen, {-HALF, Y}, {HALF, Y});
	for (int i = std::ceil((data.heading - 15) / 5); i * 5 <= data.heading + 15; i++) {
		const float x = (i * 5 - data.heading) * DEGREE;
		pen_line(pen, {x, Y}, {x, Y + (i % 2 ? 0.02f : 0.04f)});
		if (i % 2 == 0) {
			const int tens = mod(i / 2, 36);
			pen_text(pen, mu::str_tmpf("{:02}", tens ? tens : 36), {x, Y + 0.055f}, TEXT * 0.8f, PenAlign::CENTER);
		}
	}
	pen_line(pen, {0, Y}, {-0.02f, Y - 0.03f});
	pen_line(pen, {0, Y}, {0.02f, Y - 0.03f});

	const Tape airspeed { .x = -0.62f, .y_min = -0.35f, .y_max = 0.45f, .side = -1, .scale = 125, .tick = 10, .label_every = 2, .text = TEXT, .digits = 4 };
	_tape(pen, airspeed, data.airspeed);
	const Tape altitude { .x = 0.62f, .y_min = -0.35f, .y_max = 0.45f, .side = 1, .scale = 1250, .tick = 100, .label_every = 2, .text = TEXT, .digits = 5, .below_zero = true };
	_tape(pen, altitude, data.altitude);
	_climb_scale(pen, 1.12f, -0.35f, 0.45f, 1500, 100, TEXT * 0.8f, data.vertical_speed);
	pen_text(pen, "CLIMB", {1.24f, -0.44f}, TEXT * 0.7f, PenAlign::RIGHT);

	pen_text(pen, mu::str_tmpf("{:.1f}M", data.mach), {-1.22f, 0.27f}, TEXT);
	pen_text(pen, mu::str_tmpf("{:.1f}G", data.load), {-1.22f, 0.16f}, TEXT);
	_bar(pen, {-1.16f, -0.72f}, {-1.08f, -0.42f}, data.throttle, "THR", TEXT * 0.7f);
	_control_positions(self, {-0.90f, -0.76f}, {-0.60f, -0.46f});
	pen_text(pen, mu::str_tmpf("FUEL:{:.2f}%", 100 * data.fuel), {-1.22f, -0.94f}, TEXT);

	if (!_is_on_panel(self, GaugeKind::GEAR)) {
		pen_text(pen, mu::str_tmpf("LDG:{}", _device_state(controls.gear, "DWN", "UP")), {0.62f, -0.53f}, TEXT);
	}
	if (!_is_on_panel(self, GaugeKind::BRAKE)) {
		pen_text(controls.wheel_brake ? _warning(pen) : pen, controls.wheel_brake ? "BRK:ON" : "BRK:OFF", {0.62f, -0.63f}, TEXT);
	}
	if (!_is_on_panel(self, GaugeKind::FLAP)) {
		pen_text(pen, mu::str_tmpf("FLP:{:.0f}", 100 * controls.flap.actual), {0.62f, -0.73f}, TEXT);
	}
	pen_text(pen, mu::str_tmpf("SPL:{:.0f}", 100 * controls.spoiler.actual), {0.62f, -0.83f}, TEXT);
	return weapons_right;
}

///////////////////////////// what is on the picture, with a HUD or a panel /////////////////////////////

static void _nav_gauges(const HudPen& pen, const World& world, const HudShown& shown, float y) {
	const auto& panel = world.camera.aircraft->panel;
	const std::pair<NavSource, bool> gauges[] {
		{NavSource::NAV1, instrument_panel_has(panel, GaugeKind::ILS) || instrument_panel_has(panel, GaugeKind::HSI)},
		{NavSource::NAV2, instrument_panel_has(panel, GaugeKind::VOR)},
		{NavSource::ADF, instrument_panel_has(panel, GaugeKind::ADF)},
	};
	constexpr float RADIUS = 0.13f;
	float x = world.settings.hud.simple ? -0.28f : 0.62f; // the simple HUD has nothing in the middle
	for (const auto& [source, on_panel] : gauges) {
		if (nav_station_tuned(world, source) && !(shown.panel && on_panel)) {
			gauge_nav_draw(pen_with(pen, {1, 1, 1, pen.color.a}), world, source, {x, y}, RADIUS);
			x += 2.15f * RADIUS;
		}
	}
}

constexpr float WARNINGS_Y = 0.465f, WARNINGS_TEXT = 0.08f;

// Side by side above what the pilot aims at and the menu, and below the messages. null if there is no reason.
static void _warnings(const HudPen& pen, std::initializer_list<const char*> names) {
	constexpr float TEXT = WARNINGS_TEXT, SPACE = TEXT;
	float width = -SPACE;
	for (const auto* name : names) {
		width += name ? pen_text_width(name, TEXT) + SPACE : 0;
	}
	glm::vec2 p {-width / 2, WARNINGS_Y};
	for (const auto* name : names) {
		if (name) {
			pen_label(pen, name, p, TEXT);
			p.x += pen_text_width(name, TEXT) + SPACE;
		}
	}
}

// Where the player has to look first, in any view: at the missile that comes, else at the nearest enemy. False if there is neither.
// The letters of the HUD name the locked one, so only others get a mark.
static bool _enemy_arrow(World& world, const HudPen& pen, const Aircraft& aircraft) {
	const auto miles = [&](const glm::vec3& pos) {
		const float distance = glm::distance(pos, aircraft.translation) / NAUTICAL_MILE;
		return distance < 9.95f ? mu::str_tmpf("{:.1f}NM", distance) : mu::str_tmpf("{:.0f}NM", distance); // short enough for the place beside the radar
	};
	if (const int missile = aircraft_missile_incoming(world, aircraft); missile != -1) {
		const auto& pos = world.projectiles[missile].position;
		way_arrow_draw(world, _warning(pen), pos, miles(pos));
		return true;
	}
	const auto enemy = radar_nearest_enemy(world, aircraft);
	glm::vec3 pos, velocity;
	if (enemy == 0 || !world_target_at(world, enemy, pos, velocity)) {
		return false;
	}
	way_arrow_draw(world, pen, pos, mu::str_tmpf("ENEMY {}", miles(pos)));
	if (enemy != aircraft.weapons.locked_target) {
		constexpr float SIZE = 0.018f; // of the distance, so it looks the same from anywhere
		const auto way = pos - world.camera.position;
		const auto right = normalize_or_zero(glm::cross(world.camera.front, world.camera.up));
		const float half = SIZE * glm::length(way) / world.projection.magnification;
		const auto mark = hud_pen_in_world(world, pen.color, way, right * half, world.camera.up * half);
		constexpr glm::vec2 CORNERS[] {{0, 1}, {1, 0}, {0, -1}, {-1, 0}, {0, 1}};
		for (int i = 0; i < 4; i++) {
			pen_line(mark, CORNERS[i], CORNERS[i + 1]);
		}
	}
	return true;
}

constexpr float MENU_TOP = 0.42f, MENU_TEXT = 0.05f, MENU_ROW = MENU_TEXT * 1.6f;

float hud_menu_bottom(const World& world) {
	const auto rows = menu_shown(world).rows.size();
	return rows == 0 ? MENU_TOP : MENU_TOP - MENU_ROW * (rows + 1) - MENU_TEXT;
}

static void _menu(const HudPen& pen, const Menu& menu) {
	constexpr float TEXT = MENU_TEXT, ROW = MENU_ROW, MARGIN = TEXT * 0.8f;
	float width = pen_text_width(menu.title, TEXT);
	for (const auto& row : menu.rows) {
		width = std::max(width, pen_text_width(row, TEXT));
	}
	const glm::vec2 top {-width / 2, MENU_TOP};
	const float height = ROW * (menu.rows.size() + 1);
	canvas_hud_layer_begin(*pen.canvas); // above the HUD
	pen_fill_rect(pen_with(pen, {0, 0, 0, 0.8f}), {top.x - MARGIN, top.y - height - MARGIN / 2}, {-top.x + MARGIN, top.y + MARGIN / 2});
	auto p = top - glm::vec2{0, TEXT * 1.2f};
	pen_text(pen, menu.title, p, TEXT);
	for (const auto& row : menu.rows) {
		p.y -= ROW;
		pen_text(pen, row, p, TEXT);
	}
}

constexpr glm::vec4 NOTE_COLOR {1, 1, 1, 0.95f};

// lines of messages from first on, that are not wider than that. A word that is longer has its own
static mu::Vec<mu::StrView> _message_lines(const mu::Vec<Message>& messages, size_t first, float width, float text) {
	mu::Vec<mu::StrView> lines(mu::memory::tmp());
	for (size_t i = first; i < messages.size(); i++) {
		for (mu::StrView rest = messages[i].text; !rest.empty();) {
			size_t end = rest.size();
			while (pen_text_width(rest.substr(0, end), text) > width) {
				const size_t space = rest.substr(0, end).rfind(' ');
				if (space == 0 || space == mu::StrView::npos) {
					break;
				}
				end = space;
			}
			lines.push_back(rest.substr(0, end));
			rest.remove_prefix(std::min(end + 1, rest.size()));
		}
	}
	return lines;
}

// What the player reads whatever he looks at, without an aircraft too. Damage and messages stay between left and right, in the middle
// if they can, and above the warnings: many are smaller, and the oldest ones go if that isn't enough.
static void _notes(World& world, float left, float right) {
	const auto pen = hud_pen_on_picture(world, NOTE_COLOR, hud_layout_scale(world));
	const auto line = [&](const HudPen& pen, mu::StrView line, float y, float text) {
		const float half = pen_text_width(line, text) / 2;
		pen_label(pen, line, {std::max(std::min(0.0f, right - half), left + half), y}, text, PenAlign::CENTER, 0.7f);
	};

	constexpr float DAMAGE_TEXT = 0.045f;
	if (const auto* aircraft = world.camera.aircraft; aircraft && world.settings.hud.enabled && aircraft->visible && aircraft->damage.taken > 0) {
		const auto parts = damage_parts_text(aircraft->damage);
		line(_warning(pen), mu::str_tmpf("DMG {:0.0f}% {}", std::min(100 * aircraft->damage.taken / aircraft->damage.strength, 100.0f),
			parts.empty() || aircraft->damage.destroyed ? damage_cause_name(aircraft->damage.cause) : parts), 0.88f, DAMAGE_TEXT);
	}

	constexpr float TOP = 0.855f, BOTTOM = WARNINGS_Y + 1.5f * WARNINGS_TEXT, ROW = 1.45f, SIZES[] {0.045f, 0.038f, 0.032f};
	const auto& messages = world.instruments.messages;
	const auto rows_max = [](float text) { return size_t(((TOP - BOTTOM) / text - 1) / ROW) + 1; };
	mu::Vec<mu::StrView> lines(mu::memory::tmp());
	float text = 0;
	for (size_t size = 0, first = 0; first < messages.size();) {
		text = SIZES[size];
		lines = _message_lines(messages, first, right - left, text);
		if (lines.size() <= rows_max(text)) {
			break;
		}
		if (size + 1 < std::size(SIZES)) {
			size++;
		} else if (++first == messages.size()) {
			lines.resize(rows_max(text)); // of the last message
		}
	}
	for (size_t i = 0; i < lines.size(); i++) {
		line(pen, lines[i], TOP - (1 + i * ROW) * text, text);
	}
	mode_draw(world, pen);
	if (const auto menu = menu_shown(world); !menu.rows.empty()) {
		_menu(pen, menu);
	}
}

namespace sys {

	void hud_prepare_render(World& world) {
		DEF_SYSTEM

		float notes_left = -1.22f, notes_right = 1.22f;
		if (world.camera.aircraft == nullptr) {
			if (world.vehicle.id != 0 && world.settings.hud.enabled) {
				const auto pen = hud_pen_on_picture(world, {HUD_COLORS[world.instruments.hud_color], 0.9f}, hud_layout_scale(world));
				vehicle_hud_draw(pen, world);
				_hit_marker(pen, world, {0, 0});
			}
			_notes(world, notes_left, notes_right);
			return;
		}
		const Aircraft& aircraft = *world.camera.aircraft;
		const auto& instruments = world.instruments;
		const auto shown = hud_shown(world);

		// the pilot sees less and less, the instruments too
		const float darkness = camera_eye_in_cockpit(world.camera) ? glm::smoothstep(0.3f, 1.0f, std::abs(instruments.strain)) : 0;
		const float alpha = 0.9f * (1 - darkness);
		const glm::vec4 color {HUD_COLORS[instruments.hud_color], alpha};

		const float fits = hud_layout_scale(world);
		const auto on_picture = hud_pen_on_picture(world, color, fits);
		bool sees_nose = false; // on the HUD

		if (shown.hud || shown.panel) {
			const auto data = flight_data(world, aircraft);
			const auto weapons = weapons_shown(world, aircraft);
			if (shown.panel) {
				instrument_panel_draw(world, aircraft, data, 1 - darkness);
			}
			if (shown.hud) {
				const float half_height = world.projection.magnification / world.mats.projection[1][1]; // of the picture, at a distance of 1
				const auto cockpit = shown.on_glass ? glm::mat3(transformation_matrix({}, aircraft.cockpit_angles)) : glm::mat3(1);

				// what the pilot looks at may be nearer to an edge of the picture
				const auto center = glm::abs(world.projection.center);
				const float scale = fits * (shown.on_glass ? 1 - std::max(center.x, center.y) : 1);
				auto pen = hud_pen_on_picture(world, color, scale);
				if (shown.on_glass) {
					const auto axes = glm::mat3_cast(aircraft_pose_shown(world, aircraft).orientation) * cockpit;
					pen = hud_pen_in_world(world, color, axes[2], axes[0] * half_height * scale, -axes[1] * half_height * scale);
				}
				const Hud hud { pen, world, aircraft, data, glm::transpose(cockpit), 1 / (half_height * scale), shown.panel };
				const float weapons_right = (world.settings.hud.simple ? _simple_hud : _standard_hud)(hud, weapons);
				notes_left = weapons_right * scale / fits + 0.05f;
				_velocity_vector(hud);
				_ils_needles(hud, 0.045f);
				_target_and_gunsight(hud, weapons, 0.04f);
				if (const auto nose = _direction_on_hud(hud, {0, 0, 1})) {
					const auto clip = pen.to_clip * glm::vec3{*nose, 1};
					sees_nose = clip.z > 0 && std::max(std::abs(clip.x), std::abs(clip.y)) < clip.z;
					if (sees_nose) {
						_hit_marker(pen, world, *nose);
					}
				}
			}

			_nav_gauges(on_picture, world, shown, shown.panel && !shown.hud ? -0.05f : -0.84f);
			radar_draw(on_picture, world, aircraft, weapons.radar_mode, {1.02f, 0.74f}, 0.22f);
			notes_right = 0.78f;

			_warnings(_warning(on_picture), {
				instruments.stall ? "STALL" : nullptr,
				aircraft.rotor.exists && aircraft.forces.buffet > 0.2f ? "VORTEX RING" : nullptr, // more throttle doesn't help, to fly forward does
				instruments.pull_up ? "PULL UP" : nullptr,
				aircraft_missile_incoming(world, aircraft) != -1 ? "MISSILE" : nullptr,
			});
		}

		if (!sees_nose && world.settings.hud.enabled) {
			_hit_marker(on_picture, world, {0, 0});
		}

		// the way to a gate is at the same place, mode_draw() shows it
		const auto kind = world.mode.settings.kind;
		const bool has_gates = world.mode.is_running && (kind == ModeKind::RACE || (kind == ModeKind::LESSON && world.mode.lesson.kind <= LessonKind::LANDING));
		if (has_gates || (world.settings.hud.enabled && aircraft.visible && !aircraft.damage.destroyed && _enemy_arrow(world, on_picture, aircraft))) {
			notes_right = 0.37f;
		}

		// The mouse is the stick, but nobody sees the cursor. In the middle of the picture is the middle of the stick.
		if (world.settings.hud.enabled && aircraft.visible && camera_shows_hud(world.camera)
			&& (world.input.elevator_by_mouse || world.input.aileron_by_mouse)) {
			constexpr float STICK_RANGE = 0.47f, RADIUS = 0.018f;
			pen_arc(pen_with(on_picture, {1, 1, 0, alpha}), glm::vec2{aircraft.controls.aileron, aircraft.controls.elevator} * STICK_RANGE, RADIUS);
		}

		if (darkness > 0) {
			const auto pen = hud_pen_on_picture(world, instruments.strain > 0 ? glm::vec4{0, 0, 0, darkness} : glm::vec4{0.5f, 0, 0, darkness});
			pen_fill_rect(pen, {-world.projection.aspect, -1}, {world.projection.aspect, 1});
		}

		_notes(world, notes_left, notes_right);
	}

} // namespace sys
