// Noise for pictures that are made by code. uv is 0 to 1, and all of it repeats without a seam.

float random(ivec2 cell, ivec2 period, int seed) {
	cell = (cell % period + period) % period;
	uint n = uint(cell.x) * 0x8da6b343u ^ uint(cell.y) * 0xd8163841u ^ uint(seed) * 0xcb1ab31fu;
	n = (n ^ (n >> 15)) * 0x2c1b3c6du;
	n = (n ^ (n >> 12)) * 0x297a2d39u;
	return float((n ^ (n >> 15)) & 0xffffffu) / 16777215.0;
}

float noise(vec2 at, ivec2 period, int seed) { // 0 to 1
	ivec2 cell = ivec2(floor(at));
	vec2 f = fract(at);
	f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
	float low = mix(random(cell, period, seed), random(cell + ivec2(1, 0), period, seed), f.x);
	float high = mix(random(cell + ivec2(0, 1), period, seed), random(cell + ivec2(1, 1), period, seed), f.x);
	return mix(low, high, f.y);
}

// finer and finer noise, 0 to 1 and 0.5 on average
float clouds(vec2 uv, ivec2 period, int octaves, float rough, int seed) {
	float sum = 0.0, all = 0.0, strength = 1.0;
	for (int i = 0; i < octaves; i++) {
		sum += noise(uv * vec2(period), period, seed + i) * strength;
		all += strength;
		strength *= rough;
		period *= 2;
	}
	return clamp((sum / all - 0.5) * 1.7 + 0.5, 0.0, 1.0);
}

// distance to the nearest and to the second of points that are spread around, and a random number of the nearest
vec3 points(vec2 uv, int count, int seed) {
	vec2 at = uv * float(count);
	ivec2 period = ivec2(count);
	ivec2 cell = ivec2(floor(at));
	vec3 found = vec3(9.0, 9.0, 0.0);
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			ivec2 other = cell + ivec2(x, y);
			vec2 way = vec2(other) + vec2(random(other, period, seed), random(other, period, seed + 1)) - at;
			float d = length(way);
			if (d < found.x) {
				found = vec3(d, found.x, random(other, period, seed + 2));
			} else if (d < found.y) {
				found.y = d;
			}
		}
	}
	return found;
}
