#include "world.glsl"
#include "houses_vertex.glsl"

UNIFORMS(1, NatureLook, look);

layout(location = 0) out vec3 out_place;
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_at;     // in the house, metres. y is up
layout(location = 3) out vec3 out_facing; // in the house
layout(location = 4) flat out float out_shape;
layout(location = 5) flat out float out_part;

void main() {
	vec4 size = house_size(floor(instance_shape));
	out_at = house_vertex(size);
	out_facing = part == 1.0 ? normalize(vec3(0.0, -0.5 * size.y, normal.z * size.w)) : normal;
	out_normal = house_turned(out_facing);
	out_place = look.place + instance_position + house_turned(out_at * vec3(1.0, -1.0, 1.0));
	gl_Position = look.to_clip * vec4(out_place, 1.0);
	out_shape = instance_shape;
	out_part = part;
}
