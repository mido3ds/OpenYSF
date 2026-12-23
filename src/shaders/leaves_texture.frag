// What the crowns of trees consist of, made up here. The first picture is a ball of leaves, the second one are branches with needles
// that hang down from the trunk. red: how bright, green and blue: where the leaf looks to, alpha: where leaves are
#include "uniforms.h"
#include "patterns.glsl"

layout(std140, set = 3, binding = 0) uniform Look_ { LandTexture look; };
layout(location = 0) out vec4 out_color;

const float SIZE = 512.0;

void main() {
	vec2 uv = gl_FragCoord.xy / SIZE;
	vec2 bent = uv + 0.02 * (vec2(clouds(uv, ivec2(12), 3, 0.6, 1), clouds(uv, ivec2(12), 3, 0.6, 5)) - 0.5);
	bool is_ball = look.layer == 0.0;
	vec3 leaf = points(bent, is_ball ? 26 : 40, 11);
	float strands = clouds(bent + vec2(0.05 * bent.y, 0.0), ivec2(110, 9), 3, 0.7, 51); // needles hang down in bunches
	float lumps = clouds(uv, ivec2(5), 3, 0.6, 21), own = leaf.z, gap = smoothstep(0.02, 0.22, leaf.y - leaf.x);
	float inside, light;
	if (is_ball) {
		float away = length(uv * 2.0 - 1.0);
		inside = 0.86 - away + 0.42 * (lumps - 0.5) + 0.30 * (own - 0.5) - 0.10 * (1.0 - gap);
		inside = min(inside, (0.99 - away) * 3.0);
		light = 0.55 + 0.35 * own + 0.35 * (lumps - 0.5) + 0.15 * gap;
	} else {
		float branch = abs(fract(uv.x * 9.0 + 0.6 * (clouds(uv, ivec2(9, 2), 2, 0.5, 31) - 0.5)) * 2.0 - 1.0); // 1 between two
		inside = 1.0 - uv.y - 0.34 * branch - 0.30 * (1.0 - strands) + 0.05;
		light = 0.12 + 0.42 * uv.y + 0.50 * strands + 0.15 * (1.0 - branch);
		own = strands;
	}
	vec2 turned = vec2(fract(own * 7.0), fract(own * 23.0));
	out_color = vec4(clamp(light, 0.0, 1.0), turned, clamp(inside * 9.0 + 0.5, 0.0, 1.0));
}
