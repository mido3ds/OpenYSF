// Shape of the mountains between the heights of a .fld file, which are hundreds of metres apart, and of coasts between their corners. Both C++ (src/terrain.cpp) and GLSL
// read this file, so floats end with f. The simulation and the picture take the same heights from here.
// Heights are metres up. Places are metres along x and z from the corner of the terrain.

const float GULLY_DEPTH = 0.22f; // of the first gullies, parts of how much the ground rises along one of their waves

// The four corners of a cell: height, how much it rises along x and z, and how deep gullies are there, in metres.
// Without gullies a corner is as in the file, and so is the edge between two of them. Where only the corners have to stay, or only the
// edges, there are gullies in the middle of an edge or of the cell: `edges` are those at z=0, z=1, x=0 and x=1.
// A corner that is in the sea has the depth of its gullies as a negative number: near it the ground may go below 0.
struct TerrainCell {
	vec4 n00, n10, n01, n11; // n10 is the next one along x
	vec4 edges;
	float middle;
	vec2 corner, size;
	float wave; // width of the first gullies, metres
};

vec2 scattered(vec2 cell) {
	uint n = (uint(int(cell.x)) * 0x8da6b343u) ^ (uint(int(cell.y)) * 0xd8163841u);
	n = (n ^ (n >> 15)) * 0x2c1b3c6du;
	n = (n ^ (n >> 12)) * 0x297a2d39u;
	n = n ^ (n >> 15);
	return vec2(float(n & 0xffffu), float(n >> 16)) / 65535.0f;
}

// Waves whose ridges and valleys run at a right angle to `across`. Each square of a grid has its own ones, and they mix where they meet,
// so that valleys end and branch. Returns the height, -1 to 1, and how it changes along both axes.
vec3 waves_across(vec2 at, vec2 across) {
	vec2 cell = floor(at);
	vec3 sum = vec3(0.0f);
	float weights = 0.0f;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			vec2 other = cell + vec2(float(x), float(y));
			vec2 chance = scattered(other);
			vec2 way = at - (other + 0.25f + 0.5f * chance);
			float often = 0.7f + 0.6f * chance.x;
			float weight = max(1.0f - 0.64f * dot(way, way), 0.0f); // 0 where only squares that are farther away begin
			weight = weight * weight;
			float t = dot(way, across) * often;
			t = t - floor(t + 0.5f);
			float u = 2.0f * abs(t);
			float slope = -24.0f * often * u * (1.0f - u) * (t < 0.0f ? -1.0f : 1.0f);
			sum = sum + vec3(1.0f - 2.0f * u * u * (3.0f - 2.0f * u), across.x * slope, across.y * slope) * weight;
			weights = weights + weight;
		}
	}
	return sum / weights;
}

// What water has made of a slope: gullies run down, and smaller ones run down their sides. About -1.7 to 1.7.
// at: in waves. rise: of the slope along both axes
float gullies(vec2 at, vec2 rise) {
	float steep = length(rise), strength = 1.0f, waves = 1.0f, height = 0.0f;
	vec2 slope = rise;
	for (int i = 0; i < 4; i++) {
		vec2 across = vec2(-slope.y, slope.x) / (length(slope) + 0.03f);
		vec3 wave = waves_across(at * waves + 17.3f * float(i), across);
		height = height + wave.x * strength;
		slope = slope + vec2(wave.y, wave.z) * (strength * waves * GULLY_DEPTH * steep);
		strength = strength * 0.45f;
		waves = waves * 2.0f;
	}
	return height * steep / (steep + 0.08f); // peaks and the ground of valleys have none
}

// at: 0 to 1 along both sides of the cell
float terrain_height(TerrainCell cell, vec2 at) {
	float u = at.x, v = at.y;
	float flat_one = mix(mix(cell.n00.x, cell.n10.x, u), mix(cell.n01.x, cell.n11.x, u), v); // as if the ground went straight from corner to corner
	float bow_x = 4.0f * u * (1.0f - u), bow_z = 4.0f * v * (1.0f - v);
	float at_corners = mix(mix(abs(cell.n00.w), abs(cell.n10.w), u), mix(abs(cell.n01.w), abs(cell.n11.w), u), v);
	float deep = at_corners + bow_x * mix(cell.edges.x, cell.edges.y, v) + bow_z * mix(cell.edges.z, cell.edges.w, u) + bow_x * bow_z * cell.middle;
	if (deep == 0.0f) {
		return flat_one;
	}
	float refined = mix(mix(step(0.001f, abs(cell.n00.w)), step(0.001f, abs(cell.n10.w)), u), mix(step(0.001f, abs(cell.n01.w)), step(0.001f, abs(cell.n11.w)), u), v);
	float in_sea = mix(mix(step(cell.n00.w, -0.001f), step(cell.n10.w, -0.001f), u), mix(step(cell.n01.w, -0.001f), step(cell.n11.w, -0.001f), u), v);

	// a smooth surface through the corners with the slope that each has: https://en.wikipedia.org/wiki/Cubic_Hermite_spline
	vec2 a1 = vec2(u * u * (3.0f - 2.0f * u), v * v * (3.0f - 2.0f * v)), a0 = vec2(1.0f) - a1;
	vec2 b0 = vec2(u * (1.0f - u) * (1.0f - u), v * (1.0f - v) * (1.0f - v)), b1 = vec2(u * u * (u - 1.0f), v * v * (v - 1.0f));
	vec2 da1 = vec2(6.0f * u * (1.0f - u), 6.0f * v * (1.0f - v));
	vec2 db0 = vec2((1.0f - u) * (1.0f - 3.0f * u), (1.0f - v) * (1.0f - 3.0f * v)), db1 = vec2(u * (3.0f * u - 2.0f), v * (3.0f * v - 2.0f));
	vec4 h = vec4(cell.n00.x, cell.n10.x, cell.n01.x, cell.n11.x);
	vec4 gx = vec4(cell.n00.y, cell.n10.y, cell.n01.y, cell.n11.y) * cell.size.x;
	vec4 gz = vec4(cell.n00.z, cell.n10.z, cell.n01.z, cell.n11.z) * cell.size.y;
	// weights of the four corners
	vec4 aa = vec4(a0.x * a0.y, a1.x * a0.y, a0.x * a1.y, a1.x * a1.y);
	vec4 ba = vec4(b0.x * a0.y, b1.x * a0.y, b0.x * a1.y, b1.x * a1.y);
	vec4 ab = vec4(a0.x * b0.y, a1.x * b0.y, a0.x * b1.y, a1.x * b1.y);
	float smooth_one = dot(h, aa) + dot(gx, ba) + dot(gz, ab);
	vec4 along_x = vec4(-da1.x * a0.y, da1.x * a0.y, -da1.x * a1.y, da1.x * a1.y);
	vec4 along_z = vec4(-a0.x * da1.y, -a1.x * da1.y, a0.x * da1.y, a1.x * da1.y);
	vec2 rise = vec2(
		dot(h, along_x) + dot(gx, vec4(db0.x * a0.y, db1.x * a0.y, db0.x * a1.y, db1.x * a1.y)) + dot(gz, vec4(-da1.x * b0.y, da1.x * b0.y, -da1.x * b1.y, da1.x * b1.y)),
		dot(h, along_z) + dot(gx, vec4(-b0.x * da1.y, -b1.x * da1.y, b0.x * da1.y, b1.x * da1.y)) + dot(gz, vec4(a0.x * db0.y, a1.x * db0.y, a0.x * db1.y, a1.x * db1.y))
	) / cell.size;

	float height = mix(flat_one, smooth_one, refined) + deep * gullies((cell.corner + at * cell.size) / cell.wave, rise);
	return max(height, min(flat_one, 0.0f) - 4.0f * in_sea * at_corners); // the flat ground is at 0, and so is the sea
}

///////////////////////////// coasts /////////////////////////////

// If a color of a file means water, 0 to 1: blue, or the turquoise of shallow water.
float is_water(vec3 color) {
	float most = max(color.b, 0.01f);
	return smoothstep(-0.2f, -0.1f, (color.b - color.g) / most) * smoothstep(0.12f, 0.2f, (color.b - color.r) / most);
}

const float COAST_BEND_MAX = 448.0f; // metres, nothing is moved farther than that

// Two smooth patterns that change from one square of a grid to the next, 0 to 1. https://en.wikipedia.org/wiki/Value_noise
vec2 patches(vec2 at) {
	vec2 cell = floor(at), f = at - cell;
	f = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
	vec2 low = mix(scattered(cell), scattered(cell + vec2(1.0f, 0.0f)), f.x);
	vec2 high = mix(scattered(cell + vec2(0.0f, 1.0f)), scattered(cell + vec2(1.0f, 1.0f)), f.x);
	return mix(low, high, f.y);
}

// How far away the point of the file is that one sees at a place, in metres along x and z: straight lines get bays and capes.
// Where something is built coasts have to stay, see LandMap::around.
vec2 coast_bend(vec2 place) {
	vec2 sum = vec2(0.0f);
	float width = 5000.0f, strength = 240.0f;
	for (int i = 0; i < 6; i++) {
		sum = sum + (patches(place / width + 11.7f * float(i)) * 2.0f - 1.0f) * strength;
		width = width * 0.36f;
		strength = strength * 0.47f;
	}
	return sum;
}
