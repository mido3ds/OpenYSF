#include "land.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec3 color;
layout(location = 2) in vec2 uv;

TEXTURE(2) sampler2D color_texture;

UNIFORMS(1, PictureLook, look);

layout(location = 0) out vec4 out_color;

void main() {
	const vec3 UP = vec3(0.0, -1.0, 0.0);
	vec4 c = vec4(color, 1.0);
	vec3 light;
	if (look.has_texture != 0.0) {
		vec4 from_texture = texture(color_texture, uv);
		c = vec4(linear(color) * linear(from_texture.rgb), from_texture.a);
		light = c.rgb * light_on(place, UP, true);
	} else {
		light = land_light(look.is_land != 0.0 ? land_at(color, place, UP, 0.5) : paved_at(color, place, UP), place, 0.5);
	}
	light += look.specular != 0.0 ? glint(place) : vec3(0.0);
	out_color = vec4(shown(through_air(light, place)), c.a);
}
