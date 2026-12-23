#include "nature.h"

#include <algorithm>
#include <cmath>

#include <glm/glm.hpp>

#include "math.h"
#include "scenery.h"
#include "terrain.h"
#include "world.h"

namespace { // other files have the same
namespace shape {
	using namespace glm;
	#include "shaders/terrain.h"
	#include "shaders/nature.h"
}
}

static float _distance_to_line(glm::vec2 at, glm::vec2 a, glm::vec2 b) {
	const auto way = b - a;
	const float length2 = glm::dot(way, way);
	return glm::length(at - a - way * (length2 > 0 ? clamp(glm::dot(at - a, way) / length2, 0.0f, 1.0f) : 0.0f));
}

static bool _is_cleared(const mu::Vec<Nature::Clearing>& clearings, glm::vec2 at) {
	return std::any_of(clearings.begin(), clearings.end(), [&](const auto& c) { return _distance_to_line(at, c.a, c.b) < c.radius; });
}

///////////////////////////// collision models /////////////////////////////

// a ring around the y axis at each place, or a point where the radius is 0. The first one is the lowest
static void _rings_add(mu::Vec<glm::vec3>& out, int sides, std::initializer_list<glm::vec2> rings) { // height, radius
	const auto at = [&](const glm::vec2& ring, int side) {
		const auto way = heading_dir(RADIANS_MAX * side / sides) * ring.y;
		return glm::vec3{way.x, -ring.x, way.z};
	};
	for (auto low = rings.begin(), high = low + 1; high != rings.end(); low++, high++) {
		for (int i = 0; i < sides; i++) {
			const auto a = at(*low, i), b = at(*low, i+1), c = at(*high, i), d = at(*high, i+1);
			if (low->y > 0) {
				out.insert(out.end(), {a, b, c});
			}
			if (high->y > 0) {
				out.insert(out.end(), {b, d, c});
			}
		}
	}
}

static CollisionModel _tree_model(int index) {
	const auto size = shape::tree_size(index);
	const float height = size.x, radius = 0.85f * size.y; // leaves at the outside only bend
	const bool is_round = index < shape::TREE_CONIFER;
	const float crown = height * (is_round ? shape::TREE_CROWN_ROUND : shape::TREE_CROWN_CONIFER), trunk = shape::TREE_TRUNK * height;
	mu::Vec<glm::vec3> vertices;
	_rings_add(vertices, 4, {{-1, trunk}, {crown + 0.1f * height, trunk}});
	if (is_round) {
		const float middle = 0.5f * (crown + height), half = 0.5f * (height - crown);
		_rings_add(vertices, 6, {{crown, 0}, {middle - 0.5f * half, 0.87f * radius}, {middle + 0.5f * half, 0.87f * radius}, {height, 0}});
	} else {
		_rings_add(vertices, 6, {{crown, 0}, {crown, radius}, {height, 0}});
	}
	return collision_model_new(std::move(vertices));
}

static CollisionModel _house_model(int index) {
	const auto size = shape::house_size(index);
	const float x = size.x / 2, z = size.y / 2, eaves = -size.z, ridge = -size.z - size.w;
	mu::Vec<glm::vec3> vertices;
	const auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) { vertices.insert(vertices.end(), {a, b, c, a, c, d}); };
	for (const float side : {-1.0f, 1.0f}) {
		quad({-x, 1, side*z}, {x, 1, side*z}, {x, eaves, side*z}, {-x, eaves, side*z});
		quad({side*x, 1, -z}, {side*x, 1, z}, {side*x, eaves, z}, {side*x, eaves, -z});
		vertices.insert(vertices.end(), {{side*x, eaves, -z}, {side*x, eaves, z}, {side*x, ridge, 0}});
		quad({-x, eaves, side*z}, {x, eaves, side*z}, {x, ridge, 0}, {-x, ridge, 0});
	}
	return collision_model_new(std::move(vertices));
}

///////////////////////////// villages /////////////////////////////

constexpr float VILLAGE_CELL = 5000; // metres, each has one at most
constexpr float STREET_WIDTH = 5.5f, PATH_WIDTH = 2.5f;

// numbers that only depend on the place
struct Random {
	glm::vec2 seed;
	int count = 0;

	float operator()() {
		count++;
		return shape::scattered(seed + glm::vec2(17 * count, 5 * count)).x;
	}
	float between(float low, float high) { return glm::mix(low, high, (*this)()); }
};

static bool _is_level_land(const Scenery& scenery, glm::vec2 at) {
	const auto surface = scenery_surface_at(scenery, at.x, at.y);
	return surface.y == 0 && surface.normal.y == -1 && surface.area != AreaKind::WATER;
}

static bool _village_fits(const Scenery& scenery, glm::vec2 center) {
	const auto& map = scenery.land_map;
	const auto allowed = [&](glm::vec2 at) { return land_map_allowed(map, land_map_in_file(map, at)); };
	if (allowed(center) < 0.99f) {
		return false;
	}
	constexpr float FROM_RUNWAY = 2000, VILLAGE = 380, AROUND = 1600;
	for (const auto& region : scenery.ground.regions) {
		if (region.id == FieldID::RUNWAY && glm::distance(center, glm::clamp(center, region.bounds.min, region.bounds.max)) < FROM_RUNWAY) {
			return false;
		}
	}
	// no islands and no strips of land between mountains and the sea
	int good = 0, count = 0;
	for (float x = -AROUND; x <= AROUND; x += AROUND / 4) {
		for (float z = -AROUND; z <= AROUND; z += AROUND / 4) {
			good += allowed(center + glm::vec2(x, z)) > 0;
			count++;
		}
	}
	if (good < count * 0.85f) {
		return false;
	}
	for (float x = -VILLAGE; x <= VILLAGE; x += VILLAGE / 5) {
		for (float z = -VILLAGE; z <= VILLAGE; z += VILLAGE / 5) {
			if (allowed(center + glm::vec2(x, z)) < 0.99f || !_is_level_land(scenery, center + glm::vec2(x, z))) {
				return false;
			}
		}
	}
	return true;
}

static void _street_add(mu::Vec<glm::vec4>& out, const mu::Vec<glm::vec2>& points, float width) {
	const auto across = [&](size_t i) {
		const auto way = glm::normalize(points[std::min(i+1, points.size()-1)] - points[i > 0 ? i-1 : 0]);
		return glm::vec2{way.y, -way.x} * width * 0.5f;
	};
	for (size_t i = 0; i + 1 < points.size(); i++) {
		const auto a = points[i] - across(i), b = points[i] + across(i), c = points[i+1] - across(i+1), d = points[i+1] + across(i+1);
		for (const auto& p : {a, b, c, c, b, d}) {
			out.push_back({p, 0, 0});
		}
	}
}

static Nature::Village _village_new(glm::vec2 center, glm::vec2 seed) {
	Nature::Village self { .center = center };
	Random random { seed };
	const float big = random(); // 0 to 1
	const float half = glm::mix(75.0f, 190.0f, big);

	mu::Vec<mu::Vec<glm::vec2>> streets;
	const auto walk = [&](glm::vec2 from, float heading, float length, float bends) {
		constexpr float STEP = 30;
		mu::Vec<glm::vec2> points {from};
		for (float way = 0; way < length; way += STEP) {
			heading += random.between(-bends, bends);
			points.push_back(points.back() + STEP * glm::vec2(std::sin(heading), std::cos(heading)));
		}
		return points;
	};
	// the main street goes on to the fields on both sides
	constexpr float TO_FIELDS = 320;
	const float heading = random.between(0, RADIANS_MAX);
	auto main = walk({}, heading + RADIANS_MAX / 2, half + TO_FIELDS, 0.09f);
	std::reverse(main.begin(), main.end());
	const size_t middle = main.size() - 1;
	const auto rest = walk({}, heading, half + TO_FIELDS, 0.09f);
	main.insert(main.end(), rest.begin() + 1, rest.end());
	streets.push_back(main);
	const int sides = 1 + int(big * 2.99f);
	for (int i = 0; i < sides; i++) {
		const auto from = main[middle + int(random.between(-0.6f, 0.6f) * half / 30)];
		const float turn = (i % 2 == 0 ? 1 : -1) * RADIANS_MAX / 4 + random.between(-0.2f, 0.2f);
		streets.push_back(walk(from, heading + turn, random.between(90, 190), 0.06f));
	}

	mu::Vec<glm::vec4> paths;
	const auto from_streets = [&](glm::vec2 at) {
		float nearest = INFINITY;
		for (const auto& street : streets) {
			for (size_t i = 0; i + 1 < street.size(); i++) {
				nearest = std::min(nearest, _distance_to_line(at, street[i], street[i+1]));
			}
		}
		return nearest;
	};
	const auto from_houses = [&](glm::vec2 at) {
		float nearest = INFINITY;
		for (const auto& house : self.houses) {
			nearest = std::min(nearest, glm::distance(at, glm::vec2(house.position.x, house.position.z)) - 0.5f * shape::house_size(std::floor(house.shape)).x);
		}
		return nearest;
	};
	constexpr size_t HOUSES_MAX = 40;
	for (const auto& street : streets) {
		for (size_t i = 0; i + 1 < street.size(); i++) {
			const auto from = street[i], way = glm::normalize(street[i+1] - from), across = glm::vec2{way.y, -way.x};
			if (&street == &streets[0] && std::abs(int(i) - int(middle)) * 30 > half) {
				continue;
			}
			for (const float side : {-1.0f, 1.0f}) {
				const float kind = random(), along = random.between(4, 26), away = random.between(11, 18), turned = random.between(-0.07f, 0.07f), own = random();
				if (random() < 0.15f || self.houses.size() >= HOUSES_MAX) {
					continue;
				}
				const float shape_index = kind > 0.93f ? 5 : std::floor(kind / 0.93f * 4.999f);
				const auto size = shape::house_size(shape_index);
				const auto at = from + along * way + side * (away + 0.5f * size.y - 3) * across;
				if (from_streets(at) < 0.5f * size.y + 5 || from_houses(at) < 0.5f * size.x + 5) {
					continue;
				}
				// its front looks to the street
				const auto front = -side * across;
				self.houses.push_back({ .position = {at.x, 0, at.y}, .shape = shape_index + 0.999f * own, .heading = std::atan2(front.x, front.y) + turned });
				_street_add(paths, {at + front * 0.5f * size.y, from + along * way}, PATH_WIDTH);
			}
		}
	}
	for (const auto& street : streets) {
		_street_add(self.roads, street, STREET_WIDTH);
	}
	self.count_streets = self.roads.size();
	self.roads.insert(self.roads.end(), paths.begin(), paths.end());

	for (size_t i = 0, count = self.houses.size(); i < count; i++) {
		const auto house = self.houses[i].position;
		self.radius = std::max(self.radius, glm::length(house) + 15);
		for (int j = 0; j < 3; j++) {
			const float angle = random.between(0, RADIANS_MAX), away = random.between(10, 24), size = random(), own = random();
			const auto at = glm::vec2(house.x, house.z) + away * glm::vec2(std::sin(angle), std::cos(angle));
			if (from_streets(at) > 6 && from_houses(at) > 5) {
				self.trees.push_back({ .position = {at.x, 0, at.y}, .shape = std::floor(size * 5.999f) + (own > 0.9f ? shape::TREE_CONIFER : 0) + 0.999f * own });
			}
		}
	}
	return self;
}

void nature_make(Scenery& scenery) {
	auto& self = scenery.nature;
	nature_free(self);
	for (int i = 0; i < shape::TREE_SHAPES; i++) {
		self.tree_models.push_back(_tree_model(i));
	}
	for (int i = 0; i < shape::HOUSE_SHAPES; i++) {
		self.house_models.push_back(_house_model(i));
	}

	auto& map = scenery.land_map;
	constexpr float CELLS = 60; // to each side, files may have numbers of any size
	const glm::ivec2 first = glm::clamp(glm::floor(map.corner / VILLAGE_CELL), -CELLS, CELLS);
	const glm::ivec2 last = glm::clamp(glm::floor((map.corner + glm::vec2(map.size) * map.spacing) / VILLAGE_CELL), -CELLS, CELLS);
	for (int z = first.y; z <= last.y; z++) {
		for (int x = first.x; x <= last.x; x++) {
			for (int i = 0; i < 3; i++) {
				const glm::vec2 seed(x + 1000 * i, z); // scattered() needs whole numbers
				const auto at = (glm::vec2(x, z) + 0.15f + 0.7f * shape::scattered(seed + 91.0f)) * VILLAGE_CELL;
				if (_village_fits(scenery, at)) {
					constexpr size_t HOUSES_MIN = 10;
					if (auto village = _village_new(at, seed); village.houses.size() >= HOUSES_MIN) {
						self.villages.push_back(std::move(village));
						break;
					}
				}
			}
		}
	}
	// only now, because fields around one would make the next one impossible
	for (const auto& village : self.villages) {
		constexpr float FIELDS = 900; // metres
		land_map_farm(map, village.center, village.radius + FIELDS);
	}
}

void nature_free(Nature& self) {
	for (auto& [_, chunk] : self.chunks) {
		gpu_buf_free(chunk.gpu_buf);
	}
	for (auto& village : self.villages) {
		gpu_buf_free(village.houses_buf);
		gpu_buf_free(village.roads_buf);
	}
	self = {};
}

///////////////////////////// trees /////////////////////////////

constexpr float TREE_SPACING = 8; // metres
constexpr float TREE_TOP = 22;    // metres, no tree and no house is higher

static void _forest_add(const Scenery& scenery, glm::ivec2 chunk, mu::Vec<Nature::Tree>& out) {
	constexpr int COUNT = NATURE_CHUNK / TREE_SPACING;
	constexpr float FROM_WATER = 25; // metres
	const auto& map = scenery.land_map;
	const auto corner = glm::vec2(chunk) * NATURE_CHUNK;

	// what of the scenery is around here
	const auto low = corner - FROM_WATER - shape::COAST_BEND_MAX, high = corner + NATURE_CHUNK + FROM_WATER + shape::COAST_BEND_MAX;
	const auto is_near = [&](glm::vec2 min, glm::vec2 max) { return min.x <= high.x && max.x >= low.x && min.y <= high.y && max.y >= low.y; };
	const bool has_terrain = std::any_of(scenery.ground.terrains.begin(), scenery.ground.terrains.end(),
		[&](const auto& terrain) { return is_near(terrain.bounds.min, terrain.bounds.max); });
	mu::Vec<const LandMap::Shape*> shapes;
	bool has_water = map.around.color.a == 0;
	for (const auto& shape : map.shapes) {
		if (is_near(shape.triangle.min(), shape.triangle.max())) {
			shapes.push_back(&shape);
			has_water |= !shape.is_land;
		}
	}
	const auto is_land = [&](glm::vec2 at) {
		const auto in_file = land_map_in_file(map, at);
		for (auto shape = shapes.rbegin(); shape != shapes.rend(); ++shape) {
			if (land_triangle_distance((*shape)->triangle, in_file) == 0) {
				return (*shape)->is_land;
			}
		}
		return map.around.color.a != 0;
	};
	mu::Vec<Nature::Clearing> clearings;
	for (const auto& c : scenery.nature.clearings) {
		if (is_near(glm::min(c.a, c.b) - c.radius, glm::max(c.a, c.b) + c.radius)) {
			clearings.push_back(c);
		}
	}

	for (int j = 0; j < COUNT; j++) {
		for (int i = 0; i < COUNT; i++) {
			const auto cell = glm::vec2(chunk) * float(COUNT) + glm::vec2(i, j);
			const auto random = shape::scattered(cell), more = shape::scattered(cell + 50021.0f), last = shape::scattered(cell + 100043.0f); // whole numbers
			const auto at = (cell + 0.12f + 0.76f * random) * TREE_SPACING;
			const auto in_file = land_map_in_file(map, at);
			const float allowed = land_map_allowed(map, in_file);
			if (allowed == 0) {
				continue;
			}
			float forest = shape::growth_at(at, allowed, land_map_farms(map, in_file)).x;
			if (forest <= more.x) {
				continue;
			}
			float y = 0;
			if (has_terrain) {
				const auto surface = scenery_surface_at(scenery, at.x, at.y);
				y = surface.y;
				forest *= shape::forest_on_slope(surface.normal.y, -y);
			}
			if (forest <= more.x || _is_cleared(clearings, at)) {
				continue;
			}
			constexpr float BEACH = 6; // metres above the sea
			if (has_water && y > -BEACH && !(is_land(at + glm::vec2(FROM_WATER, 0)) && is_land(at - glm::vec2(FROM_WATER, 0))
				&& is_land(at + glm::vec2(0, FROM_WATER)) && is_land(at - glm::vec2(0, FROM_WATER)) && (y != 0 || is_land(at)))) {
				continue;
			}
			const float size = 0.6f * more.y + 0.4f * last.x;
			out.push_back(Nature::Tree {
				.position = {at.x - corner.x, y, at.y - corner.y},
				.shape = std::floor(size * 7.999f) + (shape::needles_at(at, -y) > 0.1f + 0.8f * random.y ? shape::TREE_CONIFER : 0) + 0.999f * random.x,
			});
		}
	}
}

const Nature::Chunk& nature_chunk(Scenery& scenery, glm::ivec2 at) {
	auto& nature = scenery.nature;
	const auto [it, is_new] = nature.chunks.try_emplace(nature_chunk_key(at));
	auto& self = it->second;
	self.used = nature.time;
	if (!is_new) {
		return self;
	}
	_forest_add(scenery, at, self.trees);
	const auto corner = glm::vec2(at) * NATURE_CHUNK;
	for (const auto& village : nature.villages) {
		if (glm::distance(village.center, glm::clamp(village.center, corner, corner + NATURE_CHUNK)) > village.radius + 30) {
			continue;
		}
		for (auto tree : village.trees) {
			tree.position += glm::vec3(village.center.x - corner.x, 0, village.center.y - corner.y);
			const auto& p = tree.position;
			if (p.x >= 0 && p.z >= 0 && p.x < NATURE_CHUNK && p.z < NATURE_CHUNK && !_is_cleared(nature.clearings, corner + glm::vec2(p.x, p.z))) {
				self.trees.push_back(tree);
			}
		}
	}
	const auto conifers = std::stable_partition(self.trees.begin(), self.trees.end(), [](const auto& tree) { return tree.shape < shape::TREE_CONIFER; });
	self.count_round = conifers - self.trees.begin();
	for (const auto& tree : self.trees) {
		self.lowest = std::max(self.lowest, tree.position.y);
		self.highest = std::min(self.highest, tree.position.y);
	}
	return self;
}

bool nature_clear(Nature& self, glm::vec2 a, glm::vec2 b, float radius) {
	for (const auto& c : self.clearings) {
		if (radius == c.radius && a == c.a && b == c.b) {
			return false; // the same one came again
		}
	}
	self.clearings.push_back({ a, b, radius });
	const auto min = glm::min(a, b) - radius, max = glm::max(a, b) + radius;
	for (auto it = self.chunks.begin(); it != self.chunks.end();) {
		const auto corner = glm::vec2(int32_t(it->first >> 32), int32_t(it->first)) * NATURE_CHUNK;
		if (corner.x <= max.x && corner.y <= max.y && corner.x + NATURE_CHUNK >= min.x && corner.y + NATURE_CHUNK >= min.y) {
			gpu_buf_free(it->second.gpu_buf);
			it = self.chunks.erase(it);
		} else {
			++it;
		}
	}
	for (auto& village : self.villages) {
		const auto is_gone = [&](const Nature::House& house) {
			const auto size = shape::house_size(std::floor(house.shape));
			return _distance_to_line(village.center + glm::vec2(house.position.x, house.position.z), a, b) < radius + 0.5f * size.x;
		};
		if (std::erase_if(village.houses, is_gone) > 0) {
			gpu_buf_free(village.houses_buf);
			village.houses_buf = {};
		}
	}
	return true;
}

///////////////////////////// who touches them /////////////////////////////

NatureKind nature_touched(Scenery& scenery, const CollisionModel& model, const glm::mat4& from, const glm::mat4& to, glm::vec3& point) {
	const auto a = glm::vec3(from[3]), b = glm::vec3(to[3]);
	const float radius = model.radius, lowest = std::max(a.y, b.y) + radius;
	constexpr float FAR = 1e7f, RADIUS_MAX = 1000; // metres, there is nothing, and files may have a vertex anywhere
	if (model.vertices.empty() || !(radius < RADIUS_MAX) || lowest < scenery.ground.top - TREE_TOP || !(std::abs(b.x) < FAR && std::abs(b.z) < FAR && glm::distance(a, b) < 1000)) {
		return NatureKind::NONE;
	}
	// the ground beside it isn't that much higher where a tree can stand
	constexpr float HIGHER = 150;
	if (lowest < scenery_surface_at(scenery, b.x, b.z).y - TREE_TOP - HIGHER) {
		return NatureKind::NONE;
	}

	const auto touches = [&](const glm::vec3& place, const CollisionModel& other, const glm::mat4& turned) {
		// both spheres, on the whole way
		const auto way = b - a, begin = a - place;
		const float length2 = glm::dot(way, way), t = length2 > 0 ? clamp(-glm::dot(begin, way) / length2, 0.0f, 1.0f) : 0;
		if (glm::length(begin + t * way) > radius + other.radius) {
			return false;
		}
		const auto here = glm::translate(place) * turned;
		const auto inverse = glm::inverse(here);
		if (!collision_models_touch(model, other, inverse * from, inverse * to, point)) {
			return false;
		}
		point = glm::vec3(here * glm::vec4(point, 1));
		return true;
	};

	constexpr float CROWN = 6; // metres, no crown is wider
	const auto min = glm::min(a, b) - radius - CROWN, max = glm::max(a, b) + radius + CROWN;
	const glm::ivec2 first = glm::floor(glm::vec2(min.x, min.z) / NATURE_CHUNK), last = glm::floor(glm::vec2(max.x, max.z) / NATURE_CHUNK);
	for (int z = first.y; z <= last.y; z++) {
		for (int x = first.x; x <= last.x; x++) {
			const auto& chunk = nature_chunk(scenery, {x, z});
			if (lowest < chunk.highest - TREE_TOP) {
				continue;
			}
			const auto corner = glm::vec3(x, 0, z) * NATURE_CHUNK;
			for (const auto& tree : chunk.trees) {
				if (touches(corner + tree.position, scenery.nature.tree_models[int(tree.shape)], glm::mat4(1))) {
					return NatureKind::TREE;
				}
			}
		}
	}
	for (const auto& village : scenery.nature.villages) {
		const auto center = glm::vec3(village.center.x, 0, village.center.y);
		if (lowest < -TREE_TOP || glm::distance(glm::vec2(b.x, b.z), village.center) > village.radius + radius + 50) {
			continue;
		}
		for (const auto& house : village.houses) {
			if (touches(center + house.position, scenery.nature.house_models[int(house.shape)], glm::rotate(house.heading, glm::vec3{0, 1, 0}))) {
				return NatureKind::HOUSE;
			}
		}
	}
	return NatureKind::NONE;
}

namespace sys {
	void nature_update(World& world) {
		DEF_SYSTEM

		auto& self = world.scenery.nature;

		// forget what nobody has needed for a long time
		constexpr size_t CHUNKS_MAX = 2000;
		self.time++;
		if (self.chunks.size() > CHUNKS_MAX) {
			mu::Vec<uint32_t> ages(mu::memory::tmp());
			for (const auto& [_, chunk] : self.chunks) {
				ages.push_back(self.time - chunk.used);
			}
			std::nth_element(ages.begin(), ages.begin() + CHUNKS_MAX / 2, ages.end());
			const uint32_t oldest = std::max(ages[CHUNKS_MAX / 2], 2u); // not those of this step and the frame before it
			for (auto it = self.chunks.begin(); it != self.chunks.end();) {
				if (self.time - it->second.used >= oldest) {
					gpu_buf_free(it->second.gpu_buf);
					it = self.chunks.erase(it);
				} else {
					++it;
				}
			}
		}

		// The map knows what the scenery has placed. A mission, a game mode or a player brings more.
		for (auto& ground_obj : world.ground_objs) {
			if (ground_obj.has_clearing || ground_obj.should_be_removed || ground_obj.should_be_loaded) {
				continue;
			}
			ground_obj.has_clearing = true;
			constexpr float KNOWN = 30, SPACE = 25, GATE = 300; // metres
			const bool is_known = ground_obj.scenery_index != -1 && ground_obj.scenery_index < GROUND_OBJ_NEW;
			const float radius = ground_obj.race_gate_radius > 0 ? GATE : ground_obj.collision_model.radius + SPACE;
			if (is_known && radius < KNOWN + SPACE) {
				continue;
			}
			auto from = glm::vec2(ground_obj.translation.x, ground_obj.translation.z);
			nature_clear(self, from, from, radius);
			for (size_t i = 0; i < ground_obj.motion.path.size() && !is_known; i++) {
				const auto next = glm::vec2(ground_obj.motion.path[i].x, ground_obj.motion.path[i].z);
				nature_clear(self, from, next, radius);
				from = next;
			}
		}
	}
}
