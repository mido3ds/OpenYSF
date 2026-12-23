// Tables that sky.cpp draws when the hour, the weather or the altitude changes. From a texel to what it is about and back.
#include "uniforms.h"
#include "atmosphere.h"

const vec2 SUN_TABLE = vec2(256.0, 64.0), AGAIN_TABLE = vec2(32.0, 32.0), SKY_TABLE = vec2(192.0, 108.0);

// so that the first and the last texel are exactly 0 and 1
vec2 to_table(vec2 part, vec2 size) {
	return (clamp(part, 0.0, 1.0) * (size - 1.0) + 0.5) / size;
}
vec2 from_table(vec2 texel, vec2 size) {
	return (texel - 0.5) / (size - 1.0);
}

// radius and sine of the elevation: more texels near the ground and the horizon
const float TO_HORIZON_MAX = sqrt(AIR_RADIUS * AIR_RADIUS - GROUND_RADIUS * GROUND_RADIUS);

vec2 sun_part(float radius, float up) {
	float to_horizon = sqrt(max(radius * radius - GROUND_RADIUS * GROUND_RADIUS, 0.0));
	float way = max(-radius * up + sqrt(max(radius * radius * (up * up - 1.0) + AIR_RADIUS * AIR_RADIUS, 0.0)), 0.0);
	float shortest = AIR_RADIUS - radius, longest = to_horizon + TO_HORIZON_MAX;
	return vec2((way - shortest) / (longest - shortest), to_horizon / TO_HORIZON_MAX);
}

vec2 sun_part_inverse(vec2 part) { // radius, up
	float to_horizon = TO_HORIZON_MAX * part.y;
	float radius = sqrt(to_horizon * to_horizon + GROUND_RADIUS * GROUND_RADIUS);
	float shortest = AIR_RADIUS - radius, longest = to_horizon + TO_HORIZON_MAX;
	float way = shortest + part.x * (longest - shortest);
	float up = way == 0.0 ? 1.0 : (TO_HORIZON_MAX * TO_HORIZON_MAX - to_horizon * to_horizon - way * way) / (2.0 * radius * way);
	return vec2(radius, clamp(up, -1.0, 1.0));
}

// how far the horizon is below level, in radians
float horizon_below(float radius) {
	return acos(clamp(GROUND_RADIUS / radius, 0.0, 1.0));
}

// the sun is above the horizon, with a soft edge
float sun_risen(float radius, float up) {
	float horizon = -sqrt(max(1.0 - GROUND_RADIUS * GROUND_RADIUS / (radius * radius), 0.0));
	return smoothstep(-0.005, 0.005, up - horizon);
}
