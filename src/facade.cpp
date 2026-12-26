#include "facade.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numeric>

#include <glm/glm.hpp>

namespace uniforms {
	using glm::vec2, glm::vec3, glm::vec4, glm::mat4;
	#include "shaders/uniforms.h"
}
using namespace uniforms;

struct Triangle {
	const MeshVertex* corners; // three
	glm::vec3 normal;          // of the plane, unit, to where one sees it from
	float area;
};

static mu::Vec<Triangle> _triangles(const mu::Vec<MeshVertex>& vertices, size_t count) {
	mu::Vec<Triangle> out(mu::memory::tmp());
	for (size_t i = 0; i+2 < count; i += 3) {
		const auto* c = &vertices[i];
		const auto normal = glm::cross(c[1].position - c[0].position, c[2].position - c[0].position);
		const float length = glm::length(normal);
		if (std::isfinite(length) && length > 1e-3f) {
			out.push_back({ c, normal / length * (glm::dot(normal, c[0].normal) < 0 ? -1.0f : 1.0f), length / 2 });
		}
	}
	return out;
}

// metres along the ray to the triangle, or infinity
static float _hit(const Triangle& self, const glm::vec3& from, const glm::vec3& dir) {
	const auto &a = self.corners[0].position, side = self.corners[1].position - a, other = self.corners[2].position - a;
	const auto p = glm::cross(dir, other);
	const float det = glm::dot(side, p);
	if (std::abs(det) < 1e-6f) {
		return INFINITY;
	}
	const auto way = from - a, q = glm::cross(way, side);
	const float u = glm::dot(way, p) / det, v = glm::dot(dir, q) / det, t = glm::dot(other, q) / det;
	return u >= 0 && v >= 0 && u + v <= 1 && t > 0 ? t : INFINITY;
}

// Dark or blue walls are what files have for windows and open gates
static bool _is_dark(const glm::vec4& c) {
	return std::max({c.r, c.g, c.b}) < 0.25f;
}
static bool _is_opening(const glm::vec4& c) {
	return _is_dark(c) || (c.b > 0.35f && c.r <= 0.55f * c.b && c.g <= 0.55f * c.b);
}

// those of one color in one plane
struct Wall {
	mu::Vec<const Triangle*> triangles;
	glm::vec3 normal, along; // to the right of who looks at it
	glm::vec4 color;
	glm::vec2 min {FLT_MAX}, max {-FLT_MAX}; // metres along it, and above the ground
	float area = 0;
	bool is_level = true;    // its rows go up, else it leans and only glass is on it

	glm::vec2 size() const { return max - min; }
};

constexpr float FLAT = 0.06f; // metres that a wall may be bent

static mu::Vec<Wall> _walls(const mu::Vec<Triangle>& triangles, float ground_y) {
	mu::Vec<Wall> out(mu::memory::tmp());
	for (const auto& triangle : triangles) {
		const auto& n = triangle.normal;
		if (std::abs(n.y) > 0.4f) {
			continue; // roof or floor
		}
		auto wall = std::find_if(out.begin(), out.end(), [&](const Wall& w) {
			const auto is_in_plane = [&](int i) { return std::abs(glm::dot(triangle.corners[i].position - w.triangles[0]->corners[0].position, w.normal)) < FLAT; };
			return w.color == triangle.corners[0].color && glm::dot(w.normal, n) > 0.99f && is_in_plane(0) && is_in_plane(1) && is_in_plane(2);
		});
		if (wall == out.end()) {
			wall = out.insert(wall, Wall { .triangles = mu::Vec<const Triangle*>(mu::memory::tmp()), .normal = n,
				.along = glm::normalize(glm::vec3{-n.z, 0, n.x}), .color = triangle.corners[0].color, .is_level = std::abs(n.y) < 0.03f });
		}
		wall->triangles.push_back(&triangle);
		wall->area += triangle.area;
		for (int i = 0; i < 3; i++) {
			const auto& p = triangle.corners[i].position;
			const glm::vec2 at {glm::dot(p, wall->along), ground_y - p.y};
			wall->min = glm::min(wall->min, at);
			wall->max = glm::max(wall->max, at);
		}
	}
	return out;
}

static float _ground_y(const mu::Vec<Triangle>& triangles) {
	float y = -FLT_MAX;
	for (const auto& triangle : triangles) {
		y = std::max({y, triangle.corners[0].position.y, triangle.corners[1].position.y, triangle.corners[2].position.y});
	}
	return y;
}

// a wide opening in a wall, from the ground up. A building of glass has no other wall around it
static bool _is_gate(const Wall& self, const mu::Vec<Wall>& walls) {
	return _is_opening(self.color) && self.is_level && self.min.y < 0.5f && self.size().x > 8 && self.size().y > 6 && std::any_of(walls.begin(), walls.end(), [&](const Wall& w) {
		return !_is_opening(w.color) && glm::dot(w.normal, self.normal) > 0.999f && w.min.x < self.min.x && w.max.x > self.max.x && w.max.y > self.max.y;
	});
}

bool facade_is_building(const Model& model, const DATMap& dat) {
	if (model.meshes.size() != 1 || !model.meshes[0].children.empty()) {
		return false; // something moves
	}
	const auto number = [&dat](const char* key) {
		float value = 0;
		datmap_get_floats(dat, key, {&value});
		return value;
	};
	constexpr float STRENGTH_MAX = 60; // towers of 300 m have 44, bridges and rocks up to 100000
	if (number("MAXSPEED") > 0 || number("INITIGUN") > 0 || number("INITISAM") > 0 || number("STRENGTH") > STRENGTH_MAX || dat.map.contains("GRNDTYPE")
		|| dat.map.contains("CARRIER") || dat.map.contains("RACECHKP") || dat.map.contains("VORRANGE") || dat.map.contains("NDBRANGE") || !datmap_get_bool(dat, "GAMEOBJE", true)) {
		return false;
	}

	auto mesh = model.meshes[0];
	const auto vertices = mesh_vertices(mesh);
	const auto triangles = _triangles(vertices, mesh.num_opaque_vertices);
	constexpr size_t TRIANGLES_MAX = 400; // who draws more of them draws windows too, and each cell asks all of them
	float level = 0, leaning = 0;
	for (const auto& triangle : triangles) {
		const float up = std::abs(triangle.normal.y);
		level += up < 0.03f ? triangle.area : 0;
		leaning += up >= 0.03f && up < 0.4f ? triangle.area : 0;
	}
	if (triangles.size() > TRIANGLES_MAX || leaning > 0.6f * level) {
		return false; // a cooling tower, or a shelter that is nothing but a roof
	}
	// targets have a cross on the roof
	for (const auto& one : triangles) {
		for (const auto& other : triangles) {
			const auto &a = one.corners[0], &b = other.corners[0];
			if (one.normal.y < -0.99f && other.normal.y < -0.99f && std::abs(a.position.y - b.position.y) < 0.01f && a.color != b.color && one.area > 1 && other.area > 1) {
				return false;
			}
		}
	}
	return true;
}

// Where cells of a wall may have something: all of the cell is on the wall, nothing stands before it, and there is a room behind it
struct Cells {
	glm::ivec2 count;
	float left;             // metres along the wall
	mu::Vec<uint8_t> kinds; // rows of count.x, from the ground up. 0 for nothing

	uint8_t& at(int x, int y) { return kinds[y * count.x + x]; }
};

static glm::vec3 _place(const Wall& wall, float ground_y, float along, float up) {
	const auto& on_it = wall.triangles[0]->corners[0].position;
	glm::vec3 place = wall.along * along + glm::vec3{0, ground_y - up, 0};
	return place + wall.normal * glm::dot(on_it - place, wall.normal); // only for level ones
}

// cells_left: of all walls, or a strange file takes minutes
static Cells _cells(const Wall& wall, const mu::Vec<Triangle>& triangles, float ground_y, int& cells_left) {
	constexpr float EDGE = 0.2f, ROOM = 2.5f; // metres that stay free at both ends, and how deep a room is at least
	const auto count = glm::vec2{wall.size().x - 2 * EDGE, wall.max.y - 0.1f} / glm::vec2{FACADE_CELL, FACADE_STOREY};
	Cells self { .count = glm::ivec2(glm::clamp(count, 0.0f, FACADE_ROWS - 2)), .kinds = mu::Vec<uint8_t>(mu::memory::tmp()) };
	if (self.count.x * self.count.y > cells_left) {
		self.count = {0, 0};
	}
	cells_left -= self.count.x * self.count.y;
	self.left = (wall.min.x + wall.max.x - self.count.x * FACADE_CELL) / 2;
	self.kinds.resize(self.count.x * self.count.y, 0);

	const auto is_free = [&](const glm::vec3& place) {
		bool is_on_wall = false, is_inside_other = false;
		for (const auto& triangle : triangles) {
			const float distance = _hit(triangle, place + wall.normal, -wall.normal);
			if (std::abs(distance - 1) < FLAT) {
				if (triangle.corners[0].color != wall.color || glm::dot(triangle.normal, wall.normal) < 0.9f) {
					return false; // a sign, or a window of the file
				}
				is_on_wall = true;
			} else if (_hit(triangle, place + wall.normal * FLAT, wall.normal) < INFINITY) {
				is_inside_other = !is_inside_other;
			}
		}
		return is_on_wall && !is_inside_other;
	};
	for (int y = 0; y < self.count.y; y++) {
		for (int x = 0; x < self.count.x; x++) {
			bool fits = true;
			for (int i = 0; i < 9 && fits; i++) {
				const auto part = glm::vec2(i % 3, i / 3) * 0.48f + 0.02f;
				fits = is_free(_place(wall, ground_y, self.left + (x + part.x) * FACADE_CELL, (y + part.y) * FACADE_STOREY));
			}
			float behind = INFINITY;
			for (const auto& triangle : triangles) {
				behind = std::min(behind, _hit(triangle, _place(wall, ground_y, self.left + (x + 0.5f) * FACADE_CELL, (y + 0.5f) * FACADE_STOREY) - wall.normal * FLAT, -wall.normal));
			}
			self.at(x, y) = fits && behind > ROOM && behind < INFINITY;
		}
	}
	return self;
}

mu::Vec<MeshVertex> facade_vertices(const Mesh& mesh) {
	auto flat = mesh;
	flat.is_smooth_by_angle = true; // files want some boxes round, and one would see it in the windows
	const auto vertices = mesh_vertices(flat);
	const auto triangles = _triangles(vertices, flat.num_opaque_vertices);
	mu::Vec<MeshVertex> out(vertices.begin(), vertices.begin() + flat.num_opaque_vertices, mu::memory::tmp());
	const float ground_y = _ground_y(triangles);
	const auto walls = _walls(triangles, ground_y);

	float height = 0, walls_area = 0, openings_area = 0, lowest_opening = INFINITY;
	bool has_red = false, has_gate = false;
	const auto is_red = [](const Wall& wall) { return wall.color.r > 0.6f && wall.color.g < 0.2f && wall.color.b < 0.2f; };
	for (const auto& wall : walls) {
		height = std::max(height, wall.max.y);
		walls_area += wall.area;
		has_red = has_red || is_red(wall);
		has_gate = has_gate || _is_gate(wall, walls);
	}
	const auto is_window = [&](const Wall& wall) { return _is_opening(wall.color) && !_is_gate(wall, walls) && !has_red; }; // red and blue are signs
	for (const auto& wall : walls) {
		if (is_window(wall)) {
			openings_area += wall.area;
			lowest_opening = std::min(lowest_opening, wall.min.y);
		}
	}
	// glass on top of a tower isn't what the rooms below it have
	const bool has_windows = openings_area > 0.03f * walls_area && lowest_opening < 0.6f * height;

	// the normal is that of the wall there, which may be round
	const auto vertex_at = [&](const Wall& wall, const glm::vec3& place, glm::vec2 uv) {
		MeshVertex vertex { .position = place, .color = wall.color, .normal = wall.normal, .uv = uv, .layer = 4.5f }; // above all markings
		for (const auto* triangle : wall.triangles) {
			const auto* c = triangle->corners;
			const auto a = c[1].position - c[0].position, b = c[2].position - c[0].position, p = place - c[0].position;
			const auto n = glm::cross(a, b);
			const float v = glm::dot(glm::cross(p, b), n) / glm::dot(n, n), w = glm::dot(glm::cross(a, p), n) / glm::dot(n, n);
			if (v > -0.001f && w > -0.001f && v + w < 1.002f) {
				vertex.normal = glm::normalize((1 - v - w) * c[0].normal + v * c[1].normal + w * c[2].normal);
				break;
			}
		}
		return vertex;
	};
	// left: where a cell begins, number: of the wall, so that lamps aren't the same everywhere
	const auto uv_of = [](int kind, size_t number, float left, float along, float up) {
		return glm::vec2{(along - left) / FACADE_CELL + FACADE_ROWS * (1 + number % 7), up / FACADE_STOREY + 1 + FACADE_ROWS * kind};
	};
	const auto rectangle_add = [&](const Wall& wall, int kind, size_t number, float left, const glm::vec2& from, const glm::vec2& to) {
		MeshVertex corners[4];
		for (int k = 0; k < 4; k++) {
			const float along = k & 1 ? to.x : from.x, up = k & 2 ? to.y : from.y;
			corners[k] = vertex_at(wall, _place(wall, ground_y, along, up) + wall.normal * FLAT, uv_of(kind, number, left, along, up));
		}
		for (int k : {0, 1, 2, 2, 1, 3}) {
			out.push_back(corners[k]);
		}
	};
	int cells_left = 50'000; // a big one of YSFLIGHT has 5000
	for (size_t i = 0; i < walls.size(); i++) {
		const auto& wall = walls[i];
		const auto fill_all = [&](int kind) {
			const float columns = std::round(wall.size().x / FACADE_CELL), left = (wall.min.x + wall.max.x - columns * FACADE_CELL) / 2;
			for (const auto* triangle : wall.triangles) {
				for (int k = 0; k < 3; k++) {
					auto vertex = triangle->corners[k];
					vertex.uv = uv_of(kind, i, left, glm::dot(vertex.position, wall.along), ground_y - vertex.position.y);
					vertex.layer += 0.5f;
					vertex.glass = 0;
					out.push_back(vertex);
				}
			}
		};
		if (_is_gate(wall, walls)) {
			fill_all(FACADE_GATE);
			continue;
		}
		if (is_window(wall)) {
			if (wall.size().x > 5 && wall.size().y > 2) {
				fill_all(FACADE_GLASS);
			}
			continue;
		}
		if (has_windows || !wall.is_level || _is_opening(wall.color) || is_red(wall)) {
			continue;
		}

		auto cells = _cells(wall, triangles, ground_y, cells_left);
		if (cells.kinds.empty()) {
			continue;
		}
		int fullest = 0, highest = 0; // how many cells the fullest row has, and the last row that has about as many
		for (int y = 0; y < cells.count.y; y++) {
			const int count = std::accumulate(&cells.at(0, y), &cells.at(0, y) + cells.count.x, 0);
			fullest = std::max(fullest, count);
			highest = count > 0 && count >= 0.8f * fullest ? y : highest;
		}
		for (int y = 0; y < cells.count.y; y++) {
			for (int x = 0; x < cells.count.x; x++) {
				auto& kind = cells.at(x, y);
				kind = kind == 0 || (has_gate && y != highest) ? 0 : has_gate ? FACADE_HALL : height > 50 ? FACADE_OFFICES : FACADE_WINDOWS;
			}
		}
		if (const int middle = cells.count.x / 2; wall.size().x > 8 && wall.min.y < 0.5f && cells.at(middle, 0) != 0) {
			cells.at(middle, 0) = FACADE_ENTRANCE;
		}
		// as few rectangles as possible
		for (int y = 0; y < cells.count.y; y++) {
			for (int x = 0; x < cells.count.x; x++) {
				const int kind = cells.at(x, y);
				if (kind == 0) {
					continue;
				}
				int right = x, top = y;
				while (right < cells.count.x && cells.at(right, y) == kind) {
					right++;
				}
				const auto is_same = [&](int row) {
					return std::all_of(&cells.at(x, row), &cells.at(x, row) + (right - x), [&](uint8_t k) { return k == kind; });
				};
				while (top < cells.count.y && is_same(top)) {
					std::fill_n(&cells.at(x, top), right - x, 0);
					top++;
				}
				rectangle_add(wall, kind, i, cells.left, {cells.left + x * FACADE_CELL, y * FACADE_STOREY}, {cells.left + right * FACADE_CELL, top * FACADE_STOREY});
			}
		}
	}
	return out;
}

void facade_load_to_gpu(Mesh& mesh) {
	mesh.facade = gpu_buf_new(facade_vertices(mesh));
}
