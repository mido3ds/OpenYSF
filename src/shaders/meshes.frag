#include "world.glsl"
#include "patterns.glsl"
#include "facade.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec2 uv;
layout(location = 4) in vec3 at;
layout(location = 5) flat in float one_sided;
layout(location = 6) flat in float glass;
layout(location = 7) in vec3 at_rest;
layout(location = 8) in vec3 normal_in_mesh;

TEXTURE(0) sampler2D color_texture;

UNIFORMS(1, MeshLook, look);
UNIFORMS(2, Paint, paint);

#include "paint.glsl"

#include "cockpit.glsl"

layout(location = 0) out vec4 out_color;

// Spots and streaks of old concrete, stone and paint, 1 on average. Smaller ones than a pixel vanish. biggest: metres.
// Each octave costs time, and a cockpit covers much of the picture
float stains(float biggest, int octaves) {
	vec3 dx = dFdx(at), dy = dFdy(at), side = abs(cross(dx, dy));
	// one of both wins at 45 degrees too, or rounding would choose for each pixel
	bool is_wall = side.y < 1.03 * max(side.x, side.z);
	vec2 uv = !is_wall ? at.xz : 1.03 * side.x > side.z ? at.zy : at.xy;
	float texel = max(length(dx), length(dy)), sum = 0.0;
	const ivec2 PERIOD = ivec2(4096);
	for (int i = 0; i < octaves; i++) {
		float size = biggest / float(1 << (2 * i));
		float left = 1.0 - smoothstep(0.25, 0.7, texel / size);
		vec2 stretched = is_wall && i < 2 ? vec2(1.0, 0.3) : vec2(1.0); // rain runs down
		sum += left > 0.0 ? left * (noise(uv * stretched / size + 2048.0, PERIOD, i) - 0.5) * (i == 0 ? 0.24 : 0.14) : 0.0;
	}
	return 1.0 + sum;
}

// How much of what is below the surface one sees from above. The surface mirrors some of the light, and water swallows more of it
// the longer its way is. It goes down steeper there than in the air.
float seen_through_water() {
	float depth = place.y - look.water_y;
	if (depth <= 0.0) {
		return 1.0;
	}
	float down = clamp(normalize(place).y, 0.0, 1.0), down_in_water = sqrt(1.0 - (1.0 - down * down) / (1.33 * 1.33));
	return (1.0 - 0.02 - 0.98 * pow(1.0 - down, 5.0)) * exp(-0.1 * depth / down_in_water);
}

void main() {
	// One discard here, before all that takes time: with one at the end or in a loop a GPU that draws in tiles calculates what is hidden too
	bool is_hidden = color.a == 0.0 || (one_sided != 0.0 && !gl_FrontFacing);
	if (color.a > 0.999 && dot(normal, normal) != 0.0) { // neither propellers that turn nor lamps
		is_hidden = is_hidden || paint_is_torn();
	}
	if (is_hidden) {
		discard;
	}

	vec4 c = color;
	if (look.gradient_bottom_y != look.gradient_top_y) {
		float alpha = (at.y - look.gradient_bottom_y) / (look.gradient_top_y - look.gradient_bottom_y);
		c = vec4(mix(look.gradient_bottom_color, look.gradient_top_color, clamp(alpha, 0.0, 1.0)), 1.0);
	}
	c *= texture(color_texture, uv);
	float seen = seen_through_water(); // all water is in the picture already, and has no depth

	if (dot(normal, normal) == 0.0) {
		out_color = vec4(shining_through_air(c.rgb * look.brightness, place), c.a * seen * (1.0 - look.is_flame)); // see glow.h
		return;
	}
	// everything is drawn from both sides
	vec3 facing = normalize(gl_FrontFacing ? normal : -normal), albedo = linear(c.rgb) * look.brightness;
	if (look.is_inside != 0.0) {
		// Files have black boards, but paint and plastic are never as black as that, and have a grain.
		albedo = max(albedo, vec3(0.03)) * stains(0.08, 2);
		// the sky comes in from above, so it gets darker below the eye
		float below = dot(place, vec3(look.down_x, look.down_y, look.down_z)), open = 1.0 - 0.7 * smoothstep(-0.1, 1.0, below);
		vec2 sun = cockpit_sun(place, facing, open, look.is_inside == 2.0);
		vec3 light = open * mix(ambient_at(place), frame.ambient_below, 0.5 + 0.5 * facing.y) + frame.sunlight * (sun.x + sun.y);
		vec3 shine = c.a < 1.0 ? vec3(0.0) : open * mirrored_by(place, facing, sun.x, 0.6);
		out_color = vec4(shown(through_air(albedo * light + shine, place)), c.a);
		return;
	}
	float sun = sun_on(place, facing);
	if (c.a < 1.0) { // propellers that turn
		out_color = vec4(shown(through_air(albedo * light_with(place, facing, sun), place)), c.a * seen);
		return;
	}

	float gloss = look.gloss * smoothstep(0.0, 0.02, max(albedo.r, max(albedo.g, albedo.b))); // tires are black, and rubber
	if (glass != 0.0) {
		albedo *= 0.25; // one looks into the dark behind it
		gloss = look.brightness < 1.0 ? 0.0 : 1.0; // of a wreck it's black with soot
	} else if (look.gloss < 1.0) {
		albedo *= mix(stains(6.0, 4), 1.0, look.gloss) * mix(0.72, 1.0, smoothstep(0.0, 1.5, look.ground_y - place.y));
	}
	paint_age(albedo, gloss);
	paint_hurt(albedo, gloss);
	Facade facade = facade_at(uv, albedo);
	vec3 light = facade.wall * light_with(place, facing, sun);
	if (gloss > 0.0) {
		light += gloss * mirrored_by(place, facing, sun, glass != 0.0 ? 0.12 : mix(0.6, 0.3, gloss));
	}
	out_color = vec4(shown(through_air(light, place)), c.a * seen);
	if (facade.opening > 0.0) {
		out_color = facade_over(facade, out_color.rgb, place, facing, sun, look.brightness);
	}
}
