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
