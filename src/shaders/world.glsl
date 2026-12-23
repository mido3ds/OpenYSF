// Uniforms, textures and functions that all shaders of things in the world share.
//
// Depth is near_plane / distance: 1 at the near plane and 0 at infinity. In a float that separates things that are a millimetre
// apart in a cockpit and a centimetre apart at a hundred kilometres. So the greater one is in front.
//
// Colors of files are for the eye. What computes with light does it with linear() ones, and shown() is always the last step.
// See shining_through_air() for what doesn't.

#include "uniforms.h"

#ifdef VERTEX
	#define UNIFORM_SET 1
#endif
#ifdef FRAGMENT
	#define UNIFORM_SET 3
#endif

// slot 0 is the Frame, a shader has its own ones after that
#define UNIFORMS(slot, type, name) layout(std140, set = UNIFORM_SET, binding = slot) uniform type##_ { type name; }

UNIFORMS(0, Frame, frame);

vec3 linear(vec3 color) {
	return pow(color, vec3(2.2));
}

#ifdef FRAGMENT

layout(set = 2, binding = 0) uniform sampler2D sky_table;
layout(set = 2, binding = 1) uniform sampler2DShadow shadow_texture;
#define TEXTURE(number) layout(set = 2, binding = number + 2) uniform

// Colors up to 0.76 stay, brighter ones come nearer and nearer to white. By the "PBR Neutral" tone mapper of Khronos
vec3 shown(vec3 light) {
	const float START = 0.76;
	float peak = max(light.r, max(light.g, light.b));
	if (peak > START) {
		float room = 1.0 - START, new_peak = 1.0 - room * room / (peak + room - START);
		light *= new_peak / peak;
		light = mix(vec3(new_peak), light, 1.0 / (0.15 * (peak - new_peak) + 1.0));
	}
	return pow(max(light, 0.0), vec3(1.0 / 2.2));
}

///////////////////////////// air /////////////////////////////

// how much of a thing the haze leaves
float air_left(vec3 place) {
	const float HAZE_HEIGHT = 1500.0; // metres, where it's a third
	float from = -frame.camera_pos.y / HAZE_HEIGHT, change = -place.y / HAZE_HEIGHT;
	float mean = abs(change) < 0.001 ? exp(-from) : (exp(-from) - exp(-from - change)) / change;
	float d = length(place) * max(frame.haze_density * mean, frame.cloud_density);
	return exp(-d * d);
}

// the sky without sun and stars. What is below the horizon looks like the horizon there
vec3 sky_light(vec3 dir) {
	const float RADIUS = 6360.0, RIGHT_ANGLE = 1.570796;
	const vec2 SIZE = vec2(192.0, 108.0);
	float below = acos(RADIUS / (RADIUS + frame.altitude));
	float above = max(asin(clamp(-dir.y, -1.0, 1.0)) + below, 0.0);
	vec2 to = dir.xz, sun = frame.sun_dir.xz;
	float cos_azimuth = dot(to, sun) / max(length(to) * length(sun), 1e-6);
	vec2 part = vec2(sqrt(clamp(0.5 - 0.5 * cos_azimuth, 0.0, 1.0)), sqrt(above / (RIGHT_ANGLE + below)));
	vec3 light = textureLod(sky_table, (part * (SIZE - 1.0) + 0.5) / SIZE, 0.0).rgb * frame.sky_scale; // see SKY_TABLE_SCALE
	return light + frame.sky_night * (1.0 - 0.6 * smoothstep(0.0, 0.5, above));
}

// what one sees where the air leaves nothing: the sky behind it, at the horizon or higher up, or the cloud around the camera
vec3 air_light(vec3 dir) {
	return mix(sky_light(dir), frame.ambient * 1.2 + frame.sunlight * 0.3, frame.in_cloud);
}

// light that comes from there, with the air on its way to the camera
vec3 through_air(vec3 light, vec3 place) {
	return mix(air_light(normalize(place)), light, air_left(place));
}

// Same for what shines by itself: its color is for the eye already, and stays as it is in the file. Ready to show
vec3 shining_through_air(vec3 color, vec3 place) {
	return mix(shown(air_light(normalize(place))), color, air_left(place));
}

///////////////////////////// light /////////////////////////////

float _noise(vec2 pixel) {
	return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// how much of the sun reaches the surface
float sunlit(vec3 place, vec3 normal) {
	int count = int(frame.shadows_count);
	for (int i = 0; i < count; i++) {
		float texel = frame.shadows_texel[i];
		// from there none of the texels below is behind the surface itself, however slanted it is
		vec3 at = (frame.shadows[i] * vec4(place + (normal * 2.2 + frame.light_dir * 0.5) * texel, 1.0)).xyz;
		float side = max(abs(at.x), abs(at.y));
		bool is_last = i == count - 1;
		if (side > (is_last ? 0.98 : 0.9 + 0.08 * _noise(gl_FragCoord.xy))) {
			continue; // not in this one. The noise hides where the next one begins
		}
		vec2 cell = vec2(i & 1, i >> 1);
		vec2 uv = (vec2(at.x, -at.y) * 0.5 + 0.5 + cell) * 0.5;
		vec2 step_uv = 1.0 / vec2(textureSize(shadow_texture, 0));
		float light = 0.0, depth = max(at.z, 0.0); // far behind all that throws shadows
		for (int x = -1; x <= 1; x++) {
			for (int y = -1; y <= 1; y++) {
				light += textureLod(shadow_texture, vec3(uv + vec2(x, y) * step_uv, depth), 0.0);
			}
		}
		return is_last ? mix(light / 9.0, 1.0, smoothstep(0.8, 0.98, side)) : light / 9.0;
	}
	return 1.0;
}

// what landing lights add, the slope of the surface doesn't matter
float spot_light(vec3 place) {
	const float RANGE = 800.0; // metres
	float light = 0.0;
	for (int i = 0; i < int(frame.spots_count); i++) {
		vec3 way = place - frame.spots_position[i].xyz;
		float d = length(way);
		float left = clamp(1.0 - d / RANGE, 0.0, 1.0);
		light += smoothstep(0.94, 0.99, dot(way, frame.spots_direction[i].xyz) / max(d, 0.01)) * left * left;
	}
	return min(light, 1.0);
}

// 0 on the ground and 1 at the altitude of the camera, because there is more sun and less light of the sky higher up
float height_part(vec3 place) {
	return clamp(1.0 + place.y / min(frame.camera_pos.y, -1.0), 0.0, 1.0);
}

// all that shines on a surface
vec3 light_on(vec3 place, vec3 normal, bool has_shadows) {
	float facing = max(dot(normal, frame.light_dir), 0.0);
	if (facing > 0.0 && has_shadows) {
		facing *= sunlit(place, normal);
	}
	float up = height_part(place);
	vec3 ambient = mix(mix(frame.ambient_ground, frame.ambient, up), frame.ambient_below, 0.5 + 0.5 * normal.y);
	return ambient + mix(frame.sunlight_ground, frame.sunlight, up) * facing + spot_light(place);
}

// the sun that level water mirrors to the camera
vec3 glint(vec3 place) {
	vec3 mirrored = vec3(frame.sun_dir.x, -frame.sun_dir.y, frame.sun_dir.z);
	return frame.glint_light * pow(max(dot(normalize(place), mirrored), 0.0), 30.0); // waves make it wide
}

#endif
