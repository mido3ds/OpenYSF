// smoke, fire, trails and clouds
#include "world.glsl"

layout(location = 0) in vec3 position; // around the camera
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 uv;
layout(location = 3) in float glow;

layout(location = 0) out vec3 out_clip;
layout(location = 1) out vec4 out_color;
layout(location = 2) out vec3 out_uv;
layout(location = 3) out float out_glow;

void main() {
	gl_Position = frame.projection_rotation * vec4(position, 1.0);
	out_clip = gl_Position.xyw;
	out_color = color;
	out_uv = uv;
	out_glow = glow;
}
