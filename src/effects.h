#pragma once

#include <cstdint>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <mu/utils.h>

struct World;

// Budgets. The newest one takes the place of the oldest one when there are more.
constexpr int MAX_PARTICLES    = 4096;
constexpr int MAX_TRAIL_POINTS = 8192;

// A puff of smoke, a flame, a spark. Where it is follows from its age, so nothing moves it.
struct Particle {
	double born;              // World::sim.time
	float life;               // seconds, it fades out
	glm::vec3 position, velocity; // when it was born, m and m/s over the ground
	glm::vec3 air;            // m/s, the speed that it ends up with, that is the wind and how fast it rises
	float drag;               // 1/s, how soon it does
	float fall;               // m/s^2, of what is too heavy for the air
	float radius, growth;     // m, m/s
	float angle, spin;        // radians, radians/s
	glm::vec4 color;
	float glow;               // see canvas::Sprite
	int picture;              // SPRITE_*
};

// Trails are chains of these: smoke, vapor, contrails. They stay in the air and grow.
struct TrailPoint {
	uint32_t serial;          // from 1, its place is serial % MAX_TRAIL_POINTS
	uint32_t previous, next;  // of the same trail, 0 if there is none, it may be gone already
	int steps;                // that it moves with its source already
	double born;
	float life;
	glm::vec3 position;       // when it was born
	glm::vec3 source_velocity, air; // m/s, before and after that
	float radius, growth;
	float fade_in;            // see TrailStyle
	float distance;           // m along the trail
	glm::vec4 color;
};

struct TrailStyle {
	float life;               // seconds
	float radius, growth;     // m, m/s
	int steps;                // simulation steps from one point to the next, less is smoother
	float fade_in;            // seconds until it's as thick as its color says. Its pieces would cut hard edges into flames
};

// All that can be seen in the air and doesn't touch anything, also what wheels, rotors and wings stir up from the ground.
struct Effects {
	mu::Vec<Particle> particles;      // MAX_PARTICLES once there are some
	size_t next_particle;
	mu::Vec<TrailPoint> trail_points; // MAX_TRAIL_POINTS once there are some
	uint32_t last_trail_point;        // serial
	uint32_t random_state = 1;        // the same steps give the same picture
	uint32_t steps;
};

constexpr int SMOKE_ALL = -1; // all generators of an aircraft at once

// what an aircraft leaves behind
struct AircraftEffects {
	struct SmokeGenerator {
		glm::vec3 position; // in the aircraft
		glm::vec3 color;
	};
	mu::Vec<SmokeGenerator> smoke_generators;
	glm::vec3 vapor[2]; // the tip of the right wing in the aircraft, wings swept and spread, 0 if unknown

	// ends of trails, see effects_trail()
	mu::Vec<uint32_t> smoke_trails, contrails; // of each smoke generator
	uint32_t vapor_trails[2], fire_trail;

	float burning;  // seconds since it was destroyed

	float wheel_speeds[3]; // m/s of the tyres, order of Aircraft::landing_gear. They smoke until they turn as fast as the ground goes by
	bool knows_wheels;     // false until the first step that sees it, and after a jump of a replay
};

// Continue a trail to where its source is now. Call it in each simulation step, and set `end` to 0 when the source stops.
// end: 0 begins a new trail
void effects_trail(World& world, uint32_t& end, const TrailStyle& style, const glm::vec3& position,
	const glm::vec3& velocity, const glm::vec4& color);

// everything is gone at once
void effects_clear(World& world);

// where a particle is so many seconds after it was born
glm::vec3 particle_position(const Particle& self, float age);

// how many are visible now
int effects_count_particles(const World& world);
int effects_count_trail_points(const World& world);
