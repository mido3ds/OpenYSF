// What the ground consists of. The files only have one color for each surface, so everything else is made up here: the color says what
// grows or lies there, steep slopes are rock, and what is seen are pictures of land_texture.frag in natural colors.
#include "world.glsl"

TEXTURE(0) sampler2DArray land_colors;
TEXTURE(1) sampler2DArray land_bumps;

struct Land {
	vec3 color, normal;
};

// the first LAND_* ones, linear
const vec3 LAND_COLOR[6] = vec3[](vec3(0.088, 0.125, 0.036), vec3(0.245, 0.215, 0.105), vec3(0.165, 0.118, 0.074), vec3(0.52, 0.425, 0.285),
	vec3(0.205, 0.185, 0.16), vec3(0.86, 0.89, 0.94));
const float LAND_SIZE[7] = float[](4.0, 4.0, 4.0, 8.0, 16.0, 16.0, 8.0); // metres until it repeats, each fits into tile_origin

// One picture is seen in two sizes: `size` metres, and `* FAR` turned by about 53 degrees, so that nobody sees how they repeat. Whole numbers
// keep it in step with tile_origin.
const float FAR = 64.0;
vec2 turned(vec2 at) {
	return vec2(3.0 * at.x + 4.0 * at.y, 3.0 * at.y - 4.0 * at.x);
}

struct Detail {
	vec4 color; // see land_texture.frag
	vec3 bump;
};

// of what is seen from above
Detail detail_above(vec3 at, vec3 dx, vec3 dy, float layer, float size) {
	Detail d = Detail(textureGrad(land_colors, vec3(at.xz / size, layer), dx.xz / size, dy.xz / size), vec3(0.0));
	if (frame.detail > 0.0) {
		vec2 b = textureGrad(land_bumps, vec3(at.xz / size, layer), dx.xz / size, dy.xz / size).xy * 2.0 - 1.0;
		d.bump = vec3(b.x, 0.0, b.y);
	}
	return d;
}

// of a cliff, from its sides too. parts: how much of each
Detail detail_around(vec3 at, vec3 dx, vec3 dy, float layer, float size, vec3 parts) {
	Detail d = Detail(vec4(0.0), vec3(0.0));
	if (parts.x > 0.01) {
		d.color += parts.x * textureGrad(land_colors, vec3(at.zy / size, layer), dx.zy / size, dy.zy / size);
		if (frame.detail > 0.0) {
			d.bump.zy += parts.x * (textureGrad(land_bumps, vec3(at.zy / size, layer), dx.zy / size, dy.zy / size).xy * 2.0 - 1.0);
		}
	}
	if (parts.z > 0.01) {
		d.color += parts.z * textureGrad(land_colors, vec3(at.xy / size, layer), dx.xy / size, dy.xy / size);
		if (frame.detail > 0.0) {
			d.bump.xy += parts.z * (textureGrad(land_bumps, vec3(at.xy / size, layer), dx.xy / size, dy.xy / size).xy * 2.0 - 1.0);
		}
	}
	Detail above = detail_above(at, dx, dy, layer, size);
	d.color += parts.y * above.color;
	d.bump += parts.y * above.bump;
	d.color /= parts.x + parts.y + parts.z;
	return d;
}

// from 0 (not at all) to 1: water isn't land
float is_water(vec3 color) {
	return smoothstep(0.05, 0.2, (color.b - max(color.r, color.g)) / max(color.b, 0.01));
}

// how much of each kind of land a color of a file means
void land_of_color(vec3 c, out float parts[6]) {
	float most = max(c.r, max(c.g, c.b)), least = min(c.r, min(c.g, c.b));
	float colorful = (most - least) / max(most, 0.01);
	float green = smoothstep(-0.03, 0.2, (c.g - max(c.r, c.b)) / max(most, 0.01));
	float gray = 1.0 - smoothstep(0.08, 0.3, colorful);
	float brown = (1.0 - gray) * (1.0 - green), reddish = smoothstep(0.05, 0.3, (c.r - c.g) / max(most, 0.01));
	float bright = smoothstep(0.55, 0.75, most);

	parts[LAND_GRASS] = (1.0 - gray) * green + brown * (1.0 - bright) * (1.0 - reddish) * 0.4;
	parts[LAND_DRY] = brown * mix((1.0 - reddish) * 0.6 + reddish * 0.4, 0.35 * colorful, bright);
	parts[LAND_SOIL] = brown * reddish * mix(0.6, 0.3, bright);
	parts[LAND_SAND] = brown * bright * (1.0 - 0.35 * colorful) * (1.0 - 0.3 * reddish) + gray * smoothstep(0.02, 0.06, colorful) * smoothstep(0.7, 0.8, most);
	parts[LAND_ROCK] = gray * (1.0 - smoothstep(0.65, 0.85, most));
	parts[LAND_SNOW] = gray * smoothstep(0.65, 0.85, most) * (1.0 - smoothstep(0.02, 0.06, colorful));
}

// above: 0 in a valley to 1 on a ridge, normal: of the surface, +y is down
Land land_at(vec3 file_color, vec3 place, vec3 normal, float above) {
	vec3 at = frame.tile_origin + place, dx = dFdx(place), dy = dFdy(place);
	float texel = max(length(dx), length(dy)); // metres that a pixel is wide

	float parts[6];
	land_of_color(file_color, parts);
	vec4 near_noise = textureGrad(land_colors, vec3(turned(at.xz) / 8192.0, LAND_NOISE), turned(dx.xz) / 8192.0, turned(dy.xz) / 8192.0);
	vec4 far_noise = textureGrad(land_colors, vec3(at.zx / 16384.0, LAND_NOISE), dx.zx / 16384.0, dy.zx / 16384.0);
	vec4 noise = 0.5 * (near_noise + far_noise);

	float steep = 1.0 + normal.y; // 0 is level, 45 degrees are 0.29
	float rock = smoothstep(0.13, 0.27, steep + 0.3 * (noise.r - 0.5) + 0.16 * (above - 0.5));
	float dry = parts[LAND_GRASS] * clamp(0.7 * smoothstep(0.42, 0.72, noise.g) + 0.5 * smoothstep(0.55, 0.9, above), 0.0, 0.8);
	parts[LAND_GRASS] -= dry;
	parts[LAND_DRY] += dry;
	// what is bright high up isn't a beach
	float high = parts[LAND_SAND] * smoothstep(120.0, 500.0, -(frame.camera_pos.y + place.y)) * 0.75;
	parts[LAND_SAND] -= high;
	parts[LAND_DRY] += high * 0.5;
	parts[LAND_SOIL] += high * 0.5;
	float bare = parts[LAND_DRY] * 0.45 * smoothstep(0.55, 0.75, noise.b);
	parts[LAND_DRY] -= bare;
	parts[LAND_SOIL] += bare;
	for (int i = 0; i < 6; i++) {
		if (i != LAND_ROCK) {
			float falls = i == LAND_SNOW ? smoothstep(0.25, 0.4, steep + 0.2 * (noise.r - 0.5)) : i == LAND_SAND ? 0.7 * rock : rock;
			parts[LAND_ROCK] += parts[i] * falls;
			parts[i] *= 1.0 - falls;
		}
	}

	vec3 color = vec3(0.0), bumps = vec3(0.0);
	float all = 0.0;
	vec3 sides = pow(abs(normal), vec3(4.0));
	sides /= sides.x + sides.y + sides.z;
	for (int i = 0; i < 6; i++) {
		if (parts[i] < 0.02) {
			continue;
		}
		float size = LAND_SIZE[i], layer = float(i);
		bool is_cliff = i == LAND_ROCK && sides.y < 0.9;
		Detail detail = Detail(vec4(0.5), vec3(0.0));
		vec3 variation = vec3(1.0);
		if (texel < size * 0.25) { // else there is nothing left of it
			detail = is_cliff ? detail_around(at, dx, dy, layer, size, sides) : detail_above(at, dx, dy, layer, size);
			variation = detail.color.rgb * 2.0;
		}
		if (texel < size * FAR * 0.05) {
			Detail far = is_cliff ? detail_around(at, dx, dy, layer, size * 8.0, sides)
				: detail_above(vec3(turned(at.xz), 0.0).xzy, vec3(turned(dx.xz), 0.0).xzy, vec3(turned(dy.xz), 0.0).xzy, layer, size * FAR);
			variation *= far.color.rgb * 2.0;
			detail.color.a = mix(detail.color.a, far.color.a, 0.5);
			detail.bump += 0.7 * (is_cliff ? far.bump : vec3(3.0 * far.bump.x - 4.0 * far.bump.z, 0.0, 4.0 * far.bump.x + 3.0 * far.bump.z) / 5.0);
		}
		float weight = parts[i] * (0.2 + detail.color.a * detail.color.a);
		color += LAND_COLOR[i] * variation * weight;
		bumps += detail.bump * weight;
		all += weight;
	}

	Land land;
	color /= max(all, 0.001);
	// the color of the file only tints it
	float most = max(file_color.r, max(file_color.g, file_color.b));
	vec3 pure = linear(file_color / max(most, 0.01));
	color *= mix(vec3(1.0), pure / max(dot(pure, vec3(0.3, 0.5, 0.2)), 0.05), 0.12) * mix(1.0, clamp(most / 0.5, 0.6, 1.3), 0.35);
	color *= 0.75 + 0.5 * mix(noise.a, near_noise.r, 0.5);

	float water = is_water(file_color);
	land.color = mix(color, linear(file_color), water);
	land.normal = normalize(normal + bumps / max(all, 0.001) * (1.0 - water));
	return land;
}

// roads, runways, paint and what else somebody has built
Land paved_at(vec3 file_color, vec3 place, vec3 normal) {
	vec3 at = frame.tile_origin + place, dx = dFdx(place), dy = dFdy(place);
	float size = LAND_SIZE[LAND_PAVED], large = size * 32.0;
	vec4 detail = textureGrad(land_colors, vec3(at.xz / size, LAND_PAVED), dx.xz / size, dy.xz / size);
	vec4 noise = textureGrad(land_colors, vec3(at.zx / large, LAND_NOISE), dx.zx / large, dy.zx / large);
	Land land;
	land.color = linear(file_color) * mix(1.0, detail.r * 2.0, 0.6) * (0.8 + 0.4 * noise.g);
	land.normal = normal;
	return land;
}

vec3 land_light(Land land, vec3 place, float above) {
	return land.color * light_on(place, land.normal, true) * mix(0.65, 1.0, smoothstep(0.1, 0.55, above));
}
