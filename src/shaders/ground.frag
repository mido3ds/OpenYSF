// sky and endless ground
#include "land.glsl"

layout(location = 0) in vec3 ray;

layout(location = 0) out vec4 out_color;

float random(vec3 p) {
	p = fract(p * vec3(0.1031, 0.1030, 0.0973));
	p += dot(p, p.yxz + 33.33);
	return fract((p.x + p.y) * p.z);
}

// each cell of a grid around the camera may have one
float stars(vec3 dir, float texel) {
	const float CELLS = 90.0;
	vec3 at = dir * CELLS, cell = floor(at);
	float chance = random(cell);
	if (chance < 0.985) {
		return 0.0;
	}
	vec3 star = normalize(cell + 0.25 + 0.5 * vec3(random(cell + 7.0), random(cell + 13.0), random(cell + 29.0)));
	return (1.0 - smoothstep(0.2, 1.2, length(dir - star) / max(texel, 0.0004))) * (0.08 + 0.92 * pow((chance - 0.985) / 0.015, 6.0));
}

// the sun or the moon itself, and what the eye sees around it. shines: see glow.h
vec3 disc(vec3 dir, out float shines) {
	float is_sun = float(dot(frame.sun_dir, frame.light_dir) > 0.999);
	vec3 way = dir - frame.light_dir;
	float d = length(way) / mix(0.011, 0.0055, is_sun); // radius, bigger than they are, like in the eye of a pilot
	float edge = fwidth(d);
	float shape = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, d);
	vec3 sun = frame.sunlight * (shape * 30.0 + 0.5 * exp(-d * 0.5) + 0.06 * exp(-d * 0.06));
	shines = is_sun * min(shape + 0.6 * exp(-d * 0.25), 1.0) * step(0.0001, dot(frame.sunlight, vec3(1.0)));
	vec3 moon = vec3(0.9, 0.95, 1.0) * shape * (0.55 + 0.45 * smoothstep(-0.6, 0.6, sin(way.x * 350.0) * sin(way.y * 250.0 + 1.0)))
		* step(0.0001, dot(frame.sunlight, vec3(1.0)));
	return mix(moon, sun, is_sun);
}

void main() {
	vec3 dir = normalize(ray);
	float shines;
	vec3 sun = disc(dir, shines), sky = sky_light(dir) + frame.stars * stars(dir, length(fwidth(dir))) * smoothstep(0.0, 0.3, -dir.y) + sun;

	// the ground is at y=0, and +y is down
	float t = dir.y == 0.0 ? 0.0 : -frame.camera_pos.y / dir.y;
	vec3 place = vec3(dir.xz * clamp(t, 0.0, 1e6), -frame.camera_pos.y).xzy;
	vec3 dx = dFdx(place), dy = dFdy(place); // not in the branch, they are undefined there
	if (t > 0.0) {
		const vec3 UP = vec3(0.0, -1.0, 0.0);
		MapPoint map = map_at(place, min(length(dx), length(dy)));
		vec3 light = vec3(0.0);
		if (map.land > 0.0) {
			light += map.land * land_light(land_at(map.color, place, dx, dy, UP, 0.5, max(map.shore, 0.0), map.growth), place, 0.5);
		}
		if (map.land < 1.0) {
			light += (1.0 - map.land) * water_light(place, dx, dy, max(-map.shore, 0.0), map.shallow, map.open);
		}
		out_color = vec4(shown(through_air(light, dir * min(t, 1e9))), 1.0); // not place, which stops at 1000 km and would be too low
	} else {
		vec4 clouds = clouds_all();
		out_color = vec4(shown(sky * (1.0 - clouds.a) + clouds.rgb), 1.0 - shines * (1.0 - clouds.a));
	}
}
