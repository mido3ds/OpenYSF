#include "world.glsl"
#include "terrain.h"
#include "nature.h"

layout(location = 0) in vec3 place;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 at;     // in the house, metres. y is up
layout(location = 3) in vec3 facing; // in the house
layout(location = 4) flat in float shape;
layout(location = 5) flat in float part;

layout(location = 0) out vec4 out_color;

const vec3 WALLS[6] = vec3[](vec3(0.70, 0.67, 0.60), vec3(0.62, 0.53, 0.38), vec3(0.30, 0.145, 0.10), vec3(0.72, 0.70, 0.67), vec3(0.42, 0.39, 0.35),
	vec3(0.55, 0.38, 0.22));
const vec3 ROOFS[5] = vec3[](vec3(0.27, 0.095, 0.055), vec3(0.15, 0.095, 0.065), vec3(0.095, 0.10, 0.115), vec3(0.20, 0.075, 0.05), vec3(0.23, 0.17, 0.12));

// 1 inside of a rectangle around `middle`, soft where a pixel has both
float inside(vec2 p, vec2 middle, vec2 half_size, float texel) {
	vec2 d = half_size - abs(p - middle);
	return clamp(min(d.x, d.y) / texel + 0.5, 0.0, 1.0);
}

void main() {
	float random = fract(shape), index = floor(shape);
	vec4 size = house_size(index);
	float lit = 0.0; // see glow.h
	vec3 n = normalize(normal), color, shine = vec3(0.0), dx = dFdx(at), dy = dFdy(at);
	float texel = max(max(length(dx), length(dy)), 0.001), detail = 1.0 - smoothstep(0.15, 0.6, texel);
	if (part == 1.0) {
		color = ROOFS[int(fract(random * 7.0) * 4.999)] * (0.85 + 0.3 * fract(random * 31.0));
		float down = length(vec2(at.y - size.z - size.w, at.z)); // from the ridge
		float row = fract(down / 0.36), tiles = 0.5 + 0.5 * sin(at.x * 6.2831853 / 0.3);
		color *= 1.0 + detail * (0.35 * row - 0.25 + 0.2 * tiles) * (1.0 - smoothstep(0.05, 0.25, texel));
	} else {
		color = WALLS[int(fract(random * 13.0) * 5.999)] * (0.85 + 0.25 * fract(random * 47.0));
		if (part == 0.0) {
			bool is_side = abs(facing.x) > 0.5, is_front = facing.z > 0.5;
			float along = is_side ? at.z : at.x, wide = is_side ? size.y : size.x;
			const float STOREY = 2.75;
			float columns = max(floor((wide - 1.0) / 2.5), 1.0), column = clamp(floor((along / wide + 0.5) * columns), 0.0, columns - 1.0);
			float storey = max(floor(at.y / STOREY), 0.0);
			vec2 p = vec2(along - ((column + 0.5) / columns - 0.5) * wide, at.y - storey * STOREY);
			bool has_door = is_front && storey == 0.0 && column == floor(columns / 2.0);
			bool is_wall = (storey + 1.0) * STOREY < size.z + 0.4; // or below the roof
			vec2 middle = has_door ? vec2(0.0, 1.0) : vec2(0.0, 1.5), half_size = has_door ? vec2(0.5, 1.05) : vec2(0.52, 0.66);
			float opening = is_wall ? inside(p, middle, half_size, texel) : 0.0, rim = is_wall ? inside(p, middle, half_size + 0.11, texel) : 0.0;
			color = mix(color, vec3(0.62, 0.60, 0.56), (rim - opening) * 0.8);
			vec2 own = scattered(vec2(column + 7.0 * storey + (is_side ? 40.0 : 0.0) + (facing.x + facing.z > 0.0 ? 80.0 : 0.0), floor(random * 997.0) + index * 11.0));
			if (has_door) {
				color = mix(color, mix(vec3(0.10, 0.055, 0.03), vec3(0.05, 0.08, 0.09), step(0.5, fract(random * 91.0))), opening);
			} else {
				// glass is dark and mirrors the sky. In the evening somebody is at home
				vec3 look_dir = normalize(place), mirrored = reflect(look_dir, n);
				float bars = max(inside(p, middle, vec2(0.035, 0.7), texel), inside(p, middle + vec2(0.0, 0.2), vec2(0.6, 0.03), texel)) * detail;
				float fresnel = 0.06 + 0.94 * pow(1.0 - abs(dot(look_dir, n)), 5.0);
				color = mix(color, mix(vec3(0.015), vec3(0.6), bars), opening);
				shine = sky_light(mirrored) * fresnel * opening * (1.0 - bars);
				float evening = smoothstep(-0.06, 0.06, frame.sun_dir.y), is_lit = step(own.x, 0.42);
				lit = evening * is_lit * opening * (1.0 - bars);
				shine += lit * mix(vec3(0.95, 0.55, 0.22), vec3(0.9, 0.75, 0.5), own.y) * (0.6 + 0.4 * own.y);
			}
			color *= mix(0.75, 1.0, smoothstep(0.0, 0.8, at.y)); // dirt
		}
	}
	out_color = vec4(shown(through_air(color * light_on(place, n, true) + shine, place)), 1.0 - WINDOW_GLOW * lit);
}
