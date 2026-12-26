#include "cockpit.h"

#include <functional>
#include <numeric>

#include "aircraft.h"

// All lengths are metres and all numbers about sizes are guessed from pictures of real cockpits, no file knows them. x is right, y is down
// and z is front, as everywhere.

constexpr float COLUMN_ANGLE = glm::radians(6.0f); // of a yoke, to the front and back

enum class CockpitKind {
	FIGHTER,           // stick, throttle on the left console. Jets of all sizes that one flies alone or with somebody else
	PROPELLER_FIGHTER, // stick, throttle at the wall, no consoles
	LIGHT,             // wheels that come out of the board, throttle in the middle
	CABIN,             // yokes on columns, throttles in the middle
	HELICOPTER,        // stick, and a lever beside the seat in place of the throttle
};

// shortcut: classes and not types, so the B-2 and the TU-160 have yokes, and the F-16 a stick between the knees
static CockpitKind _kind(const Aircraft& self) {
	if (self.rotor.exists) {
		return CockpitKind::HELICOPTER;
	}
	const auto category = datmap_get_str(self.dat, "CATEGORY");
	if (category == "WW2FIGHTER") {
		return CockpitKind::PROPELLER_FIGHTER;
	}
	for (const char* name : {"NORMAL", "UTILITY", "TRAINER", "HEAVYBOMBER", "WW2BOMBER"}) {
		if (category == name) {
			return self.mass.clean < 2000 ? CockpitKind::LIGHT : CockpitKind::CABIN;
		}
	}
	return CockpitKind::FIGHTER;
}

///////////////////////////// shapes /////////////////////////////

using Ring = mu::Vec<glm::vec3>;

// inside: a place behind the triangle, it faces away from there
static void _triangle(Mesh& self, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& inside, const glm::vec3& color) {
	const bool turns = glm::dot(glm::cross(b - a, c - a), a - inside) < 0;
	const uint32_t first = self.vertices.size();
	for (const auto& vertex : {a, turns ? c : b, turns ? b : c}) {
		self.vertices.push_back(vertex);
		self.vertices_has_smooth_shading.push_back(false);
	}
	self.faces.push_back(Face { .vertices_ids = {first, first + 1, first + 2}, .color = {color, 1}, .center = (a + b + c) / 3.0f });
}

static glm::vec3 _middle(const Ring& ring) {
	return std::accumulate(ring.begin(), ring.end(), glm::vec3(0)) / float(ring.size());
}

// a skin around rings of as many points each, closed at both ends
static void _loft(Mesh& self, const mu::Vec<Ring>& rings, const glm::vec3& color) {
	for (size_t i = 0; i + 1 < rings.size(); i++) {
		const auto &from = rings[i], &to = rings[i+1];
		const auto inside = (_middle(from) + _middle(to)) / 2.0f;
		for (size_t k = 0; k < from.size(); k++) {
			const size_t next = (k + 1) % from.size();
			_triangle(self, from[k], from[next], to[next], inside, color);
			_triangle(self, from[k], to[next], to[k], inside, color);
		}
	}
	const auto inside = (_middle(rings.front()) + _middle(rings.back())) / 2.0f;
	for (const auto* end : {&rings.front(), &rings.back()}) {
		for (size_t k = 1; k + 1 < end->size(); k++) {
			_triangle(self, (*end)[0], (*end)[k], (*end)[k+1], inside, color);
		}
	}
}

// a box without sharp edges
static void _block(Mesh& self, const glm::vec3& min, const glm::vec3& max, float round, const glm::vec3& color) {
	mu::Vec<Ring> rings(mu::memory::tmp());
	for (const auto& [z, less] : {std::pair{min.z, round}, std::pair{min.z + round, 0.0f}, std::pair{max.z - round, 0.0f}, std::pair{max.z, round}}) {
		const glm::vec2 a = glm::vec2(min) + less, b = glm::vec2(max) - less;
		const float r = round;
		rings.push_back(Ring {{a.x + r, a.y, z}, {b.x - r, a.y, z}, {b.x, a.y + r, z}, {b.x, b.y - r, z}, {b.x - r, b.y, z}, {a.x + r, b.y, z}, {a.x, b.y - r, z}, {a.x, a.y + r, z}});
	}
	_loft(self, rings, color);
}

struct TubePoint {
	glm::vec3 place;
	float radius;
};

static void _tube(Mesh& self, const mu::Vec<TubePoint>& points, const glm::vec3& color, int sides = 8) {
	mu::Vec<Ring> rings(mu::memory::tmp());
	glm::vec3 side {1, 0, 0};
	for (size_t i = 0; i < points.size(); i++) {
		const auto way = glm::normalize(points[std::min(i + 1, points.size() - 1)].place - points[i > 0 ? i - 1 : 0].place);
		side -= way * glm::dot(way, side);
		side = glm::length(side) > 0.1f ? glm::normalize(side) : glm::normalize(glm::cross(way, glm::vec3{0.3f, 0.5f, 0.8f}));
		const auto up = glm::cross(way, side);
		Ring ring;
		for (int k = 0; k < sides; k++) {
			const float angle = RADIANS_MAX * k / sides;
			ring.push_back(points[i].place + points[i].radius * (std::cos(angle) * side + std::sin(angle) * up));
		}
		rings.push_back(std::move(ring));
	}
	_loft(self, rings, color);
}

///////////////////////////// what is there /////////////////////////////

// meshes.frag makes nothing darker than BLACK in a cockpit
constexpr glm::vec3 BLACK {0.19f, 0.19f, 0.2f}, LEVER {0.3f, 0.3f, 0.31f}, CUSHION {0.27f, 0.28f, 0.24f}, METAL {0.55f, 0.56f, 0.57f}, LABEL {0.62f, 0.62f, 0.58f};

struct Maker {
	CockpitKind kind;
	CollisionModel there;       // all that the file has, and the board
	mu::Vec<glm::vec3> eyes;    // of all views from inside
	mu::Vec<glm::vec3> gauges;  // nine places on each of them
	glm::vec3 color;            // of the walls
	glm::vec2 ahead;            // half of the picture ahead at a distance of 1, in the widest window. With a panel it shows more, see hud_panel_fovy()
	Mesh fixed;                 // what doesn't move
	mu::Vec<CockpitPart>& parts;
};

struct Seat {
	glm::vec3 eye;
	bool has_wall[2]; // left and right, else another seat is there
	float floor;      // below the eye
	float pan;        // same, where one sits
};

// how far it is from there along the way to what the file has, or all of the way
static float _room(const Maker& self, const glm::vec3& from, const glm::vec3& way) {
	float t;
	glm::vec3 normal;
	return glm::length(way) * (collision_model_segment_hit(self.there, from, from + way, t, normal) ? t : 1);
}

constexpr float FLOOR_MAX = 1.8f, WALL_MAX = 2.5f, FRONT_MAX = 2;

// z: before the eye, from: a height below it that is above the floor and below the board
static float _floor(const Maker& self, const glm::vec3& eye, float z, float from = 0) {
	return from + _room(self, eye + glm::vec3{0, from, z}, {0, FLOOR_MAX - from, 0});
}

// side: -1 is left and 1 is right
static float _wall(const Maker& self, const glm::vec3& eye, float side, float y, float z) {
	return _room(self, eye + glm::vec3{0, y, z}, {side * WALL_MAX, 0, 0});
}

static bool _hides_gauge(const Maker& self, const AABB& box) {
	const auto model = collision_model_from_box({ box.min - 0.01f, box.max + 0.01f });
	float t;
	glm::vec3 normal;
	return std::any_of(self.eyes.begin(), self.eyes.end(), [&](const auto& eye) {
		return std::any_of(self.gauges.begin(), self.gauges.end(), [&](const auto& gauge) { return collision_model_segment_hit(model, eye, gauge, t, normal); });
	});
}

// Is there room for a part in this box around the eye: nothing of the file is there or before it, and it's below the picture ahead and hides
// no gauge from anybody
static bool _is_free(const Maker& self, const glm::vec3& eye, const glm::vec3& min, const glm::vec3& max) {
	constexpr float BELOW = 0.45f; // more than the tangent of half of PerspectiveProjection::fovy
	if (min.y < BELOW * max.z) {
		return false;
	}
	const AABB box { eye + min, eye + max };
	const auto here = glm::identity<glm::mat4>();
	glm::vec3 point, normal;
	float t;
	return !collision_models_touch(collision_model_from_box(box), self.there, here, here, point)
		&& !collision_model_segment_hit(self.there, eye, eye + (min + max) / 2.0f, t, normal) && !_hides_gauge(self, box);
}

///////////////////////////// parts /////////////////////////////

static Mesh& _part_add(Maker& self, CockpitControl control, const glm::vec3& pivot, const glm::vec3& hub = {}) {
	self.parts.push_back({ .mesh = { .name = "cockpit", .is_smooth_by_angle = true }, .control = control, .pivot = pivot, .hub = hub });
	return self.parts.back().mesh;
}

// half of what is between two pilots
static float _pedestal_half(const Seat& seat) {
	return clamp(std::abs(seat.eye.x) - 0.23f, 0.045f, 0.13f);
}

static void _seat_add(Maker& self, const Seat& seat) {
	float half = 0.23f;
	for (const float side : {-1, 1}) {
		if (!seat.has_wall[side > 0]) {
			half = std::min(half, std::abs(seat.eye.x) - _pedestal_half(seat) - 0.005f);
		}
		for (const float z : {-0.25f, 0.1f}) {
			half = std::min(half, _wall(self, seat.eye, side, seat.pan, z) - 0.04f);
		}
	}
	if (half < 0.1f) {
		return;
	}
	const auto at = [&](float x, float y, float z) { return seat.eye + glm::vec3{x, y, z}; };
	const float bottom = std::min(seat.pan + 0.16f, seat.floor);
	_block(self.fixed, at(-half, seat.pan, -0.3f), at(half, bottom, 0.12f), 0.03f, CUSHION);
	for (const float side : {-1, 1}) { // its edges
		const float x = side * (half - 0.02f);
		_block(self.fixed, at(x - 0.02f, seat.pan - 0.05f, -0.3f), at(x + 0.02f, bottom, 0.08f), 0.015f, 0.8f * self.color);
	}
	// shortcut: the back ends below the eye, although real ones have a head rest there: one has to see who is behind
	if (_is_free(self, seat.eye, {-half, 0.14f, -0.42f}, {half, seat.pan, -0.31f})) {
		_block(self.fixed, at(-0.85f * half, 0.14f, -0.42f), at(0.85f * half, seat.pan, -0.31f), 0.03f, CUSHION);
	}
}

static void _stick_add(Maker& self, const Seat& seat) {
	const float top = seat.pan - 0.14f;
	for (float z = 0.42f; z > 0.17f; z -= 0.04f) {
		const float floor = _floor(self, seat.eye, z, seat.pan), length = floor - top;
		const float sway = 0.03f + 0.2f * length;
		if (length < 0.12f || !_is_free(self, seat.eye, {-sway, top - 0.01f, z - sway}, {sway, floor - 0.07f, z + sway})) {
			continue;
		}
		_tube(self.fixed, {{seat.eye + glm::vec3{0, floor, z}, 0.07f}, {seat.eye + glm::vec3{0, floor - 0.03f, z}, 0.055f}, {seat.eye + glm::vec3{0, floor - 0.07f, z}, 0.02f}}, BLACK);
		auto& mesh = _part_add(self, CockpitControl::STICK, seat.eye + glm::vec3{0, floor, z});
		const float grip = std::min(0.12f, 0.4f * length);
		_tube(mesh, {{{0, -0.02f, 0}, 0.012f}, {{0, -(length - grip), 0}, 0.012f}}, LEVER);
		_tube(mesh, {{{0, -(length - grip), 0}, 0.02f}, {{0, -(length - 0.6f * grip), 0.004f}, 0.016f}, {{0, -(length - 0.25f * grip), 0.006f}, 0.019f}, {{0, -length, -0.004f}, 0.022f}}, BLACK);
		_tube(mesh, {{{0.008f, -length, -0.012f}, 0.006f}, {{0.008f, -length - 0.008f, -0.013f}, 0.005f}}, {0.6f, 0.08f, 0.06f}, 6);
		_tube(mesh, {{{0, -(length - 0.35f * grip), 0.014f}, 0.005f}, {{0, -(length - 0.6f * grip), 0.028f}, 0.005f}}, {0.5f, 0.07f, 0.05f}, 6); // trigger
		return;
	}
}

static void _pedals_add(Maker& self, const Seat& seat) {
	for (float z = 0.92f; z > 0.4f; z -= 0.04f) {
		const float floor = _floor(self, seat.eye, z, seat.pan), top = floor - 0.2f;
		const float apart = std::min({0.11f, _wall(self, seat.eye, -1, top, z) - 0.07f, _wall(self, seat.eye, 1, top, z) - 0.07f});
		if (apart < 0.05f || !_is_free(self, seat.eye, {-apart - 0.05f, top, z - 0.08f}, {apart + 0.05f, floor - 0.02f, z + 0.1f})) {
			continue;
		}
		for (const float side : {-1, 1}) {
			const float half = std::min(0.045f, apart - 0.01f);
			auto& mesh = _part_add(self, side < 0 ? CockpitControl::LEFT_PEDAL : CockpitControl::RIGHT_PEDAL, seat.eye + glm::vec3{side * apart, floor, z});
			mu::Vec<Ring> plate;
			for (const float x : {-half, half}) { // it leans to the front
				plate.push_back({{x, -0.05f, -0.01f}, {x, -0.19f, 0.03f}, {x, -0.19f, 0.045f}, {x, -0.05f, 0.005f}});
			}
			_loft(mesh, plate, METAL);
			for (const float y : {-0.08f, -0.115f, -0.15f}) {
				const float ahead = -0.01f + 0.04f * (-0.05f - y) / 0.14f;
				_tube(mesh, {{{-0.8f * half, y, ahead}, 0.005f}, {{0.8f * half, y, ahead}, 0.005f}}, BLACK, 5);
			}
			_tube(mesh, {{{0, -0.12f, 0.03f}, 0.01f}, {{0, 0, 0.05f}, 0.01f}}, LEVER, 6);
		}
		return;
	}
}

// a wheel with two horns, around its middle, for hands at both sides
static void _yoke_shape(Mesh& mesh, float half) {
	for (const float side : {-1, 1}) {
		_tube(mesh, {{{0, 0.01f, 0}, 0.014f}, {{side * 0.6f * half, 0.02f, 0}, 0.013f}, {{side * 0.93f * half, 0.005f, 0}, 0.014f}, {{side * half, -0.03f, 0}, 0.016f}, {{side * 0.96f * half, -0.09f, -0.005f}, 0.016f}}, BLACK);
	}
	_block(mesh, {-0.045f, -0.025f, -0.02f}, {0.045f, 0.045f, 0.02f}, 0.01f, LEVER);
}

static void _yoke_add(Maker& self, const Seat& seat) {
	constexpr float HALF = 0.15f, AROUND = 0.18f; // m: of the yoke, and what it needs when it turns
	const float top = std::max(0.3f, seat.pan - 0.3f);
	for (float y = top; y < seat.floor - 0.2f; y += 0.03f) {
		for (float z = 0.42f; z > 0.17f; z -= 0.03f) {
			const float floor = _floor(self, seat.eye, z + 0.1f, seat.pan), travel = 0.03f + (floor - y) * std::sin(COLUMN_ANGLE);
			if (!_is_free(self, seat.eye, {-AROUND, y - AROUND, z - travel}, {AROUND, y + AROUND, z + travel})
				|| !_is_free(self, seat.eye, {-0.03f, y, z - 0.02f}, {0.03f, floor - 0.1f, z + 0.14f})) {
				continue;
			}
			const auto base = seat.eye + glm::vec3{0, floor, z + 0.1f}, hub = glm::vec3{0, y - floor, -0.1f};
			_tube(_part_add(self, CockpitControl::COLUMN, base), {{{0, 0, 0}, 0.026f}, {hub + glm::vec3{0, 0.03f, 0.03f}, 0.02f}, {hub, 0.016f}}, LEVER);
			_yoke_shape(_part_add(self, CockpitControl::YOKE, base, hub), HALF);
			return;
		}
	}
}

// out of the board
static void _wheel_add(Maker& self, const Seat& seat) {
	constexpr float HALF = 0.14f, TRAVEL = 0.05f, AROUND = 0.17f;
	for (float y = 0.3f; y < seat.floor - 0.2f; y += 0.03f) {
		const float board = _room(self, seat.eye + glm::vec3{0, y, 0}, {0, 0, FRONT_MAX});
		const float z = std::min(board - 0.14f, 0.5f);
		if (z < 0.2f || board >= FRONT_MAX || !_is_free(self, seat.eye, {-AROUND, y - AROUND, z - TRAVEL - 0.03f}, {AROUND, y + AROUND, z + TRAVEL + 0.03f})) {
			continue;
		}
		auto& mesh = _part_add(self, CockpitControl::WHEEL, seat.eye + glm::vec3{0, y, z});
		_yoke_shape(mesh, HALF);
		_tube(mesh, {{{0, 0.01f, 0}, 0.012f}, {{0, 0.01f, board - z + TRAVEL}, 0.012f}}, METAL);
		return;
	}
}

// place: where it turns
static void _throttle_add(Maker& self, const glm::vec3& place, int levers) {
	auto& mesh = _part_add(self, CockpitControl::THROTTLE, place);
	for (int i = 0; i < levers; i++) {
		const float x = (i - (levers - 1) / 2.0f) * 0.032f;
		_tube(mesh, {{{x, 0, 0}, 0.006f}, {{x, -0.1f, 0}, 0.006f}}, METAL, 6);
		_block(mesh, {x - 0.014f, -0.135f, -0.022f}, {x + 0.014f, -0.095f, 0.022f}, 0.008f, BLACK);
	}
}

struct Span { float from, to; }; // from the left to the right

// Switches, lamps and small panels on what looks up, from z_min to z_max, as wide as it is there. Which ones follows only from where they are.
static void _switches_add(Mesh& mesh, float y, float z_min, float z_max, const std::function<Span(float)>& width_at) {
	constexpr float LONG = 0.11f, GAP = 0.012f;
	int n = 0;
	for (float z = z_min; z + LONG < z_max; z += LONG + GAP, n++) {
		const auto first = width_at(z), last = width_at(z + LONG);
		const float width = std::min(first.to - first.from, last.to - last.from);
		if (width < 0.05f) {
			continue;
		}
		// part: of the way from the left to the right
		const auto on = [&](float part, float along, float above) {
			const float where = along / LONG;
			return glm::vec3{glm::mix(glm::mix(first.from, last.from, where), glm::mix(first.to, last.to, where), part), y - above, z + along};
		};
		mu::Vec<Ring> plate(mu::memory::tmp());
		for (const float along : {0.0f, LONG}) {
			plate.push_back({on(0, along, 0.004f), on(1, along, 0.004f), on(1, along, -0.004f), on(0, along, -0.004f)});
		}
		_loft(mesh, plate, n % 3 == 1 ? 1.25f * BLACK : BLACK);
		const int across = std::max(int(width / 0.035f), 1);
		for (int i = 0; i < across; i++) {
			for (int row = 0; row < 3; row++) {
				const float part = (i + 0.5f) / across, along = LONG * (row + 0.5f) / 3;
				const int kind = (n * 7 + i * 5 + row * 3) % 8;
				if (kind < 6) { // what is written beside it
					const float half = 0.008f / width, near = along + 0.013f, far = near + 0.003f;
					_triangle(mesh, on(part - half, near, 0.0045f), on(part + half, near, 0.0045f), on(part + half, far, 0.0045f), on(part, near, 0), LABEL);
					_triangle(mesh, on(part - half, near, 0.0045f), on(part + half, far, 0.0045f), on(part - half, far, 0.0045f), on(part, near, 0), LABEL);
				}
				if (kind < 3) { // knob
					_tube(mesh, {{on(part, along, 0.003f), 0.009f}, {on(part, along, 0.016f), 0.007f}}, LEVER, 6);
				} else if (kind < 6) { // switch
					_tube(mesh, {{on(part, along, 0.003f), 0.003f}, {on(part, along + (kind - 4) * 0.006f, 0.018f), 0.0025f}}, METAL, 4);
				} else if (kind == 6) { // button
					const glm::vec3 colors[] {{0.5f, 0.42f, 0.12f}, {0.55f, 0.12f, 0.08f}, {0.15f, 0.35f, 0.2f}, {0.4f, 0.4f, 0.4f}};
					_tube(mesh, {{on(part, along, 0.003f), 0.006f}, {on(part, along, 0.008f), 0.006f}}, colors[(n + i + row) % 4], 4);
				}
			}
		}
	}
}

// Along a wall, with the throttle on the left one. A small one is only what the throttle needs. False if there is no room.
static bool _console_add(Maker& self, const Seat& seat, float side, bool is_small) {
	const float z_min = is_small ? -0.05f : -0.3f, z_max = is_small ? 0.35f : 0.8f;
	const float top = is_small ? 0.55f * seat.floor : seat.pan - 0.04f, bottom = is_small ? top + 0.08f : seat.floor;
	const bool has_throttle = side < 0 && (self.kind == CockpitKind::FIGHTER || is_small);
	constexpr float STEP = 0.1f, slot = 0.16f; // where the lever is
	mu::Vec<Ring> rings;
	mu::Vec<Span> spans; // of its upper side, one for each ring
	float z_begin = 0, out_before = 0;
	for (float z = z_min; z <= z_max + 0.001f; z += STEP) {
		// what is there may come nearer between top and bottom, so the narrowest place counts
		const float out_top = _wall(self, seat.eye, side, top, z) - 0.004f, out_bottom = std::min(_wall(self, seat.eye, side, bottom - 0.03f, z) - 0.004f, out_top);
		const float in = std::max(out_top - (is_small ? 0.07f : 0.2f), is_small ? 0.0f : 0.13f);
		const bool turns = !rings.empty() && std::abs(out_top - out_before) > STEP; // to the front of the cockpit
		out_before = out_top;
		if (turns || out_top > WALL_MAX - 0.1f || out_top - in < 0.04f || (!is_small && _floor(self, seat.eye + glm::vec3{side * (in + 0.01f), 0, 0}, z) < bottom - 0.12f)) {
			if (rings.empty()) {
				continue;
			}
			break;
		}
		if (rings.empty()) {
			z_begin = z;
		}
		const auto at = [&](float x, float y) { return seat.eye + glm::vec3{side * x, y, z}; };
		const float low = std::min(in + 0.02f, out_bottom - 0.01f);
		rings.push_back({at(out_top, top), at(in + 0.015f, top), at(in, top + 0.015f), at(low, bottom), at(std::max(out_bottom, low + 0.005f), bottom)});
		spans.push_back(side < 0 ? Span{-out_top + 0.012f, -in - 0.02f} : Span{in + 0.02f, out_top - 0.012f});
	}
	if (rings.size() < 2) {
		return false;
	}
	const float z_end = z_begin + STEP * (rings.size() - 1);
	const auto span = [&](float z) { // around the eye
		const float at = clamp((z - z_begin) / STEP, 0.0f, rings.size() - 1.001f);
		const auto &near = spans[int(at)], &far = spans[int(at) + 1];
		return Span {glm::mix(near.from, far.from, at - int(at)), glm::mix(near.to, far.to, at - int(at))};
	};
	for (const float z : {z_begin + 0.02f, z_end - 0.02f}) {
		if (!_is_free(self, seat.eye, {span(z).from, top - 0.02f, z - 0.01f}, {std::max(span(z).to, span(z).from + 0.01f), top - 0.005f, z + 0.01f})) {
			return false;
		}
	}
	_loft(self.fixed, rings, self.color);

	const auto width_at = [&](float z) { return Span {seat.eye.x + span(z - seat.eye.z).from, seat.eye.x + span(z - seat.eye.z).to}; };
	const auto switches_add = [&](float from, float to) {
		if (!is_small) {
			_switches_add(self.fixed, seat.eye.y + top, seat.eye.z + from, seat.eye.z + to, width_at);
		}
	};
	if (has_throttle && z_begin < slot - 0.1f && z_end > slot + 0.1f) {
		const float middle = (span(slot).from + span(slot).to) / 2;
		_block(self.fixed, seat.eye + glm::vec3{middle - 0.03f, top - 0.012f, slot - 0.1f}, seat.eye + glm::vec3{middle + 0.03f, top + 0.01f, slot + 0.1f}, 0.006f, BLACK);
		_throttle_add(self, seat.eye + glm::vec3{middle, top + 0.01f, slot}, 1);
		switches_add(z_begin + 0.02f, slot - 0.11f);
		switches_add(slot + 0.11f, z_end);
	} else {
		switches_add(z_begin + 0.02f, z_end);
	}
	return true;
}

// between two pilots, with the throttles
static void _pedestal_add(Maker& self, const Seat& seat, float side, int levers) {
	const float middle = side * std::abs(seat.eye.x), half = _pedestal_half(seat);
	for (float top = seat.pan - 0.1f; top < seat.floor - 0.15f; top += 0.05f) { // not before the gauges
		for (float z = 0.75f; z > 0.2f; z -= 0.05f) {
			if (!_is_free(self, seat.eye, {middle - half, top - 0.15f, -0.1f}, {middle + half, seat.floor - 0.03f, z})) {
				continue;
			}
			const auto at = [&](float x, float y, float z) { return seat.eye + glm::vec3{middle + x, y, z}; };
			_block(self.fixed, at(-half, top, -0.12f), at(half, seat.floor, z), 0.015f, self.color);
			const float slot = std::min(0.22f, z - 0.12f), wide = std::min(0.02f + 0.018f * levers, half - 0.01f);
			_block(self.fixed, at(-wide, top - 0.012f, slot - 0.1f), at(wide, top + 0.01f, slot + 0.1f), 0.006f, BLACK);
			_throttle_add(self, at(0, top + 0.01f, slot), levers);
			const auto width_at = [&](float) { return Span {seat.eye.x + middle - half + 0.02f, seat.eye.x + middle + half - 0.02f}; };
			_switches_add(self.fixed, seat.eye.y + top, seat.eye.z - 0.1f, seat.eye.z + slot - 0.11f, width_at);
			_switches_add(self.fixed, seat.eye.y + top, seat.eye.z + slot + 0.11f, seat.eye.z + z, width_at);
			return;
		}
	}
}

static void _collective_add(Maker& self, const Seat& seat) {
	const float x = -0.27f, y = seat.floor - 0.12f;
	if (_is_free(self, seat.eye, {x - 0.03f, seat.pan - 0.12f, -0.2f}, {x + 0.03f, seat.floor - 0.04f, 0.32f})) {
		auto& mesh = _part_add(self, CockpitControl::COLLECTIVE, seat.eye + glm::vec3{x, y, -0.18f});
		_tube(mesh, {{{0, 0, 0}, 0.016f}, {{0, -0.03f, 0.28f}, 0.014f}}, LEVER);
		_tube(mesh, {{{0, -0.03f, 0.28f}, 0.02f}, {{0, -0.045f, 0.42f}, 0.02f}}, BLACK);
		_block(mesh, {-0.03f, -0.075f, 0.41f}, {0.03f, -0.02f, 0.47f}, 0.012f, BLACK);
	}
}

// Rails on the upper edge of the walls, and hoops of a canopy if the file has no frame at all. All of them stay out of the picture ahead.
static void _frame_add(Maker& self, const Seat& pilot, bool has_canopy) {
	const auto& eye = pilot.eye;
	struct Sill { float x, y; };
	const auto sill = [&](float side, float z) -> Sill {
		Sill out {WALL_MAX, 0};
		float step = 0.032f;
		for (float y = 0.75f * pilot.floor; y > -0.3f; y -= step) {
			const float x = _wall(self, eye, side, y, z);
			if (x < WALL_MAX - 0.1f && x < out.x + 0.1f && x > 0.15f) {
				out = {x, y};
			} else if (out.x < WALL_MAX && step > 0.0005f) { // above the edge, which has to be exact, or the rail is wavy
				y += step;
				step /= 2;
			} else {
				return out;
			}
		}
		return {WALL_MAX, 0}; // it's closed up there
	};
	for (const float side : {-1, 1}) {
		constexpr float STEP = 0.075f, RADIUS = 0.014f, FRONT = 1.04f;
		mu::Vec<TubePoint> rail;
		for (float z = -0.75f; z < FRONT + STEP; z += STEP) {
			const auto [x, y] = sill(side, z);
			const auto place = eye + glm::vec3{side * (x - 0.012f), y + 0.024f, z};
			// where the edge climbs a post of the canopy, or goes across to the other side, it isn't a sill anymore
			const auto way = rail.empty() ? glm::vec3(0) : glm::abs(place - rail.back().place);
			const bool goes_on = x < WALL_MAX && z < FRONT && way.y < 0.4f * STEP && way.x < 0.7f * STEP
				&& (rail.empty() || !_hides_gauge(self, { glm::min(place, rail.back().place) - RADIUS, glm::max(place, rail.back().place) + RADIUS }));
			if (!goes_on) {
				if (rail.size() > 5) {
					_tube(self.fixed, rail, 0.85f * self.color, 6);
				}
				rail.clear();
			}
			if (x < WALL_MAX) {
				rail.push_back({place, RADIUS});
			}
		}
	}
	if (!has_canopy) {
		return;
	}
	constexpr float TOP = -0.26f;
	const auto hoop_at = [&](float z) {
		const auto left = sill(-1, z), right = sill(1, z);
		mu::Vec<TubePoint> hoop;
		constexpr int STEPS = 14;
		for (int i = 0; i <= STEPS && left.x < WALL_MAX && right.x < WALL_MAX; i++) {
			const float part = float(i) / STEPS, angle = part * RADIANS_MAX / 2, bottom = glm::mix(left.y, right.y, part) + 0.02f;
			const float x = glm::mix(-left.x, right.x, 0.5f - 0.5f * std::copysign(std::pow(std::abs(std::cos(angle)), 0.75f), std::cos(angle)));
			const float y = glm::mix(bottom, TOP, std::pow(std::max(std::sin(angle), 0.0f), 0.75f));
			if (std::abs(x) - 0.03f < self.ahead.x * z && std::abs(y) - 0.03f < self.ahead.y * z) {
				return mu::Vec<TubePoint>{}; // in the picture ahead
			}
			hoop.push_back({eye + glm::vec3{x, y, z}, 0.02f});
		}
		return hoop;
	};
	const auto hoop_add = [&](float z_first, float z_last) {
		for (float z = z_first; z >= z_last; z -= 0.03f) {
			if (const auto hoop = hoop_at(z); !hoop.empty()) {
				_tube(self.fixed, hoop, 0.85f * self.color, 6);
				return;
			}
		}
	};
	hoop_add(0.27f, 0);
	if (std::none_of(self.eyes.begin(), self.eyes.end(), [&](const auto& other) { return other.z < eye.z - 0.5f; })) { // it would be before them
		hoop_add(-0.5f, -0.5f);
	}
}

///////////////////////////// all of it /////////////////////////////

// Walls, floor and front for who has no model at all, like the CESSNA_172R. Then it's as if the file had them.
static void _hull_add(Maker& self, const glm::vec3& eye) {
	float half = std::abs(eye.x) + 0.32f;
	for (const auto& vertex : self.there.vertices) { // the board ends at the walls
		half = std::max(half, std::abs(vertex.x));
	}
	const bool has_roof = self.kind == CockpitKind::LIGHT || self.kind == CockpitKind::CABIN || self.kind == CockpitKind::HELICOPTER;
	const float floor = 1.0f, sill = 0.34f, back = -0.9f, front = 0.95f;
	const auto at = [&](float x, float y, float z) { return glm::vec3{x, eye.y + y, eye.z + z}; };
	const auto quad = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
		_triangle(self.fixed, a, b, c, eye, self.color);
		_triangle(self.fixed, a, c, d, eye, self.color);
	};
	quad(at(-half, floor, back), at(half, floor, back), at(half, floor, front), at(-half, floor, front));
	quad(at(-half, sill, back), at(half, sill, back), at(half, floor, back), at(-half, floor, back));
	quad(at(-half, sill, front), at(half, sill, front), at(half, floor, front), at(-half, floor, front));
	for (const float x : {-half, half}) {
		quad(at(x, sill, back), at(x, sill, front), at(x, floor, front), at(x, floor, back));
	}
	if (has_roof) {
		constexpr float ROOF = -0.27f, ROOF_FRONT = 0.15f; // out of the picture ahead
		quad(at(-half, ROOF, back), at(half, ROOF, back), at(half, ROOF, ROOF_FRONT), at(-half, ROOF, ROOF_FRONT));
		for (const float x : {-half, half}) {
			for (const auto& [top, bottom] : {std::pair{ROOF_FRONT, ROOF_FRONT}, std::pair{-0.25f, -0.25f}, std::pair{back, back}}) {
				_tube(self.fixed, {{at(x, ROOF, top), 0.025f}, {at(x, sill, bottom), 0.025f}}, self.color, 6);
			}
		}
	}
	self.there.vertices.insert(self.there.vertices.end(), self.fixed.vertices.begin(), self.fixed.vertices.end());
	self.there = collision_model_new(std::move(self.there.vertices));
}

// of all faces, big ones count more
static glm::vec3 _color_of(const Model& model) {
	glm::vec3 sum {};
	float area_all = 0;
	meshes_foreach(model.meshes, [&](const Mesh& mesh) {
		for (const auto& face : mesh.faces) {
			for (size_t i = 0; i + 2 < face.vertices_ids.size(); i += 3) {
				const auto& a = mesh.vertices[face.vertices_ids[i]];
				const float area = glm::length(glm::cross(mesh.vertices[face.vertices_ids[i+1]] - a, mesh.vertices[face.vertices_ids[i+2]] - a));
				sum += area * glm::vec3(face.color);
				area_all += area;
			}
		}
		return true;
	});
	const auto color = area_all > 0 ? sum / area_all : glm::vec3(0.3f);
	const float gray = glm::dot(color, glm::vec3(1 / 3.0f));
	return glm::mix(color, glm::vec3(std::max(gray, 0.42f)), 0.9f); // some are black, or have parts of a loud blue
}

void cockpit_make(Aircraft& self) {
	cockpit_free(self.cockpit);
	self.cockpit.is_made = true;

	Maker maker { .kind = _kind(self), .there = collision_model_from_model(self.cockpit_model), .color = _color_of(self.cockpit_model), .ahead = self.panel.in_aircraft ? glm::vec2{2.4f, 1.3f} : glm::vec2{1, 0.5f}, .parts = self.cockpit.parts };
	maker.fixed.name = "cockpit";
	maker.fixed.is_smooth_by_angle = true;

	// somebody sits at each place that the file has a camera for, and beside a pilot who isn't in the middle
	mu::Vec<Seat> seats;
	const auto seat_add = [&seats](const glm::vec3& eye) {
		if (std::none_of(seats.begin(), seats.end(), [&](const auto& seat) { return std::hypot(seat.eye.x - eye.x, seat.eye.z - eye.z) < 0.3f; })) {
			seats.push_back({ .eye = eye, .has_wall = {true, true} });
		}
	};
	const auto pilot = self.cockpit_pos;
	seat_add(pilot);
	maker.eyes.push_back(pilot);
	for (const auto& camera : self.excameras) {
		if (camera.inside) {
			seat_add(camera.pos);
			maker.eyes.push_back(camera.pos);
		}
	}
	const bool is_side_by_side = std::abs(pilot.x) > 0.15f;
	if (is_side_by_side) {
		seat_add({-pilot.x, pilot.y, pilot.z});
	}

	const auto& panel = self.panel;
	if (panel.exists && panel.in_aircraft) {
		for (const auto& gauge : panel.gauges) {
			for (int i = 0; i < 9; i++) {
				maker.gauges.push_back(panel.transformation * glm::vec4{glm::mix(gauge.min, gauge.max, glm::vec2{i % 3, i / 3} / 2.0f), -0.01f, 1});
			}
		}
		for (const auto& vertex : panel.board.vertices) {
			maker.there.vertices.push_back(panel.transformation * glm::vec4{vertex.x, -vertex.y, vertex.z, 1});
		}
		maker.there = collision_model_new(std::move(maker.there.vertices));
	}
	if (collision_model_from_model(self.cockpit_model).vertices.empty()) {
		_hull_add(maker, pilot);
	}

	for (auto& seat : seats) {
		seat.floor = _floor(maker, seat.eye, 0.1f);
		seat.pan = std::min(0.72f * seat.floor, 0.75f);
		for (const auto& other : seats) {
			if (std::abs(other.eye.z - seat.eye.z) < 0.5f && std::abs(other.eye.x - seat.eye.x) > 0.2f) {
				seat.has_wall[other.eye.x > seat.eye.x] = false;
			}
		}
	}
	const auto& there = maker.there.vertices;
	const bool has_frame = std::any_of(there.begin(), there.end(), [&](const auto& vertex) {
		const auto at = vertex - pilot;
		return at.y < -0.05f && at.z > -0.4f && at.z < 1.5f; // more than a head rest
	});
	for (size_t i = 0; i < seats.size(); i++) {
		const auto& seat = seats[i];
		if (seat.floor > FLOOR_MAX - 0.05f || seat.floor < 0.35f) {
			continue; // there is none, or somebody has put the eye next to it
		}
		_seat_add(maker, seat);
		for (const float side : {-1, 1}) {
			if (seat.has_wall[side > 0] && maker.kind != CockpitKind::LIGHT) {
				const bool is_fighter = maker.kind == CockpitKind::FIGHTER || maker.kind == CockpitKind::PROPELLER_FIGHTER;
				if (maker.kind != CockpitKind::PROPELLER_FIGHTER && _console_add(maker, seat, side, false)) {
					continue;
				}
				if (is_fighter && side < 0) {
					_console_add(maker, seat, side, true);
				}
			}
		}
		_pedals_add(maker, seat);
		switch (maker.kind) {
		case CockpitKind::HELICOPTER: _collective_add(maker, seat); [[fallthrough]];
		case CockpitKind::FIGHTER: case CockpitKind::PROPELLER_FIGHTER: _stick_add(maker, seat); break;
		case CockpitKind::LIGHT: _wheel_add(maker, seat); break;
		case CockpitKind::CABIN: _yoke_add(maker, seat); break;
		}
		if (i == 0 && is_side_by_side && (maker.kind == CockpitKind::CABIN || maker.kind == CockpitKind::LIGHT)) {
			_pedestal_add(maker, seat, pilot.x < 0 ? 1 : -1, maker.kind == CockpitKind::LIGHT ? 1 : 2);
		}
	}
	_frame_add(maker, seats[0], !has_frame);

	if (!maker.fixed.vertices.empty()) {
		self.cockpit.parts.push_back({ .mesh = std::move(maker.fixed) });
	}
	for (auto& part : self.cockpit.parts) {
		mesh_load_to_gpu(part.mesh);
	}
}

void cockpit_free(Cockpit& self) {
	for (auto& part : self.parts) {
		mesh_unload_from_gpu(part.mesh);
	}
	self = {};
}

glm::mat4 cockpit_part_place(const CockpitPart& self, const AircraftControls& controls) {
	constexpr float STICK_ANGLE = glm::radians(11.0f), YOKE_ANGLE = glm::radians(55.0f), THROTTLE_ANGLE = glm::radians(32.0f), COLLECTIVE_ANGLE = glm::radians(16.0f);
	constexpr float PEDAL_TRAVEL = 0.05f, WHEEL_TRAVEL = 0.05f; // m
	constexpr glm::vec3 RIGHT {1, 0, 0}, FRONT {0, 0, 1};
	const auto to_pivot = glm::translate(self.pivot);
	const float ahead = clamp(controls.elevator + controls.trim, -1.0f, 1.0f); // as the elevator itself, see _aircraft_mesh_animate()
	switch (self.control) {
	case CockpitControl::NONE:       return to_pivot;
	case CockpitControl::STICK:      return to_pivot * glm::rotate(controls.aileron * STICK_ANGLE, FRONT) * glm::rotate(-ahead * STICK_ANGLE, RIGHT);
	case CockpitControl::COLUMN:     return to_pivot * glm::rotate(-ahead * COLUMN_ANGLE, RIGHT);
	case CockpitControl::YOKE:       return to_pivot * glm::rotate(-ahead * COLUMN_ANGLE, RIGHT) * glm::translate(self.hub) * glm::rotate(controls.aileron * YOKE_ANGLE, FRONT);
	case CockpitControl::WHEEL:      return to_pivot * glm::translate(ahead * WHEEL_TRAVEL * FRONT) * glm::rotate(controls.aileron * YOKE_ANGLE, FRONT);
	case CockpitControl::THROTTLE:   return to_pivot * glm::rotate((1 - 2 * controls.throttle) * THROTTLE_ANGLE, RIGHT);
	case CockpitControl::COLLECTIVE: return to_pivot * glm::rotate(controls.throttle * COLLECTIVE_ANGLE, RIGHT);
	case CockpitControl::LEFT_PEDAL: return to_pivot * glm::translate(-controls.rudder * PEDAL_TRAVEL * FRONT);
	case CockpitControl::RIGHT_PEDAL: return to_pivot * glm::translate(controls.rudder * PEDAL_TRAVEL * FRONT);
	}
	return to_pivot;
}
