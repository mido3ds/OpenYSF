// Pictures of grass, rock, sand and so on, all made up here. Each repeats without a seam. Of colors 0.5 means as bright as usual, and
// their alpha is the height, for bumps and for what shows through where two kinds of land meet.
#include "uniforms.h"
#include "patterns.glsl"

layout(std140, set = 3, binding = 0) uniform Look_ { LandTexture look; };
layout(location = 0) out vec4 out_color;

const float SIZE = 512.0;

// waves of all sizes that the wind has made, it comes from the left
float waves(vec2 uv) {
	float sum = 0.0, all = 0.0;
	for (int i = 0; i < 48; i++) {
		float often = 4.0 * pow(2.0, 3.6 * float(i) / 47.0); // waves in the picture
		float angle = (random(ivec2(i, 1), ivec2(64), 161) - 0.5) * 2.4;
		vec2 way = round(often * vec2(cos(angle), sin(angle)));
		float strength = 1.0 / length(way);
		float t = 6.2831853 * (dot(way, uv) + random(ivec2(i, 2), ivec2(64), 162));
		sum += strength * (sin(t) + 0.25 * sin(2.0 * t + 1.5707963)); // crests are sharp
		all += strength;
	}
	return clamp(0.5 + 1.7 * sum / all, 0.0, 1.0);
}

float height_of(int layer, vec2 uv) {
	switch (layer) {
	case LAND_WAVES:
		return waves(uv);
	case LAND_GRASS: { // 4 m
		vec2 bent = uv + 0.03 * vec2(clouds(uv, ivec2(6), 2, 0.5, 50), clouds(uv, ivec2(6), 2, 0.5, 60));
		float blades = max(clouds(bent, ivec2(96, 24), 2, 0.6, 1), clouds(bent, ivec2(24, 96), 2, 0.6, 5));
		return blades * 0.65 + 0.35 * clouds(uv, ivec2(20), 3, 0.7, 9);
	}
	case LAND_DRY: {
		vec3 tufts = points(uv, 20, 11);
		float blades = max(clouds(uv, ivec2(80, 20), 2, 0.6, 12), clouds(uv, ivec2(20, 80), 2, 0.6, 15));
		return clamp(blades * 0.5 + 0.6 * (1.0 - smoothstep(0.1, 0.75, tufts.x)) * (0.4 + 0.6 * tufts.z), 0.0, 1.0);
	}
	case LAND_SOIL: {
		vec3 stones = points(uv, 40, 21);
		return clamp(clouds(uv, ivec2(16), 4, 0.7, 22) * 0.7 + 0.5 * (1.0 - smoothstep(0.1, 0.35, stones.x)) * step(0.7, stones.z), 0.0, 1.0);
	}
	case LAND_SAND: { // 8 m, the wind makes ripples
		float bend = clouds(uv, ivec2(4), 3, 0.5, 31);
		float ripples = 0.5 + 0.5 * sin(6.2831853 * (uv.y * 28.0 + uv.x * 4.0 + 5.0 * bend));
		return ripples * 0.3 + 0.5 * clouds(uv, ivec2(24), 4, 0.75, 36) + 0.1;
	}
	case LAND_ROCK: { // 16 m. Layers lie on each other from its top to its bottom, and cracks go through them
		vec2 bent = uv + 0.06 * vec2(clouds(uv, ivec2(5), 4, 0.55, 41), clouds(uv, ivec2(5), 4, 0.55, 45));
		float layers = clouds(bent, ivec2(3, 14), 4, 0.6, 49);
		float ridges = 1.0 - abs(2.0 * clouds(bent, ivec2(7), 5, 0.6, 53) - 1.0);
		float cracks = smoothstep(0.0, 0.07, abs(clouds(bent, ivec2(9, 4), 4, 0.6, 58) - 0.5));
		return clamp((0.45 * layers + 0.55 * ridges) * (0.45 + 0.55 * cracks) + 0.25 * (clouds(uv, ivec2(48), 3, 0.7, 62) - 0.5), 0.0, 1.0);
	}
	case LAND_SNOW:
		return clouds(uv, ivec2(9), 5, 0.5, 71);
	case LAND_FOREST: { // 128 m, crowns from above
		vec2 bent = uv + 0.006 * (vec2(clouds(uv, ivec2(40), 3, 0.6, 201), clouds(uv, ivec2(40), 3, 0.6, 205)) - 0.5);
		vec3 crowns = points(bent, 17, 211);
		float dome = sqrt(max(1.0 - crowns.x * crowns.x * 1.7, 0.0));
		return clamp(dome * (0.6 + 0.4 * crowns.z) + 0.25 * (clouds(uv, ivec2(90), 3, 0.7, 215) - 0.5), 0.0, 1.0);
	}
	case LAND_PAVED: { // 8 m
		float cracks = smoothstep(0.0, 0.02, abs(clouds(uv, ivec2(4), 5, 0.55, 81) - 0.5));
		return 0.55 + 0.3 * (clouds(uv, ivec2(128), 2, 0.7, 76) - 0.5) - 0.3 * (1.0 - cracks) * clouds(uv, ivec2(3), 1, 0.5, 79);
	}
	}
	return clouds(uv, ivec2(4), 7, 0.6, 91);
}

vec3 color_of(int layer, vec2 uv, float height) {
	float light = height - 0.5, large = clouds(uv, ivec2(14), 3, 0.6, 101) - 0.5, small = clouds(uv, ivec2(48), 3, 0.7, 111) - 0.5;
	switch (layer) {
	case LAND_GRASS: return vec3(1.0 + 0.9 * light) + vec3(0.5, 0.15, 0.1) * large + vec3(0.35, 0.1, -0.1) * small;
	case LAND_DRY:   return vec3(1.0 + 0.8 * light) + vec3(0.25, 0.2, 0.05) * large + vec3(0.2, 0.15, 0.1) * small;
	case LAND_SOIL:  return vec3(1.0 + 0.7 * light) + vec3(0.2, 0.15, 0.1) * large + vec3(0.1) * small;
	case LAND_SAND:  return vec3(1.0 + 0.35 * light) + vec3(0.1, 0.08, 0.04) * large + vec3(0.12) * small;
	case LAND_ROCK:  return vec3(1.0 + 0.8 * light) + vec3(0.25, 0.18, 0.08) * large + vec3(0.15) * small;
	case LAND_SNOW:  return vec3(1.0 + 0.08 * light) + vec3(0.03, 0.02, 0.0) * large;
	case LAND_FOREST: return vec3(0.25 + 1.15 * height) + vec3(0.5, 0.3, 0.1) * (points(uv, 17, 211).z - 0.5) + vec3(0.3, 0.2, 0.1) * large;
	}
	return vec3(1.0 + 0.7 * light) + vec3(0.12) * large; // paved
}

void main() {
	int layer = int(look.layer);
	vec2 uv = gl_FragCoord.xy / SIZE;
	if (layer == LAND_NOISE) {
		out_color = vec4(height_of(layer, uv), clouds(uv, ivec2(5), 7, 0.55, 131), clouds(uv, ivec2(6), 6, 0.6, 141), clouds(uv, ivec2(9), 6, 0.6, 151));
	} else if (look.is_bumps != 0.0) {
		vec2 texel = vec2(1.0 / SIZE, 0.0);
		vec2 rise = vec2(height_of(layer, uv + texel) - height_of(layer, uv - texel), height_of(layer, uv + texel.yx) - height_of(layer, uv - texel.yx));
		out_color = vec4(normalize(vec3(-rise * 3.0, 1.0)) * 0.5 + 0.5, 1.0);
	} else if (layer == LAND_WAVES) { // foam
		vec3 bubbles = points(uv + 0.03 * vec2(clouds(uv, ivec2(9), 3, 0.6, 171), clouds(uv, ivec2(9), 3, 0.6, 175)), 24, 181);
		float nets = 1.0 - smoothstep(0.0, 0.35, bubbles.y - bubbles.x);
		out_color = vec4(vec3(0.5), clamp(0.55 * nets + 0.7 * clouds(uv, ivec2(12), 5, 0.6, 191) - 0.1, 0.0, 1.0));
	} else {
		float height = height_of(layer, uv);
		out_color = vec4(clamp(color_of(layer, uv, height) * 0.5, 0.0, 1.0), height);
	}
}
