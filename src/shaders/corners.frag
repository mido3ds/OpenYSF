// How much of the sky is open at each place of the picture, by what is near it there. After "Scalable Ambient Obscurance" (McGuire, Mara, Luebke 2012):
// each place that lies in front of the surface hides some of it, the more the nearer it is, and nothing beyond the radius. So nothing gets a dark
// edge in front of the sky or of a mountain.
#include "uniforms.h"

layout(std140, set = 3, binding = 0) uniform Frame_ { Frame frame; };
layout(std140, set = 3, binding = 1) uniform Look_ { CornerLook look; };
layout(set = 2, binding = 0) uniform sampler2D depths;

layout(location = 0) out vec4 out_open; // and 1 / distance

vec3 down; // in the axes of the picture

vec3 ray_of(ivec2 texel) {
	return vec3(look.first + vec2(texel) * look.step, -1.0);
}

// 1 / distance along the axis of the view. Flat ground isn't in the depth, but everybody knows where it is
float near_at(ivec2 texel, vec3 ray) {
	return max(texelFetch(depths, texel, 0).r / frame.near_plane, dot(down, ray) / max(-frame.camera_pos.y, 0.01));
}

vec3 place_at(ivec2 texel) {
	texel = clamp(texel, ivec2(0), ivec2(look.size) - 1);
	vec3 ray = ray_of(texel);
	return ray / max(near_at(texel, ray), 1e-6);
}

// along the surface to a neighbor, the one that is on the same surface
vec3 along(vec3 here, ivec2 texel, ivec2 way) {
	vec3 a = place_at(texel + way) - here, b = here - place_at(texel - way);
	return abs(a.z) < abs(b.z) ? a : b;
}

void main() {
	const int COUNT = 11;
	const int TURNED[16] = int[](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
	const float TURNS = 7.0, RADIUS_MIN = 3.0, RADIUS_MAX = 12.0; // metres
	ivec2 texel = ivec2(gl_FragCoord.xy);
	down = vec3(frame.view_inverse[0].y, frame.view_inverse[1].y, frame.view_inverse[2].y);
	vec3 ray = ray_of(texel);
	float near = near_at(texel, ray);
	if (near < 1.0 / CORNERS_END) {
		out_open = vec4(1.0, max(near, 0.0), 0.0, 0.0);
		return;
	}
	ivec2 inside = clamp(texel, ivec2(1), ivec2(look.size) - 2); // where all neighbors are in the picture
	vec3 here = place_at(inside), normal = normalize(cross(along(here, inside, ivec2(0, 1)), along(here, inside, ivec2(1, 0))));
	here = ray / near;
	if (dot(normal, here) > 0.0) {
		normal = -normal;
	}
	float far = 1.0 / near, radius = clamp(0.25 * far, RADIUS_MIN, RADIUS_MAX), pixels = radius * near / look.step.x;
	// The first sample has another direction in each pixel of a square of 4x4, and corners_smooth.frag takes the mean of such a square. Always the same
	// ones, so nothing flickers while the picture stands still
	int turn = TURNED[(texel.x & 3) + 4 * (texel.y & 3)];
	float hidden = 0.0;
	for (int i = 0; i < COUNT; i++) {
		float part = (float(i) + (float(turn) + 0.5) / 16.0) / float(COUNT), angle = part * TURNS * 6.2832 + float(turn) * 2.4;
		vec3 way = place_at(texel + ivec2(round(vec2(cos(angle), sin(angle)) * part * pixels))) - here;
		float d = length(way);
		hidden += max(1.0 - d * d / (radius * radius), 0.0) * max((dot(way, normal) - 0.002 * far) / max(d, 0.001) - 0.05, 0.0);
	}
	out_open = vec4(max(1.0 - hidden * 8.0 / float(COUNT), 0.0), near, 0.0, 0.0);
}
