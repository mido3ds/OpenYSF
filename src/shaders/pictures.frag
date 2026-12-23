#include "land.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec3 color;
layout(location = 2) in vec2 uv;

TEXTURE(4) sampler2D color_texture;

UNIFORMS(1, PictureLook, look);

layout(location = 0) out vec4 out_color;

void main() {
	const vec3 UP = vec3(0.0, -1.0, 0.0);
	vec4 c = vec4(color, 1.0);
	vec3 dx = dFdx(place), dy = dFdy(place);
	vec3 light;
	if (look.has_texture != 0.0) {
		vec4 from_texture = texture(color_texture, uv);
		c = vec4(linear(color) * linear(from_texture.rgb), from_texture.a);
		light = c.rgb * light_on(place, UP, true);
	} else {
		light = surface_light(color, look.is_land != 0.0, place, dx, dy, UP, vec2(0.0));
	}
	out_color = vec4(shown(through_air(light, place)), c.a);
}
