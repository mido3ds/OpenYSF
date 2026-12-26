// What years of flying leave on painted metal: panels, dirt that the air blows back, soot behind exhausts and guns. All of it follows from
// the place in the model, so it's the same wherever faces and meshes end. What is smaller than a pixel fades to its average.

const ivec2 PAINT_PERIOD = ivec2(4096);

float paint_random(float cell, float row, int seed) {
	return random(ivec2(int(cell), int(row)), PAINT_PERIOD, seed);
}

// Panels between lines across one axis, all of another size: where the one before `at` and the one after it are, and which panel it is
vec3 paint_panel(float at, float size, float row, int seed) {
	float cell = floor(at / size);
	float line = (cell + 0.5 * paint_random(cell, row, seed)) * size;
	return at < line ? vec3((cell - 1.0 + 0.5 * paint_random(cell - 1.0, row, seed)) * size, line, cell - 1.0)
		: vec3(line, (cell + 1.0 + 0.5 * paint_random(cell + 1.0, row, seed)) * size, cell);
}

// How much of the pixel the nearer line covers. along: metres across that axis for one metre on the surface, pixel: metres of the axis in a pixel
float paint_line(float at, vec3 panel, float along, float pixel) {
	float width = 0.01 * along, shown_width = max(width, pixel);
	float away = min(at - panel.x, panel.y - at);
	return clamp((0.5 * (shown_width + pixel) - away) / pixel, 0.0, 1.0) * width / shown_width;
}

float paint_noise(vec3 at, int seed) {
	float layer = floor(at.z);
	vec2 step_aside = vec2(37.0, 17.0);
	return mix(noise(at.xy + layer * step_aside, PAINT_PERIOD, seed), noise(at.xy + (layer + 1.0) * step_aside, PAINT_PERIOD, seed), smoothstep(0.0, 1.0, at.z - layer));
}

void paint_age(inout vec3 albedo, inout float gloss) {
	if (paint.panel == 0.0) {
		return;
	}
	// both sides of an aircraft are the same
	vec3 p = vec3(abs(at_rest.x), at_rest.yz), facing = abs(normalize(normal_in_mesh));
	vec3 pixel = max(sqrt(dFdx(at_rest) * dFdx(at_rest) + dFdy(at_rest) * dFdy(at_rest)), vec3(1e-5));
	vec3 along = sqrt(max(1.0 - facing * facing, 0.0));
	float texel = max(pixel.x, max(pixel.y, pixel.z)), left = 1.0 - smoothstep(0.1, 0.5, texel / paint.panel);

	// frames go around the body and across the wings, and between two of them other lines go from one to the other
	vec3 frame_panel = paint_panel(p.z, paint.panel, 0.0, 1);
	float goes_down = smoothstep(-0.12, 0.12, facing.x - facing.y), not_ahead = smoothstep(0.2, 0.45, along.z);
	vec3 side_panel = paint_panel(p.y, paint.panel * 0.8, frame_panel.z, 2), top_panel = paint_panel(p.x, paint.panel * 1.1, frame_panel.z, 3);
	float lines = max(paint_line(p.z, frame_panel, along.z, pixel.z), max(paint_line(p.y, side_panel, along.y, pixel.y) * goes_down,
		paint_line(p.x, top_panel, along.x, pixel.x) * (1.0 - goes_down))) * not_ahead;
	float tint = mix(paint_random(top_panel.z, frame_panel.z, 4), paint_random(side_panel.z, frame_panel.z, 5), goes_down) - 0.5;

	// Dirt gathers behind the lines and the air draws it out to streaks. They are narrow, so they are the first to go far away
	float streaks = mix(0.5, noise(p.xy / 0.05 + 2048.0, PAINT_PERIOD, 6), 1.0 - smoothstep(0.01, 0.04, max(pixel.x, pixel.y)));
	float behind = (frame_panel.y - p.z) / paint.panel;
	float dirt = 0.6 * streaks * exp(-3.0 * behind) + 0.4 * noise(vec2(p.x + p.y, 0.3 * p.z) / (1.3 * paint.panel) + 2048.0, PAINT_PERIOD, 7);
	dirt *= paint.dirt;

	float soot = 0.0;
	for (int i = 0; i < int(paint.soot_count); i++) {
		vec3 way = (at_rest - paint.soot[i].xyz) / paint.soot[i].w;
		float back = max(-way.z, 0.0);
		float here = 1.0 - smoothstep(0.7, 1.7, length(way.xy) / (1.0 + 0.1 * back));
		soot = max(soot, here * (way.z < 0.0 ? exp(-0.1 * back) : 1.0 - smoothstep(0.0, 1.5, way.z)));
	}
	soot *= 0.6 + 0.8 * (streaks - 0.5);

	albedo *= (1.0 + 0.1 * tint * left * not_ahead) * (1.0 - 0.45 * lines * left);
	albedo = mix(albedo, albedo * vec3(0.62, 0.58, 0.52), 0.45 * dirt);
	albedo = mix(albedo, vec3(0.012), soot);
	gloss *= (1.0 - 0.4 * dirt) * (1.0 - soot);
}

struct Hole {
	vec3 way;          // from its middle, as parts of its size
	float torn;        // how far that is with a rough edge, up to 0.6 nothing is left
	float rough, fine; // of the edge, 0 on average
};

// Metres in a pixel. Ask before any `if` that only some pixels go into, a GPU compares neighbours for it
float paint_texel() {
	return max(length(dFdx(at_rest)), length(dFdy(at_rest)));
}

// false if it's far away
bool paint_hole(int i, float texel, out Hole hole) {
	const mat3 ASKEW = mat3(0.36, 0.48, -0.8, -0.8, 0.6, 0.0, 0.48, 0.64, 0.6); // or the squares of the noise lie along the wing
	float size = paint.holes[i].w;
	vec3 way = (at_rest - paint.holes[i].xyz) / size;
	if (max(abs(way.x), abs(way.y)) > 2.5 || way.z > 2.5 || way.z < -7.0) {
		return false;
	}
	texel /= size;
	vec3 at = ASKEW * way + 2048.0;
	float rough = (paint_noise(at * 2.3, 10 + i) - 0.5) * (1.0 - smoothstep(0.1, 0.5, texel));
	float fine = (paint_noise(at * 9.0, 20 + i) - 0.5) * (1.0 - smoothstep(0.03, 0.12, texel));
	hole = Hole(way, length(way) + 0.8 * rough + 0.35 * fine, rough, fine);
	return true;
}

// Where it was hit something is torn away
bool paint_is_torn() {
	Hole hole;
	float texel = paint_texel();
	bool is_torn = false;
	for (int i = 0; i < int(paint.holes_count); i++) {
		is_torn = is_torn || (paint_hole(i, texel, hole) && (hole.torn < 0.6 || (hole.fine > 0.3 && hole.torn < 1.2)));
	}
	return is_torn;
}

// Around that the metal is bare, and the air has drawn soot back over the paint
void paint_hurt(inout vec3 albedo, inout float gloss) {
	Hole hole;
	float texel = paint_texel();
	for (int i = 0; i < int(paint.holes_count); i++) {
		if (!paint_hole(i, texel, hole)) {
			continue;
		}
		vec3 way = hole.way;
		float back = max(-way.z, 0.0);
		float soot = 1.0 - smoothstep(0.6, 2.0, length(vec3(way.xy / (1.0 + 0.15 * back), way.z < 0.0 ? 0.3 * back : way.z)) + 0.6 * hole.rough + 0.5 * hole.fine);
		albedo = mix(albedo, vec3(0.015), 0.92 * soot);
		gloss *= 1.0 - soot;
		float bare = (1.0 - smoothstep(0.65, 0.95, hole.torn)) * smoothstep(-0.25, 0.05, hole.fine);
		albedo = mix(albedo, vec3(0.3) * look.brightness, bare);
		gloss = look.brightness < 1.0 ? 0.0 : max(gloss, bare); // that of a wreck is burnt too
		// Through the hole one sees the inside of the other wall, which is dark. The faces of many wings look the wrong way, so that alone doesn't tell.
		vec3 look = normalize(at_rest - paint.eye);
		float behind = dot(way, look), aside = length(way - behind * look);
		if (!gl_FrontFacing && aside < min(0.5 * behind, 1.2)) {
			albedo = vec3(0.02);
			gloss = 0.0;
		}
	}
}
