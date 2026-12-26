#include "world.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;    // zero -> bright, light and night don't change it
layout(location = 3) in vec2 uv;
layout(location = 4) in float one_sided; // not zero -> only seen from where the normal points to
layout(location = 5) in float layer;     // the higher ones lie on others in the same plane
layout(location = 6) in float glass;     // 1 -> mirrors like a window
layout(location = 7) in vec3 at_rest;    // in the whole model, when nothing in it is animated

UNIFORMS(1, Placement, placement);

layout(location = 0) out vec3 out_place;
layout(location = 1) out vec4 out_color;
layout(location = 2) out vec3 out_normal;
layout(location = 3) out vec2 out_uv;
layout(location = 4) out vec3 out_at; // in the model
layout(location = 5) flat out float out_one_sided;
layout(location = 6) flat out float out_glass;
layout(location = 7) out vec3 out_at_rest;
layout(location = 8) out vec3 out_normal_in_mesh;

void main() {
	out_place = (placement.model * vec4(position, 1.0)).xyz;
	gl_Position = frame.projection_rotation * vec4(out_place, 1.0);
	gl_Position.z *= 1.0 + 2e-5 * layer;
	out_color = color;
	out_normal = mat3(placement.model) * normal;
	out_uv = uv;
	out_at = position;
	out_one_sided = one_sided;
	out_glass = glass;
	out_at_rest = at_rest;
	out_normal_in_mesh = normal;
}
