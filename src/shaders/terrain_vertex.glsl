// Corner of a quad of a refined cell. Around each cell hangs a skirt, that hides the gap to a neighbour with bigger quads.
// Vertices are numbered as in _grid_indices() of canvas.cpp.
layout(location = 0) in vec2 instance_cell;
layout(location = 1) in vec2 instance_quads; // how many there are along a side, and how long the skirt is

layout(set = 0, binding = 0) uniform sampler2D heights;

ivec2 terrain_texel(TerrainLook look, out float down) {
	int quads = int(instance_quads.x), side = quads + 1, i = gl_VertexIndex;
	ivec2 at = ivec2(i % side, i / side);
	down = 0.0;
	if (i >= side * side) {
		i -= side * side;
		int along = i % side, edge = i / side;
		at = edge == 0 ? ivec2(along, 0) : edge == 1 ? ivec2(along, quads) : edge == 2 ? ivec2(0, along) : ivec2(quads, along);
		down = instance_quads.y;
	}
	return (ivec2(instance_cell) * quads + at) * (int(look.quads) / quads);
}

vec3 terrain_position(TerrainLook look, ivec2 texel, float down) {
	vec2 at = vec2(texel) / look.quads * look.cell_size;
	return vec3(at.x, down - texelFetch(heights, texel, 0).r, at.y);
}
