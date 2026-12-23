#include "trees_vertex.glsl"

layout(std140, set = 1, binding = 0) uniform Look_ { NatureLook look; };

layout(location = 0) out vec3 out_uv;

void main() {
	vec3 turned;
	float radius;
	gl_Position = look.to_clip * vec4(tree_vertex(look, turned, radius), 1.0);
	out_uv = uv;
}
