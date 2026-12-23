// light that is scattered again and again: elevation of the sun and altitude
#include "sky.glsl"

layout(std140, set = 3, binding = 0) uniform Sky_ { SkyTables tables; };
layout(set = 2, binding = 0) uniform sampler2D sun_table;
layout(location = 0) out vec4 out_color;

vec3 sun_left(float radius, float up, float haze) {
	return texture(sun_table, to_table(sun_part(radius, up), SUN_TABLE)).rgb * sun_risen(radius, up);
}
vec3 sky_left(float radius, float up, float haze) { return vec3(0.0); }

void main() {
	vec2 part = from_table(gl_FragCoord.xy, AGAIN_TABLE);
	float radius = GROUND_RADIUS + 0.01 + part.y * (AIR_RADIUS - GROUND_RADIUS - 0.02);
	out_color = vec4(scattered_often(radius, part.x * 2.0 - 1.0, tables.haze), 1.0);
}
