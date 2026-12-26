// what the sun sees
#include "uniforms.h"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec2 uv;
layout(location = 4) in float one_sided;
layout(location = 5) in float layer;
layout(location = 6) in float glass;
layout(location = 7) in vec3 at_rest;

layout(std140, set = 1, binding = 0) uniform Placement_ { Placement placement; };

void main() {
	gl_Position = placement.model * vec4(position, 1.0);
}
