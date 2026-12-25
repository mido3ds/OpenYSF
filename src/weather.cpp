// Wind with its gusts, by height and over slopes, and clouds. World::wind and World::environment say how much of them there is.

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

// -1..1, smooth, changes from one whole number to the next. Between them it's a mean of random numbers, so it's up to 2.8 times as strong at whole
// numbers. If it's `even` its standard deviation is 1 everywhere, or gusts above a runway would be too strong or too weak forever by its height.
static float _noise(glm::dvec3 p, int seed, bool even = false) {
	p = glm::clamp(p, -1e9, 1e9); // so that it has a whole number
	const auto corner = glm::floor(p);
	const glm::ivec3 i {corner};
	glm::vec3 f {p - corner};
	f = f * f * (3.0f - 2.0f * f);
	float sum = 0, squares = 0;
	for (int k = 0; k < 8; k++) {
		const int x = k & 1, y = k >> 1 & 1, z = k >> 2;
		const float weight = (x ? f.x : 1 - f.x) * (y ? f.y : 1 - f.y) * (z ? f.z : 1 - f.z);
		sum += weight * _hash(i.x + x, i.y + y, i.z + z, seed);
		squares += weight * weight;
	}
	return even ? (2 * sum - 1) * std::sqrt(3 / squares) : 2 * sum - 1;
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

// Noise is flat where it has a whole number, so there no gust rolls anybody. Without another shift for each size all of them have that at 0, where a runway may lie.
static double _shift(int seed) {
	return 0.37 * seed;
}

// Noise whose pieces are about `size` metres large, and its standard deviation is 1. It's mixed of fixed sizes, because noise that is stretched by
// the height would race past everybody who climbs.
static float _gust(const glm::dvec3& in_air, float size, int seed) {
	const float power = std::log2(clamp(size, 16.0f, 512.0f)), low = std::floor(power), part = power - low;
	const auto of_size = [&](int exponent) {
		const int its_seed = seed + 3 * exponent;
		return _noise(in_air / std::exp2((double) exponent) + _shift(its_seed), its_seed, true);
	};
	return std::sqrt(1 - part) * of_size(low) + (part > 0 ? std::sqrt(part) * of_size(low + 1) : 0);
}

// 1 up to 1000 ft above the ground, 0 from WIND_FREE_HEIGHT on, so that nobody feels a step there
static float _fades_to_free(float height) {
	constexpr float FROM = 1000 * 0.3048f;
	return clamp((WIND_FREE_HEIGHT - height) / (WIND_FREE_HEIGHT - FROM), 0.0f, 1.0f);
}

// what comes on top of the steady wind, height: see wind_height_at(), rough: times as strong as above flat land
static glm::vec3 _gusts(const World& world, const glm::vec3& pos, float height, float rough) {
	// The air moves with the wind and its gusts stay as they are in it, which is known as Taylor's hypothesis.
	const auto in_air = glm::dvec3(pos) - glm::dvec3(world.wind) * world.sim.time;
	glm::vec3 gusts {-0.0f}; // who adds that has the same bits as before
	if (world.is_realistic && height < WIND_FREE_HEIGHT) {
		// MIL-F-8785C, 3.7.3.4 and its figures 10 and 11. The curves of these as formulas are in the documentation of MATLAB's block "Dryden Wind Turbulence
		// Model (Discrete)": h in feet from 10 to 1000, u20 is the wind 20 ft above the ground. From there they fade up to WIND_FREE_HEIGHT.
		constexpr float FT = 0.3048f;
		const float h = clamp(height / FT, 10.0f, 1000.0f), u20 = glm::length(wind_at_height(world, 20 * FT));
		const float curve = 0.177f + 0.000823f * h;
		const float up = 0.1f * u20 * rough * _fades_to_free(height); // m/s
		const float level = up / std::pow(curve, 0.4f);
		// The scale length, h up and down, is the integral of the correlation. That of _noise() is 0.7 of its size, and across the way it's half of that.
		const float up_size = 0.71f * h * FT, level_size = 1.43f * h * FT / std::pow(curve, 1.2f);
		gusts = {level * _gust(in_air, level_size, 10), up * _gust(in_air, up_size, 11), level * _gust(in_air, level_size, 12)};
	}
	if (const float turbulence = world.environment.turbulence; turbulence > 0) {
		// shortcut: gusts of two sizes, and as strong near the ground as above it. Use the spectrum of von Karman when somebody
		// compares it to real turbulence.
		glm::vec3 gust;
		const double shifted = world.is_realistic ? 1 : 0; // with the switch off nothing may change
		for (int axis = 0; axis < 3; axis++) {
			// noise is mostly between -0.5 and 0.5, and turbulence should be what is typical
			gust[axis] = 2 * _noise(in_air / 300.0 + shifted * _shift(axis), axis) + _noise(in_air / 70.0 + shifted * _shift(3 + axis), 3 + axis);
		}
		gusts += gust * turbulence * (1 + cloud_density_at(world, pos));
	}
	return gusts;
}

glm::vec3 wind_steady_at(const World& world, const glm::vec3& pos) {
	return wind_at_height(world, wind_height_at(world, pos));
}

glm::vec3 wind_at(const World& world, const glm::vec3& pos) {
	const float height = wind_height_at(world, pos);
	return wind_at_height(world, height) + _gusts(world, pos, height, 1);
}

WindAround wind_around(const World& world, const glm::vec3& pos, const glm::vec3& half) {
	const float height = wind_height_at(world, pos);
	auto steady = wind_at_height(world, height);
	float rough = 1;
	if (const float speed = std::hypot(steady.x, steady.z); height < WIND_FREE_HEIGHT && speed > 0) {
		// Air has to go up where the ground does, less the higher it is above it. Behind a hill it's rough.
		// shortcut: all four are guessed, and valleys, cliffs and what goes around a hill are left out. Use a table of the terrain when somebody soars.
		constexpr float FAR = 200;        // m, before and after, it flows over smaller hills
		constexpr float FADES = 300;      // m of height, until a third is left
		constexpr float SLOPE_MAX = 0.6f; // it doesn't follow steeper ones
		constexpr float ROUGH = 5;
		const float x = FAR * steady.x / speed, z = FAR * steady.z / speed;
		// y is down, so +ve -> the ground sinks along the wind
		const float sinks = scenery_surface_at(world.scenery, pos.x + x, pos.z + z).y - scenery_surface_at(world.scenery, pos.x - x, pos.z - z).y;
		const float slope = clamp(sinks / (2 * FAR), -SLOPE_MAX, SLOPE_MAX) * std::exp(-std::max(height, 0.0f) / FADES) * _fades_to_free(height);
		steady.y += speed * slope;
		rough += ROUGH * std::max(slope, 0.0f);
	}
	const auto gusts = _gusts(world, pos, height, rough);
	WindAround out {.middle = steady + gusts};
	if (half != glm::vec3{}) {
		out.left = _gusts(world, pos - half, height, rough) - gusts;
		out.right = _gusts(world, pos + half, height, rough) - gusts;
	}
	return out;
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
