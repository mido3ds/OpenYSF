// sky and endless ground
#include "world.glsl"

layout(location = 0) in vec3 ray;
layout(location = 1) in vec3 view_ray;

layout(set = RESOURCE_SET, binding = 0) uniform sampler2D tile_texture;

UNIFORMS(1, GroundLook, ground);

layout(location = 0) out vec4 out_color;

const float HAZE_TOP = 2000.0; // metres, above is clear air

void main() {
	vec3 dir = normalize(ray);

	// the ground is at y=0, and +y is down
	float t = dir.y == 0.0 ? 0.0 : -frame.camera_pos.y / dir.y;
	vec3 pos = frame.camera_pos + dir * max(t, 0.0);
	vec3 tile = texture(tile_texture, pos.xz / 600.0).rrr; // not in the branch, derivatives are undefined there

	if (t > 0.0) {
		float d = t * frame.fog_density;
		vec3 light = frame.ambient + frame.sunlight * -frame.sun_dir.y + spot_light(view_ray * (t / length(ray)));
		vec3 color = ground.color * light + (ground.specular != 0.0 ? glint(view_ray) : vec3(0.0));
		out_color = vec4(mix(frame.haze_color, color * tile, exp(-d * d)), 1.0);
	} else {
		// the lower the sky the longer the way through the haze
		float d = HAZE_TOP / max(-dir.y, 0.0001) * frame.haze_density;
		out_color = vec4(mix(frame.haze_color, frame.sky_color, exp(-d * d)), 1.0);
	}
}
