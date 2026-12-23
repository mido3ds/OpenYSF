// normal of a terrain at each of its heights (x and z of it), and if the place is in a valley (0) or on a ridge (1)
#include "uniforms.h"

layout(std140, set = 3, binding = 0) uniform Look_ { TerrainLook look; };
layout(set = 2, binding = 0) uniform sampler2D heights;
layout(location = 0) out vec4 out_color;

float height_at(ivec2 at) {
	return texelFetch(heights, clamp(at, ivec2(0), textureSize(heights, 0) - 1), 0).r;
}

void main() {
	ivec2 at = ivec2(gl_FragCoord.xy);
	vec2 size = look.cell_size / look.quads;
	const ivec2 X = ivec2(1, 0), Y = ivec2(0, 1);
	vec2 rise = vec2(height_at(at + X) - height_at(at - X), height_at(at + Y) - height_at(at - Y)) / (2.0 * size);
	vec3 normal = normalize(vec3(-rise.x, -1.0, -rise.y));

	float around = 0.0;
	for (int far = 2; far <= 6; far += 2) {
		around += height_at(at + X * far) + height_at(at - X * far) + height_at(at + Y * far) + height_at(at - Y * far);
	}
	float above = (height_at(at) - around / 12.0) / (4.0 * max(size.x, size.y));
	out_color = vec4(normal.xz * 0.5 + 0.5, clamp(0.5 + above * 1.5, 0.0, 1.0), 1.0);
}
