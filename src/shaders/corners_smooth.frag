// Mean of 4x4 pixels of corners.frag that are on the same surface. 1 / distance of a flat one changes evenly over the picture
#include "uniforms.h"

layout(std140, set = 3, binding = 0) uniform Frame_ { Frame frame; }; // not needed, but the next shaders do
layout(std140, set = 3, binding = 1) uniform Look_ { CornerLook look; };
layout(set = 2, binding = 0) uniform sampler2D rough;

layout(location = 0) out vec4 out_open;

vec2 at(ivec2 texel) {
	return texelFetch(rough, clamp(texel, ivec2(0), ivec2(look.size) - 1), 0).rg;
}

float change(float here, ivec2 texel, ivec2 way) {
	float a = at(texel + way).g - here, b = here - at(texel - way).g;
	return abs(a) < abs(b) ? a : b;
}

void main() {
	ivec2 texel = ivec2(gl_FragCoord.xy);
	float near = at(texel).g;
	vec2 slope = vec2(change(near, texel, ivec2(1, 0)), change(near, texel, ivec2(0, 1)));
	float sum = 0.0, weights = 0.0;
	for (int i = 0; i < 16; i++) {
		ivec2 way = ivec2(i & 3, i >> 2) - 2;
		vec2 one = at(texel + way);
		float weight = max(1.0 - abs(one.g - near - dot(slope, vec2(way))) / (0.03 * near + 1e-6), 0.0);
		sum += one.r * weight;
		weights += weight;
	}
	out_open = vec4(sum / max(weights, 0.0001), near, 0.0, 0.0);
}
