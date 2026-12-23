#include "world.glsl"

layout(location = 0) in vec4 color;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 clip;
layout(location = 3) in vec2 uv;
layout(location = 4) in float y;
layout(location = 5) flat in float one_sided;

layout(set = RESOURCE_SET, binding = 0) uniform sampler2D color_texture;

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
	c.rgb *= look.brightness;

	if (dot(normal, normal) > 0.0) {
		// everything is drawn from both sides
		vec3 n = normalize(gl_FrontFacing ? normal : -normal);
		c.rgb *= frame.ambient + frame.sunlight * max(dot(n, frame.sun_dir), 0.0) + spot_light(view_position(clip));
	}

	out_color = vec4(mix(frame.haze_color, c.rgb, fog_visible(clip)), c.a);
}
