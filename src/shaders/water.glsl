// Seas, lakes and rivers. They are level, all waves are only in the light.
// Reference: https://en.wikipedia.org/wiki/Schlick%27s_approximation, https://en.wikipedia.org/wiki/Specular_highlight#Beckmann_distribution, and
// "Real-time Realistic Ocean Lighting using Seamless Transitions from Geometry to BRDF" by Bruneton et al. for water that is far away

struct WavesSize {
	float tile; // metres, fits into tile_origin
	float speed, height;
};
const WavesSize WAVES[4] = WavesSize[](WavesSize(256.0, 9.0, 0.5), WavesSize(128.0, 5.0, 0.8), WavesSize(32.0, 2.6, 1.0), WavesSize(8.0, 1.3, 1.0));
const float WAVES_VARIANCE = 0.012; // of the slopes of each size with height 1

// slope of the surface along x and z. variance: of the slopes that are too small to see, it grows by them
vec2 waves_slope(vec3 at, vec3 dx, vec3 dy, float height, inout float variance) {
	vec2 slope = vec2(0.0);
	float texel = max(length(dx), length(dy));
	for (int i = 0; i < 4; i++) {
		float tile = WAVES[i].tile, h = WAVES[i].height * height;
		float seen = 1.0 - smoothstep(0.012, 0.05, texel / tile);
		variance += (1.0 - seen * seen) * WAVES_VARIANCE * h * h;
		if (seen <= 0.0) {
			continue;
		}
		// every second one is turned, see turned()
		bool is_turned = (i & 1) == 1;
		vec2 p = is_turned ? turned(at.xz) : at.xz, px = is_turned ? turned(dx.xz) : dx.xz, py = is_turned ? turned(dy.xz) : dy.xz;
		vec2 way = vec2(WAVES[i].speed * frame.time / tile, 0.0);
		vec2 s = textureGrad(land_bumps, vec3(p / tile - way, LAND_WAVES), px / tile, py / tile).xy * 2.0 - 1.0;
		slope += (is_turned ? vec2(3.0 * s.x - 4.0 * s.y, 4.0 * s.x + 3.0 * s.y) / 5.0 : s) * h * seen;
	}
	return slope;
}

// shore: metres to the coast. shallow: 0 to 1, as the file has it. open: 0 for a pond to 1 for the sea
vec3 water_light(vec3 place, vec3 dx, vec3 dy, float shore, float shallow, float open) {
	vec3 at = frame.tile_origin + place;
	vec4 noise = textureGrad(land_colors, vec3(at.zx / 16384.0, LAND_NOISE), dx.zx / 16384.0, dy.zx / 16384.0);
	vec4 near_noise = textureGrad(land_colors, vec3(turned(at.xz) / 8192.0, LAND_NOISE), turned(dx.xz) / 8192.0, turned(dy.xz) / 8192.0);
	float wind = 0.55 + 0.9 * mix(noise.g, near_noise.b, 0.4); // some places have more of it than others
	float height = mix(0.3, 1.0, open) * wind * smoothstep(-2.0, 40.0, shore);

	vec3 view = normalize(-place);
	float variance = 0.0015;
	vec2 slope = waves_slope(at, dx, dy, height, variance);
	vec3 normal = normalize(vec3(-slope.x, -1.0, -slope.y));
	float facing = clamp(dot(normal, view), 0.03, 1.0), rough = sqrt(variance);

	vec3 mirrored = reflect(-view, normal);
	mirrored.y = min(mirrored.y, -0.01) - 0.6 * rough; // from farther up where waves are rough
	float mirrors = 0.02 + 0.98 * pow(1.0 - facing, 5.0 * exp(-2.69 * rough)) / (1.0 + 22.7 * pow(rough, 1.5));

	float lit = sunlit(place, vec3(0.0, -1.0, 0.0));
	vec3 sun = frame.sunlight_ground * lit;
	vec3 light = mix(sky_light(normalize(mirrored)), frame.clouds_ambient, clouds_above(place)) * mirrors;

	// the sun on all the small waves that face it
	vec3 half_way = normalize(view + frame.light_dir);
	float up = max(dot(half_way, normal), 0.01), up2 = up * up, tan2 = (1.0 - up2) / up2;
	float mirrors_sun = 0.02 + 0.98 * pow(1.0 - max(dot(half_way, view), 0.0), 5.0);
	light += sun * min(mirrors_sun * exp(-tan2 / (2.0 * variance)) / (8.0 * variance * up2 * up2 * facing), 40.0);

	// What comes from below the surface. It's green where the ground isn't far below, because water swallows red first.
	float depth = min(0.3 + 0.03 * shore + 30.0 * pow(min(shore / 256.0, 1.0), 2.0), 1.5 + 45.0 * pow(1.0 - shallow, 4.0));
	vec3 swallows = vec3(0.42, 0.085, 0.07) * (1.0 + 0.6 * (1.0 - open));
	vec3 deep = mix(vec3(0.010, 0.035, 0.030), vec3(0.003, 0.021, 0.042), open) * (0.8 + 0.4 * noise.b);
	vec3 bottom = vec3(0.42, 0.36, 0.25) * (0.75 + 0.5 * near_noise.a);
	vec3 body = deep + bottom * exp(-2.0 * depth * swallows);

	// Waves break on the beach.
	float texel = max(length(dx), length(dy));
	vec2 p = turned(at.xz) / 64.0;
	float pattern = texel < 3.0 ? textureGrad(land_colors, vec3(p, LAND_WAVES), turned(dx.xz) / 64.0, turned(dy.xz) / 64.0).a : 0.4;
	float shift = near_noise.r * 9.0;
	float row = pow(0.5 + 0.5 * sin(6.28 * (shore / 17.0 + shift + frame.time * 0.12)), 6.0) * (1.0 - smoothstep(4.0, 38.0, shore));
	float edge = 1.0 - smoothstep(0.5, 5.0, shore + 1.5 * sin(frame.time * 0.75 + shift * 6.28));
	float foam = clamp((row * smoothstep(0.35, 0.65, pattern) + edge * smoothstep(0.2, 0.5, pattern)) * open * open * 1.3, 0.0, 1.0);
	foam *= 1.0 - smoothstep(3.0, 12.0, texel) * 0.6;

	vec3 day = ambient_at(place) + sun * max(-frame.light_dir.y, 0.0);
	float lamps = spot_light(place); // of aircraft, they come in so flat that little of it gets into the water
	return mix(light + body * (1.0 - mirrors) * (day + 0.15 * lamps), vec3(0.75) * (day + lamps), foam * 0.85);
}
