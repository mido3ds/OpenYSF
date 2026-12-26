#include "land_map.h"

#include <algorithm>
#include <cmath>
#include <thread>

#include <glm/glm.hpp>

#include "field.h"
#include "shaders.gen.h"
#include "stp.h"
#include "terrain.h"

namespace uniforms {
	using namespace glm;
	#include "shaders/uniforms.h"
}
static_assert(std::size(LandPictures {}.levels) == uniforms::LAND_MAP_LEVELS);

///////////////////////////// what is built /////////////////////////////

static glm::vec2 _on_map(const glm::mat4& m, glm::vec2 p) {
	const auto q = m * glm::vec4{p.x, 0, p.y, 1};
	return {q.x, q.z};
}

static void _add_box(mu::Vec<LandTriangle>& out, const glm::mat4& m, glm::vec2 min, glm::vec2 max) {
	const auto a = _on_map(m, min), b = _on_map(m, {max.x, min.y}), c = _on_map(m, max), d = _on_map(m, {min.x, max.y});
	out.push_back({a, b, c});
	out.push_back({a, c, d});
}

// https://en.wikipedia.org/wiki/Hyperplane_separation_theorem
bool land_triangles_overlap(const LandTriangle& one, const LandTriangle& other) {
	const glm::vec2 p[] {one.a, one.b, one.c}, q[] {other.a, other.b, other.c};
	for (const auto* corners : {p, q}) {
		for (int i = 0; i < 3; i++) {
			const auto side = corners[(i+1) % 3] - corners[i];
			const float length = glm::length(side);
			if (length < 0.01f) {
				continue;
			}
			const glm::vec2 across = glm::vec2{-side.y, side.x} / length;
			float p_min = INFINITY, p_max = -INFINITY, q_min = INFINITY, q_max = -INFINITY;
			for (int j = 0; j < 3; j++) {
				const float a = glm::dot(p[j], across), b = glm::dot(q[j], across);
				p_min = std::min(p_min, a);
				p_max = std::max(p_max, a);
				q_min = std::min(q_min, b);
				q_max = std::max(q_max, b);
			}
			if (p_max < q_min + 0.05f || q_max < p_min + 0.05f) {
				return false;
			}
		}
	}
	return true;
}

float land_triangle_distance(const LandTriangle& self, glm::vec2 at) {
	const glm::vec2 corners[] {self.a, self.b, self.c};
	float nearest = INFINITY;
	int left = 0, right = 0;
	for (int i = 0; i < 3; i++) {
		const auto from = corners[i], side = corners[(i+1) % 3] - from, way = at - from;
		const float length2 = glm::dot(side, side);
		nearest = std::min(nearest, glm::length(way - (length2 > 0 ? side * std::clamp(glm::dot(way, side) / length2, 0.0f, 1.0f) : side)));
		const float across = side.x * way.y - side.y * way.x;
		left += across > 0;
		right += across < 0;
	}
	return left == 3 || right == 3 ? 0 : nearest;
}

struct Grid {
	glm::vec2 corner;
	float spacing;
	glm::ivec2 size;
};

// calls f(first, last) with the index of all cells that the triangle touches, row by row
template<typename F>
static void _cells_of(const Grid& grid, const LandTriangle& t, F f) {
	const glm::vec2 p[] {(t.a - grid.corner) / grid.spacing, (t.b - grid.corner) / grid.spacing, (t.c - grid.corner) / grid.spacing};
	const float first = std::max(std::min({p[0].y, p[1].y, p[2].y}), 0.0f), last = std::min(std::max({p[0].y, p[1].y, p[2].y}), grid.size.y - 1.0f);
	if (!(first <= last)) { // beside the grid, and maybe too far away for an int
		return;
	}
	for (int z = first; z <= last; z++) {
		// what of it is in this row
		float left = INFINITY, right = -INFINITY;
		const auto add = [&](float x) {
			left = std::min(left, x);
			right = std::max(right, x);
		};
		for (int i = 0; i < 3; i++) {
			const auto a = p[i], b = p[(i+1) % 3];
			if (a.y >= z && a.y <= z+1) {
				add(a.x);
			}
			for (const float side : {float(z), float(z+1)}) {
				if ((a.y < side) != (b.y < side)) {
					add(a.x + (b.x - a.x) * (side - a.y) / (b.y - a.y));
				}
			}
		}
		left = std::max(left, 0.0f);
		right = std::min(right, grid.size.x - 1.0f);
		if (left <= right) {
			f(size_t(z) * grid.size.x + size_t(left), size_t(z) * grid.size.x + size_t(right));
		}
	}
}

// How far each cell is from the next of these. 5 is a step to a neighbour, and 7 one to a diagonal neighbour:
// https://en.wikipedia.org/wiki/Chamfer_distance
static mu::Vec<uint16_t> _steps_to(const Grid& grid, const mu::Vec<LandTriangle>& built) {
	constexpr uint16_t NOTHING = 60000;
	const int width = grid.size.x, depth = grid.size.y;
	mu::Vec<uint16_t> steps(size_t(width) * depth, NOTHING);
	for (const auto& t : built) {
		_cells_of(grid, t, [&](size_t first, size_t last) { std::fill(steps.begin() + first, steps.begin() + last + 1, uint16_t(0)); });
	}
	// the outermost cells have fewer neighbours, but nothing is built there
	for (int z = 1; z < depth; z++) {
		auto* row = steps.data() + size_t(z) * width;
		const auto* before = row - width;
		for (int x = 1; x < width - 1; x++) {
			row[x] = std::min({int(row[x]), row[x-1] + 5, before[x] + 5, before[x-1] + 7, before[x+1] + 7});
		}
	}
	for (int z = depth - 2; z >= 0; z--) {
		auto* row = steps.data() + size_t(z) * width;
		const auto* after = row + width;
		for (int x = width - 2; x >= 1; x--) {
			row[x] = std::min({int(row[x]), row[x+1] + 5, after[x] + 5, after[x-1] + 7, after[x+1] + 7});
		}
	}
	return steps;
}

struct ColoredTriangle {
	LandTriangle triangle;
	bool is_fertile;
};

constexpr float FAR = 1e7f; // metres, there is nothing

// stays: where coasts don't move. clear: nothing grows there, and nowhere on land that isn't fertile
static void _cells_make(LandMap& self, const mu::Vec<LandTriangle>& stays, const mu::Vec<LandTriangle>& clear, const mu::Vec<ColoredTriangle>& land, bool is_fertile_around) {
	constexpr float STAYS = 20, BENDS_FULLY = 700, SPACING_MIN = 40, GROWS_FROM = 30, GROWS_FULLY = 90, LAND_AROUND = 20e3; // metres
	constexpr int CELLS_MAX = TEXTURE_SIDE_MAX;
	glm::vec2 min {INFINITY}, max {-INFINITY}, land_min {INFINITY}, land_max {-INFINITY};
	for (const auto* list : {&stays, &clear}) {
		for (const auto& t : *list) {
			min = glm::min(min, t.min());
			max = glm::max(max, t.max());
		}
	}
	for (const auto& [t, is_fertile] : land) {
		land_min = glm::min(land_min, t.min());
		land_max = glm::max(land_max, t.max());
	}
	if (min.x > max.x) {
		min = max = {0, 0};
	}
	if (land_min.x <= land_max.x) {
		const auto low = min - LAND_AROUND, high = max + LAND_AROUND;
		min = glm::min(min, glm::max(land_min, low));
		max = glm::max(max, glm::min(land_max, high));
	}
	min = glm::clamp(min, -FAR, FAR);
	max = glm::clamp(max, -FAR, FAR);
	const float widest = std::max(max.x - min.x, max.y - min.y);
	self.spacing = std::max(SPACING_MIN, widest / (CELLS_MAX - 2 * (BENDS_FULLY + STAYS) / SPACING_MIN - 8));
	const float margin = STAYS + BENDS_FULLY + 3 * self.spacing;
	self.corner = min - margin;
	self.size = glm::ivec2(glm::ceil((max - min + 2 * margin) / self.spacing));
	const Grid grid { self.corner, self.spacing, self.size };

	mu::Vec<uint16_t> to_stays, to_clear;
#ifdef __EMSCRIPTEN__ // has no threads
	to_stays = _steps_to(grid, stays);
	to_clear = _steps_to(grid, clear);
#else
	std::thread other([&] { to_stays = _steps_to(grid, stays); });
	to_clear = _steps_to(grid, clear);
	other.join();
#endif

	self.cells.assign(to_clear.size(), LandMap::Cell { .allowed = uint8_t(is_fertile_around ? 255 : 0) });
	for (const auto& [t, is_fertile] : land) {
		_cells_of(grid, t, [&, value = uint8_t(is_fertile ? 255 : 0)](size_t first, size_t last) {
			for (size_t i = first; i <= last; i++) {
				self.cells[i].allowed = value;
			}
		});
	}
	const auto ramp = [&](uint16_t steps, float from, float to) {
		const float distance = (steps / 5.0f - 1) * self.spacing; // it may be at the near end of its cell
		return uint8_t(glm::smoothstep(from, to, distance) * 255 + 0.5f);
	};
	for (size_t i = 0; i < self.cells.size(); i++) {
		self.cells[i].bend = ramp(to_stays[i], STAYS, STAYS + BENDS_FULLY);
		self.cells[i].allowed = std::min(self.cells[i].allowed, ramp(to_clear[i], GROWS_FROM, GROWS_FULLY));
	}
}

// 0 to 1, same as what the GPU does with cells_texture
static float _cells_at(const LandMap& self, glm::vec2 at, uint8_t LandMap::Cell::*member) {
	const auto p = glm::clamp((at - self.corner) / self.spacing - 0.5f, glm::vec2(0), glm::vec2(self.size - 1));
	if (self.cells.empty() || !(p.x >= 0 && p.y >= 0)) {
		return 0; // not a number
	}
	const glm::ivec2 low(p), high = glm::min(low + 1, self.size - 1);
	const auto part = p - glm::vec2(low);
	const auto value = [&](int x, int z) { return float(self.cells[size_t(z)*self.size.x + x].*member); };
	return glm::mix(glm::mix(value(low.x, low.y), value(high.x, low.y), part.x), glm::mix(value(low.x, high.y), value(high.x, high.y), part.x), part.y) / 255;
}

glm::vec2 land_map_in_file(const LandMap& self, glm::vec2 at) {
	const float strength = std::abs(at.x) < FAR && std::abs(at.y) < FAR ? _cells_at(self, at, &LandMap::Cell::bend) : 0;
	return strength == 0 ? at : at + terrain_coast_bend(at) * strength;
}

static glm::ivec2 _near_cell(const LandMap& self, glm::vec2 in_file) {
	const auto p = (in_file - self.near_corner) / self.near_spacing;
	const auto clamped = [&](float cell) { return int(std::min(std::max(0.0f, cell), self.near_size - 1.0f)); }; // 0 if it isn't a number
	return {clamped(p.x), clamped(p.y)};
}

static void _near_make(LandMap& self) {
	constexpr int CELLS_MAX = 64, INDICES_MAX = 1 << 26; // so many are there if each triangle is as big as the grid
	const auto is_far = [](const LandTriangle& t) { // or not a number
		const auto min = t.min(), max = t.max();
		return !(min.x > -FAR && min.y > -FAR && max.x < FAR && max.y < FAR);
	};
	const auto foreach = [&](auto f) {
		for (uint32_t i = 0; i < self.shapes.size(); i++) {
			f(self.shapes[i].triangle, &LandMap::Near::shapes, i);
		}
		for (uint32_t i = 0; i < self.paved.size(); i++) {
			f(self.paved[i], &LandMap::Near::paved, i);
		}
	};
	glm::vec2 low {FAR}, high {-FAR};
	foreach([&](const LandTriangle& t, auto, uint32_t) {
		if (!is_far(t)) {
			low = glm::min(low, t.min());
			high = glm::max(high, t.max());
		}
	});
	self.near_size = std::clamp<int>(std::sqrt(INDICES_MAX / (self.shapes.size() + self.paved.size() + 1)), 1, CELLS_MAX);
	self.near_corner = low;
	self.near_spacing = glm::max((high - low) / float(self.near_size), 1.0f);
	self.near.resize(size_t(self.near_size) * self.near_size);
	foreach([&](const LandTriangle& t, auto list, uint32_t index) {
		glm::ivec2 first {0}, last {self.near_size - 1};
		if (!is_far(t)) { // else its numbers are too big to tell where it is
			// land_triangle_distance() may take what is a little beside it for inside, because of the rounding
			const float margin = 1 + 1e-5f * (t.max().y - t.min().y);
			first = _near_cell(self, t.min() - margin);
			last = _near_cell(self, t.max() + margin);
		}
		for (int z = first.y; z <= last.y; z++) {
			for (int x = first.x; x <= last.x; x++) {
				(self.near[z * self.near_size + x].*list).push_back(index);
			}
		}
	});
}

static bool _triangle_has(const LandTriangle& t, glm::vec2 at) {
	return at.x >= std::min({t.a.x, t.b.x, t.c.x}) && at.x <= std::max({t.a.x, t.b.x, t.c.x}) && land_triangle_distance(t, at) == 0;
}

LandLook land_map_look(const LandMap& self, glm::vec2 in_file) {
	if (self.version != 0) {
		const auto cell = _near_cell(self, in_file);
		const auto& near = self.near[cell.y * self.near_size + cell.x];
		const auto paved = std::find_if(near.paved.rbegin(), near.paved.rend(), [&](uint32_t i) { return _triangle_has(self.paved[i], in_file); });
		if (paved != near.paved.rend()) {
			const auto color = self.paved_colors[*paved];
			return {glm::vec3(color) / 255.0f, color.a != 0, true};
		}
		const auto shape = std::find_if(near.shapes.rbegin(), near.shapes.rend(), [&](uint32_t i) { return _triangle_has(self.shapes[i].triangle, in_file); });
		if (shape != near.shapes.rend()) {
			return {glm::vec3(self.shapes[*shape].color) / 255.0f, false, true};
		}
	}
	return {glm::vec3(self.around.color), false, self.around.color.a != 0};
}

bool land_map_shows_water(const LandMap& self, glm::vec2 in_file) {
	if (self.version == 0) {
		return false;
	}
	const auto has = [&](const LandTriangle& t) { return _triangle_has(t, in_file); };
	const auto cell = _near_cell(self, in_file);
	const auto& near = self.near[cell.y * self.near_size + cell.x];
	if (std::any_of(near.paved.begin(), near.paved.end(), [&](uint32_t i) { return has(self.paved[i]); })) {
		return false;
	}
	const auto top = std::find_if(near.shapes.rbegin(), near.shapes.rend(), [&](uint32_t i) { return has(self.shapes[i].triangle); });
	if (top == near.shapes.rend()) {
		return self.around.color.a == 0;
	}
	const auto& shape = self.shapes[*top];
	const auto cross = [](glm::vec2 p, glm::vec2 q) { return p.x * q.y - p.y * q.x; };
	const auto a = shape.triangle.a - in_file, b = shape.triangle.b - in_file, c = shape.triangle.c - in_file;
	const glm::vec3 parts {cross(b, c), cross(c, a), cross(a, b)}; // of each corner, all together are the area
	return glm::dot(parts, shape.land) / (parts.x + parts.y + parts.z) < 0.5f;
}

float land_map_allowed(const LandMap& self, glm::vec2 in_file) {
	return _cells_at(self, in_file, &LandMap::Cell::allowed);
}

float land_map_farms(const LandMap& self, glm::vec2 in_file) {
	return _cells_at(self, in_file, &LandMap::Cell::farms);
}

void land_map_farm(LandMap& self, glm::vec2 center, float radius) {
	const auto low = glm::max(glm::ivec2((center - radius - self.corner) / self.spacing), glm::ivec2(0));
	const auto high = glm::min(glm::ivec2((center + radius - self.corner) / self.spacing), self.size - 1);
	for (int z = low.y; z <= high.y; z++) {
		for (int x = low.x; x <= high.x; x++) {
			auto& farms = self.cells[size_t(z)*self.size.x + x].farms;
			const auto at = self.corner + (glm::vec2(x, z) + 0.5f) * self.spacing;
			farms = std::max<int>(farms, 255 * (1 - glm::smoothstep(0.7f, 1.0f, glm::distance(at, center) / radius)));
		}
	}
}

void land_map_cells_to_gpu(LandMap& self) {
	static_assert(sizeof(LandMap::Cell) == 4);
	self.cells_texture = gpu_texture_new({ .size = self.size, .repeats_x = false, .repeats_y = false }, self.cells.data());
}

///////////////////////////// triangles /////////////////////////////

static LandMap::Vertex _vertex_of(const glm::vec3& color) {
	if (terrain_is_water(color) > 0.5f) {
		return { .shallow = std::clamp(color.r * 1.4f, 0.0f, 1.0f) };
	}
	return { .color = glm::vec4(color, 1), .shallow = 1 };
}

constexpr int TERRAIN_DETAIL = 32;

static bool _is_partly_in_sea(const TerrMesh& mesh, size_t x, size_t z) {
	return terrain_is_refined(mesh, x, z) && mesh.shape.cell_heights[z * mesh.blocks[z].size() + x].x < 0;
}

// What of a terrain is above the sea. detail: at most that many squares along each side of a cell that is partly below it
static void _terrain_add(mu::Vec<LandMap::Vertex>& out, const TerrMesh& mesh, const glm::mat4& m, int detail) {
	detail = std::min<int>(detail, mesh.shape.quads); // the ground has no more
	const auto push = [&](LandMap::Vertex vertex, std::initializer_list<glm::vec2> corners) {
		for (const auto& p : corners) {
			vertex.position = _on_map(m, p * mesh.scale);
			out.push_back(vertex);
		}
	};
	const auto color_of = [&](size_t x, size_t z) {
		const auto& colors = mesh.blocks[z][x].faces_color;
		return colors[colors[0].a != 0 ? 0 : 1];
	};
	// Cells of one color are one rectangle, or a big map has a million triangles. Between rows whose corners aren't at the same places there are
	// no cracks as long as they run from west to east.
	const bool is_straight = m[0].z == 0 && m[2].x == 0;
	for (size_t z = 0; z < mesh.blocks.size(); z++) {
		for (size_t x = 0; x < mesh.blocks[z].size(); x++) {
			const auto& block = mesh.blocks[z][x];
			const glm::vec2 corner(x, z);
			const auto a = corner, b = corner + glm::vec2{1, 0}, c = corner + glm::vec2{0, 1}, d = corner + glm::vec2{1, 1};
			if (!terrain_is_refined(mesh, x, z)) {
				for (int face = 0; face < 2; face++) {
					if (block.faces_color[face].a != 0) {
						const bool is_right = block.orientation == Block::RIGHT;
						const auto vertex = _vertex_of(block.faces_color[face]);
						is_right ? push(vertex, {a, d, face == 0 ? c : b}) : push(vertex, {b, c, face == 0 ? d : a});
					}
				}
				continue;
			}
			auto vertex = _vertex_of(color_of(x, z));
			if (!_is_partly_in_sea(mesh, x, z)) {
				size_t end = x + 1;
				while (is_straight && end < mesh.blocks[z].size() && terrain_is_refined(mesh, end, z) && !_is_partly_in_sea(mesh, end, z) && color_of(end, z) == color_of(x, z)) {
					end++;
				}
				push(vertex, {a, {end, z + 1}, c, a, {end, z}, {end, z + 1}});
				x = end - 1;
				continue;
			}

			// Squares of some metres, cut where the ground goes below the sea: https://en.wikipedia.org/wiki/Marching_squares
			float heights[TERRAIN_DETAIL+1][TERRAIN_DETAIL+1], lowest = 0;
			for (int j = 0; j <= detail; j++) {
				for (int i = 0; i <= detail; i++) {
					heights[j][i] = terrain_height_at(mesh, x, z, glm::vec2(i, j) / float(detail));
					lowest = std::min(lowest, heights[j][i]);
				}
			}
			if (lowest >= 0) { // cell_heights is careful
				push(vertex, {a, d, c, a, b, d});
				continue;
			}
			for (int j = 0; j < detail; j++) {
				for (int i = 0; i < detail; i++) {
					constexpr int AROUND[4][2] {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
					glm::vec2 polygon[8];
					int count = 0;
					for (int k = 0; k < 4; k++) {
						const auto [x0, z0] = AROUND[k];
						const auto [x1, z1] = AROUND[(k+1) % 4];
						const float from = heights[j+z0][i+x0], to = heights[j+z1][i+x1];
						const glm::vec2 p(i + x0, j + z0), q(i + x1, j + z1);
						if (from >= 0) {
							polygon[count++] = p;
						}
						if ((from >= 0) != (to >= 0)) {
							polygon[count++] = glm::mix(p, q, from / (from - to));
						}
					}
					for (int k = 2; k < count; k++) {
						push(vertex, {corner + polygon[0] / float(detail), corner + polygon[k-1] / float(detail), corner + polygon[k] / float(detail)});
					}
				}
			}
		}
	}
}

// Open land inside of four corners, in their order around it. Like coasts its edges are bent, but only away from it: nobody cuts a forest
// along a ruler.
static void _open_land_add(mu::Vec<LandTriangle>& out, const glm::mat4& m, const mu::Arr<glm::vec2, 4>& corners) {
	constexpr float STEP = 50, BEND = 150, WIDEST = 1e5, FARTHEST = 1e7; // metres
	constexpr float SHORTER = 3.5f; // bays than those of coasts, which would look straight along a runway
	out.push_back({_on_map(m, corners[0]), _on_map(m, corners[1]), _on_map(m, corners[2])});
	out.push_back({_on_map(m, corners[0]), _on_map(m, corners[2]), _on_map(m, corners[3])});
	const auto middle = (corners[0] + corners[1] + corners[2] + corners[3]) / 4.0f;
	if (!(glm::length(_on_map(m, middle)) < FARTHEST)) { // files may have any number
		return;
	}
	glm::vec2 first {}, last {};
	for (int side = 0; side < 4; side++) {
		const auto from = corners[side], to = corners[(side+1) % 4];
		const float length = glm::distance(from, to);
		if (!(length > 0 && length < WIDEST)) {
			return;
		}
		auto away = glm::vec2{to.y - from.y, from.x - to.x} / length;
		away = glm::dot(away, from - middle) < 0 ? -away : away;
		const int steps = std::ceil(length / STEP);
		for (int i = 0; i <= steps; i++) {
			const auto at = glm::mix(from, to, i / float(steps));
			const float bend = glm::clamp(terrain_coast_bend(_on_map(m, at) * SHORTER).x, -BEND, BEND);
			const auto edge = _on_map(m, at + away * (BEND + bend));
			if (side == 0 && i == 0) {
				first = edge;
			} else { // at i = 0 it's around the corner
				const auto before = _on_map(m, glm::mix(from, to, std::max(i - 1, 0) / float(steps)));
				out.push_back({before, last, edge});
				out.push_back({before, edge, _on_map(m, at)});
			}
			last = edge;
		}
	}
	out.push_back({_on_map(m, corners[0]), last, first});
}

// where nobody may have a tree in the way: beside a runway, and where aircraft come down or climb out
static void _runway_add(mu::Vec<LandTriangle>& out, const FieldRegion& region, const glm::mat4& m) {
	constexpr float BESIDE = 100, FAR = 4000, WIDER = 0.1f; // metres, and metres on each side for each metre away from it
	const auto min = region.min - BESIDE, max = region.max + BESIDE, size = region.max - region.min;
	_open_land_add(out, m, {min, {max.x, min.y}, max, {min.x, max.y}});
	const auto add = [&](glm::vec2 a, glm::vec2 b, glm::vec2 away) {
		const auto wider = glm::normalize(b - a) * FAR * WIDER;
		_open_land_add(out, m, {a, b, b + away * FAR + wider, a + away * FAR - wider});
	};
	if (size.y >= size.x) {
		add(min, {max.x, min.y}, {0, -1});
		add({min.x, max.y}, max, {0, 1});
	} else {
		add(min, {min.x, max.y}, {-1, 0});
		add({max.x, min.y}, max, {1, 0});
	}
}

static bool _is_at_sea_level(const glm::mat4& m) {
	return std::abs(m[3].y) < 0.01f && m[1].y > 0.9999f;
}

// Strips whose color changes from land to water have the coast somewhere between their sides: how far from the land, 0 to 1.
// triangles: two for each piece, see pictures.vert
static float _coast_in_strip(const mu::Vec<LandTriangle>& triangles, bool is_first_land, const std::function<AreaKind(glm::vec2)>& area_at) {
	constexpr int SAMPLES = 16;
	float sum = 0;
	int count = 0;
	for (size_t i = 0; i + 1 < triangles.size(); i += 2) {
		auto from = 0.5f * (triangles[i+1].a + triangles[i+1].b), to = 0.5f * (triangles[i].b + triangles[i].c);
		if (!is_first_land) {
			std::swap(from, to);
		}
		int land = 0;
		while (land < SAMPLES && area_at(glm::mix(from, to, (land + 0.5f) / SAMPLES)) == AreaKind::LAND) {
			land++;
		}
		if (land > 0) {
			sum += float(land) / SAMPLES;
			count++;
		}
	}
	return count > 0 ? sum / count : 0.5f; // some sceneries don't tell where land is
}

void land_map_make(LandMap& self, const mu::Vec<Field*>& fields, const mu::Vec<StartInfo>& starts, const std::function<AreaKind(glm::vec2)>& area_at) {
	land_map_free(self);
	static int version = 0;
	self.version = ++version;
	self.around = _vertex_of(fields.empty() ? glm::vec3{} : fields[0]->ground_color);

	// not in the temporary memory, which keeps all that a vector was before it grew: that's a hundred megabytes in a big map, and a browser never gives them back
	mu::Vec<LandMap::Vertex> vertices;
	mu::Vec<LandTriangle> stays, built, clear; // see _cells_make()
	mu::Vec<ColoredTriangle> land;

	// as fine as a buffer can hold it
	constexpr float TERRAIN_SQUARES_MAX = 1 << 20;
	size_t cells_in_sea = 1;
	for (const Field* field : fields) {
		for (const auto& mesh : field->terr_meshes) {
			for (size_t z = 0; z < mesh.blocks.size(); z++) {
				for (size_t x = 0; x < mesh.blocks[z].size(); x++) {
					cells_in_sea += _is_partly_in_sea(mesh, x, z);
				}
			}
		}
	}
	const int terrain_detail = std::clamp<int>(std::sqrt(TERRAIN_SQUARES_MAX / cells_in_sea), 1, TERRAIN_DETAIL);

	for (Field* field : fields) {
		if (!field->visible) {
			continue;
		}
		for (auto& picture : field->pictures) {
			const auto m = field->transformation * transformation_matrix(picture.translation, picture.rotation);
			for (auto& primitive : picture.primitives) {
				primitive.is_in_map = false;
				if (!picture.visible || primitive.vertices.empty()) {
					continue;
				}
				mu::Vec<LandTriangle> triangles(mu::memory::tmp());
				const bool is_points = primitive.kind == Primitive2D::Kind::POINTS || primitive.kind == Primitive2D::Kind::APPROACH_LIGHTS;
				const bool is_lines = primitive.kind == Primitive2D::Kind::LINES || primitive.kind == Primitive2D::Kind::LINE_SEGMENTS;
				const size_t step = is_points || primitive.kind == Primitive2D::Kind::LINE_SEGMENTS ? 1 : is_lines ? 2 : 3;
				for (size_t i = 0; i + (is_points ? 0 : is_lines ? 1 : 2) < primitive.vertices.size(); i += step) {
					const auto a = _on_map(m, primitive.vertices[i]);
					const auto b = is_points ? a : _on_map(m, primitive.vertices[i+1]);
					triangles.push_back({a, b, is_points || is_lines ? b : _on_map(m, primitive.vertices[i+2])});
				}

				constexpr float ALWAYS_SEEN = 1e5; // metres, of Primitive2D::max_distance
				bool is_built = !primitive.is_land || (primitive.max_distance > 0 && primitive.max_distance < ALWAYS_SEEN) || !_is_at_sea_level(m);
				if (!is_built) {
					// Grass between runways lies on what is paved, so it's drawn as a picture after that. All else is in the map, also land
					// of many kilometres that covers the end of a road, and rivers below bridges.
					const float built_max = terrain_is_water(primitive.color) > 0.5f ? 1e5 : 5e6; // square metres
					float area = 0;
					for (const auto& [a, b, c] : triangles) {
						area += 0.5f * std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
					}
					for (const auto& triangle : triangles) {
						if (area > built_max) {
							break;
						}
						const auto min = triangle.min(), max = triangle.max();
						is_built = is_built || std::any_of(self.paved.begin(), self.paved.end(), [&](const LandTriangle& other) {
							const auto other_min = other.min(), other_max = other.max();
							return other_min.x < max.x && other_max.x > min.x && other_min.y < max.y && other_max.y > min.y && land_triangles_overlap(triangle, other);
						});
					}
					primitive.is_in_map = !is_built;
					const glm::vec3 colors[] {primitive.color, primitive.kind == Primitive2D::Kind::GRADATION_QUAD_STRIPS ? primitive.gradient_color2 : primitive.color};
					LandMap::Vertex sides[] {_vertex_of(colors[0]), _vertex_of(colors[1])};
					const int land_side = sides[0].color.a != 0 ? 0 : 1;
					bool is_land = sides[land_side].color.a != 0;
					if (is_land && sides[1 - land_side].color.a == 0) {
						// what is less than half land is water
						const float coast = _coast_in_strip(triangles, land_side == 0, area_at);
						sides[1 - land_side].color = sides[land_side].color * std::max(1 - 0.5f / coast, 0.0f);
						is_land = coast > 0.9f;
					}
					constexpr int SIDE[6] {0, 1, 1, 0, 0, 1}; // see pictures.vert
					for (size_t i = 0; i < triangles.size() * 3; i++) {
						auto vertex = sides[SIDE[i % 6]];
						vertex.position = (&triangles[i / 3].a)[i % 3];
						vertices.push_back(vertex);
					}
					const bool is_fertile = terrain_is_fertile(sides[1 - land_side].color.a == 1 ? 0.5f * (colors[0] + colors[1]) : colors[land_side]);
					const glm::u8vec4 look {glm::clamp(glm::vec3(sides[land_side].color), 0.0f, 1.0f) * 255.0f, 0};
					for (size_t i = 0; i < triangles.size(); i++) {
						const auto share = [&](size_t corner) { return sides[SIDE[(i * 3 + corner) % 6]].color.a; };
						self.shapes.push_back({triangles[i], is_land, {share(0), share(1), share(2)}, look});
						land.push_back({triangles[i], is_fertile});
					}
				}
				if (is_built) {
					built.insert(built.end(), triangles.begin(), triangles.end());
					if (!is_points) {
						self.paved.insert(self.paved.end(), triangles.begin(), triangles.end());
						const bool grows = primitive.is_land || terrain_is_fertile(primitive.color); // also a lawn that is too small for Primitive2D::is_land
						self.paved_colors.resize(self.paved.size(), glm::u8vec4{glm::clamp(primitive.color, 0.0f, 1.0f) * 255.0f, grows ? 0 : 255});
					}
				}
			}
		}
		for (const auto& region : field->regions) {
			const auto m = field->transformation * region.transformation;
			if (region.id == FieldID::AIRPORT_AREA) {
				const auto &min = region.min, &max = region.max;
				_add_box(stays, m, min, max);
				_open_land_add(clear, m, {min, {max.x, min.y}, max, {min.x, max.y}});
			} else {
				_add_box(built, m, region.min, region.max);
			}
			if (region.id == FieldID::RUNWAY) {
				_runway_add(clear, region, m);
			}
		}
		for (const auto& pos : field->gobs_of_scenery) { // on all computers the same, a client doesn't have the mission
			const auto p = _on_map(field->transformation, {pos.x, pos.z});
			built.push_back({p, p, p});
		}
		for (const auto& path : field->ground_paths) {
			if (path.area == AreaKind::NOAREA) { // else it's a coast
				const auto m = field->transformation * transformation_matrix(path.pos, path.rotation);
				for (size_t i = 0; i + 1 < path.points.size() + path.is_loop; i++) {
					const auto &from = path.points[i], &to = path.points[(i+1) % path.points.size()];
					const auto a = _on_map(m, {from.x, from.z}), b = _on_map(m, {to.x, to.z});
					built.push_back({a, b, b});
				}
			}
		}
		meshes_foreach(field->meshes, [&](const Mesh& mesh) {
			_add_box(built, mesh.transformation, {mesh.bounds.min.x, mesh.bounds.min.z}, {mesh.bounds.max.x, mesh.bounds.max.z});
			return true;
		});
		for (const auto& mesh : field->terr_meshes) {
			const auto m = field->transformation * transformation_matrix(mesh.translation, mesh.rotation);
			if (!mesh.visible) {
				continue;
			}
			// mountains don't move with the coast
			for (size_t z = 0; z < mesh.blocks.size(); z++) {
				for (size_t x = 0; x < mesh.blocks[z].size(); x++) {
					const auto& block = mesh.blocks[z][x];
					if (block.faces_color[0].a == 0 && block.faces_color[1].a == 0) {
						continue;
					}
					const size_t first = stays.size();
					_add_box(stays, m, glm::vec2(x, z) * mesh.scale, glm::vec2(x+1, z+1) * mesh.scale);
					const glm::vec3 color = mesh.gradient.enabled ? 0.5f * (mesh.gradient.bottom_color + mesh.gradient.top_color)
						: glm::vec3(block.faces_color[block.faces_color[0].a != 0 ? 0 : 1]);
					// what has a picture shows what is there, and small cells are something that somebody has built
					const bool is_wild = mesh.tex_name.empty() && std::min(mesh.scale.x, mesh.scale.y) >= TERRAIN_CELL_MIN && terrain_is_fertile(color);
					for (size_t i = first; i < stays.size(); i++) {
						land.push_back({stays[i], is_wild});
					}
				}
			}
		}
	}
	for (const auto& start : starts) {
		const glm::vec2 p {start.position.x, start.position.z};
		built.push_back({p, p, p});
		if (start.speed == 0) {
			// on the ground, and it takes off to the front
			constexpr float AROUND = 200, FAR = 3000;
			_open_land_add(clear, transformation_matrix(start.position, {start.attitude.x, 0, 0}), {{
				glm::vec2{-AROUND, -AROUND}, {AROUND, -AROUND}, {AROUND, FAR}, {-AROUND, FAR},
			}});
		}
	}

	stays.insert(stays.end(), built.begin(), built.end());
	clear.insert(clear.end(), built.begin(), built.end());
	_cells_make(self, stays, clear, land, terrain_is_fertile(fields.empty() ? glm::vec3{} : fields[0]->ground_color));
	for (const Field* field : fields) { // on top of all pictures
		for (const auto& mesh : field->terr_meshes) {
			if (const auto m = field->transformation * transformation_matrix(mesh.translation, mesh.rotation); field->visible && mesh.visible && _is_at_sea_level(m)) {
				_terrain_add(vertices, mesh, m, terrain_detail);
			}
		}
	}
	self.triangles = gpu_buf_new(vertices);
	constexpr size_t RUN = 256 * 3; // vertices
	for (size_t first = 0; first < vertices.size(); first += RUN) {
		LandMap::Run run { .first = first, .count = std::min(RUN, vertices.size() - first), .min = glm::vec2(INFINITY), .max = glm::vec2(-INFINITY) };
		for (size_t i = first; i < first + run.count; i++) {
			run.min = glm::min(run.min, vertices[i].position);
			run.max = glm::max(run.max, vertices[i].position);
		}
		self.runs.push_back(run);
	}
	_near_make(self);
}

mu::Vec<LandMap::Run> land_map_runs(const LandMap& self, glm::vec2 center, float size) {
	const auto low = center - size / 2, high = center + size / 2;
	mu::Vec<LandMap::Run> out(mu::memory::tmp());
	for (const auto& run : self.runs) {
		if (run.min.x > high.x || run.min.y > high.y || run.max.x < low.x || run.max.y < low.y) {
			continue;
		}
		if (!out.empty() && out.back().first + out.back().count == run.first) {
			out.back().count += run.count;
			out.back().min = glm::min(out.back().min, run.min);
			out.back().max = glm::max(out.back().max, run.max);
		} else {
			out.push_back(run);
		}
	}
	return out;
}

void land_map_free(LandMap& self) {
	gpu_texture_free(self.cells_texture);
	gpu_buf_free(self.triangles);
	self = {};
}

///////////////////////////// pictures /////////////////////////////

// A level is made for a place on a grid, and not for where the camera is, so it stays longer. Once it's drawn again it doesn't
// depend on the way there.
constexpr float LEVEL_SIZE = 2048, LEVEL_STEPS = 8; // metres of the smallest one
constexpr int BANDS = 8; // that a level is drawn in when there is time for it

// What the file has is needed in a bigger square: on each side of the smallest level by COAST_BEND_MAX
constexpr float BORDER = 1.4375f;
constexpr int SAMPLES = 4; // of a pixel of what is in the file, so that coasts are smooth

static uniforms::LandMapLook _look_of(const LandMap& map, const LandPictures::Level& level) {
	return {
		.center = level.center, .size = level.size, .size_in_file = level.size * BORDER,
		.cells_corner = map.corner, .cells_size = glm::vec2(map.size) * map.spacing,
	};
}

// what the file has around a level, _level_draw() makes the level of it
static void _file_draw(LandPictures& self, const LandMap& map, const LandPictures::Level& level) {
	const glm::vec4 around[] {map.around.color, glm::vec4(map.around.shallow)};
	const auto draw = [&](const GpuPass& pass, bool is_shallow) {
		auto its_look = _look_of(map, level);
		its_look.kind = is_shallow;
		gpu_pass_begin(pass);
		if (map.triangles.len > 0) {
			gpu_pipeline_use({ .vertex = &shaders::LAND_MAP_FILE_VERT, .fragment = &shaders::LAND_MAP_FILE_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
			gpu_uniforms_set(GpuStage::VERTEX, 0, its_look);
			gpu_uniforms_set(GpuStage::FRAGMENT, 0, its_look);
			for (const auto& run : land_map_runs(map, level.center, its_look.size_in_file)) {
				gpu_draw(map.triangles.handle, run.first, run.count);
			}
		}
		gpu_pass_end();
	};
	const bool has_samples = self.file_samples.handle;
	draw({ .color = has_samples ? self.file_samples.handle : self.file.handle, .resolve = has_samples ? self.file.handle : nullptr,
		.samples = has_samples ? SAMPLES : 1, .clears_color = true, .clear_color = around[0] }, false);
	gpu_mipmaps_make(self.file);
	draw({ .color = self.shallow.handle, .clears_color = true, .clear_color = around[1] }, true);
}

static void _level_draw(LandPictures& self, const LandMap& map, const LandPictures::Level& level, int first_row, int rows) {
	for (const auto* texture : {&self.colors, &self.shore}) {
		auto its_look = _look_of(map, level);
		its_look.kind = texture == &self.shore;
		gpu_pass_begin({ .color = texture->handle, .color_layer = level.layer });
		gpu_viewport_set({0, first_row}, {self.pixels, rows});
		gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LAND_MAP_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
		gpu_uniforms_set(GpuStage::FRAGMENT, 0, its_look);
		gpu_textures_use({self.file, self.shallow, map.cells_texture});
		gpu_draw_nothing(3);
		gpu_pass_end();
	}
}

bool land_pictures_update(LandPictures& self, const LandMap& map, glm::vec2 camera, int detail, bool at_once) {
	const int pixels = detail == 0 ? 1024 : 2048;
	if (self.pixels != pixels) {
		land_pictures_free(self);
		self.pixels = pixels;
		const glm::ivec2 size(pixels), size_in_file(pixels * BORDER);
		for (auto* texture : {&self.colors, &self.shore}) {
			*texture = gpu_texture_new({ .size = size, .layers = uniforms::LAND_MAP_LEVELS + 1, .filter = GpuFilter::MIPMAPS, .repeats_x = false, .repeats_y = false, .is_target = true });
		}
		if (gpu_samples_supported(SAMPLES) == SAMPLES) {
			self.file_samples = gpu_texture_new({ .size = size_in_file, .samples = SAMPLES, .is_target = true });
		}
		self.file = gpu_texture_new({ .size = size_in_file, .filter = GpuFilter::MIPMAPS, .repeats_x = false, .repeats_y = false, .is_target = true });
		self.shallow = gpu_texture_new({ .size = size_in_file / 4, .repeats_x = false, .repeats_y = false, .is_target = true });
		for (int i = 0; i < uniforms::LAND_MAP_LEVELS; i++) {
			self.levels[i].layer = i;
		}
		self.next.layer = uniforms::LAND_MAP_LEVELS;
	}

	auto& next = self.next;
	bool is_new = false;
	float size = LEVEL_SIZE;
	for (int i = 0; i < uniforms::LAND_MAP_LEVELS; i++, size *= 4) {
		auto& level = self.levels[i];
		const float step = size / LEVEL_STEPS;
		const auto center = glm::round(camera / step) * step;
		// one step beside it along each axis at most, there is still enough of it around the camera
		const auto is_near = [&](const LandPictures::Level& other) { return other.version == map.version && glm::distance(other.center, center) < 1.5f * step; };
		if (self.next_level == i && !is_near(next)) {
			self.next_step = 0; // the camera has turned around
		}
		if (level.version == map.version && level.center == center) {
			continue;
		}
		if (at_once || is_new || !is_near(level)) { // after a jump all of them at once, that frame takes long anyway
			level = { .center = center, .size = size, .version = map.version, .layer = level.layer };
			_file_draw(self, map, level);
			_level_draw(self, map, level, 0, self.pixels);
			is_new = true;
		} else if (self.next_step == 0) {
			next = { .center = center, .size = size, .version = map.version, .layer = next.layer };
			self.next_level = i;
			self.next_step = 1;
		}
	}
	if (is_new) {
		self.next_step = 0; // what the file has around it is gone
	} else if (self.next_step == 0) {
		return false;
	} else if (self.next_step == 1) {
		_file_draw(self, map, next);
	} else if (self.next_step <= 1 + BANDS) {
		const int rows = self.pixels / BANDS;
		_level_draw(self, map, next, (self.next_step - 2) * rows, rows);
	} else {
		std::swap(self.levels[self.next_level], next);
		self.next_step = 0;
		is_new = true;
	}
	if (is_new) {
		gpu_mipmaps_make(self.colors);
		gpu_mipmaps_make(self.shore);
	} else {
		self.next_step++;
	}
	return true;
}

void land_pictures_free(LandPictures& self) {
	for (auto* texture : {&self.colors, &self.shore, &self.file_samples, &self.file, &self.shallow}) {
		gpu_texture_free(*texture);
	}
	self = {};
}
