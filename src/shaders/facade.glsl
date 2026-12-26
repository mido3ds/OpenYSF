// Windows, doors and gates on the walls of buildings, where facade.cpp has found place for them. world.glsl and patterns.glsl come before it.

struct Facade {
	vec3 wall, inside;   // albedo of what is between the windows, and of what is behind them
	vec3 lamp;           // color of the lit ones by night, for the eye
	float opening, lit;  // how much of the pixel is a window, and how much of that is lit
};

// How much of a pixel is between two places of a cell, along one axis. Cells repeat, and this is the exact mean for a pixel of any size, so far
// away nothing flickers
float between(float at, float pixel, float from, float to) {
	vec2 ends = fract(at) + vec2(-0.5, 0.5) * pixel;
	vec2 sum = floor(ends) * (to - from) + clamp(fract(ends) - from, 0.0, to - from);
	return clamp((sum.y - sum.x) / pixel, 0.0, 1.0);
}

// same for a rectangle, in metres from the middle of the bottom of the cell
float rectangle(vec2 at, vec2 pixel, float half_width, float bottom, float top) {
	const vec2 CELL = vec2(FACADE_CELL, FACADE_STOREY);
	return between(at.x, pixel.x, 0.5 - half_width / CELL.x, 0.5 + half_width / CELL.x) * between(at.y, pixel.y, bottom / CELL.y, top / CELL.y);
}

// What each window has of its own: is it lit, how warm that light is, how bright its blind is. The mean of those in the pixel, and where a
// pixel is as big as a cell that of all
vec3 own_of_windows(vec2 uv, vec2 pixel, float lit_share) {
	vec2 last = floor(uv + 0.5 * pixel), share = clamp((uv + 0.5 * pixel - last) / pixel, 0.0, 1.0); // of the cells at the right and above
	vec3 sum = vec3(0.0);
	for (int i = 0; i < 4; i++) {
		ivec2 back = ivec2(i & 1, i >> 1), cell = ivec2(last) - back;
		float part = (back.x == 0 ? share.x : 1.0 - share.x) * (back.y == 0 ? share.y : 1.0 - share.y);
		if (part > 0.0) {
			float some = random(cell, ivec2(4096), 1), other = random(cell, ivec2(4096), 2);
			sum += part * vec3(step(some, lit_share), other, step(other, 0.2) * (0.5 + some));
		}
	}
	return mix(sum, vec3(lit_share, 0.5, 0.2), smoothstep(0.5, 1.0, max(pixel.x, pixel.y)));
}

Facade facade_at(vec2 uv, vec3 albedo) {
	Facade self = Facade(albedo, vec3(0.0), vec3(0.0), 0.0, 0.0);
	vec2 pixel = max(fwidth(uv), vec2(1e-4));
	int kind = int(uv.y / FACADE_ROWS);
	if (kind == 0) {
		return self;
	}
	const vec3 METAL = vec3(0.36, 0.37, 0.38);
	vec3 frame_color = kind == FACADE_GLASS ? METAL : min(albedo * 1.25, vec3(0.8));
	float all, bars, rim = 0.0, lit_share = 0.35; // window, what of it is a frame, and the frame around it
	if (kind == FACADE_WINDOWS) {
		all = rectangle(uv, pixel, 0.72, 0.95, 2.45);
		bars = rectangle(uv, pixel, 0.035, 0.95, 2.45);
		rim = rectangle(uv, pixel, 0.84, 0.83, 2.57) - all;
	} else if (kind == FACADE_OFFICES) {
		all = rectangle(uv, pixel, 1.5, 0.95, 2.75);
		bars = rectangle(uv, pixel, 0.05, 0.95, 2.75) + rectangle(uv + vec2(0.5, 0.0), pixel, 0.12, 0.95, 2.75);
	} else if (kind == FACADE_GLASS) {
		all = 1.0;
		bars = rectangle(uv, pixel, 0.03, 0.35, 3.2) + rectangle(uv + vec2(0.5, 0.0), pixel, 0.06, 0.35, 3.2) + rectangle(uv, pixel, 1.5, 0.0, 0.35);
	} else if (kind == FACADE_HALL) {
		all = rectangle(uv, pixel, 1.35, 1.1, 2.3);
		bars = rectangle(uv, pixel, 0.04, 1.1, 2.3) + rectangle(uv + vec2(0.225, 0.0), pixel, 0.04, 1.1, 2.3) + rectangle(uv - vec2(0.225, 0.0), pixel, 0.04, 1.1, 2.3);
		lit_share = 0.2;
	} else if (kind == FACADE_ENTRANCE) {
		all = rectangle(uv, pixel, 1.0, 0.05, 2.4);
		bars = rectangle(uv, pixel, 0.05, 0.05, 2.4);
		rim = rectangle(uv, pixel, 1.15, 0.0, 2.55) - all;
		lit_share = 1.0;
	} else { // sliding panels of two cells, with a row of panes that nobody can reach
		float seam = between(uv.x * 0.5, pixel.x * 0.5, 0.0, 0.015), ribs = between(uv.x * 6.0, pixel.x * 6.0, 0.0, 0.5);
		float up = uv.y - float(kind) * FACADE_ROWS, row = clamp((min(up + 0.5 * pixel.y, 3.0) - max(up - 0.5 * pixel.y, 2.0)) / pixel.y, 0.0, 1.0);
		all = row * between(uv.x, pixel.x, 0.1, 0.9) * between(up, min(pixel.y, 1.0), 0.25, 0.6);
		bars = row * between(uv.x, pixel.x, 0.485, 0.515) * between(up, min(pixel.y, 1.0), 0.25, 0.6);
		self.wall = METAL * (1.0 - 0.75 * seam) * (0.94 + 0.12 * ribs);
		lit_share = 0.1;
	}
	self.opening = max(all - bars, 0.0);
	self.wall = mix(self.wall, frame_color, 0.8 * clamp((rim + min(bars, all)) / max(1.0 - self.opening, 0.01), 0.0, 1.0));

	vec3 own = own_of_windows(uv, pixel, lit_share);
	self.lit = own.x * smoothstep(-0.06, 0.06, frame.sun_dir.y);
	self.lamp = shown(mix(vec3(0.95, 0.55, 0.22), vec3(0.9, 0.8, 0.6), own.y) * (0.6 + 0.4 * own.y)); // about as those of houses.frag
	self.inside = kind == FACADE_GLASS ? 0.12 * albedo : vec3(0.015 + 0.2 * own.z); // what the file has as glass keeps some of its color
	return self;
}

// Color of the pixel, for the eye. wall: that of the wall alone. Each part is made for the eye before they are mixed, as the samples of an
// edge are, so a building doesn't get brighter where its windows are too small to see. Alpha: see glow.h
vec4 facade_over(Facade self, vec3 wall, vec3 place, vec3 facing, float sun, float brightness) {
	vec3 light = self.inside * brightness * light_with(place, facing, sun);
	if (brightness == 1.0) { // no glass and no lamps in a wreck
		light += 3.0 * mirrored_by(place, facing, sun, 0.12); // two panes have four sides, and it's about one
	}
	vec3 window = shown(through_air(light, place));
	float lit = brightness == 1.0 ? self.lit : 0.0;
	if (lit > 0.0) {
		window = mix(window, shining_through_air(self.lamp, place), lit);
	}
	return vec4(mix(wall, window, self.opening), 1.0 - WINDOW_GLOW * lit * self.opening);
}
