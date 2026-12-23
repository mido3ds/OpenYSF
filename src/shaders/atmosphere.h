// The air around the earth, and how it scatters the light of the sun. Both C++ (src/sky.cpp) and GLSL read this file, so floats end
// with f. Here +y is up, lengths are kilometres, and the center of the earth is the origin.
//
// The model and its numbers are from S. Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique", 2020.
// haze: how much of the light a kilometre of the air near the ground scatters that isn't clean

const float PI = 3.14159265f;
const float GROUND_RADIUS = 6360.0f, AIR_RADIUS = 6460.0f;
const vec3 GROUND_ALBEDO = vec3(0.15f, 0.17f, 0.14f);

struct Air {
	vec3 rayleigh; // scattered by a kilometre of it
	float mie;
	vec3 extinction; // scattered or absorbed
};

Air air_at(float altitude, float haze) {
	Air air;
	air.rayleigh = vec3(0.005802f, 0.013558f, 0.0331f) * exp(-altitude / 8.0f);
	air.mie = haze * exp(-altitude / 1.2f);
	float ozone = max(1.0f - abs(altitude - 25.0f) / 15.0f, 0.0f);
	air.extinction = air.rayleigh + vec3(air.mie * 1.1f) + vec3(0.00065f, 0.001881f, 0.000085f) * ozone;
	return air;
}

// how far a sphere is along the ray, or -1 if the ray doesn't meet it
float way_to_sphere(vec3 from, vec3 dir, float radius) {
	float b = dot(from, dir), r = length(from);
	float c = (r - radius) * (r + radius);
	float d = b * b - c;
	if (d < 0.0f) {
		return -1.0f;
	}
	d = sqrt(d);
	return c > 0.0f ? -b - d : -b + d;
}

// what is left of light that comes through the whole air, up: sine of its elevation
vec3 left_from_space(float radius, float up, float haze, int steps) {
	vec3 from = vec3(0.0f, radius, 0.0f), dir = vec3(sqrt(max(1.0f - up * up, 0.0f)), up, 0.0f);
	float step_length = max(way_to_sphere(from, dir, AIR_RADIUS), 0.0f) / float(steps);
	vec3 depth = vec3(0.0f);
	for (int i = 0; i < steps; i++) {
		vec3 p = from + dir * ((float(i) + 0.5f) * step_length);
		depth = depth + air_at(length(p) - GROUND_RADIUS, haze).extinction * step_length;
	}
	return exp(-depth);
}

float phase_rayleigh(float cosine) {
	return 3.0f / (16.0f * PI) * (1.0f + cosine * cosine);
}

// most of it goes on nearly as before, that is the glow around the sun
float phase_mie(float cosine) {
	const float G = 0.65f;
	float d = 1.0f + G * G - 2.0f * G * cosine;
	return 3.0f / (8.0f * PI) * (1.0f - G * G) * (1.0f + cosine * cosine) / ((2.0f + G * G) * d * sqrt(d));
}

// Whoever includes this file has these two, `up` is the sine of the elevation of the sun:
// what the sun sends there, of 1. None in the shadow of the earth
vec3 sun_left(float radius, float up, float haze);
// light that was scattered more than once, from all sides
vec3 sky_left(float radius, float up, float haze);

struct Scattered {
	vec3 light; // that comes along the ray
	vec3 again; // of a light that is 1 everywhere, that is scattered to here
	vec3 left;  // of what is behind the air
};

// even: scattered to all sides evenly, which is good enough for light that will be scattered again
Scattered scattered_along(vec3 from, vec3 dir, vec3 sun, float haze, int steps, bool even) {
	float to_ground = way_to_sphere(from, dir, GROUND_RADIUS);
	bool hits_ground = to_ground >= 0.0f && dot(from, dir) < 0.0f;
	float way = hits_ground ? to_ground : max(way_to_sphere(from, dir, AIR_RADIUS), 0.0f);
	float cosine = dot(dir, sun);
	float rayleigh = even ? 1.0f / (4.0f * PI) : phase_rayleigh(cosine);
	float mie = even ? 1.0f / (4.0f * PI) : phase_mie(cosine);

	Scattered self;
	self.light = self.again = vec3(0.0f);
	self.left = vec3(1.0f);
	float before = 0.0f;
	for (int i = 0; i < steps; i++) {
		// smaller steps where the air is dense, near to who looks
		float part = float(i + 1) / float(steps);
		float after = way * part * part;
		float step_length = after - before;
		vec3 p = from + dir * (before + 0.5f * step_length);
		before = after;

		float radius = length(p);
		float up = dot(p, sun) / radius;
		Air air = air_at(radius - GROUND_RADIUS, haze);
		vec3 scattering = air.rayleigh + vec3(air.mie);
		vec3 light = sun_left(radius, up, haze) * (air.rayleigh * rayleigh + vec3(air.mie * mie));
		if (!even) {
			light = light + sky_left(radius, up, haze) * scattering;
		}
		vec3 step_left = exp(-air.extinction * step_length);
		vec3 part_of_step = (vec3(1.0f) - step_left) / air.extinction * self.left;
		self.light = self.light + light * part_of_step;
		self.again = self.again + scattering * part_of_step;
		self.left = self.left * step_left;
	}
	if (hits_ground && even) {
		vec3 p = from + dir * way;
		float up = dot(p, sun) / GROUND_RADIUS;
		self.light = self.light + self.left * GROUND_ALBEDO * sun_left(GROUND_RADIUS, up, haze) * max(up, 0.0f) / PI;
	}
	return self;
}

// what sky_left() has to be at that place: light that was scattered twice, and then again and again
vec3 scattered_often(float radius, float up, float haze) {
	const int RINGS = 6, SECTORS = 8;
	vec3 from = vec3(0.0f, radius, 0.0f), sun = vec3(sqrt(max(1.0f - up * up, 0.0f)), up, 0.0f);
	vec3 light = vec3(0.0f), again = vec3(0.0f);
	for (int ring = 0; ring < RINGS; ring++) {
		float y = 1.0f - 2.0f * (float(ring) + 0.5f) / float(RINGS), flat_part = sqrt(1.0f - y * y);
		for (int sector = 0; sector < SECTORS; sector++) {
			float angle = 2.0f * PI * (float(sector) + 0.5f) / float(SECTORS);
			Scattered s = scattered_along(from, vec3(flat_part * cos(angle), y, flat_part * sin(angle)), sun, haze, 16, true);
			light = light + s.light / float(RINGS * SECTORS);
			again = again + s.again / float(RINGS * SECTORS);
		}
	}
	return light / (vec3(1.0f) - min(again, vec3(0.95f)));
}
