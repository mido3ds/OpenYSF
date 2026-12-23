#include "world.glsl"

layout(location = 0) in vec3 clip;

UNIFORMS(1, ShadowLook, look);

layout(location = 0) out vec4 out_color;

void main() {
	out_color = vec4(0.0, 0.0, 0.0, look.strength * fog_visible(clip));
}
