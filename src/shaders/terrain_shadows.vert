#include "uniforms.h"
#include "terrain_vertex.glsl"

layout(std140, set = 1, binding = 0) uniform Placement_ { Placement placement; }; // to the depth that the sun sees
layout(std140, set = 1, binding = 1) uniform Look_ { TerrainLook look; };

void main() {
	float down;
	ivec2 texel = terrain_texel(look, down);
	gl_Position = placement.model * vec4(terrain_position(look, texel, down), 1.0);
}
