// Where forests and farmland are, and how big trees and houses are. Both C++ (src/nature.cpp) and GLSL read this file, so floats end with f.
// It needs terrain.h before it. The simulation and the picture have the same trees from here.

// How much of the ground at a place is forest, and how much is farmland, 0 to 1 each. The rest is wild.
// allowed, farms: see LandMap::Cell, 0 to 1
vec2 growth_at(vec2 place, float allowed, float farms) {
	vec2 sum = vec2(0.0f);
	float width = 2600.0f, strength = 0.5f;
	for (int i = 0; i < 5; i++) {
		sum = sum + patches(place / width + 5.3f * float(i)) * strength;
		width = width * 0.41f;
		strength = strength * 0.5f;
	}
	float wood = smoothstep(0.52f, 0.535f, sum.x), farm = smoothstep(0.1f, 0.3f, farms);
	float forest = wood * smoothstep(0.75f, 0.9f, allowed) * (1.0f - farm);
	float field = max(smoothstep(0.455f, 0.465f, sum.y) * (1.0f - wood), farm) * smoothstep(0.35f, 0.45f, allowed);
	return vec2(forest, field * (1.0f - forest));
}

// 1 where most trees of a forest have needles, 0 where they have round crowns. More of them grow high up
float needles_at(vec2 place, float altitude) {
	return smoothstep(0.52f, 0.60f, patches(place / 1700.0f + 40.0f).x + 0.5f * smoothstep(300.0f, 1000.0f, altitude));
}

// Forest that is left on a slope: nothing on cliffs, and nothing high up.
float forest_on_slope(float normal_y, float altitude) {
	return smoothstep(0.74f, 0.84f, -normal_y) * (1.0f - smoothstep(1300.0f, 1700.0f, altitude));
}

// 0 if a color of a file is a desert, bare rock, snow or something that somebody has painted, 1 for all that is green
float is_fertile(vec3 color) {
	float most = max(max(color.r, color.g), max(color.b, 0.01f)), least = min(color.r, min(color.g, color.b));
	float green = (color.g - max(color.r, color.b)) / most;
	float olive = smoothstep(-0.15f, -0.02f, green) * (1.0f - smoothstep(0.55f, 0.7f, most));
	return max(smoothstep(0.02f, 0.12f, green), olive) * smoothstep(0.1f, 0.3f, (most - least) / most);
}

// There are 8 sizes of trees with a round crown, and then 8 of those with needles.
const float TREE_SHAPES = 16.0f, TREE_CONIFER = 8.0f;

// where the crown begins, and the radius of the trunk, as parts of the height
const float TREE_CROWN_ROUND = 0.28f, TREE_CROWN_CONIFER = 0.12f, TREE_TRUNK = 0.018f;

// height and radius of the crown, metres
vec2 tree_size(float shape) {
	return shape < TREE_CONIFER ? vec2(7.0f, 2.6f) + shape * vec2(1.3f, 0.38f) : vec2(9.0f, 2.1f) + (shape - TREE_CONIFER) * vec2(1.7f, 0.24f);
}

const float HOUSE_SHAPES = 6.0f;

// width along x, depth along z, height of the walls and of the roof, metres. The ridge of the roof is along x
vec4 house_size(float shape) {
	return shape < 1.0f ? vec4(8.0f, 6.5f, 2.8f, 2.3f) : shape < 2.0f ? vec4(10.5f, 7.5f, 2.9f, 2.7f) : shape < 3.0f ? vec4(12.0f, 8.0f, 5.4f, 2.9f)
		: shape < 4.0f ? vec4(14.0f, 9.0f, 5.5f, 3.3f) : shape < 5.0f ? vec4(9.0f, 9.0f, 5.6f, 3.2f) : vec4(22.0f, 11.0f, 4.6f, 3.8f);
}
