#include "world.glsl"
#include "terrain.h"
#include "nature.h"

layout(location = 0) in vec3 place;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 uv;
layout(location = 3) flat in float shape;
layout(location = 4) flat in float radius;

TEXTURE(0) sampler2DArray leaves;

UNIFORMS(1, NatureLook, look);

layout(location = 0) out vec4 out_color; // alpha: how many samples of the pixel it covers

#ifdef WEB
// shortcut: WebGL 2 can't tell which of the smaller pictures is read, so without the anisotropy of the sampler
vec2 query_lod(vec2 texel) {
	vec2 dx = dFdx(texel), dy = dFdy(texel);
	return vec2(0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1.0)));
}
#define textureQueryLod(of, at) query_lod(at * vec2(textureSize(of, 0).xy))
#endif

void main() {
	float random = fract(shape), other = fract(random * 57.0), is_leaf = float(uv.z > 0.5);
	vec4 leaf = texture(leaves, vec3(uv.xy, max(uv.z - 1.0, 0.0)));
	vec3 n = normalize(normal), color;
	float alpha = 1.0;
	if (uv.z > 0.5) {
		// smaller pictures of it have less that is nearly 1, and trees would get thin far away
		float there = leaf.a * (1.0 + 0.25 * max(textureQueryLod(leaves, uv.xy).x, 0.0));
		alpha = clamp((there - 0.5) / max(fwidth(there), 0.001) + 0.5, 0.0, 1.0);
		if (alpha < 0.02) {
			discard;
		}
		float below = 0.5 + 0.5 * n.y; // of the crown, less light comes there
		if (uv.z < 1.5) {
			vec2 at = uv.xy * 2.0 - 1.0;
			vec3 toward = cross(look.up, look.right);
			vec3 ball = look.right * at.x + look.up * at.y + (dot(toward, place) < 0.0 ? toward : -toward) * sqrt(max(1.0 - dot(at, at), 0.05));
			n = normalize(0.6 * ball + 0.7 * n + 0.45 * (vec3(leaf.gb, fract(leaf.g * 3.0 + leaf.b)) * 2.0 - 1.0));
			color = mix(vec3(0.050, 0.083, 0.022), vec3(0.088, 0.105, 0.028), other * other) * (0.75 + 0.5 * random);
		} else {
			n = normalize(n + 0.5 * (vec3(leaf.gb, fract(leaf.g * 3.0 + leaf.b)) * 2.0 - 1.0));
			color = mix(vec3(0.022, 0.047, 0.020), vec3(0.046, 0.066, 0.023), other) * (0.75 + 0.5 * random);
		}
		color *= 2.0 * leaf.r * mix(1.1, 0.5, below);
	} else {
		color = mix(vec3(0.085, 0.056, 0.034), vec3(0.15, 0.125, 0.10), other);
	}

	// Leaves let some light through, and their own ball isn't between them and the sun.
	float facing = clamp(mix(0.0, 0.25, is_leaf) + mix(1.0, 0.75, is_leaf) * dot(n, frame.light_dir), 0.0, 1.0);
	if (facing > 0.0) {
		// towards the sun and not along the normal, which goes into the next tree
		facing *= sunlit(place + frame.light_dir * radius * 0.6 * is_leaf, is_leaf > 0.0 ? frame.light_dir : n);
	}
	vec3 light = mix(ambient_at(place), frame.ambient_below, 0.5 + 0.5 * n.y)
		+ mix(frame.sunlight_ground, frame.sunlight, height_part(place)) * facing + spot_light(place);
	out_color = vec4(shown(through_air(color * light, place)), alpha);
}
