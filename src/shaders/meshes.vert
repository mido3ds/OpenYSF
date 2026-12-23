#include "world.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;    // zero -> bright, light and night don't change it
layout(location = 3) in vec2 uv;
layout(location = 4) in float one_sided; // not zero -> only seen from where the normal points to
layout(location = 5) in float layer;     // the higher ones lie on others in the same plane

UNIFORMS(1, Placement, placement);

layout(location = 0) out vec4 out_color;
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_clip;
layout(location = 3) out vec2 out_uv;
layout(location = 4) out float out_y;
layout(location = 5) flat out float out_one_sided;

void main() {
	gl_Position = placement.projection_view_model * vec4(position, 1.0);
	out_clip = gl_Position.xyw;
	gl_Position.z *= 1.0 + 2e-5 * layer;
	out_color = color;
	out_normal = mat3(placement.model) * normal;
	out_uv = uv;
	out_y = position.y;
	out_one_sided = one_sided;
}
