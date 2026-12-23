#pragma once

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "canvas.h"

// Draws shapes on a plane: the picture itself, the glass of a HUD in front of the pilot, or a panel in the cockpit.
// x goes to the right and y up. All angles are radians clockwise from 12 o'clock, as on dials.
// Lines and text are above everything that is filled, whatever was drawn first, until canvas_hud_layer_begin().
struct HudPen {
	Canvas* canvas;
	glm::mat3 to_clip; // (x, y, 1) on the plane -> (x, y, w) of clip space
	glm::vec4 color;
};

// The plane is the picture: 0 is its middle, and 1 is its upper edge.
HudPen hud_pen_on_picture(World& world, const glm::vec4& color, float scale = 1);

// The layout of the HUD is so wide, a narrower picture has a smaller one: scale for hud_pen_on_picture().
float hud_layout_scale(const World& world);

// The plane is in the world, all relative to the camera. right and up: vectors for a unit of the plane.
HudPen hud_pen_in_world(World& world, const glm::vec4& color, const glm::vec3& origin, const glm::vec3& right, const glm::vec3& up);

void pen_line(const HudPen& self, glm::vec2 a, glm::vec2 b);
void pen_rect(const HudPen& self, glm::vec2 min, glm::vec2 max);
void pen_arc(const HudPen& self, glm::vec2 center, float radius, float from = 0, float to = RADIANS_MAX);

void pen_fill_triangle(const HudPen& self, glm::vec2 a, glm::vec2 b, glm::vec2 c);
void pen_fill_rect(const HudPen& self, glm::vec2 min, glm::vec2 max);
// a part of a disc, or of a ring if radius_inner isn't 0
void pen_fill_arc(const HudPen& self, glm::vec2 center, float radius, float from = 0, float to = RADIANS_MAX, float radius_inner = 0);

// an arrow around a point, 0 is up
void pen_pointer(const HudPen& self, glm::vec2 center, float radius, float angle);

enum class PenAlign { LEFT, CENTER, RIGHT };
// p: on the base line. height: of capital letters
void pen_text(const HudPen& self, mu::StrView text, glm::vec2 p, float height, PenAlign align = PenAlign::LEFT);
float pen_text_width(mu::StrView text, float height);
// Above all that was drawn before, in a box that hides that. darkness: of the box, 0..1
void pen_label(const HudPen& self, mu::StrView text, glm::vec2 p, float height, PenAlign align = PenAlign::LEFT, float darkness = 0.6f);

// a pen of another color
HudPen pen_with(const HudPen& self, const glm::vec4& color);

// that far from the center, to that direction
inline glm::vec2 on_dial(glm::vec2 center, float radius, float angle) {
	return center + radius * glm::vec2{std::sin(angle), std::cos(angle)};
}
