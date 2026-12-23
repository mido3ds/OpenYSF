// Colors are multiplied by their alpha already, so what shines and what covers can be drawn together.
#include "world.glsl"

layout(location = 0) in vec3 clip;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 uv;
layout(location = 3) in float glow;

layout(set = RESOURCE_SET, binding = 0) uniform sampler2DArray pictures;

layout(location = 0) out vec4 out_color;

void main() {
	float alpha = color.a * texture(pictures, uv).r;
	if (alpha < 0.002) {
		discard;
	}

	float visible = fog_visible(clip);
	vec3 light = frame.ambient + frame.sunlight * 0.7; // from all sides
	vec3 smoke = mix(frame.haze_color, color.rgb * light, visible);
	out_color = vec4(mix(smoke, color.rgb * visible, glow) * alpha, alpha * (1.0 - glow));
}
