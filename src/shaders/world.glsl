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
layout(set = 2, binding = 2) uniform sampler2D clouds_light; // see clouds.frag
layout(set = 2, binding = 3) uniform sampler2D clouds_distance;
layout(set = 2, binding = 4) uniform sampler2D clouds_shadow; // see clouds_shadow.frag
layout(set = 2, binding = 5) uniform sampler2D corners; // see corners.h
#define TEXTURE(number) layout(set = 2, binding = number + 6) uniform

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
	float d = length(place) * frame.haze_density * mean;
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

// what one sees where the air leaves nothing: the sky behind it, which is gray below clouds
vec3 air_light(vec3 dir) {
	return mix(sky_light(dir), frame.clouds_ambient, frame.clouds_hide);
}

// light of all clouds that one sees through this pixel, and how much they hide
vec4 clouds_all() {
	return frame.clouds_count > 0.0 ? textureLod(clouds_light, (gl_FragCoord.xy - frame.clouds_view.xy) * frame.clouds_view.zw, 0.0) : vec4(0.0);
}

// Same of those that are nearer than a place. Most of a cloud is around its mean distance, by a normal distribution of the logarithm
vec4 clouds_before(vec3 place) {
	vec4 all = clouds_all();
	if (all.a > 0.0) {
		vec2 at = textureLod(clouds_distance, (gl_FragCoord.xy - frame.clouds_view.xy) * frame.clouds_view.zw, 0.0).rg;
		all /= 1.0 + exp(-1.7 * (log(max(length(place), 0.001)) - at.x) / max(at.y, 0.03));
	}
	return all;
}

// light that comes from there, with the air and the clouds on its way to the camera
vec3 through_air(vec3 light, vec3 place) {
	vec4 clouds = clouds_before(place);
	return mix(air_light(normalize(place)), light, air_left(place)) * (1.0 - clouds.a) + clouds.rgb;
}

// how much of a light that is there arrives, for what only adds light
float light_left(vec3 place) {
	return air_left(place) * (1.0 - clouds_before(place).a);
}

// Same as through_air() for what shines by itself: its color is for the eye already, and stays as it is in the file. Ready to show
vec3 shining_through_air(vec3 color, vec3 place) {
	vec4 clouds = clouds_before(place);
	return mix(mix(shown(air_light(normalize(place))), color, air_left(place)), shown(clouds.rgb / max(clouds.a, 0.001)), clouds.a);
}

///////////////////////////// light /////////////////////////////

float _noise(vec2 pixel) {
	return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// how much of the sun clouds leave
float sun_through_clouds(vec3 place) {
	if (frame.clouds_count == 0.0) {
		return 1.0;
	}
	float altitude = -frame.camera_pos.y - place.y;
	vec3 hides = textureLod(clouds_shadow, (frame.clouds_origin + place.xz - frame.clouds_slope * altitude) / CLOUDS_PERIOD, 0.0).rgb;
	return 1.0 - hides.r * (1.0 - smoothstep(-1.7, 1.7, (altitude * 0.001 - hides.g) / max(hides.b, 0.01)));
}

// how much of the sky they hide
float clouds_above(vec3 place) {
	float altitude = -frame.camera_pos.y - place.y, left = 1.0;
	for (int i = 0; i < int(frame.clouds_count); i++) {
		left *= 1.0 - frame.clouds[i].w * (1.0 - smoothstep(frame.clouds[i].x, frame.clouds[i].y, altitude));
	}
	return 1.0 - left;
}

// how much of the sun reaches the surface
float sunlit(vec3 place, vec3 normal) {
	int count = int(frame.shadows_count);
	float clouds = sun_through_clouds(place);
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
		float depth = max(at.z, 0.0); // far behind all that throws shadows
		// The mean of 3x3 samples a texel apart. The texture filters each of them, so together they weigh the 4 texels of a row by 1 - part, 1, 1
		// and part. One sample between two texels has both with their weights, so 2x2 samples are the same.
		vec2 size = vec2(textureSize(shadow_texture, 0)), part = fract(uv * size - 0.5), second = uv * size - part; // middle of the second texel
		vec2 weight_a = 2.0 - part, weight_b = 1.0 + part;
		vec2 a = (second - 1.0 + 1.0 / weight_a) / size, b = (second + 1.0 + part / weight_b) / size;
		float light = (weight_a.x * weight_a.y * textureLod(shadow_texture, vec3(a.x, a.y, depth), 0.0)
			+ weight_b.x * weight_a.y * textureLod(shadow_texture, vec3(b.x, a.y, depth), 0.0)
			+ weight_a.x * weight_b.y * textureLod(shadow_texture, vec3(a.x, b.y, depth), 0.0)
			+ weight_b.x * weight_b.y * textureLod(shadow_texture, vec3(b.x, b.y, depth), 0.0)) / 9.0;
		return clouds * (is_last ? mix(light, 1.0, smoothstep(0.8, 0.98, side)) : light);
	}
	return clouds;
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

// light of the sky on what looks up
vec3 ambient_at(vec3 place) {
	return mix(mix(frame.ambient_ground, frame.ambient, height_part(place)), frame.clouds_ambient, clouds_above(place));
}

// how much of the sun a surface gets
float sun_on(vec3 place, vec3 normal) {
	float facing = max(dot(normal, frame.light_dir), 0.0);
	return facing > 0.0 ? facing * sunlit(place, normal) : 0.0;
}

vec3 sunlight_at(vec3 place) {
	return mix(frame.sunlight_ground, frame.sunlight, height_part(place));
}

// how much of the sky is open in a corner. 1 for what isn't in that picture, like glass, leaves and the cockpit
float open_in_corner(vec3 place, vec3 normal) {
	float far = -dot(place, frame.view_inverse[2].xyz);
	if (frame.corners_view.z == 0.0 || far > CORNERS_END) {
		return 1.0;
	}
	vec2 at = (gl_FragCoord.xy - frame.corners_view.xy) * 0.5 - 0.5, part = fract(at);
	// the mean of four pixels, but only of those that are on the same surface. A slanted one is farther away in the next pixel
	float same = 0.02 + 3.0 * frame.corners_view.w * length(place) / max(abs(dot(place, normal)), 0.001);
	vec2 sum = vec2(0.01);
	for (int i = 0; i < 4; i++) {
		ivec2 next = ivec2(i & 1, i >> 1);
		vec2 known = texelFetch(corners, max(ivec2(floor(at)) + next, ivec2(0)), 0).rg, weight = mix(1.0 - part, part, vec2(next));
		sum += vec2(known.r, 1.0) * weight.x * weight.y * max(1.0 - abs(known.g * far - 1.0) / same, 0.0);
	}
	return mix(sum.x / sum.y, 1.0, smoothstep(0.5 * CORNERS_END, CORNERS_END, far));
}

// all that shines on a surface, sun: of sun_on()
vec3 light_with(vec3 place, vec3 normal, float sun) {
	vec3 ambient = mix(ambient_at(place), frame.ambient_below, 0.5 + 0.5 * normal.y);
	return ambient * open_in_corner(place, normal) + sunlight_at(place) * sun + spot_light(place);
}

vec3 light_on(vec3 place, vec3 normal, bool has_shadows) {
	return light_with(place, normal, has_shadows ? sun_on(place, normal) : max(dot(normal, frame.light_dir), 0.0));
}

///////////////////////////// what shines back /////////////////////////////

// Light of the sky and the ground that a smooth surface mirrors, and of the sun, of which it gets as much as `sun` says. Not more than
// a few hundredths unless one sees the surface from the side. roughness: 0 is a mirror, 1 is chalk. By the model of Cook and Torrance,
// with the distribution of Trowbridge and Reitz
vec3 mirrored_by(vec3 place, vec3 normal, float sun, float roughness) {
	const float STRAIGHT = 0.045; // paint and glass
	vec3 to_eye = -normalize(place), dir = reflect(-to_eye, normal);
	float slanted = STRAIGHT + max((1.0 - roughness) * (1.0 - roughness) - STRAIGHT, 0.0) * pow(1.0 - clamp(dot(normal, to_eye), 0.0, 1.0), 5.0);
	vec3 sky = mix(sky_light(dir), frame.clouds_ambient, clouds_above(place));
	float blur = 0.03 + 0.5 * roughness;
	vec3 light = mix(frame.ambient_below, sky, smoothstep(-blur, blur, -dir.y)) * slanted;
	if (sun > 0.0) {
		vec3 middle = normalize(to_eye + frame.light_dir);
		float a = max(roughness * roughness, 0.01), across = clamp(dot(normal, middle), 0.0, 1.0), along = max(dot(middle, frame.light_dir), 0.3);
		float d = across * across * (a * a - 1.0) + 1.0;
		light += sunlight_at(place) * sun * STRAIGHT * a * a / (d * d * 4.0 * along * along * (roughness + 0.5));
	}
	return light;
}

#endif
