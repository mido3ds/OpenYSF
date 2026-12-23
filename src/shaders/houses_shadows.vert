#include "houses_vertex.glsl"

layout(std140, set = 1, binding = 0) uniform Look_ { NatureLook look; };

void main() {
	vec3 at = house_vertex(house_size(floor(instance_shape)));
	gl_Position = look.to_clip * vec4(look.place + instance_position + house_turned(at * vec3(1.0, -1.0, 1.0)), 1.0);
}
