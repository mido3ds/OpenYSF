// flat on the ground
#include "world.glsl"

layout(location = 0) in vec2 position;
layout(location = 1) in vec2 uv;

UNIFORMS(1, Placement, placement);
UNIFORMS(2, PictureColors, picture);

layout(location = 0) out vec3 out_clip;
layout(location = 1) out vec3 out_color;
layout(location = 2) out vec2 out_uv;
layout(location = 3) out vec2 out_tile_uv;

const int SIDE[6] = int[](0, 1, 1, 0, 0, 1);

void main() {
	vec4 place = vec4(position.x, 0.0, position.y, 1.0);
	gl_Position = placement.projection_view_model * place;
	out_clip = gl_Position.xyw;
	gl_Position.z *= 1.0002 + 0.1 / max(gl_Position.w, 20.0); // above the terrain that it lies on
	out_color = picture.colors[SIDE[gl_VertexIndex % 6]].rgb;
	out_uv = uv;
	out_tile_uv = (placement.model * place).xz / 600.0;
}
