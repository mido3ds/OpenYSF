// Wind with turbulence, and clouds. World::wind and World::environment say how much of them there is.

#include "world.h"

///////////////////////////// random numbers that a place always has /////////////////////////////

// 0..1
static float _hash(int x, int y, int z, int seed) {
	uint32_t h = x * 374761393u + y * 668265263u + z * 1440662683u + seed * 3266489917u;
	h = (h ^ (h >> 15)) * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return ((h ^ (h >> 16)) & 0xFFFFFF) / (float) 0x1000000;
}

// -1..1, smooth, changes from one whole number to the next
static float _noise(glm::dvec3 p, int seed) {
	p = glm::clamp(p, -1e9, 1e9); // so that it has a whole number
	const auto corner = glm::floor(p);
	const glm::ivec3 i {corner};
	glm::vec3 f {p - corner};
	f = f * f * (3.0f - 2.0f * f);
	float sum = 0;
	for (int k = 0; k < 8; k++) {
		const int x = k & 1, y = k >> 1 & 1, z = k >> 2;
		sum += (x ? f.x : 1 - f.x) * (y ? f.y : 1 - f.y) * (z ? f.z : 1 - f.z) * _hash(i.x + x, i.y + y, i.z + z, seed);
	}
	return 2 * sum - 1;
}

///////////////////////////// wind /////////////////////////////

glm::vec3 wind_at(const World& world, const glm::vec3& pos) {
	const float turbulence = world.environment.turbulence;
	if (turbulence <= 0) {
		return world.wind;
	}

	// The air moves with the wind and its gusts stay as they are in it, which is known as Taylor's hypothesis.
	// shortcut: gusts of two sizes, and as strong near the ground as above it. Use the spectrum of von Karman when somebody
	// compares it to real turbulence.
	const auto in_air = glm::dvec3(pos) - glm::dvec3(world.wind) * world.sim.time;
	glm::vec3 gust;
	for (int axis = 0; axis < 3; axis++) {
		// noise is mostly between -0.5 and 0.5, and turbulence should be what is typical
		gust[axis] = 2 * _noise(in_air / 300.0, axis) + _noise(in_air / 70.0, 3 + axis);
	}
	return world.wind + gust * turbulence * (1 + cloud_density_at(world, pos));
}

///////////////////////////// clouds /////////////////////////////

// Single clouds are heaps of puffs, one heap at most in each square of a grid that moves with the wind.
constexpr double CLOUD_CELL = 2000; // m
constexpr int CLOUD_PUFFS = 10;

struct CloudPuff {
	glm::vec3 center;
	float radius, half_height; // m
	int picture; // SPRITE_SMOKE
};

// where the grid of clouds is now, in the world
static glm::dvec2 _cloud_grid_origin(const World& world) {
	return glm::dvec2(world.wind.x, world.wind.z) * world.sim.time;
}

// index of the square that a place is in, along one axis. Whoever is beyond the end of the numbers is in the last one.
static int _cloud_cell(double distance) {
	return clamp(std::floor(distance / CLOUD_CELL), -1e9, 1e9);
}

// calls f(puff) for the cloud in a square of the grid, if there is one
template<typename F>
static void _cloud_puffs(const CloudLayer& layer, int layer_index, int x, int z, const glm::dvec2& origin, F f) {
	const auto random = [&](int i) { return _hash(x, i, z, 100 + layer_index); };
	if (random(0) >= 1.3f * layer.coverage) {
		return;
	}
	const float size = (float) CLOUD_CELL * (0.25f + 0.25f * layer.coverage + 0.15f * random(1)); // from its middle to its edge
	const float half_height = std::max((layer.top - layer.bottom) / 2, 1.0f);
	const auto middle = origin + CLOUD_CELL * glm::dvec2{x + 0.3f + 0.4f * random(2), z + 0.3f + 0.4f * random(3)};

	for (int i = 0; i < CLOUD_PUFFS; i++) {
		// the ones in the middle are bigger
		const float out = std::sqrt((i + 0.5f) / CLOUD_PUFFS);
		const float angle = i * 2.4f + RADIANS_MAX * random(4);
		CloudPuff puff {
			.radius = size * glm::mix(0.6f, 0.35f, out),
			.picture = std::min((int) (random(10 + i) * SPRITE_SMOKE_COUNT), SPRITE_SMOKE_COUNT - 1),
		};
		puff.half_height = std::min(puff.radius, half_height * glm::mix(1.0f, 0.5f, out));
		const float distance = (size - puff.radius) * out;
		puff.center = {
			middle.x + std::cos(angle) * distance,
			-(layer.bottom + puff.half_height), // flat below
			middle.y + std::sin(angle) * distance,
		};
		f(puff);
	}
}

float cloud_density_at(const World& world, const glm::vec3& pos) {
	const float altitude = -pos.y;
	const auto origin = _cloud_grid_origin(world);
	float density = 0;
	for (int i = 0; i < (int) world.environment.clouds.size(); i++) {
		const auto& layer = world.environment.clouds[i];
		if (altitude <= layer.bottom || altitude >= layer.top) {
			continue;
		}
		if (layer.coverage > CLOUDS_OVERCAST) {
			constexpr float EDGE = 20; // m
			density += std::min(altitude - layer.bottom, layer.top - altitude) / std::min(EDGE, (layer.top - layer.bottom) / 2);
			continue;
		}
		const int x = _cloud_cell(pos.x - origin.x), z = _cloud_cell(pos.z - origin.y);
		for (int dx = -1; dx <= 1; dx++) {
			for (int dz = -1; dz <= 1; dz++) {
				_cloud_puffs(layer, i, x + dx, z + dz, origin, [&](const CloudPuff& puff) {
					const auto offset = (pos - puff.center) / glm::vec3{puff.radius, puff.half_height, puff.radius};
					density += std::max(1.5f * (1 - glm::length(offset)), 0.0f);
				});
			}
		}
	}
	return std::min(density, 1.0f);
}

namespace sys {

	void clouds_prepare_render(World& world) {
		DEF_SYSTEM

		if (!world.settings.rendering.solid_clouds || !world.settings.rendering.clouds) {
			return; // canvas_render_clouds() draws them, if anybody does
		}

		constexpr float RANGE = 16000; // m, they fade out there
		const int cells = std::ceil(RANGE / CLOUD_CELL);
		const auto& camera = world.camera.position;
		const glm::vec3 back = world.mats.view_inverse[2];
		const auto origin = _cloud_grid_origin(world);
		const int x = _cloud_cell(camera.x - origin.x), z = _cloud_cell(camera.z - origin.y);

		for (int i = 0; i < (int) world.environment.clouds.size(); i++) {
			const auto& layer = world.environment.clouds[i];
			if (layer.coverage <= 0 || layer.coverage > CLOUDS_OVERCAST) {
				continue;
			}
			for (int dx = -cells; dx <= cells; dx++) {
				for (int dz = -cells; dz <= cells; dz++) {
					_cloud_puffs(layer, i, x + dx, z + dz, origin, [&](const CloudPuff& puff) {
						const auto center = puff.center - camera;
						const float distance = glm::length(center);
						// what is around the camera is fog, see canvas_atmosphere()
						const float alpha = 0.95f * clamp((RANGE - distance) / 4000, 0.0f, 1.0f)
							* clamp(distance / puff.radius - 0.3f, 0.0f, 1.0f);
						if (alpha <= 0 || glm::dot(center, back) > puff.radius) {
							return;
						}

						// it turns to the camera around the vertical, so clouds don't roll with an aircraft
						const auto way = center / distance;
						auto right = glm::cross(way, glm::vec3{0, -1, 0});
						right = glm::length(right) < 0.01f ? glm::vec3{1, 0, 0} : glm::normalize(right);
						const auto up = glm::cross(right, way);
						const float height = glm::length(glm::vec2{up.y * puff.half_height, std::sqrt(std::max(1 - up.y * up.y, 0.0f)) * puff.radius});

						canvas::Sprite sprite { .distance = -glm::dot(center, back) };
						for (int k = 0; k < 4; k++) {
							const float sx = k & 1 ? 1 : -1, sy = k & 2 ? 1 : -1;
							const auto offset = right * sx * puff.radius * 1.3f + up * sy * height * 1.3f; // pictures have wide edges
							// white in the sun and gray below
							const float light = 1.05f - 0.25f * clamp(offset.y / puff.half_height, -1.0f, 1.0f);
							sprite.vertices[k] = {
								.position = center + offset,
								.color = {light, light, light, alpha},
								.uv = {0.5f + 0.5f * sx, 0.5f - 0.5f * sy, SPRITE_SMOKE + puff.picture},
							};
						}
						canvas_add(world.canvas, std::move(sprite));
					});
				}
			}
		}
	}

} // namespace sys
