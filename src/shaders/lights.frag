#include "world.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec3 color;
layout(location = 2) in float strength;
layout(location = 3) in vec2 corner;

layout(location = 0) out vec4 out_color;

void main() {
	float alpha = 1.0 - smoothstep(0.4, 1.0, length(corner));
	if (alpha == 0.0) {
		discard;
	}
	out_color = vec4(color, alpha * strength * light_left(place));
}
