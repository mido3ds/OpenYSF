#include "world.glsl"
#include "terrain_vertex.glsl"

UNIFORMS(1, Placement, placement);
UNIFORMS(2, TerrainLook, look);

layout(location = 0) out vec3 out_place;
layout(location = 1) out vec2 out_at; // in cells
layout(location = 2) out float out_y;

void main() {
	float down;
	ivec2 texel = terrain_texel(look, down);
	vec3 position = terrain_position(look, texel, down);
	out_place = (placement.model * vec4(position, 1.0)).xyz;
	gl_Position = frame.projection_rotation * vec4(out_place, 1.0);
#ifndef WEB // see terrain.frag
	gl_ClipDistance[0] = 0.05 - (out_place.y + frame.camera_pos.y); // the sea is drawn already
#endif
	out_at = vec2(texel) / look.quads;
	out_y = position.y;
}
