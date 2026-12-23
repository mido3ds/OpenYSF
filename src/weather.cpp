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
