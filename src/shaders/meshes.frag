#include "world.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec2 uv;
layout(location = 4) in float y;
layout(location = 5) flat in float one_sided;

TEXTURE(0) sampler2D color_texture;

UNIFORMS(1, MeshLook, look);

layout(location = 0) out vec4 out_color;

void main() {
	if (color.a == 0.0 || (one_sided != 0.0 && !gl_FrontFacing)) {
		discard;
	}

	vec4 c = color;
	if (look.gradient_bottom_y != look.gradient_top_y) {
		float alpha = (y - look.gradient_bottom_y) / (look.gradient_top_y - look.gradient_bottom_y);
		c = vec4(mix(look.gradient_bottom_color, look.gradient_top_color, clamp(alpha, 0.0, 1.0)), 1.0);
	}
	c *= texture(color_texture, uv);

	if (dot(normal, normal) == 0.0) {
		out_color = vec4(shining_through_air(c.rgb * look.brightness, place), c.a);
		return;
	}
	// everything is drawn from both sides
	vec3 facing = normalize(gl_FrontFacing ? normal : -normal), light;
	if (look.is_inside != 0.0) {
		// shortcut: a part of the sun everywhere, cockpits need walls and a roof to have shadows
		light = mix(ambient_at(place), frame.ambient_below, 0.5 + 0.5 * facing.y)
			+ frame.sunlight * max(dot(facing, frame.light_dir), 0.0) * 0.35 * sun_through_clouds(place);
	} else {
		light = light_on(place, facing, true);
	}
	out_color = vec4(shown(through_air(linear(c.rgb) * look.brightness * light, place)), c.a);
}
