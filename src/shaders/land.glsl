// What the ground consists of. The files only have one color for each surface, so everything else is made up here: the color says what
// grows or lies there, steep slopes are rock, and what is seen are pictures of land_texture.frag in natural colors.
#include "world.glsl"
#include "terrain.h"
#include "nature.h"

TEXTURE(0) sampler2DArray land_colors;
TEXTURE(1) sampler2DArray land_bumps;
TEXTURE(2) sampler2DArray map_colors; // see LandPictures
TEXTURE(3) sampler2DArray map_shore;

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

// The map of the scenery at a place at sea level
struct MapPoint {
	vec3 color;    // of the land, as in the file
	float shallow; // see water_light()
	float land;    // 0 or 1, and between them for a pixel that has both
	float shore;   // metres to the coast, negative in the sea
	float open;    // see water_light()
	vec2 growth;   // see growth_at()
};

vec2 growth_of(float baked) { // see land_map.frag
	return clamp(vec2(2.0 * baked - 1.0, 1.0 - 2.0 * baked), 0.0, 1.0);
}

MapPoint map_level_at(int level, vec2 uv, float texel) {
	float size = frame.land_map[level].z, layer = frame.land_map[level].w, pixels = float(textureSize(map_shore, 0).x);
	float lod = log2(max(texel * pixels / size, 1.0));
	vec4 color = textureLod(map_colors, vec3(uv, layer), lod), shore = textureLod(map_shore, vec3(uv, layer), max(lod - 1.0, 0.0));
	float metres = shore.g * 2.0 - 1.0, sharp = clamp(0.5 * texel * pixels / size, 0.08, 0.5);
	return MapPoint(color.rgb, color.a, smoothstep(0.5 - sharp, 0.5 + sharp, shore.r), sign(metres) * metres * metres * 256.0, shore.b, growth_of(shore.a));
}

// texel: metres that a pixel is wide, from the front and not along the view, else coasts far away are lost
MapPoint map_at(vec3 place, float texel) {
	const int LAST = LAND_MAP_LEVELS - 1;
	for (int i = 0; i <= LAST; i++) {
		vec2 uv = (place.xz + frame.land_map[i].xy) / frame.land_map[i].z;
		float side = max(abs(uv.x), abs(uv.y));
		if (side < 0.49 || i == LAST) {
			MapPoint found = map_level_at(i, uv + 0.5, texel);
			if (side > 0.45 && i != LAST) { // nobody sees where the next one begins
				MapPoint next = map_level_at(i + 1, (place.xz + frame.land_map[i + 1].xy) / frame.land_map[i + 1].z + 0.5, texel);
				float part = smoothstep(0.45, 0.49, side);
				found = MapPoint(mix(found.color, next.color, part), mix(found.shallow, next.shallow, part), mix(found.land, next.land, part),
					mix(found.shore, next.shore, part), mix(found.open, next.open, part), mix(found.growth, next.growth, part));
			}
			return found;
		}
	}
	return MapPoint(vec3(0.0), 0.0, 0.0, 0.0, 0.0, vec2(0.0));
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

// Fields of farmers, each about 100 to 200 m wide. at: in the world, or in tile_origin
vec3 field_color(vec2 at, vec2 dx, vec2 dy, vec4 noise, out float edge) {
	const float WIDE = 1024.0; // 205 m, because turned() makes all 5 times bigger. 16 of them fit into tile_origin
	vec2 p = turned(at) / WIDE + 0.05 * (noise.ba - 0.5);
	float texel = max(length(dx), length(dy)), row = floor(p.y);
	p.x += scattered(vec2(mod(row, 16.0), 3.0)).x;
	vec2 cell = mod(vec2(floor(p.x), row), 16.0), in_cell = vec2(fract(p.x), fract(p.y));
	vec2 random = scattered(cell + 20.0);
	float strips = 1.0 + floor(random.x * 2.99), strip = floor(in_cell.x * strips);
	vec2 own = scattered(cell + vec2(40.0 + 16.0 * strip, 60.0));
	vec2 from_side = 0.5 - abs(vec2(fract(in_cell.x * strips), in_cell.y) - 0.5);
	float metres = min(from_side.x / strips, from_side.y) * WIDE / 5.0;
	edge = 1.0 - smoothstep(1.2, 1.2 + max(1.0, 1.5 * texel), metres);

	vec3 crop = own.x < 0.26 ? vec3(0.10, 0.15, 0.040) : own.x < 0.46 ? vec3(0.30, 0.235, 0.10) : own.x < 0.62 ? vec3(0.135, 0.098, 0.066)
		: own.x < 0.80 ? vec3(0.075, 0.125, 0.038) : own.x < 0.86 ? vec3(0.36, 0.33, 0.055) : vec3(0.21, 0.20, 0.085);
	crop *= 0.82 + 0.36 * own.y;
	// rows, and the tracks of tractors between them
	bool is_across = random.y < 0.5 && strips < 2.0;
	float along = (is_across ? p.y : p.x) * WIDE / 5.0;
	float rows = 0.5 + 0.5 * sin(along * 6.2831853 / 1.6);
	crop *= 1.0 + 0.3 * (rows - 0.5) * (1.0 - smoothstep(0.15, 0.6, texel));
	float track = abs(fract(along / 17.0) - 0.5) * 17.0;
	crop *= 1.0 - 0.28 * (1.0 - smoothstep(0.4, 0.8 + texel, abs(track - 1.0))) * (1.0 - smoothstep(1.0, 4.0, texel));
	return crop;
}

// Adds `part` of one kind of land. sides: how much of a cliff is seen from each, see detail_around()
void land_add(int kind, float part, vec3 at, vec3 dx, vec3 dy, float texel, vec3 sides, inout vec3 color, inout vec3 bumps, inout float all) {
	if (part < 0.02) {
		return;
	}
	float size = LAND_SIZE[kind], layer = float(kind);
	bool is_cliff = kind == LAND_ROCK && sides.y < 0.9;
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
	float weight = part * (0.2 + detail.color.a * detail.color.a);
	color += LAND_COLOR[kind] * variation * weight;
	bumps += detail.bump * weight;
	all += weight;
}

// above: 0 in a valley to 1 on a ridge. normal: of the surface, +y is down. shore: metres to the coast. growth: see growth_at()
// dx, dy: derivatives of the place, which can't be asked for in a branch
Land land_at(vec3 file_color, vec3 place, vec3 dx, vec3 dy, vec3 normal, float above, float shore, vec2 growth) {
	vec3 at = frame.tile_origin + place;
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
	// beaches, some are wide and some coasts have none
	float altitude = -(frame.camera_pos.y + place.y), beach_width = mix(5.0, 60.0, smoothstep(0.35, 0.65, far_noise.b)) * (0.7 + 0.6 * near_noise.r);
	float beach = (1.0 - smoothstep(0.6 * beach_width, beach_width, shore)) * (1.0 - smoothstep(2.0, 7.0, altitude + 4.0 * (near_noise.g - 0.5)));
	for (int i = 0; i < 6; i++) {
		parts[i] *= 1.0 - beach;
	}
	parts[LAND_SAND] += beach;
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
	// not a loop, that takes a tenth more time in the mountains in a browser
	land_add(LAND_GRASS, parts[LAND_GRASS], at, dx, dy, texel, sides, color, bumps, all);
	land_add(LAND_DRY, parts[LAND_DRY], at, dx, dy, texel, sides, color, bumps, all);
	land_add(LAND_SOIL, parts[LAND_SOIL], at, dx, dy, texel, sides, color, bumps, all);
	land_add(LAND_SAND, parts[LAND_SAND], at, dx, dy, texel, sides, color, bumps, all);
	land_add(LAND_ROCK, parts[LAND_ROCK], at, dx, dy, texel, sides, color, bumps, all);
	land_add(LAND_SNOW, parts[LAND_SNOW], at, dx, dy, texel, sides, color, bumps, all);

	Land land;
	color /= max(all, 0.001);
	// the color of the file only tints it
	float most = max(file_color.r, max(file_color.g, file_color.b));
	vec3 pure = linear(file_color / max(most, 0.01));
	color *= mix(vec3(1.0), pure / max(dot(pure, vec3(0.3, 0.5, 0.2)), 0.05), 0.12) * mix(1.0, clamp(most / 0.5, 0.6, 1.3), 0.35);
	color *= 0.75 + 0.5 * mix(noise.a, near_noise.r, 0.5);

	float field = growth.y * (1.0 - smoothstep(0.004, 0.012, steep)) * (1.0 - smoothstep(1000.0, 1400.0, altitude)) * (1.0 - beach);
	if (field > 0.01) {
		float edge;
		vec3 crop = field_color(at.xz, dx.xz, dy.xz, noise, edge) * (0.8 + 0.4 * mix(noise.r, near_noise.g, 0.5));
		color = mix(color, mix(crop * mix(vec3(1.0), color / max(dot(color, vec3(0.33)), 0.01), 0.15), color * 0.75, edge), field);
	}
	// Trees are there up to frame.trees_end, and below them it's dark. Farther away is a picture of their crowns.
	float forest = growth.x * forest_on_slope(normal.y, altitude) * (1.0 - beach);
	if (forest > 0.01) {
		const float CROWNS = 128.0; // metres
		float far = smoothstep(0.8, 0.98, length(place) / frame.trees_end);
		Detail crowns = detail_above(at, dx, dy, LAND_FOREST, CROWNS);
		vec3 leaves = mix(vec3(0.092, 0.128, 0.035), vec3(0.034, 0.054, 0.024), needles_at(frame.camera_pos.xz + place.xz, altitude)) * crowns.color.rgb * 2.0 * (0.8 + 0.4 * near_noise.g);
		color = mix(color, mix(color * vec3(0.42, 0.36, 0.34), leaves, far), forest);
		bumps = mix(bumps, crowns.bump * 1.5 * max(all, 0.001), forest * far);
	}

	land.color = color * mix(1.0, 0.55, beach * (1.0 - smoothstep(1.0, 9.0, shore + 3.0 * (near_noise.a - 0.5)))); // wet sand is dark
	land.normal = normalize(normal + bumps / max(all, 0.001));
	return land;
}

// roads, runways, paint and what else somebody has built
Land paved_at(vec3 file_color, vec3 place, vec3 dx, vec3 dy, vec3 normal) {
	vec3 at = frame.tile_origin + place;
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

#include "water.glsl"

// a surface that isn't in the map: land, water, or what somebody has built
vec3 surface_light(vec3 file_color, bool is_land, vec3 place, vec3 dx, vec3 dy, vec3 normal, vec2 growth) {
	if (is_land && is_water(file_color) > 0.5) {
		return water_light(place, dx, dy, 60.0, clamp(file_color.r * 1.4, 0.0, 1.0), 0.0);
	}
	return land_light(is_land ? land_at(file_color, place, dx, dy, normal, 0.5, 1000.0, growth) : paved_at(file_color, place, dx, dy, normal), place, 0.5);
}
