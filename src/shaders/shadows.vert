// flattened aircraft
#include "world.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec2 uv;
layout(location = 4) in float one_sided;
layout(location = 5) in float layer;

UNIFORMS(1, Placement, placement);

layout(location = 0) out vec3 out_clip;

void main() {
	gl_Position = placement.projection_view_model * vec4(position, 1.0);
	out_clip = gl_Position.xyw;
	gl_Position.z *= 1.001; // above the ground that it lies on
}
