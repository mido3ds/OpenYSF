#include "world.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec3 color;
layout(location = 2) in vec2 uv;

TEXTURE(0) sampler2D color_texture;
TEXTURE(1) sampler2D tile_texture;

UNIFORMS(1, PictureLook, look);

layout(location = 0) out vec4 out_color;

void main() {
	const vec3 UP = vec3(0.0, -1.0, 0.0);
	vec4 c = vec4(color * light_on(place, UP, true) + (look.specular != 0.0 ? glint(place) : vec3(0.0)), 1.0);
	if (look.has_texture != 0.0) {
		vec4 from_texture = texture(color_texture, uv);
		c *= vec4(linear(from_texture.rgb), from_texture.a);
	} else {
		c.rgb *= linear(texture(tile_texture, (frame.camera_pos.xz + place.xz) / 600.0).rrr);
	}
	out_color = vec4(shown(through_air(c.rgb, place)), c.a);
}
