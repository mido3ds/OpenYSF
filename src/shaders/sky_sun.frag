// how much of the light of the sun reaches a place: altitude and elevation of the sun
#include "sky.glsl"

layout(std140, set = 3, binding = 0) uniform Sky_ { SkyTables tables; };
layout(location = 0) out vec4 out_color;

vec3 sun_left(float radius, float up, float haze) { return vec3(0.0); }
vec3 sky_left(float radius, float up, float haze) { return vec3(0.0); }

void main() {
	vec2 at = sun_part_inverse(from_table(gl_FragCoord.xy, SUN_TABLE));
	out_color = vec4(left_from_space(at.x, at.y, tables.haze, 40), 1.0);
}
