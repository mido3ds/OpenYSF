#include "world.glsl"
#include "trees_vertex.glsl"

UNIFORMS(1, NatureLook, look);

layout(location = 0) out vec3 out_place;
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_uv;
layout(location = 3) flat out float out_shape;
layout(location = 4) flat out float out_radius;

void main() {
	out_place = tree_vertex(look, out_normal, out_radius);
	gl_Position = look.to_clip * vec4(out_place, 1.0);
	out_uv = uv;
	out_shape = instance_shape;
}
