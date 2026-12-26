// how much of a sprite shines, for GpuBlend::GLOW
#include "world.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 uv;
layout(location = 3) in float glow;

TEXTURE(0) sampler2DArray pictures;

layout(location = 0) out vec4 out_color;

void main() {
	float alpha = glow > 0.0 ? glow * color.a * texture(pictures, uv).r : 0.0;
	if (alpha < 0.002) {
		discard;
	}
	out_color = vec4(0.0, 0.0, 0.0, alpha * light_left(place));
}
