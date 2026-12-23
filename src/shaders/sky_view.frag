// the sky from the altitude of the camera: direction from the azimuth of the sun, and elevation above the horizon
#include "sky.glsl"

layout(std140, set = 3, binding = 0) uniform Sky_ { SkyTables tables; };
layout(set = 2, binding = 0) uniform sampler2D sun_table;
layout(set = 2, binding = 1) uniform sampler2D again_table;
layout(location = 0) out vec4 out_color;

vec3 sun_left(float radius, float up, float haze) {
	return texture(sun_table, to_table(sun_part(radius, up), SUN_TABLE)).rgb * sun_risen(radius, up);
}
vec3 sky_left(float radius, float up, float haze) {
	return texture(again_table, to_table(vec2(up * 0.5 + 0.5, (radius - GROUND_RADIUS) / (AIR_RADIUS - GROUND_RADIUS)), AGAIN_TABLE)).rgb;
}

void main() {
	vec2 part = from_table(gl_FragCoord.xy, SKY_TABLE);
	float radius = GROUND_RADIUS + tables.altitude, below = horizon_below(radius);
	float elevation = part.y * part.y * (0.5 * PI + below) - below;
	float cos_azimuth = 1.0 - 2.0 * part.x * part.x;
	vec3 dir = vec3(cos(elevation) * cos_azimuth, sin(elevation), cos(elevation) * sqrt(max(1.0 - cos_azimuth * cos_azimuth, 0.0)));
	vec3 sun = vec3(sqrt(max(1.0 - tables.sun_up * tables.sun_up, 0.0)), tables.sun_up, 0.0);
	out_color = vec4(scattered_along(vec3(0.0, radius, 0.0), dir, sun, tables.haze, 40, false).light * SKY_TABLE_SCALE, 1.0);
}
