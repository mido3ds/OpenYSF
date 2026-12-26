// faces of terrains that are as in the file
#include "land.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec2 uv;
layout(location = 4) in vec3 at;
layout(location = 5) flat in float one_sided;

TEXTURE(4) sampler2D picture;

UNIFORMS(1, TerrainFaces, look);

layout(location = 0) out vec4 out_color;

void main() {
	vec3 c = color.rgb;
	if (look.gradient_bottom_y != look.gradient_top_y) {
		float part = (at.y - look.gradient_bottom_y) / (look.gradient_top_y - look.gradient_bottom_y);
		c = mix(look.gradient_bottom_color, look.gradient_top_color, clamp(part, 0.0, 1.0));
	}
	if (dot(normal, normal) == 0.0) { // the holes of hills
		out_color = vec4(shining_through_air(c, place), 1.0);
		return;
	}
	vec3 dx = dFdx(place), dy = dFdy(place), facing = normalize(gl_FrontFacing ? normal : -normal), light;
	if (look.has_picture != 0.0) {
		light = linear(c * texture(picture, uv).rgb) * light_on(place, facing, true);
	} else {
		vec2 growth = look.is_land != 0.0 ? map_at(place, max(length(dx.xz), length(dy.xz))).growth : vec2(0.0);
		light = surface_light(c, look.is_land != 0.0, place, dx, dy, facing, growth);
	}
	out_color = vec4(shown(through_air(light, place)), 1.0);
}
