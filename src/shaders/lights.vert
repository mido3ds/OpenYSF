// round lights that always face the camera, each a square of pixels
#include "world.glsl"

layout(location = 0) in vec3 instance_position;
layout(location = 1) in vec3 instance_color;

UNIFORMS(1, Placement, placement);
UNIFORMS(2, LightsLook, look);

layout(location = 0) out vec3 out_place;
layout(location = 1) out vec3 out_color;
layout(location = 2) out float out_strength;
layout(location = 3) out vec2 out_corner;

const vec2 CORNERS[6] = vec2[](vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(-1, 1), vec2(1, -1), vec2(1, 1));

void main() {
	out_place = (placement.model * vec4(instance_position, 1.0)).xyz;
	gl_Position = frame.projection_rotation * vec4(out_place, 1.0);
	out_color = instance_color;
	out_corner = CORNERS[gl_VertexIndex];

	// far ones get darker as they can't get smaller
	float distance = gl_Position.w, size = look.pixels / max(distance, 0.01);
	out_strength = clamp(size / look.pixels_min, look.strength_min, 1.0);
	gl_Position.xy += out_corner * clamp(size, look.pixels_min, 64.0) / look.picture_size * distance;

	// in front of the lamp
	gl_Position.z = min(frame.near_plane * distance / max(distance * 0.998 - 0.3, frame.near_plane), distance);
	if (distance <= frame.near_plane) {
		gl_Position = vec4(0.0, 0.0, -1.0, 1.0); // behind the camera
	}
}
