// Colors are multiplied by their alpha already, so what shines and what covers can be drawn together.
#include "world.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 uv;
layout(location = 3) in float glow;

TEXTURE(0) sampler2DArray pictures;

layout(location = 0) out vec4 out_color;

void main() {
	float alpha = color.a * texture(pictures, uv).r;
	if (alpha < 0.002) {
		discard;
	}
	vec3 light = ambient_at(place) + frame.sunlight * 0.6 * sun_through_clouds(place); // from all sides
	vec3 smoke = shown(through_air(linear(color.rgb) * light, place));
	out_color = vec4(mix(smoke, color.rgb * light_left(place), glow) * alpha, alpha * (1.0 - glow));
}
