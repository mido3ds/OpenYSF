#include "world.glsl"

layout(location = 0) in vec3 clip;
layout(location = 1) in vec3 color;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec2 tile_uv;

layout(set = RESOURCE_SET, binding = 0) uniform sampler2D color_texture;
layout(set = RESOURCE_SET, binding = 1) uniform sampler2D tile_texture;

UNIFORMS(1, PictureLook, look);

layout(location = 0) out vec4 out_color;

void main() {
	vec3 place = view_position(clip);
	vec3 light = frame.ambient + frame.sunlight * -frame.sun_dir.y;
	vec4 c = vec4(color * (light + spot_light(place)) + (look.specular != 0.0 ? glint(place) : vec3(0.0)), 1.0);
	if (look.has_texture != 0.0) {
		c *= texture(color_texture, uv);
	} else {
		c.rgb *= texture(tile_texture, tile_uv).r;
	}
	out_color = vec4(mix(frame.haze_color, c.rgb, fog_visible(clip)), c.a);
}
