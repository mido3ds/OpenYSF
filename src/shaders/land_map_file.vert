// what the file has around a place, seen from above
#include "uniforms.h"

layout(location = 0) in vec2 position; // x and z in the world
layout(location = 1) in vec4 color;
layout(location = 2) in float shallow;

layout(std140, set = 1, binding = 0) uniform Look_ { LandMapLook look; };

layout(location = 0) out vec4 out_color;

void main() {
	vec2 at = (position - look.center) * 2.0 / look.size_in_file;
	gl_Position = vec4(at.x, -at.y, 0.0, 1.0);
	out_color = look.kind == 0.0 ? color : vec4(shallow);
}
