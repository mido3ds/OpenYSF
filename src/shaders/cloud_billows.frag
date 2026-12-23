// One slice of a cube of billows, which repeats along all axes. red: round ones, big with smaller ones on them, 0 to 1
#include "uniforms.h"

layout(std140, set = 3, binding = 0) uniform Look_ { LandTexture look; }; // layer: which slice
layout(location = 0) out vec4 out_color;

const float SIZE = 64.0;

vec3 random(ivec3 cell) {
	uvec3 n = uvec3(cell) * uvec3(0x8da6b343u, 0xd8163841u, 0xcb1ab31fu);
	uint one = n.x ^ n.y ^ n.z;
	one = (one ^ (one >> 15)) * 0x2c1b3c6du;
	one = (one ^ (one >> 12)) * 0x297a2d39u;
	one ^= one >> 15;
	return vec3(uvec3(one, one >> 10, one >> 20) & 1023u) / 1023.0;
}

// 1 at some points, one in each cube of a grid, and 0 one cube away from all of them
float heaps(vec3 at, int count) {
	ivec3 cell = ivec3(floor(at * float(count)));
	float nearest = 1.0;
	for (int i = 0; i < 27; i++) {
		ivec3 other = cell + ivec3(i % 3, i / 3 % 3, i / 9) - 1;
		vec3 way = vec3(other) + random((other + count) % count + count * 64) - at * float(count);
		nearest = min(nearest, dot(way, way));
	}
	return 1.0 - sqrt(nearest);
}

void main() {
	vec3 at = vec3(gl_FragCoord.xy, look.layer + 0.5) / SIZE;
	float sum = heaps(at, 4) * 0.55 + heaps(at, 8) * 0.3 + heaps(at, 16) * 0.15;
	out_color = vec4(clamp((sum - 0.25) * 1.8, 0.0, 1.0));
}
