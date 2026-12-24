// Wind with turbulence, and clouds. World::wind and World::environment say how much of them there is.

#include "world.h"

namespace { // other files have the same
namespace shape {
	using namespace glm;
	#include "shaders/uniforms.h"
	#include "shaders/terrain.h"
	#include "shaders/clouds.h"
}
}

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

// Metres above the ground (not a deck, the wind blows around a ship as over the sea), where that matters for the wind. Most aircraft are above
// all mountains, and there this costs nothing.
float wind_height_at(const World& world, const glm::vec3& pos) {
	const float top = world.scenery.ground.top; // world y, so the smaller one is higher
	if (!world.is_realistic || world.wind == glm::vec3{} || pos.y < top - WIND_FREE_HEIGHT) {
		return WIND_FREE_HEIGHT;
	}
	return scenery_surface_at(world.scenery, pos.x, pos.z).y - pos.y;
}

glm::vec3 wind_at_height(const World& world, float height) {
	if (!world.is_realistic || height >= WIND_FREE_HEIGHT) {
		return world.wind;
	}
	// The power law, 1/7 is for flat open land in neutral air.
	constexpr float LOWEST = 2; // m, below that it would soon stand still
	const float share = std::pow(std::max(height, LOWEST) / WIND_FREE_HEIGHT, 1 / 7.0f);
	// Friction turns it to the left on the northern half of the earth, where all sceneries are.
	// shortcut: how far is guessed, 10 degrees at 10 m. Textbooks have 10 over water to 45 over rough land, GroundSurface::area knows which.
	constexpr float TURN = 0.4f; // radians
	const float angle = TURN * (1 - share), c = std::cos(angle), s = std::sin(angle);
	return share * glm::vec3{c * world.wind.x - s * world.wind.z, world.wind.y, s * world.wind.x + c * world.wind.z};
}

glm::vec3 wind_steady_at(const World& world, const glm::vec3& pos) {
	return wind_at_height(world, wind_height_at(world, pos));
}

glm::vec3 wind_at(const World& world, const glm::vec3& pos) {
	const auto steady = wind_steady_at(world, pos);
	const float turbulence = world.environment.turbulence;
	if (turbulence <= 0) {
		return steady;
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
	return steady + gust * turbulence * (1 + cloud_density_at(world, pos));
}

///////////////////////////// clouds /////////////////////////////

// The billows of the picture are left out, they are half inside and half outside of this.
float cloud_density_at(const World& world, const glm::vec3& pos) {
	const float altitude = -pos.y;
	const auto at = glm::dvec2(pos.x, pos.z) - glm::dvec2(world.wind.x, world.wind.z) * world.sim.time;
	float density = 0;
	for (const auto& layer : world.environment.clouds) {
		if (layer.coverage > 0 && altitude > layer.bottom && altitude < layer.top) {
			const glm::vec3 shown {layer.bottom, layer.top, std::min(layer.coverage, 1.0f)};
			const glm::vec2 there = glm::mod(at + double(shape::cloud_shift(shown)), double(shape::CLOUDS_PERIOD));
			const float depth = shape::cloud_depth(shown, shape::cloud_cover_at(there), altitude);
			density += clamp(std::min(depth, 2 * (altitude - layer.bottom)) / shape::cloud_edge(shown), 0.0f, 1.0f);
		}
	}
	return std::min(density, 1.0f);
}
