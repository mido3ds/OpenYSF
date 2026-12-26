// Shapes of trees and houses, and which of them are in the picture

#include <algorithm>
#include <cmath>

#include "nature.h"
#include "world.h"

///////////////////////////// trees /////////////////////////////

struct TreeVertex { // see trees_vertex.glsl
	glm::vec3 position, normal;
	glm::vec2 card;
	glm::vec3 uv;
};

enum { BARK, LEAVES, NEEDLES };

// low and high: height and radius
static void _trunk_add(mu::Vec<TreeVertex>& out, int sides, glm::vec2 low, glm::vec2 high) {
	for (int i = 0; i < sides; i++) {
		const auto at = [&](int side, const glm::vec2& ring) {
			const auto way = heading_dir(RADIANS_MAX * side / sides);
			return TreeVertex { .position = {way.x * ring.y, -ring.x, way.z * ring.y}, .normal = way, .uv = {0, 0, BARK} };
		};
		const auto a = at(i, low), b = at(i+1, low), c = at(i, high), d = at(i+1, high);
		out.insert(out.end(), {a, b, c, b, d, c});
	}
}

static void _ball_add(mu::Vec<TreeVertex>& out, const glm::vec3& position, const glm::vec3& normal, float radius) {
	constexpr glm::vec2 CORNERS[] {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
	for (const auto& corner : CORNERS) {
		out.push_back({ .position = position, .normal = normal, .card = corner * radius, .uv = {corner * 0.5f + 0.5f, LEAVES} });
	}
}

// balls on the outside of the crown, evenly spread: https://en.wikipedia.org/wiki/Geodesic_polyhedron would need more of them
static void _round_crown_add(mu::Vec<TreeVertex>& out, int balls, float away, float radius) {
	constexpr float MIDDLE = 0.64f, HALF = 0.36f; // see TREE_CROWN_ROUND
	if (balls == 1) {
		_ball_add(out, {0, -MIDDLE, 0}, {0, -1, 0}, radius);
		return;
	}
	for (int i = 0; i < balls; i++) {
		const float up = 1 - 2 * (i + 0.5f) / balls, around = i * 2.399963f; // the golden angle
		const auto way = heading_dir(around) * std::sqrt(1 - up * up) + glm::vec3{0, -up, 0};
		const float own = 0.85f + 0.3f * std::fmod(i * 0.618034f, 1.0f);
		_ball_add(out, {way.x * away * own, -MIDDLE + way.y * HALF * away, way.z * away * own}, way, radius * (1.9f - own * 0.9f));
	}
}

// layers of branches on each other
static void _needles_crown_add(mu::Vec<TreeVertex>& out, int layers, int sides) {
	constexpr float LOW = 0.12f; // see TREE_CROWN_CONIFER
	for (int i = 0; i < layers; i++) {
		const float base = LOW + (1 - LOW) * i / (layers + 0.35f), tip = std::min(base + 1.9f * (1 - LOW) / layers, 1.0f);
		const float radius = 1.08f * std::pow(1 - float(i) / layers, 0.85f);
		for (int j = 0; j < sides; j++) {
			const float turned = 0.4f * i;
			const auto a = heading_dir(RADIANS_MAX * j / sides + turned), b = heading_dir(RADIANS_MAX * (j+1) / sides + turned);
			const auto normal = [](const glm::vec3& way) { return glm::normalize(way + glm::vec3{0, -0.6f, 0}); };
			const float often = 2.0f / sides;
			out.push_back({ .position = {0, -tip, 0}, .normal = normal(a + b), .uv = {(j + 0.5f) * often, 0, NEEDLES} });
			out.push_back({ .position = {a.x * radius, -base, a.z * radius}, .normal = normal(a), .uv = {j * often, 1, NEEDLES} });
			out.push_back({ .position = {b.x * radius, -base, b.z * radius}, .normal = normal(b), .uv = {(j+1) * often, 1, NEEDLES} });
		}
	}
}

///////////////////////////// houses /////////////////////////////

struct HouseVertex { // see houses_vertex.glsl
	glm::vec4 position;
	glm::vec3 normal;
	float part;
};

enum { WALL, ROOF, CHIMNEY };

static mu::Vec<HouseVertex> _house_vertices() {
	mu::Vec<HouseVertex> out;
	const auto quad = [&](int part, const glm::vec3& normal, glm::vec4 a, glm::vec4 b, glm::vec4 c, glm::vec4 d) {
		for (const auto& p : {a, b, c, a, c, d}) {
			out.push_back({p, normal, float(part)});
		}
	};
	constexpr float X = 0.5f, Z = 0.5f, LOW = -0.2f; // the ground isn't level everywhere
	constexpr float EAVES_X = 0.53f, EAVES_Z = 0.57f, EAVES = -0.14f; // the roof goes on over the walls
	for (const float side : {-1.0f, 1.0f}) {
		quad(WALL, {0, 0, side}, {-X, LOW, side*Z, 0}, {X, LOW, side*Z, 0}, {X, 1, side*Z, 0}, {-X, 1, side*Z, 0});
		quad(WALL, {side, 0, 0}, {side*X, LOW, -Z, 0}, {side*X, LOW, Z, 0}, {side*X, 1, Z, 0}, {side*X, 1, -Z, 0});
		for (const auto& p : {glm::vec4{side*X, 1, -Z, 0}, {side*X, 1, Z, 0}, {side*X, 1, 0, 1}}) {
			out.push_back({p, {side, 0, 0}, WALL});
		}
		quad(ROOF, {0, -1, side}, {-EAVES_X, 1, side*EAVES_Z, EAVES}, {EAVES_X, 1, side*EAVES_Z, EAVES}, {EAVES_X, 1, 0, 1}, {-EAVES_X, 1, 0, 1});
	}
	constexpr float LEFT = 0.2f, RIGHT = 0.27f, BACK = -0.22f, FRONT = -0.12f, TOP = 1.2f;
	quad(CHIMNEY, {0, 0, -1}, {LEFT, 1, BACK, 0.4f}, {RIGHT, 1, BACK, 0.4f}, {RIGHT, 1, BACK, TOP}, {LEFT, 1, BACK, TOP});
	quad(CHIMNEY, {0, 0, 1}, {LEFT, 1, FRONT, 0.4f}, {RIGHT, 1, FRONT, 0.4f}, {RIGHT, 1, FRONT, TOP}, {LEFT, 1, FRONT, TOP});
	quad(CHIMNEY, {-1, 0, 0}, {LEFT, 1, BACK, 0.4f}, {LEFT, 1, FRONT, 0.4f}, {LEFT, 1, FRONT, TOP}, {LEFT, 1, BACK, TOP});
	quad(CHIMNEY, {1, 0, 0}, {RIGHT, 1, BACK, 0.4f}, {RIGHT, 1, FRONT, 0.4f}, {RIGHT, 1, FRONT, TOP}, {RIGHT, 1, BACK, TOP});
	quad(CHIMNEY, {0, -1, 0}, {LEFT, 1, BACK, TOP}, {RIGHT, 1, BACK, TOP}, {RIGHT, 1, FRONT, TOP}, {LEFT, 1, FRONT, TOP});
	return out;
}

void nature_shapes_make(Canvas& canvas) {
	auto& self = canvas.nature;
	mu::Vec<TreeVertex> vertices;
	for (int kind = 0; kind < 2; kind++) {
		constexpr struct { int trunk, balls; float away, radius; int layers, sides; } LEVELS[] {
			{6, 24, 0.68f, 0.48f, 7, 9}, {3, 8, 0.52f, 0.66f, 4, 6}, {0, 1, 0, 1.06f, 2, 5},
		};
		static_assert(std::size(LEVELS) == NATURE_LEVELS);
		for (int i = 0; i < NATURE_LEVELS; i++) {
			const auto& level = LEVELS[i];
			const size_t first = vertices.size();
			if (level.trunk > 0) {
				kind == 0 ? _trunk_add(vertices, level.trunk, {-0.06f, 0.065f}, {0.6f, 0.03f}) : _trunk_add(vertices, level.trunk, {-0.06f, 0.11f}, {0.5f, 0.05f});
			}
			kind == 0 ? _round_crown_add(vertices, level.balls, level.away, level.radius) : _needles_crown_add(vertices, level.layers, level.sides);
			self.tree_vertices[kind][i] = { first, vertices.size() - first };
		}
	}
	self.trees = gpu_buf_new(vertices);
	self.houses = gpu_buf_new(_house_vertices());
}

///////////////////////////// the picture /////////////////////////////

static float _distance_to_box(const glm::vec3& at, const glm::vec3& corner, const AABB& box) {
	return glm::distance(at, glm::clamp(at, corner + box.min, corner + box.max));
}

namespace sys {
	void nature_prepare_render(World& world) {
		DEF_SYSTEM

		constexpr float TREES_END[] {1200, 2000, 3000}, HOUSES_END[] {3000, 5000, 8000}; // metres, for each GraphicsQuality
		constexpr float NEAR[] {40, 70, 100}, MIDDLE[] {250, 400, 600}; // where the next NATURE_LEVELS begin
		constexpr float HIGHEST = 25; // metres, of trees and houses
		const int detail = clamp(world.settings.rendering.detail, 0, 2);
		auto& scenery = world.scenery;
		auto& nature = scenery.nature;
		const auto camera = world.camera.position;
		const float end = world.canvas.nature.trees_end = TREES_END[detail];
		constexpr float FAR = 1e7f; // there is nothing
		if (nature.tree_models.empty() || !(glm::length(glm::vec2(camera.x, camera.z)) < FAR)) {
			return;
		}

		struct Missing {
			float distance;
			glm::ivec2 chunk;
		};
		mu::Vec<Missing> missing(mu::memory::tmp());
		const auto draw = [&](const Nature::Chunk& chunk, const glm::vec3& corner) {
			const AABB box { .min = {0, chunk.highest - HIGHEST, 0}, .max = {NATURE_CHUNK, chunk.lowest, NATURE_CHUNK} };
			const float distance = _distance_to_box(camera, corner, box);
			if (chunk.gpu_buf.len == 0 || distance > end) {
				return;
			}
			const auto around_camera = canvas_around_camera(world, glm::translate(corner));
			canvas::Trees trees {
				.buf = chunk.gpu_buf.handle, .count_round = chunk.count_round, .count = chunk.trees.size(), .place = glm::vec3(around_camera[3]),
				.distance = distance, .level = distance < NEAR[detail] ? 0 : distance < MIDDLE[detail] ? 1 : 2,
				.is_visible = canvas_size_on_screen(world, around_camera, box) > 0,
				.cascades = canvas_shadow_cascades(world, around_camera, box) & 0b111, // a tree is smaller than a texel of the last one
			};
			if (trees.is_visible || trees.cascades != 0) {
				canvas_add(world.canvas, std::move(trees));
			}
		};
		const bool is_far_above = camera.y < scenery.ground.top - HIGHEST - end;
		const glm::ivec2 first = glm::floor((glm::vec2(camera.x, camera.z) - end) / NATURE_CHUNK), last = glm::floor((glm::vec2(camera.x, camera.z) + end) / NATURE_CHUNK);
		for (int z = first.y; z <= last.y && !is_far_above; z++) {
			for (int x = first.x; x <= last.x; x++) {
				const auto corner = glm::vec3(x, 0, z) * NATURE_CHUNK;
				const float distance = _distance_to_box({camera.x, 0, camera.z}, corner, { .min = {}, .max = {NATURE_CHUNK, 0, NATURE_CHUNK} });
				if (distance > end) {
					continue;
				}
				const auto it = nature.chunks.find(nature_chunk_key({x, z}));
				if (it == nature.chunks.end() || (it->second.gpu_buf.len == 0 && !it->second.trees.empty())) {
					missing.push_back({distance, {x, z}});
				} else {
					it->second.used = nature.time;
					draw(it->second, corner);
				}
			}
		}
		// the nearest ones first, and not so many at once that somebody notices it. Scripts want the same picture each time
		const size_t count = world.headless || world.controlled ? missing.size() : std::min<size_t>(missing.size(), 12);
		std::partial_sort(missing.begin(), missing.begin() + count, missing.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; });
		for (size_t i = 0; i < count; i++) {
			const auto at = missing[i].chunk;
			nature_chunk(scenery, at);
			auto& chunk = nature.chunks[nature_chunk_key(at)];
			if (!chunk.trees.empty()) {
				chunk.gpu_buf = gpu_buf_new(chunk.trees);
			}
			draw(chunk, glm::vec3(at.x, 0, at.y) * NATURE_CHUNK);
		}

		auto& trees = world.canvas.nature.list_trees;
		std::stable_sort(trees.begin(), trees.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; }); // they hide the others

		for (auto& village : nature.villages) {
			const auto center = glm::vec3(village.center.x, 0, village.center.y);
			constexpr float ROADS = 600; // metres, how far they go
			if (glm::distance(camera, center) > 2 * HOUSES_END[detail] + ROADS) {
				continue;
			}
			const auto around_camera = canvas_around_camera(world, glm::translate(center));
			const float side = village.radius + 20;
			const AABB box { .min = {-side, -HIGHEST, -side}, .max = {side, 0, side} }, roads { .min = {-ROADS, 0, -ROADS}, .max = {ROADS, 0, ROADS} };
			if (village.roads_buf.len == 0) {
				village.roads_buf = gpu_buf_new(village.roads);
			}
			if (village.houses_buf.len == 0 && !village.houses.empty()) {
				village.houses_buf = gpu_buf_new(village.houses);
			}
			if (canvas_size_on_screen(world, around_camera, roads) > TINY_MODEL_SIZE) {
				canvas::GndPic picture { .model = around_camera, .list_primitives = mu::Vec<canvas::GndPic::Primitive>(&world.canvas.arena) };
				// paths first, so that they end where the street begins
				const canvas::GndPic::Primitive primitive { .buf = village.roads_buf.handle, .type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST };
				auto &paths = picture.list_primitives.emplace_back(primitive);
				paths.first = village.count_streets;
				paths.buf_len = village.roads.size() - village.count_streets;
				paths.color = {0.55f, 0.50f, 0.43f};
				auto &streets = picture.list_primitives.emplace_back(primitive);
				streets.buf_len = village.count_streets;
				streets.color = {0.36f, 0.36f, 0.37f};
				canvas_add(world.canvas, std::move(picture));
			}
			canvas::Houses houses {
				.buf = village.houses_buf.handle, .count = village.houses.size(), .place = glm::vec3(around_camera[3]),
				.is_visible = canvas_size_on_screen(world, around_camera, box) > 0 && _distance_to_box(camera, center, box) < HOUSES_END[detail],
				.cascades = canvas_shadow_cascades(world, around_camera, box) & 0b111,
			};
			if (houses.count > 0 && (houses.is_visible || houses.cascades != 0)) {
				canvas_add(world.canvas, std::move(houses));
			}
		}
	}
}
