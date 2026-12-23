// round lights that always face the camera, each a square of pixels
#include "world.glsl"

layout(location = 0) in vec3 instance_position;
layout(location = 1) in vec3 instance_color;

UNIFORMS(1, Placement, placement);
UNIFORMS(2, LightsLook, look);

layout(location = 0) out vec3 out_clip;
layout(location = 1) out vec3 out_color;
layout(location = 2) out float out_strength;
layout(location = 3) out vec2 out_corner;

const vec2 CORNERS[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(-1, 1), vec2(1, -1), vec2(1, 1));

void main() {
	gl_Position = placement.projection_view_model * vec4(instance_position, 1.0);
	out_clip = gl_Position.xyw;
	out_color = instance_color;
	out_corner = CORNERS[gl_VertexIndex];

	// far ones get darker as they can't get smaller
	float size = look.pixels / max(gl_Position.w, 0.01);
	out_strength = clamp(size / look.pixels_min, look.strength_min, 1.0);
	gl_Position.xy += out_corner * clamp(size, look.pixels_min, 64.0) / look.picture_size * gl_Position.w;

	// in front of the lamp
	gl_Position.z = min(frame.near_plane * gl_Position.w / max(gl_Position.w * 0.998 - 0.3, frame.near_plane), gl_Position.w);
	if (out_clip.z <= frame.near_plane) {
		gl_Position = vec4(0.0, 0.0, -1.0, 1.0); // behind the camera
	}
}
