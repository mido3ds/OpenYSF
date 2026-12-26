#include "instrument_panel.h"

#include "hud.h"
#include "hud_pen.h"
#include "world.h"

///////////////////////////// file /////////////////////////////

// how the panel looks without a file, places are the ones of the picture in the manual
constexpr mu::StrView DEFAULT_PANEL = R"(
PNLRANGE -0.80 -1.0 0.80 -0.37
AIRSPEED -0.64 -0.52 0.15
ATTITUDE -0.32 -0.52 0.15
ALTITUDE 0 -0.52 0.15
ILS_____ 0.32 -0.52 0.15
TRNCOORD -0.64 -0.84 0.15
HEADING_ -0.32 -0.84 0.15
VERTICAL 0 -0.84 0.15
VOR_____ 0.32 -0.84 0.15
THROTTLE 0.64 -0.84 0.15
FLAP____ 0.50 -0.67 0.62 -0.37
FUEL____ 0.65 -0.67 0.77 -0.37
BRAKE___ 0.80 -0.51 0.92 -0.37
)";

struct GaugeName {
	const char* name;
	GaugeKind kind;
	bool is_round; // x y radius, otherwise x1 y1 x2 y2
};

static const GaugeName GAUGE_NAMES[] = {
	{"AIRSPEED", GaugeKind::AIRSPEED, true},
	{"ATTITUDE", GaugeKind::ATTITUDE, true},
	{"ALTITUDE", GaugeKind::ALTITUDE, true},
	{"VERTICAL", GaugeKind::VERTICAL_SPEED, true},
	{"HEADING_", GaugeKind::HEADING, true},
	{"HSI_____", GaugeKind::HSI, true},
	{"THROTTLE", GaugeKind::THROTTLE, true},
	{"TRNCOORD", GaugeKind::TURN, true},
	{"ILS_____", GaugeKind::ILS, true},
	{"VOR_____", GaugeKind::VOR, true},
	{"ADF_____", GaugeKind::ADF, true},
	{"AMMO____", GaugeKind::AMMO, true},
	{"CROSHAIR", GaugeKind::CROSSHAIR, true},
	{"FUEL____", GaugeKind::FUEL, false},
	{"FLAP____", GaugeKind::FLAP, false},
	{"SPOILER_", GaugeKind::SPOILER, false},
	{"GEAR____", GaugeKind::GEAR, false},
	{"GLOADING", GaugeKind::LOAD, false},
	{"BRAKE___", GaugeKind::BRAKE, false},
};

// all the numbers of a line, false if something else is there
static bool _parse_numbers(mu::StrView str, mu::Vec<float>& out) {
	try {
		auto parser = parser_from_str(str, mu::memory::tmp());
		while (parser_accept(parser, ' ') || parser_accept(parser, '\t')) { }
		while (!parser_finished(parser)) {
			out.push_back(parser_token_float(parser) * parser_accept_unit(parser));
			if (!std::isfinite(out.back()) || std::abs(out.back()) > 1e6f) {
				return false;
			}
			while (parser_accept(parser, ' ') || parser_accept(parser, '\t')) { }
		}
	} catch (const ParserError&) {
		return false;
	}
	return true;
}

// index is the first number of all TACHO* lines
static bool _tachometer_parse_line(InstrumentPanel& self, mu::StrView key, const mu::Vec<float>& v) {
	constexpr int TACHOMETERS_MAX = 8;
	if (v.empty() || v[0] < 0 || v[0] >= TACHOMETERS_MAX) {
		return false;
	}
	const int index = v[0];
	if ((int) self.tachometers.size() <= index) {
		self.tachometers.resize(index + 1);
	}
	auto& tacho = self.tachometers[index];

	if (key == "TACHOPOS" && v.size() == 4 && v[3] > 0) {
		self.gauges.push_back({GaugeKind::TACHOMETER, {v[1] - v[3], v[2] - v[3]}, {v[1] + v[3], v[2] + v[3]}, index});
	} else if (key == "TACHORPM" && v.size() == 3 && v[1] < v[2]) {
		tacho.rpm_min = v[1];
		tacho.rpm_max = v[2];
	} else if (key == "TACHOGRN" && v.size() == 3) {
		tacho.green = {v[1], v[2]};
	} else if (key == "TACHORED" && v.size() == 2) {
		tacho.red = v[1];
	} else if (key == "TACHOTCK") {
		tacho.ticks.assign(v.begin() + 1, v.end());
	} else if (key == "TACHOANG" && v.size() == 3) {
		tacho.angle_min = glm::radians(v[1]);
		tacho.angle_max = glm::radians(v[2]);
	} else {
		return false;
	}
	return true;
}

static bool _parse_line(InstrumentPanel& self, mu::StrView key, mu::StrView value) {
	constexpr float KNOTS = 3600.0f / NAUTICAL_MILE;
	if (key == "SPEEDMCH") {
		self.shows_mach = value == "TRUE";
		return self.shows_mach || value == "FALSE";
	}

	mu::Vec<float> v(mu::memory::tmp());
	if (!_parse_numbers(value, v)) {
		return false;
	}
	if (key == "NUMTACHO") {
		return true; // there are as many as have a place
	}
	if (key.starts_with("TACHO")) {
		return _tachometer_parse_line(self, key, v);
	}
	if (key == "PNLRANGE" && v.size() == 4) {
		self.min = glm::min(glm::vec2{v[0], v[1]}, glm::vec2{v[2], v[3]});
		self.max = glm::max(glm::vec2{v[0], v[1]}, glm::vec2{v[2], v[3]});
		return true;
	}
	if (key == "SPEEDARC" && v.size() == 1 && v[0] > 0 && v[0] <= 360) {
		self.speed_arc = glm::radians(v[0]);
		return true;
	}
	for (const auto& [name, speed] : {std::pair{"SPEEDVFE", &self.speed_flaps}, std::pair{"SPEEDVNO", &self.speed_normal},
			std::pair{"SPEEDVNE", &self.speed_never}, std::pair{"SPEEDRNG", &self.speed_range}}) {
		if (key == name && v.size() == 1 && v[0] >= 0) {
			*speed = v[0] * KNOTS;
			return true;
		}
	}
	for (const auto& gauge : GAUGE_NAMES) {
		if (key != gauge.name) {
			continue;
		}
		if (gauge.is_round && v.size() == 3 && v[2] > 0) {
			self.gauges.push_back({gauge.kind, {v[0] - v[2], v[1] - v[2]}, {v[0] + v[2], v[1] + v[2]}});
			return true;
		}
		if (!gauge.is_round && v.size() == 4) { // f15d_rear.ist has one upside down
			const glm::vec2 a {v[0], v[1]}, b {v[2], v[3]};
			self.gauges.push_back({gauge.kind, glm::min(a, b), glm::max(a, b)});
			return true;
		}
	}
	return false;
}

InstrumentPanel instrument_panel_from_str(mu::StrView str, mu::StrView file_path) {
	constexpr mu::StrView SPACES = " \t\r";
	InstrumentPanel self {};
	while (!str.empty()) {
		const auto end = std::min(str.find('\n'), str.size());
		auto line = str.substr(0, end);
		str.remove_prefix(std::min(end + 1, str.size()));

		line.remove_prefix(std::min(line.find_first_not_of(SPACES), line.size()));
		line.remove_suffix(line.size() - (line.find_last_not_of(SPACES) + 1));
		const auto key = line.substr(0, std::min(line.find_first_of(SPACES), line.size()));
		if (key.empty() || key == "REM") {
			continue;
		}
		const auto value = line.substr(std::min(line.find_first_not_of(SPACES, key.size()), line.size()));
		if (!_parse_line(self, key, value)) {
			mu::log_warning("{}: skip '{}'", file_path, line);
		}
	}
	return self;
}

InstrumentPanel instrument_panel_from_dat(const DATMap& dat) {
	const auto it = dat.map.find("INSTPANL");
	if (it == dat.map.end()) {
		return {};
	}

	// INSTPANL aircraft/cessna172r.ist
	InstrumentPanel self {};
	if (!it->second.empty()) {
		parser_try(it->second, [&] {
			self = instrument_panel_from_str(parser_from_file(assets_path(it->second)).str, it->second);
		});
	}
	if (self.gauges.empty()) {
		self = instrument_panel_from_str(DEFAULT_PANEL, "default panel");
	}
	self.exists = true;
	// ISPNLHUD TRUE   #Both HUD and the panel
	self.with_hud = datmap_get_bool(dat, "ISPNLHUD", false);
	// CKPITIST FALSE  #The panel is only there for EXCAMERAs
	self.in_cockpit = datmap_get_bool(dat, "CKPITIST", true);

	// ISPNLPOS 0.0m 0.45m 0.9m  #Origin of the panel
	// ISPNLSCL 0.6              #Metres for each unit of the panel
	// ISPNLATT 0deg -10deg 0deg #How it is turned
	glm::vec3 pos {}, angles {};
	float scale = 1;
	self.in_aircraft = datmap_get_floats(dat, "ISPNLPOS", {&pos.x, &pos.y, &pos.z});
	datmap_get_floats(dat, "ISPNLSCL", {&scale});
	datmap_get_floats(dat, "ISPNLATT", {&angles.x, &angles.y, &angles.z});
	pos.y = -pos.y; // files have +y up
	self.transformation = glm::scale(transformation_matrix(pos, glm::radians(angles)), glm::vec3{scale, -scale, scale});
	return self;
}

// A board around these places, as far from them as its corners are round, and a hood over it which keeps the sun off the gauges.
// It goes down to bottom. y of the mesh is down, and the pilot looks to the front.
static Mesh _board_new(mu::Vec<glm::vec2>& places, float bottom) {
	constexpr float round = 0.08f;
	constexpr glm::vec3 BOARD {0.22f, 0.23f, 0.25f}, HOOD {0.1f, 0.1f, 0.11f};
	std::sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
	// the upper half of the convex hull, from the left to the right
	mu::Vec<glm::vec2> hull(mu::memory::tmp());
	const auto cross = [](glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; };
	for (const auto& place : places) {
		while (hull.size() > 1 && cross(hull.back() - hull[hull.size() - 2], place - hull.back()) >= 0) {
			hull.pop_back();
		}
		hull.push_back(place);
	}

	struct Edge { glm::vec2 pos, out; };
	mu::Vec<Edge> edge(mu::memory::tmp());
	edge.push_back({{hull[0].x - round, -bottom}, {-1, 0}});
	float angle = -RADIANS_MAX/4; // from upward to the right
	for (size_t i = 0; i < hull.size(); i++) {
		const auto way = i + 1 < hull.size() ? hull[i+1] - hull[i] : glm::vec2{0, -1};
		const float to = std::atan2(-way.y, way.x);
		const int steps = 1 + int(std::abs(to - angle) / (RADIANS_MAX/32));
		for (int step = 0; step <= steps; step++) {
			const float at = angle + (to - angle) * step / steps;
			const glm::vec2 out {std::sin(at), -std::cos(at)};
			edge.push_back({glm::vec2{hull[i].x, -hull[i].y} + round * out, out});
		}
		angle = to;
	}
	edge.push_back({{hull.back().x + round, -bottom}, {1, 0}});

	Mesh self {};
	self.name = "board";
	self.is_smooth_by_angle = true;
	self.transformation = glm::identity<glm::mat4>();
	const auto triangle = [&self](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& color) {
		const uint32_t first = self.vertices.size();
		for (const auto& vertex : {a, b, c}) {
			self.vertices.push_back(vertex);
			self.vertices_has_smooth_shading.push_back(false);
		}
		self.faces.push_back(Face { .vertices_ids = {first, first + 1, first + 2}, .color = {color, 1}, .center = (a + b + c) / 3.0f });
	};
	// a strip along the edge, from so far outside of it and in front of the board to there
	const auto strip = [&](glm::vec2 from, glm::vec2 to, const glm::vec3& color) {
		const auto at = [&](int i, glm::vec2 way) { return glm::vec3{edge[i].pos + way.x * edge[i].out, way.y}; };
		for (int i = 0; i + 1 < (int) edge.size(); i++) {
			triangle(at(i, from), at(i, to), at(i + 1, to), color);
			triangle(at(i, from), at(i + 1, to), at(i + 1, from), color);
		}
	};
	constexpr float SHADE = 0.05f, LIP = 0.03f, OVER = -0.1f, DEEP = 0.5f;
	strip({0, 0}, {-SHADE / 2, 0}, 0.5f * BOARD); // the shadow of the hood
	strip({-SHADE / 2, 0}, {-SHADE, 0}, 0.75f * BOARD);
	strip({0, 0}, {0, OVER}, HOOD);
	strip({0, OVER}, {LIP, OVER}, HOOD);
	strip({LIP, OVER}, {LIP / 2, DEEP}, HOOD);
	const glm::vec3 middle {(edge[0].pos + edge.back().pos) / 2.0f, 0};
	for (int i = 0; i + 1 < (int) edge.size(); i++) {
		triangle(middle, {edge[i].pos - SHADE * edge[i].out, 0}, {edge[i+1].pos - SHADE * edge[i+1].out, 0}, BOARD);
	}
	return self;
}

void instrument_panel_board_load(InstrumentPanel& self, const Model& cockpit) {
	const bool is_open = std::all_of(cockpit.meshes.begin(), cockpit.meshes.end(), [](const auto& mesh) { return mesh.vertices.empty() && mesh.children.empty(); });
	if (!self.exists || (self.in_aircraft && !is_open)) {
		return;
	}
	mu::Vec<glm::vec2> places(mu::memory::tmp());
	for (const auto& gauge : self.gauges) {
		if (gauge.kind != GaugeKind::CROSSHAIR) { // it's on the glass
			places.push_back({gauge.min.x, gauge.max.y});
			places.push_back(gauge.max);
		}
	}
	if (is_open) { // shortcut: guessed, from one wall to the other, as far from the middle of the aircraft as the gauges go
		const float scale = self.transformation[0].x;
		const bool has_walls = self.in_aircraft && scale > 0;
		const float middle = has_walls ? -self.transformation[3].x / scale : 0;
		const float half = has_walls ? std::max(self.max.x - middle, middle - self.min.x) : 4;
		places.push_back({middle + half, self.max.y});
		places.push_back({middle - half, self.max.y});
	}
	if (places.empty()) {
		return;
	}
	self.board = _board_new(places, self.min.y - 3);
	mesh_load_to_gpu(self.board);
}

bool instrument_panel_has(const InstrumentPanel& self, GaugeKind kind) {
	return std::any_of(self.gauges.begin(), self.gauges.end(), [&](const auto& gauge) { return gauge.kind == kind; });
}

///////////////////////////// gauges /////////////////////////////

constexpr glm::vec4 WHITE {0.95f, 0.95f, 0.95f, 1}, GRAY {0.55f, 0.55f, 0.55f, 1}, BLACK {0.03f, 0.03f, 0.03f, 1};
constexpr glm::vec4 GREEN {0.1f, 0.7f, 0.2f, 1}, YELLOW {0.95f, 0.8f, 0.1f, 1}, RED {0.9f, 0.15f, 0.1f, 1};
constexpr glm::vec4 SKY {0.15f, 0.45f, 0.85f, 1}, EARTH {0.45f, 0.28f, 0.12f, 1};

// all the colors of a gauge fade together
static HudPen _pen(const HudPen& self, glm::vec4 color) {
	color.a *= self.color.a;
	return pen_with(self, color);
}

static void _dial_draw(const HudPen& pen, glm::vec2 c, float r) {
	pen_fill_arc(_pen(pen, BLACK), c, r);
	pen_arc(_pen(pen, GRAY), c, r);
}

// A rim of metal around a gauge, with the light from the left above. The color of the pen is that light.
static void _rim_draw(const HudPen& pen, const Gauge& self) {
	const auto metal = [&pen](float angle) {
		const float gray = 0.27f + 0.2f * std::cos(angle + RADIANS_MAX/8);
		return pen_with(pen, {gray * glm::vec3(pen.color), pen.color.a});
	};
	const auto c = (self.min + self.max) / 2.0f, half = (self.max - self.min) / 2.0f;
	const bool is_round = std::abs(half.x - half.y) < 1e-4f * half.x && self.kind != GaugeKind::GEAR && self.kind != GaugeKind::BRAKE;
	if (is_round) {
		constexpr int PARTS = 12;
		for (int i = 0; i < PARTS; i++) {
			const float from = RADIANS_MAX * i / PARTS, to = RADIANS_MAX * (i + 1) / PARTS;
			pen_fill_arc(metal((from + to) / 2), c, 1.05f * half.x, from, to, half.x);
		}
		return;
	}
	constexpr float WIDTH = 0.008f;
	const glm::vec2 corners[] {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
	for (int i = 0; i < 4; i++) {
		const auto a = corners[i], b = corners[(i + 1) % 4];
		const auto side = metal(RADIANS_MAX * (i + 3) / 4);
		pen_fill_triangle(side, c + a * half, c + a * (half + WIDTH), c + b * (half + WIDTH));
		pen_fill_triangle(side, c + a * half, c + b * (half + WIDTH), c + b * half);
	}
}

static void _tick(const HudPen& pen, glm::vec2 c, float r, float angle, float length) {
	pen_line(pen, on_dial(c, r, angle), on_dial(c, r * (1 - length), angle));
}

// letters stay upright, their middle is there
static void _label(const HudPen& pen, mu::StrView text, glm::vec2 c, float r, float angle, float height) {
	pen_text(pen, text, on_dial(c, r, angle) - glm::vec2{0, height / 2}, height, PenAlign::CENTER);
}

static void _needle(const HudPen& pen, glm::vec2 c, float length, float width, float angle) {
	pen_line(pen, on_dial(c, width, angle - RADIANS_MAX/4), on_dial(c, length, angle));
	pen_line(pen, on_dial(c, width, angle + RADIANS_MAX/4), on_dial(c, length, angle));
	pen_line(pen, c, on_dial(c, length, angle));
}

// the first step that makes no more than `count_max` of them
static float _step_for(float range, int count_max) {
	for (float step = 10; ; step *= 10) {
		for (const float multiple : {1, 2, 5}) {
			if (range / (step * multiple) <= count_max) {
				return step * multiple;
			}
		}
	}
}

static void _airspeed_draw(const HudPen& pen, const Aircraft& aircraft, const FlightData& data, const InstrumentPanel& panel, glm::vec2 c, float r) {
	float range = panel.speed_range;
	if (!(range > 0)) {
		float speed_max = 300;
		datmap_get_floats(aircraft.dat, "MAXSPEED", {&speed_max});
		range = clamp(speed_max * 3600 / NAUTICAL_MILE, 100.0f, 2000.0f);
	}
	const auto angle = [&](float speed) { return clamp(speed / range, 0.0f, 1.0f) * panel.speed_arc; };

	const auto band = [&](const glm::vec4& color, float from, float to, float outer, float inner) {
		if (to > from) {
			pen_fill_arc(_pen(pen, color), c, r * outer, angle(from), angle(to), r * inner);
		}
	};
	band(GREEN, 0.25f * panel.speed_normal, panel.speed_normal, 0.98f, 0.9f);
	band(YELLOW, panel.speed_normal, panel.speed_never, 0.98f, 0.9f);
	band(RED, panel.speed_never > 0 ? panel.speed_never : range, range, 0.98f, 0.9f);
	band(WHITE, 0.2f * panel.speed_flaps, panel.speed_flaps, 0.9f, 0.86f);

	const auto white = _pen(pen, WHITE);
	const float step = _step_for(range, 8);
	for (int i = 0; i * step <= range; i++) {
		const float a = angle(i * step);
		_tick(white, c, r, a, 0.15f);
		if (i > 0 && (a < RADIANS_MAX - 0.2f)) {
			_label(white, mu::str_tmpf("{:.0f}", i * step), c, r * 0.64f, a, r * 0.16f);
		}
	}
	_needle(white, c, r * 0.85f, r * 0.04f, angle(data.airspeed));
	pen_label(white, mu::str_tmpf("{:.0f}", data.airspeed), c + glm::vec2{0, r * 0.2f}, r * 0.18f, PenAlign::CENTER, 1);
	pen_label(white, panel.shows_mach ? mu::str_tmpf("M{:.2f}", data.mach) : mu::str_tmpf("KT"), c - glm::vec2{0, r * 0.38f}, r * 0.13f, PenAlign::CENTER, 1);
}

static void _attitude_draw(const HudPen& pen, const FlightData& data, glm::vec2 c, float r) {
	constexpr float PITCH_SHOWN = 30; // degrees, from the middle to the edge
	const float up = -glm::radians(data.bank); // of the horizon
	const auto along = on_dial({}, 1, up + RADIANS_MAX/4);

	// what is below the horizon is a part of the disc
	pen_fill_arc(_pen(pen, SKY), c, r);
	const float half = std::acos(clamp(data.pitch / PITCH_SHOWN, -1.0f, 1.0f)), down = up + RADIANS_MAX/2;
	constexpr int SEGMENTS = 24;
	const auto edge = [&](int i) { return on_dial(c, r, down - half + 2 * half * i / SEGMENTS); };
	for (int i = 1; i < SEGMENTS; i++) {
		pen_fill_triangle(_pen(pen, EARTH), edge(0), edge(i), edge(i + 1));
	}

	const auto white = _pen(pen, WHITE);
	if (half > 0 && half < RADIANS_MAX/2) {
		pen_line(white, edge(0), edge(SEGMENTS));
	}
	for (int degrees = -80; degrees <= 80; degrees += 10) {
		const auto middle = on_dial(c, r * (degrees - data.pitch) / PITCH_SHOWN, up);
		if (degrees != 0 && glm::distance(middle, c) < r * 0.75f) {
			pen_line(white, middle - along * r * 0.25f, middle + along * r * 0.25f);
		}
	}
	for (const float degrees : {-60, -30, -20, -10, 0, 10, 20, 30, 60}) {
		_tick(white, c, r, glm::radians(degrees), 0.08f);
	}
	// shows the bank on these ticks
	const auto yellow = _pen(pen, YELLOW);
	const auto tip = on_dial(c, r * 0.92f, up);
	pen_fill_triangle(yellow, tip, on_dial(c, r * 0.8f, up - 0.08f), on_dial(c, r * 0.8f, up + 0.08f));

	// the aircraft
	pen_line(yellow, c - glm::vec2{r * 0.5f, 0}, c - glm::vec2{r * 0.15f, 0});
	pen_line(yellow, c + glm::vec2{r * 0.15f, 0}, c + glm::vec2{r * 0.5f, 0});
	pen_arc(yellow, c, r * 0.04f);
	pen_arc(_pen(pen, GRAY), c, r);
}

static void _altitude_draw(const HudPen& pen, const FlightData& data, glm::vec2 c, float r) {
	const auto white = _pen(pen, WHITE);
	for (int i = 0; i < 50; i++) {
		_tick(white, c, r, i * RADIANS_MAX / 50, i % 5 ? 0.06f : 0.14f);
	}
	for (int i = 0; i < 10; i++) {
		_label(white, mu::str_tmpf("{}", i), c, r * 0.7f, i * RADIANS_MAX / 10, r * 0.2f);
	}
	pen_text(white, "ALT", c + glm::vec2{0, r * 0.22f}, r * 0.15f, PenAlign::CENTER);
	_needle(white, c, r * 0.5f, r * 0.06f, data.altitude / 10000 * RADIANS_MAX);
	_needle(white, c, r * 0.88f, r * 0.04f, std::fmod(data.altitude, 1000) / 1000 * RADIANS_MAX);
	pen_label(white, mu::str_tmpf("{:.0f}", data.altitude), c - glm::vec2{0, r * 0.45f}, r * 0.18f, PenAlign::CENTER, 1);
}

static void _vertical_speed_draw(const HudPen& pen, const FlightData& data, const InstrumentPanel& panel, glm::vec2 c, float r) {
	// the slow ones don't climb faster
	const bool slow = panel.speed_range > 0 && panel.speed_range <= 250;
	const float range = slow ? 2000 : 6000, step = slow ? 500 : 2000;
	const auto angle = [&](float speed) { return RADIANS_MAX * (0.75f + 0.46f * clamp(speed / range, -1.0f, 1.0f)); };
	const auto white = _pen(pen, WHITE);
	for (float speed = -range; speed <= range; speed += step / 5) {
		_tick(white, c, r, angle(speed), 0.06f);
	}
	for (float speed = -range; speed <= range; speed += step) {
		_tick(white, c, r, angle(speed), 0.15f);
		if (speed > -range) { // both ends are at the same place
			_label(white, mu::str_tmpf("{:.0f}", std::abs(speed) / 100), c, r * 0.66f, angle(speed), r * 0.19f);
		}
	}
	pen_text(white, "X100", c + glm::vec2{r * 0.1f, r * 0.2f}, r * 0.14f, PenAlign::CENTER);
	_needle(white, c, r * 0.85f, r * 0.04f, angle(data.vertical_speed));
}

// turns so that what is in front is at the top. degrees clockwise from magnetic north
static void _compass_card_draw(const HudPen& pen, float heading, glm::vec2 c, float r) {
	constexpr const char* NAMES[] {"N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33"};
	for (int i = 0; i < 36; i++) {
		_tick(pen, c, r, glm::radians(i * 10 - heading), i % 3 ? 0.07f : 0.13f);
	}
	for (int i = 0; i < 12; i++) {
		_label(pen, NAMES[i], c, r * 0.72f, glm::radians(i * 30 - heading), r * 0.19f);
	}
}

static void _heading_bug_draw(const HudPen& pen, const Instruments& instruments, float heading, glm::vec2 c, float r) {
	const float angle = glm::radians(instruments.heading_bug - heading);
	pen_fill_triangle(_pen(pen, YELLOW), on_dial(c, r * 0.86f, angle), on_dial(c, r, angle - 0.1f), on_dial(c, r, angle + 0.1f));
}

static void _heading_draw(const HudPen& pen, const World& world, const FlightData& data, glm::vec2 c, float r) {
	const auto white = _pen(pen, WHITE);
	_compass_card_draw(white, data.heading, c, r);
	_heading_bug_draw(pen, world.instruments, data.heading, c, r);
	// the aircraft from above
	pen_line(white, c + glm::vec2{0, r * 0.35f}, c - glm::vec2{0, r * 0.3f});
	pen_line(white, c - glm::vec2{r * 0.3f, 0}, c + glm::vec2{r * 0.3f, 0});
	pen_line(white, c - glm::vec2{r * 0.12f, r * 0.25f}, c + glm::vec2{r * 0.12f, -r * 0.25f});
}

static const char* _nav_name(NavSource source) {
	return source == NavSource::NAV1 ? "NAV1" : source == NavSource::NAV2 ? "NAV2" : "ADF";
}

// degrees as compasses have them, 1..360
static int _compass_degrees(float radians) {
	const int degrees = mod((int) std::lround(glm::degrees(radians)), 360);
	return degrees ? degrees : 360;
}

static void _hsi_draw(const HudPen& pen, const World& world, const FlightData& data, glm::vec2 c, float r) {
	const auto white = _pen(pen, WHITE), yellow = _pen(pen, YELLOW), green = _pen(pen, GREEN);
	_compass_card_draw(white, data.heading, c, r);
	_heading_bug_draw(pen, world.instruments, data.heading, c, r);

	const auto reading = nav_reading_tuned(world, NavSource::NAV1);
	const float course = reading.received
		? glm::degrees(reading.course - world.scenery.root_fld.magnetic_variation) : world.instruments.obs[0];
	const float angle = glm::radians(course - data.heading);
	const auto across = on_dial({}, 1, angle + RADIANS_MAX/4);
	pen_line(green, on_dial(c, r * 0.6f, angle), on_dial(c, r * 0.32f, angle));
	pen_line(green, on_dial(c, -r * 0.6f, angle), on_dial(c, -r * 0.32f, angle));
	pen_fill_triangle(green, on_dial(c, r * 0.62f, angle), on_dial(c, r * 0.48f, angle - 0.15f), on_dial(c, r * 0.48f, angle + 0.15f));
	if (reading.received) {
		const auto middle = c + across * reading.deviation * r * 0.4f;
		pen_line(green, middle + on_dial({}, r * 0.3f, angle), middle - on_dial({}, r * 0.3f, angle));
		pen_text(white, reading.to ? "TO" : "FR", c + glm::vec2{r * 0.25f, r * 0.18f}, r * 0.11f);
		if (reading.glide_slope) {
			const float y = c.y + *reading.glide_slope * r * 0.4f;
			pen_line(yellow, {c.x + r * 0.8f, y}, {c.x + r, y});
			pen_line(white, {c.x + r * 0.85f, c.y}, {c.x + r * 0.95f, c.y});
		}
	}
	for (const float dots : {-1.0f, -0.5f, 0.5f, 1.0f}) {
		pen_arc(white, c + across * dots * r * 0.4f, r * 0.02f);
	}
	pen_line(white, c - glm::vec2{r * 0.1f, 0}, c + glm::vec2{r * 0.1f, 0});
	pen_line(white, c - glm::vec2{0, r * 0.12f}, c + glm::vec2{0, r * 0.08f});
}

static void _box_text(const HudPen& pen, mu::StrView text, glm::vec2 middle, float height) {
	const glm::vec2 half {pen_text_width(text, height) / 2 + height * 0.3f, height * 0.75f};
	pen_fill_rect(_pen(pen, BLACK), middle - half, middle + half);
	pen_rect(_pen(pen, GRAY), middle - half, middle + half);
	pen_text(_pen(pen, WHITE), text, middle - glm::vec2{0, height / 2}, height, PenAlign::CENTER);
}

void gauge_nav_draw(const HudPen& pen, const World& world, NavSource source, glm::vec2 c, float r) {
	const auto white = _pen(pen, WHITE);
	const auto station = nav_station_tuned(world, source);
	const auto reading = nav_reading_tuned(world, source);
	const int player = player_index(world);
	_dial_draw(pen, c, r);

	if (source == NavSource::ADF) {
		const float heading = player == -1 ? 0 : attitude_from_orientation(world.aircrafts[player].orientation).heading;
		for (int i = 0; i < 12; i++) {
			_tick(white, c, r, i * RADIANS_MAX / 12, i % 3 ? 0.08f : 0.16f);
		}
		if (reading.received) {
			const float angle = reading.bearing - glm::radians(heading);
			_needle(_pen(pen, YELLOW), c, r * 0.8f, r * 0.05f, angle);
			pen_line(_pen(pen, YELLOW), c, on_dial(c, -r * 0.6f, angle));
		}
	} else {
		for (int i = -4; i <= 4; i++) {
			pen_arc(white, c + glm::vec2{i * r * 0.15f, 0}, r * 0.015f);
			if (reading.glide_slope) {
				pen_arc(white, c + glm::vec2{0, i * r * 0.15f}, r * 0.015f);
			}
		}
		if (reading.received) { // both needles hang on an edge
			const auto yellow = _pen(pen, YELLOW);
			pen_line(yellow, c + glm::vec2{0, r * 0.7f}, c + glm::vec2{reading.deviation * r * 0.6f, -r * 0.55f});
			if (reading.glide_slope) {
				pen_line(yellow, c - glm::vec2{r * 0.7f, 0}, c + glm::vec2{r * 0.55f, *reading.glide_slope * r * 0.6f});
			}
			if (station->kind == NavKind::VOR) {
				_box_text(pen, reading.to ? "TO" : "FR", c + glm::vec2{r * 0.62f, r * 0.3f}, r * 0.17f);
			}
		}
		const bool is_ils = station && station->kind == NavKind::ILS;
		const int course = is_ils ? _compass_degrees(station->course - world.scenery.root_fld.magnetic_variation)
			: _compass_degrees(glm::radians((float) world.instruments.obs[(int) source]));
		_box_text(pen, mu::str_tmpf("{:03}", course), c + glm::vec2{-r * 0.6f, r * 0.3f}, r * 0.17f);
	}

	if (reading.distance) {
		_box_text(pen, mu::str_tmpf("{:.1f}NM", *reading.distance), c + glm::vec2{0, r * 0.8f}, r * 0.17f);
	}
	const mu::StrView name = station ? mu::StrView(station->name).substr(0, 10) : "**";
	_box_text(pen, name, c - glm::vec2{0, r * 0.82f}, r * 0.17f);
	pen_text(white, _nav_name(source), c + glm::vec2{0, -r * 0.58f}, r * 0.14f, PenAlign::CENTER);
	if (world.instruments.current == source) {
		pen_fill_rect(white, c + glm::vec2{-r, -r}, c + glm::vec2{-r * 0.85f, -r * 0.85f});
	}
}

static void _arc_gauge_draw(const HudPen& pen, float value, float from, float to, glm::vec2 c, float r) {
	const auto white = _pen(pen, WHITE);
	pen_arc(white, c, r * 0.95f, from, to);
	_needle(white, c, r * 0.8f, r * 0.05f, glm::mix(from, to, clamp(value, 0.0f, 1.0f)));
}

static void _throttle_draw(const HudPen& pen, const FlightData& data, glm::vec2 c, float r) {
	constexpr float END = RADIANS_MAX * 3/8;
	const auto white = _pen(pen, WHITE);
	for (int i = 0; i <= 10; i++) {
		_tick(white, c, r * 0.95f, glm::mix(-END, END, i / 10.0f), i % 5 ? 0.08f : 0.16f);
	}
	_arc_gauge_draw(pen, data.rpm, -END, END, c, r);
	pen_text(white, "IDLE", c + glm::vec2{-r * 0.5f, -r * 0.8f}, r * 0.16f, PenAlign::CENTER);
	pen_text(white, "MAX", c + glm::vec2{r * 0.5f, -r * 0.8f}, r * 0.16f, PenAlign::CENTER);
	pen_text(white, mu::str_tmpf("RPM {:.0f}%", 100 * data.rpm), c + glm::vec2{0, -r * 0.5f}, r * 0.16f, PenAlign::CENTER);
}

static void _tachometer_draw(const HudPen& pen, const FlightData& data, const Tachometer& tacho, glm::vec2 c, float r) {
	const auto part = [&](float rpm) { return clamp((rpm - tacho.rpm_min) / (tacho.rpm_max - tacho.rpm_min), 0.0f, 1.0f); };
	const auto angle = [&](float rpm) { return glm::mix(tacho.angle_min, tacho.angle_max, part(rpm)); };
	const auto white = _pen(pen, WHITE);
	if (tacho.green.x < tacho.green.y) {
		pen_fill_arc(_pen(pen, GREEN), c, r * 0.95f, angle(tacho.green.x), angle(tacho.green.y), r * 0.85f);
	}
	if (tacho.red > 0 && tacho.red < tacho.rpm_max) {
		pen_fill_arc(_pen(pen, RED), c, r * 0.95f, angle(tacho.red), angle(tacho.rpm_max), r * 0.85f);
	} else if (tacho.red > 0) {
		_tick(_pen(pen, RED), c, r * 0.95f, angle(tacho.red), 0.2f);
	}
	for (const float rpm : tacho.ticks) {
		_tick(white, c, r * 0.95f, angle(rpm), 0.13f);
		_label(white, mu::str_tmpf("{:.0f}", rpm / 100), c, r * 0.65f, angle(rpm), r * 0.18f);
	}
	const float rpm = glm::mix(tacho.rpm_min, tacho.rpm_max, data.rpm);
	_arc_gauge_draw(pen, part(rpm), tacho.angle_min, tacho.angle_max, c, r);
	pen_text(white, mu::str_tmpf("{:.0f}", rpm), c + glm::vec2{0, -r * 0.5f}, r * 0.18f, PenAlign::CENTER);
	pen_text(white, "X100", c + glm::vec2{0, -r * 0.8f}, r * 0.14f, PenAlign::CENTER);
}

static void _turn_draw(const HudPen& pen, const FlightData& data, glm::vec2 c, float r) {
	// a turn by 3 degrees/s, all around in 2 minutes, puts the wing on the mark
	constexpr float MARK = RADIANS_MAX / 18, STANDARD_RATE = 3;
	const auto white = _pen(pen, WHITE);
	const float tilt = clamp(data.turn_rate / STANDARD_RATE, -2.0f, 2.0f) * MARK;
	for (const float side : {-1, 1}) {
		_tick(white, c, r, side * RADIANS_MAX/4, 0.15f);
		_tick(white, c, r, side * (RADIANS_MAX/4 + MARK), 0.15f);
		pen_line(white, on_dial(c, r * 0.1f, side * RADIANS_MAX/4 + tilt), on_dial(c, r * 0.78f, side * RADIANS_MAX/4 + tilt));
	}
	pen_arc(white, c, r * 0.1f);
	pen_line(white, on_dial(c, r * 0.1f, tilt), on_dial(c, r * 0.3f, tilt));
	pen_text(white, "L", c + glm::vec2{-r * 0.75f, -r * 0.5f}, r * 0.13f, PenAlign::CENTER);
	pen_text(white, "R", c + glm::vec2{r * 0.75f, -r * 0.5f}, r * 0.13f, PenAlign::CENTER);

	const auto tube = c - glm::vec2{0, r * 0.55f};
	const glm::vec2 half {r * 0.45f, r * 0.1f};
	pen_rect(white, tube - half, tube + half);
	pen_line(white, tube + glm::vec2{-r * 0.12f, -half.y}, tube + glm::vec2{-r * 0.12f, half.y});
	pen_line(white, tube + glm::vec2{r * 0.12f, -half.y}, tube + glm::vec2{r * 0.12f, half.y});
	pen_fill_arc(white, tube + glm::vec2{data.slip * (half.x - half.y), 0}, half.y * 0.9f);
}

static void _bar_draw(const HudPen& pen, float value, const char* title, const char* top, const char* bottom, const Gauge& self) {
	const auto white = _pen(pen, WHITE);
	const auto size = self.max - self.min;
	const float text = std::min(size.x / (4 * 0.92f + 0.4f), size.y / 10);
	const float y0 = self.min.y + 3.4f * text, y1 = self.max.y - 1.7f * text;
	const float x0 = self.min.x + size.x * 0.35f, x1 = self.max.x - size.x * 0.35f, middle = (self.min.x + self.max.x) / 2;
	pen_fill_rect(_pen(pen, BLACK), self.min, self.max);
	pen_rect(_pen(pen, GRAY), self.min, self.max);
	pen_fill_rect(white, {x0, y0}, {x1, glm::mix(y0, y1, clamp(value, 0.0f, 1.0f))});
	pen_rect(white, {x0, y0}, {x1, y1});
	pen_text(white, top, {middle, self.max.y - 1.35f * text}, text, PenAlign::CENTER);
	pen_text(white, bottom, {middle, self.min.y + 1.9f * text}, text, PenAlign::CENTER);
	pen_text(white, title, {middle, self.min.y + 0.4f * text}, text, PenAlign::CENTER);
}

static void _lamp_draw(const HudPen& pen, mu::StrView title, mu::StrView state, const glm::vec4& color, const Gauge& self) {
	const auto size = self.max - self.min, middle = (self.min + self.max) / 2.0f;
	const float text = std::min(size.x / (5 * 0.92f), size.y / 3.5f);
	pen_fill_rect(_pen(pen, color), self.min, self.max);
	pen_rect(_pen(pen, GRAY), self.min, self.max);
	pen_text(_pen(pen, WHITE), title, middle + glm::vec2{0, text * 0.25f}, text, PenAlign::CENTER);
	pen_text(_pen(pen, WHITE), state, middle - glm::vec2{0, text * 1.25f}, text, PenAlign::CENTER);
}

static void _gauge_draw(const HudPen& pen, const World& world, const Aircraft& aircraft, const FlightData& data,
		const InstrumentPanel& panel, const Gauge& self) {
	const glm::vec2 c = (self.min + self.max) / 2.0f;
	const float r = (self.max.x - self.min.x) / 2;
	const auto& controls = aircraft.controls;

	switch (self.kind) {
	case GaugeKind::AIRSPEED:
		_dial_draw(pen, c, r);
		_airspeed_draw(pen, aircraft, data, panel, c, r);
		break;
	case GaugeKind::ATTITUDE:
		_attitude_draw(pen, data, c, r);
		break;
	case GaugeKind::ALTITUDE:
		_dial_draw(pen, c, r);
		_altitude_draw(pen, data, c, r);
		break;
	case GaugeKind::VERTICAL_SPEED:
		_dial_draw(pen, c, r);
		_vertical_speed_draw(pen, data, panel, c, r);
		break;
	case GaugeKind::HEADING:
		_dial_draw(pen, c, r);
		_heading_draw(pen, world, data, c, r);
		break;
	case GaugeKind::HSI:
		_dial_draw(pen, c, r);
		_hsi_draw(pen, world, data, c, r);
		break;
	case GaugeKind::THROTTLE:
		_dial_draw(pen, c, r);
		_throttle_draw(pen, data, c, r);
		break;
	case GaugeKind::TACHOMETER:
		_dial_draw(pen, c, r);
		_tachometer_draw(pen, data, panel.tachometers[self.tachometer], c, r);
		break;
	case GaugeKind::TURN:
		_dial_draw(pen, c, r);
		_turn_draw(pen, data, c, r);
		break;
	case GaugeKind::ILS:
		gauge_nav_draw(pen, world, NavSource::NAV1, c, r);
		break;
	case GaugeKind::VOR:
		gauge_nav_draw(pen, world, NavSource::NAV2, c, r);
		break;
	case GaugeKind::ADF:
		gauge_nav_draw(pen, world, NavSource::ADF, c, r);
		break;
	case GaugeKind::AMMO:
		_dial_draw(pen, c, r);
		for (const auto& item : weapons_shown(world, aircraft).items) {
			if (item.selected) {
				pen_text(_pen(pen, WHITE), item.name, c + glm::vec2{0, r * 0.15f}, r * 0.35f, PenAlign::CENTER);
				pen_text(_pen(pen, WHITE), mu::str_tmpf("{}", item.count), c - glm::vec2{0, r * 0.5f}, r * 0.35f, PenAlign::CENTER);
			}
		}
		break;
	case GaugeKind::CROSSHAIR:
		pen_arc(_pen(pen, RED), c, r);
		pen_line(_pen(pen, RED), c - glm::vec2{r, 0}, c + glm::vec2{r, 0});
		pen_line(_pen(pen, RED), c - glm::vec2{0, r}, c + glm::vec2{0, r});
		break;
	case GaugeKind::FUEL:
		_bar_draw(pen, data.fuel, "FUEL", "FULL", "EMTY", self);
		break;
	case GaugeKind::FLAP:
		_bar_draw(pen, controls.flap.actual, "FLAP", "DOWN", "UP", self);
		break;
	case GaugeKind::SPOILER:
		_bar_draw(pen, controls.spoiler.actual, "SPLR", "OPEN", "IN", self);
		break;
	case GaugeKind::LOAD:
		_bar_draw(pen, (data.load + 3) / 12, "G", "+9", "-3", self);
		break;
	case GaugeKind::GEAR: {
		const float gear = controls.gear.actual;
		_lamp_draw(pen, "GEAR", gear >= 1 ? "DOWN" : gear <= 0 ? "UP" : "MOVE", gear >= 1 ? GREEN : gear <= 0 ? BLACK : RED, self);
		break;
	}
	case GaugeKind::BRAKE:
		_lamp_draw(pen, "BRK", controls.wheel_brake ? "ON" : "OFF", controls.wheel_brake ? RED : BLACK, self);
		break;
	}
}

// how the panel lies around the camera: 1 to the right, 1 down and 1 to the front of it, and its middle
static glm::mat4 _place(World& world, const Aircraft& aircraft) {
	const auto& self = aircraft.panel;
	if (self.in_aircraft) {
		const auto pose = aircraft_pose_shown(world, aircraft);
		return glm::translate(pose.translation - world.camera.position) * glm::mat4_cast(pose.orientation) * self.transformation * glm::scale(glm::vec3{1, -1, 1});
	}
	// on the picture, and nearer than what the cockpit has there
	constexpr float DISTANCE = 0.1f;
	const auto pen = hud_pen_on_picture(world, {}, std::min(world.projection.aspect, 1.0f));
	const auto from_clip = glm::inverse(world.mats.projection_rotation);
	const auto at = [&](glm::vec2 p) {
		const auto place = from_clip * glm::vec4{DISTANCE * glm::vec2(pen.to_clip * glm::vec3{p, 1}), world.projection.near, DISTANCE};
		return glm::vec3(place) / place.w;
	};
	const auto middle = at({0, 0}), right = at({1, 0}) - middle, down = at({0, -1}) - middle;
	return {{right, 0}, {down, 0}, {glm::cross(right, down) / glm::length(right), 0}, {middle, 1}};
}

void instrument_panel_board_prepare_render(World& world) {
	if (hud_shown(world).panel && !world.camera.aircraft->panel.board.vertices.empty()) {
		const auto& panel = world.camera.aircraft->panel;
		canvas_add_mesh(world, panel.board, _place(world, *world.camera.aircraft), panel.in_aircraft ? CanvasMeshKind::COCKPIT : CanvasMeshKind::PANEL);
	}
}

void instrument_panel_draw(World& world, const Aircraft& aircraft, const FlightData& data, float alpha) {
	const auto& self = aircraft.panel;
	// the rims are as bright as the cockpit, the gauges have lamps
	const auto& atmosphere = world.canvas.atmosphere;
	const float light = std::pow(clamp(glm::dot(atmosphere.ambient + 0.2f * atmosphere.sunlight, glm::vec3(1 / 3.0f)), 0.0f, 1.0f), 1 / 2.2f);
	const glm::vec4 color {glm::vec3(light), alpha};
	auto pen = hud_pen_on_picture(world, color, std::min(world.projection.aspect, 1.0f));
	if (self.in_aircraft) {
		const auto place = _place(world, aircraft);
		pen = hud_pen_in_world(world, color, place[3], place[0], -place[1]);
	}

	for (const auto& gauge : self.gauges) {
		if (gauge.kind != GaugeKind::CROSSHAIR) {
			_rim_draw(pen, gauge);
		}
		_gauge_draw(pen, world, aircraft, data, self, gauge);
	}
}
