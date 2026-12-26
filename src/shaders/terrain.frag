// refined cells of a terrain
#include "land.glsl"

layout(location = 0) in vec3 place;
layout(location = 1) in vec2 at; // in cells
layout(location = 2) in float y;

TEXTURE(4) sampler2D normals;
TEXTURE(5) sampler2D colors;
TEXTURE(6) sampler2D picture;
TEXTURE(7) sampler2D near_normals; // see TerrainWindow

UNIFORMS(1, TerrainFaces, look);

layout(location = 0) out vec4 out_color;

void main() {
	vec2 cells = vec2(textureSize(colors, 0) - 1), texels = vec2(textureSize(normals, 0));
	vec4 bumps = texture(normals, (at / cells * (texels - 1.0) + 0.5) / texels);
	if (look.near_quads != 0.0) {
		vec4 finer = texture(near_normals, (at * look.near_quads + 0.5) / vec2(textureSize(near_normals, 0)));
		bumps = mix(finer, bumps, smoothstep(0.8, 1.0, length(place.xz) / look.near_end));
	}
	vec3 normal = vec3(bumps.x * 2.0 - 1.0, 0.0, bumps.y * 2.0 - 1.0);
	normal.y = -sqrt(max(1.0 - dot(normal, normal), 0.01));
	normal = normalize(mat3(look.turn) * normal);

	vec3 color = texture(colors, (at + 0.5) / (cells + 1.0)).rgb;
	if (look.gradient_bottom_y != look.gradient_top_y) {
		float part = (y - look.gradient_bottom_y) / (look.gradient_top_y - look.gradient_bottom_y);
		color = mix(look.gradient_bottom_color, look.gradient_top_color, clamp(part, 0.0, 1.0));
	}
	vec3 light, dx = dFdx(place), dy = dFdy(place);
	if (look.has_picture != 0.0) {
		light = linear(color * texture(picture, at / cells).rgb) * light_on(place, normal, true);
	} else {
		MapPoint map = map_at(place, max(length(dx.xz), length(dy.xz)));
		float shore = frame.camera_pos.y + place.y > -12.0 ? max(map.shore, 0.0) : 1000.0;
		light = land_light(land_at(color, place, dx, dy, normal, bumps.z, shore, map.growth), place, bumps.z);
	}
#ifdef WEB
	if (place.y + frame.camera_pos.y > 0.05) { // WebGL 2 has no gl_ClipDistance
		discard;
	}
#endif
	out_color = vec4(shown(through_air(light, place)), 1.0);
}
