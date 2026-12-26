// light of what shines, the mean of 4x4 pixels. All of them, or a lamp would twinkle when it moves
#include "uniforms.h"

layout(std140, set = 3, binding = 0) uniform Frame_ { Frame frame; }; // not needed, but the next shaders do
layout(std140, set = 3, binding = 1) uniform Look_ { GlowLook look; };
layout(set = 2, binding = 0) uniform sampler2D picture;

layout(location = 0) out vec4 out_light;

void main() {
	ivec2 corner = ivec2(gl_FragCoord.xy) * 4, size = ivec2(look.picture_size);
	vec3 sum = vec3(0.0);
	for (int i = 0; i < 16; i++) {
		ivec2 at = corner + ivec2(i & 3, i >> 2);
		if (at.x < size.x && at.y < size.y) {
			vec4 color = texelFetch(picture, at, 0);
			sum += pow(color.rgb, vec3(2.2)) * (1.0 - color.a); // see glow.h
		}
	}
	out_light = vec4(sum / 16.0 * look.strength, 1.0);
}
