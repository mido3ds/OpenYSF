#include "hud_pen.h"

#include "stroke_font.h"
#include "world.h"

constexpr float W_MIN = 1e-3f; // nearer to the eye there is nothing to see

HudPen hud_pen_on_picture(World& world, const glm::vec4& color, float scale) {
	glm::mat3 to_clip(1);
	to_clip[0][0] = scale / world.projection.aspect;
	to_clip[1][1] = scale;
	return HudPen { &world.canvas, to_clip, color };
}

float hud_layout_scale(const World& world) {
	constexpr float WIDTH = 1.27f;
	return std::min(world.projection.aspect / WIDTH, 1.0f);
}

HudPen hud_pen_in_world(World& world, const glm::vec4& color, const glm::vec3& origin, const glm::vec3& right, const glm::vec3& up) {
	glm::mat3 to_clip;
	const glm::vec4 columns[] {{right, 0}, {up, 0}, {origin, 1}};
	for (int i = 0; i < 3; i++) {
		const auto clip = world.mats.projection_rotation * columns[i];
		to_clip[i] = {clip.x, clip.y, clip.w};
	}
	return HudPen { &world.canvas, to_clip, color };
}

HudPen pen_with(const HudPen& self, const glm::vec4& color) {
	return HudPen { self.canvas, self.to_clip, color };
}

static glm::vec2 _on_picture(const glm::vec3& clip) {
	return glm::vec2(clip) / clip.z * 0.5f + 0.5f;
}

void pen_line(const HudPen& self, glm::vec2 a, glm::vec2 b) {
	auto from = self.to_clip * glm::vec3{a, 1}, to = self.to_clip * glm::vec3{b, 1};
	if (from.z < W_MIN && to.z < W_MIN) {
		return;
	}
	if (from.z < W_MIN) {
		from = glm::mix(from, to, (W_MIN - from.z) / (to.z - from.z));
	} else if (to.z < W_MIN) {
		to = glm::mix(to, from, (W_MIN - to.z) / (from.z - to.z));
	}
	canvas_add(*self.canvas, canvas::hud::Line { .p0 = _on_picture(from), .p1 = _on_picture(to), .color = self.color });
}

void pen_rect(const HudPen& self, glm::vec2 min, glm::vec2 max) {
	const glm::vec2 corners[] {min, {max.x, min.y}, max, {min.x, max.y}};
	for (int i = 0; i < 4; i++) {
		pen_line(self, corners[i], corners[(i+1) % 4]);
	}
}

static int _segments(float from, float to) {
	constexpr float SEGMENT = RADIANS_MAX / 36;
	return clamp(int(std::ceil((to - from) / SEGMENT)), 1, 72);
}

void pen_arc(const HudPen& self, glm::vec2 center, float radius, float from, float to) {
	const int segments = _segments(from, to);
	for (int i = 0; i < segments; i++) {
		pen_line(self, on_dial(center, radius, glm::mix(from, to, (float) i / segments)),
			on_dial(center, radius, glm::mix(from, to, (i+1.0f) / segments)));
	}
}

void pen_pointer(const HudPen& self, glm::vec2 center, float radius, float angle) {
	const auto tip = on_dial(center, radius, angle);
	pen_line(self, on_dial(center, -radius, angle), tip);
	pen_line(self, tip, on_dial(center, 0.5f * radius, angle + 0.6f));
	pen_line(self, tip, on_dial(center, 0.5f * radius, angle - 0.6f));
}

// shortcut: not drawn at all if a corner is behind the eye, clip it when somebody can get so near to a panel
void pen_fill_triangle(const HudPen& self, glm::vec2 a, glm::vec2 b, glm::vec2 c) {
	glm::vec2 corners[3];
	int i = 0;
	for (const auto& p : {a, b, c}) {
		const auto clip = self.to_clip * glm::vec3{p, 1};
		if (clip.z < W_MIN) {
			return;
		}
		corners[i++] = _on_picture(clip);
	}
	canvas_add(*self.canvas, canvas::hud::FilledTriangle { corners[0], corners[1], corners[2], self.color });
}

void pen_fill_rect(const HudPen& self, glm::vec2 min, glm::vec2 max) {
	pen_fill_triangle(self, min, {max.x, min.y}, max);
	pen_fill_triangle(self, min, max, {min.x, max.y});
}

void pen_fill_arc(const HudPen& self, glm::vec2 center, float radius, float from, float to, float radius_inner) {
	const int segments = _segments(from, to);
	for (int i = 0; i < segments; i++) {
		const float a = glm::mix(from, to, (float) i / segments), b = glm::mix(from, to, (i+1.0f) / segments);
		pen_fill_triangle(self, on_dial(center, radius_inner, a), on_dial(center, radius, a), on_dial(center, radius, b));
		if (radius_inner > 0) {
			pen_fill_triangle(self, on_dial(center, radius_inner, a), on_dial(center, radius, b), on_dial(center, radius_inner, b));
		}
	}
}

float pen_text_width(mu::StrView text, float height) {
	return text.empty() ? 0 : height * ((text.size() - 1) * STROKE_FONT_ADVANCE + STROKE_FONT_WIDTH);
}

void pen_text(const HudPen& self, mu::StrView text, glm::vec2 p, float height, PenAlign align) {
	if (align != PenAlign::LEFT) {
		p.x -= pen_text_width(text, height) * (align == PenAlign::CENTER ? 0.5f : 1);
	}
	// so small that the perspective doesn't change inside of it
	const auto corner = self.to_clip * glm::vec3{p, 1};
	const auto right = self.to_clip * glm::vec3{p.x + height, p.y, 1}, up = self.to_clip * glm::vec3{p.x, p.y + height, 1};
	if (corner.z < W_MIN || right.z < W_MIN || up.z < W_MIN) {
		return;
	}
	const auto origin = _on_picture(corner);
	canvas_add(*self.canvas, canvas::hud::StrokeText {
		.text = mu::Str(text, mu::memory::tmp()),
		.p = origin,
		.right = _on_picture(right) - origin,
		.up = _on_picture(up) - origin,
		.color = self.color,
	});
}

void pen_label(const HudPen& self, mu::StrView text, glm::vec2 p, float height, PenAlign align, float darkness) {
	const float width = pen_text_width(text, height), margin = height * 0.3f;
	p.x -= width * (align == PenAlign::CENTER ? 0.5f : align == PenAlign::RIGHT ? 1 : 0);
	canvas_hud_layer_begin(*self.canvas);
	pen_fill_rect(pen_with(self, {0, 0, 0, darkness * self.color.a}), p - margin, p + glm::vec2{width, height} + margin);
	pen_text(self, text, p, height);
}
