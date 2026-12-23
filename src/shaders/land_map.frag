// A level of the map: what the file has there, with bent coasts. See land_map.h
#include "uniforms.h"
#include "terrain.h"
#include "nature.h"

layout(std140, set = 3, binding = 0) uniform Look_ { LandMapLook look; };
layout(set = 2, binding = 0) uniform sampler2D file; // color of the land, multiplied by how much of it is land
layout(set = 2, binding = 1) uniform sampler2D shallow;
layout(set = 2, binding = 2) uniform sampler2D cells; // LandMap::Cell

layout(location = 0) out vec4 out_color;

// How much land there is in a square of some texels, without seams between them: https://en.wikipedia.org/wiki/Bicubic_interpolation of
// B-splines, by four samples as in GPU Gems 2, chapter 20
float land_around(vec2 uv, float lod) {
	vec2 size = vec2(textureSize(file, int(lod))), at = uv * size - 0.5, cell = floor(at), f = at - cell;
	vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
	vec2 w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;
	vec2 low = (cell - 0.5 + w1 / (w0 + w1)) / size, high = (cell + 1.5 + w3 / (w2 + w3)) / size, part = w2 + w3;
	return mix(mix(textureLod(file, low, lod).a, textureLod(file, vec2(high.x, low.y), lod).a, part.x),
		mix(textureLod(file, vec2(low.x, high.y), lod).a, textureLod(file, high, lod).a, part.x), part.y);
}

// Metres to the coast, negative in the sea. How much land there is in squares of growing size says it.
float distance_to_coast(vec2 uv, float texel) {
	float land = textureLod(file, uv, 0.0).a, found = land > 0.5 ? 1000.0 : -1000.0;
	for (float width = 1024.0; width >= 4.0 && width >= texel; width *= 0.5) {
		float part = land_around(uv, log2(width / texel));
		float here = (part - 0.5) * width * 1.5; // the square is wider, but has less at its sides
		found = mix(found, here, clamp(6.0 * part * (1.0 - part), 0.0, 1.0));
		found = part < 0.002 ? min(found, -width) : part > 0.998 ? max(found, width) : found;
	}
	return found;
}

void main() {
	float texel = look.size / float(textureSize(file, 0).x) * (look.size_in_file / look.size); // metres
	vec2 place = look.center + (gl_FragCoord.xy * texel - 0.5 * look.size);
	vec2 in_file = place + coast_bend(place) * textureLod(cells, (place - look.cells_corner) / look.cells_size, 0.0).r;
	vec2 uv = (in_file - look.center) / look.size_in_file + 0.5;

	if (look.kind == 0.0) {
		// where there is water the color of the next land, else beaches would be blue
		vec4 color = vec4(0.0);
		for (float lod = 0.0; lod < 10.0; lod += 1.5) {
			color += (1.0 - min(color.a, 1.0)) * textureLod(file, uv, lod);
		}
		out_color = vec4(color.rgb / max(color.a, 0.001), textureLod(shallow, uv, 0.0).r);
	} else {
		float metres = distance_to_coast(uv, texel);
		vec4 cell = textureLod(cells, (in_file - look.cells_corner) / look.cells_size, 0.0);
		vec2 growth = growth_at(place, cell.g, cell.b);
		float open = 1.0 - textureLod(file, uv, log2(3000.0 / texel)).a;
		out_color = vec4(textureLod(file, uv, 0.0).a, 0.5 + 0.5 * sign(metres) * sqrt(min(abs(metres) / 256.0, 1.0)), open, 0.5 + 0.5 * (growth.x - growth.y));
	}
}
