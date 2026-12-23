// What one sees of all clouds through each pixel, as if nothing else were there: their light and how much they hide, and
// how far away they are. Each surface puts in front of itself what is nearer than it, see clouds_before() in world.glsl.
#include "world.glsl"
#include "terrain.h"
#include "clouds.h"

layout(location = 0) in vec3 ray;

TEXTURE(0) sampler2D cloud_map;
TEXTURE(1) sampler3D cloud_billows;
UNIFORMS(1, CloudLook, look);

layout(location = 0) out vec4 out_light;
layout(location = 1) out vec4 out_distance; // mean of the logarithm of the distance, and its deviation

#include "clouds.glsl"

// how much more light goes in a direction than in any other, 1 on average. By Henyey and Greenstein
float phase(float cos_angle, float forward) {
	float f = forward * forward;
	return (1.0 - f) / pow(1.0 + f - 2.0 * forward * cos_angle, 1.5);
}

// Light that has been scattered once, and more and more often: it comes through more cloud, and from all sides.
// By "Oz: the great and volumetric" of Wrenninge and others
float scattered_light(float before, float cos_angle) {
	float sum = 0.0, strength = 0.45, thin = 1.0, straight = 1.0;
	for (int i = 0; i < 4; i++) {
		sum += strength * exp(-before * thin) * mix(phase(cos_angle, -0.2 * straight), phase(cos_angle, 0.7 * straight), 0.5);
		strength *= 0.6;
		thin *= 0.3;
		straight *= 0.4;
	}
	return sum;
}

void main() {
	vec3 dir = normalize(ray);
	dir.y = abs(dir.y) < 1e-5 ? 1e-5 : dir.y;
	float altitude = -frame.camera_pos.y;
	float end = min(dir.y > 0.0 ? max(altitude, 0.0) / dir.y : 1e9, look.range);
	float cos_angle = dot(dir, frame.light_dir);
	float jitter = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715))));

	float left = 1.0, mean = 0.0, square = 0.0;
	vec3 light = vec3(0.0);
	int steps = 0, count = int(frame.clouds_count);
	for (int i = 0; i < count; i++) {
		int number = dir.y < 0.0 ? i : count - 1 - i; // the nearest one first
		vec3 layer = frame.clouds[number].xyz;
		float a = (altitude - layer.x) / dir.y, b = (altitude - layer.y) / dir.y;
		float t = max(min(a, b), 0.0), to = min(max(a, b), end);
		t += jitter * (look.step_min + look.step_part * t);
		// others hide the sun from its top
		float below = 1.0;
		for (int k = 0; k < count; k++) {
			below *= k == number ? 1.0 : 1.0 - frame.clouds[k].w * (1.0 - smoothstep(frame.clouds[k].x, frame.clouds[k].y, layer.y));
		}
		vec3 sunlight = frame.sunlight * below, ambient = mix(frame.clouds_ambient, frame.ambient, below);
		while (t < to && steps < int(look.steps) && left > 0.01) {
			steps++;
			float step_size = look.step_min + look.step_part * t, away;
			vec3 at = vec3(frame.clouds_origin.x + dir.x * t, altitude - dir.y * t, frame.clouds_origin.y + dir.z * t);
			float density = cloud_density(layer, at, true, away);
			if (density <= 0.0) {
				t += step_size + away;
				continue;
			}
			// what is between here and the sun
			float before = 0.0, along = 0.0;
			for (int k = 0; k < int(look.light_steps); k++) {
				float size = 25.0 * exp2(float(k)), unused;
				vec3 there = at + vec3(frame.light_dir.x, -frame.light_dir.y, frame.light_dir.z) * (along + 0.5 * size);
				before += cloud_density(layer, there, false, unused) * size * EXTINCTION;
				along += size;
			}
			float up = clamp((at.y - layer.x) / (layer.y - layer.x), 0.0, 1.0);
			vec3 here = sunlight * scattered_light(before, cos_angle) + mix(frame.ambient_below, ambient, 0.35 + 0.65 * up);
			float part = left * (1.0 - exp(-density * EXTINCTION * step_size)), far = log(max(t, 0.1));
			light += part * here;
			mean += part * far;
			square += part * far * far;
			left -= part;
			t += step_size;
		}
	}
	float hidden = 1.0 - left;
	if (hidden < 0.001) {
		out_light = vec4(0.0);
		out_distance = vec4(log(look.range), 1.0, 0.0, 0.0);
		return;
	}
	mean /= hidden;
	float air = air_left(dir * exp(mean));
	hidden = min(hidden / 0.99, 1.0);
	out_light = vec4(light * air + air_light(dir) * (1.0 - air) * hidden, hidden);
	out_distance = vec4(mean, sqrt(max(square / (1.0 - left) - mean * mean, 0.0)), 0.0, 0.0);
}
