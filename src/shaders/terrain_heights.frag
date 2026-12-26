// heights of the finest quads of a terrain, metres up
#include "uniforms.h"
#include "terrain.h"

layout(std140, set = 3, binding = 0) uniform Look_ { TerrainLook look; };
layout(set = 2, binding = 0) uniform sampler2D nodes;
layout(set = 2, binding = 1) uniform sampler2D edges;
layout(location = 0) out float out_height;

void main() {
	ivec2 quads = ivec2(int(look.quads));
	ivec2 at = min(ivec2(gl_FragCoord.xy) + ivec2(look.first), ivec2(look.cells) * quads);
	ivec2 cell = min(at / quads, ivec2(look.cells) - 1);
	const ivec2 X = ivec2(1, 0), Z = ivec2(0, 1);
	vec4 edge = texelFetch(edges, cell, 0);
	out_height = terrain_height(TerrainCell(
		texelFetch(nodes, cell, 0), texelFetch(nodes, cell + X, 0), texelFetch(nodes, cell + Z, 0), texelFetch(nodes, cell + X + Z, 0),
		vec4(edge.x, texelFetch(edges, cell + Z, 0).x, edge.y, texelFetch(edges, cell + X, 0).y), edge.z,
		vec2(cell) * look.cell_size, look.cell_size, look.wave
	), vec2(at - cell * quads) / look.quads);
}
