#pragma once

#include <cstdint>

#include <glad/glad.h>
#include <SDL.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/vec2.hpp>
#include <glm/mat4x4.hpp>
#include <glm/mat3x3.hpp>

#include <mu/utils.h>

#include "graphics.h"
#include "math.h"

struct World;
struct Mesh;

// Clouds between two altitudes in metres above y=0, from weather to rendering: put them in Environment::clouds.
struct CloudLayer {
	float coverage; // of the sky, 0..1, nobody sees anything inside an overcast one (1)
	float bottom, top;
};
constexpr float CLOUDS_OVERCAST = 0.9f; // coverage from which on a layer has no holes, else it consists of single clouds

namespace canvas {
	// all state of loaded glyph using FreeType
	// https://learnopengl.com/img/in-practice/glyph_offset.png
	struct Glyph {
		glm::vec2 uv_min, uv_max; // in the texture of all the glyphs
		glm::ivec2 size;
		// Offset from baseline to left/top of glyph
		glm::ivec2 bearing;
		// horizontal offset to advance to next glyph
		uint32_t advance;
	};

	// text for debugging, rendered in imgui overlay window
	struct TextOverlay {
		mu::Str text;
	};

	// light of an aircraft or a ground object
	struct ZLPoint {
		glm::vec3 center; // around the camera
		glm::vec3 color;
	};

	// lights of a scenery that are in the GPU already
	struct Lights {
		GLuint vao;
		size_t buf_len;
		glm::mat4 projection_view_model;
	};

	// text that always faces camera
	struct Text {
		mu::Str text;
		glm::vec3 p; // world coords, left-bottom corner
		float scale;
		glm::vec4 color;
	};

	struct Axis {
		glm::mat4 transformation;
	};

	struct Line {
		// world coordinates
		glm::vec3 p0, p1;
		glm::vec4 color;
	};

	struct Box {
		glm::vec3 translation, scale, color;
	};

	struct Mesh {
		GLuint vao;
		size_t buf_len;
		glm::mat4 projection_view_model;
		glm::mat3 model_normal;

		GLuint texture_id = 0; // 0 -> none
		float brightness = 1;  // of its color, less if it's burnt
	};

	// drawn after all that isn't transparent, the farthest first
	struct TransparentFace {
		GLuint vao;
		size_t first, buf_len;
		glm::mat4 projection_view_model;
		glm::mat3 model_normal;
		float brightness = 1;
		float distance; // to the camera
	};

	// what falls on the ground, the model is flattened by its matrix already
	struct Shadow {
		GLuint vao;
		size_t buf_len;
		glm::mat4 projection_view_model;
		float strength; // 0..1, 1 is black
	};

	// What smoke, fire, trails and clouds consist of: a quadrilateral that whoever adds it turns to the camera.
	struct Sprite {
		struct Vertex {
			glm::vec3 position; // around the camera
			glm::vec4 color;
			glm::vec3 uv;       // x, y and SPRITE_* picture
			float glow;         // 0 -> covers what is behind and the sun lights it, 1 -> shines and covers nothing
		} vertices[4]; // left and right, then left and right of the other end
		float distance; // to the camera
	};

	// landing light of an aircraft
	struct Spot {
		glm::vec3 position, direction; // around the camera
	};

	struct GradientMesh {
		GLuint vao;
		size_t buf_len;
		glm::mat4 projection_view_model;
		glm::mat3 model_normal;

		float gradient_bottom_y, gradient_top_y;
		glm::vec3 gradient_bottom_color, gradient_top_color;
	};

	struct Ground {
		glm::vec3 color;
		bool specular; // mirrors the sun
	};

	// 2d picture rendered on ground
	struct GndPic {
		glm::mat4 projection_view_model;
		glm::mat4 model;
		bool on_terrain; // above y=0, otherwise terrain covers it

		// points, lines, line segments or triangles
		struct Primitive {
			GLuint vao;
			size_t buf_len;
			GLenum gl_primitive_type;

			glm::vec3 color;
			bool gradient_enabled;
			glm::vec3 gradient_color2;
			bool specular;

			GLuint texture_id = 0; // 0 -> none
		};

		mu::Vec<Primitive> list_primitives;

		// Lies on a terrain, which is drawn later and mustn't cover it, but mountains in front of it do.
		// The others lie on the endless ground, and have to be added first.
		bool is_elevated = false;
	};

	// heads up display, 2d shapes that sticks to window
	// all positions are in [0,1] range
	namespace hud {
		struct Text {
			mu::Str text;
			glm::vec2 p; // left-bottom corner
			float scale;
			glm::vec4 color;
		};

		// Letters made of lines, for any size and direction, see stroke_font.h.
		struct StrokeText {
			mu::Str text;
			glm::vec2 p;         // left end of the base line
			glm::vec2 right, up; // as long as the letters are high
			glm::vec4 color;
		};

		// how many of each were there when it began
		struct Layer {
			size_t circles, lines, line_strips, filled_arcs, filled_triangles, texts;
		};

		struct Circle {
			glm::vec2 center;
			float radius;
			glm::vec4 color;
		};

		struct Line {
			glm::vec2 p0, p1;
			glm::vec4 color;
		};

		struct LineStrip {
			glm::vec4 color;
			mu::Vec<glm::vec2> points;
		};

		struct FilledArc {
			glm::vec2 center;
			float radius;
			float start_angle, end_angle;
			glm::vec4 color;
		};

		struct FilledTriangle {
			glm::vec2 p0, p1, p2;
			glm::vec4 color;
		};
	}

	// Light and air of a frame. fog_density: what is d metres away keeps exp(-(d*fog_density)^2) of its color, and
	// has haze_color for the rest.
	struct Atmosphere {
		glm::vec3 sky_color, haze_color;
		glm::vec3 ambient, sunlight; // a surface that faces the sun gets both
		glm::vec3 sun_dir;           // to the sun, or the moon
		float haze_density, fog_density; // of the sky, and of all below it, which is 0 without fog
		float shadow_strength;
	};

	struct Vector {
		mu::Str label;
		glm::vec3 p, dir;
		float len;
		glm::vec4 color;
	};
}

// Pictures of sprites. Some have variants, any number from the first one on that is less than the count.
constexpr int SPRITE_SMOKE = 0, SPRITE_SMOKE_COUNT = 8;
constexpr int SPRITE_FIRE  = 8, SPRITE_FIRE_COUNT = 5;
constexpr int SPRITE_GLOW  = 13; // round light
constexpr int SPRITE_TRAIL = 14; // x goes from one edge of the trail to the other, y along it and repeats after 1
constexpr int SPRITE_COUNT = 15;

constexpr int SPOTS_MAX = 4; // same as in GLSL_WORLD_FUNCTIONS

struct Canvas {
	mu::memory::Arena arena;

	// Everything is drawn here and copied to the window (or the framebuffer of a headless game) by canvas_resolve(),
	// so anti-aliasing can change at any time.
	struct {
		GLuint framebuffer, color, depth;
		glm::ivec2 size;
		glm::ivec2 view_size; // of what is drawn now, the whole picture or the sub window
		int samples;
		GLint output; // framebuffer of the window
	} target;

	canvas::Atmosphere atmosphere;
	GLuint white_texture; // for what has no texture, because samplers without one are an error on macOS

	struct {
		GLProgram program;

		mu::Vec<canvas::Mesh> list_scenery; // drawn before shadows, so that they fall on it
		mu::Vec<canvas::Mesh> list_regular;
		mu::Vec<canvas::GradientMesh> list_gradient;
		mu::Vec<canvas::Mesh> list_cockpit;
		mu::Vec<canvas::TransparentFace> list_transparent;
	} meshes;

	struct {
		GLProgram program;
		GLBuf gl_buf;
		GLuint texture; // array of the SPRITE_* pictures

		mu::Vec<canvas::Sprite> list;
	} sprites;

	mu::Vec<canvas::Spot> list_spots; // only the first SPOTS_MAX shine

	struct {
		GLProgram program;

		mu::Vec<canvas::Shadow> list;
	} shadows;

	// sky and ground, both are endless
	struct {
		GLProgram program;
		GLBuf gl_buf; // covers the picture
		GLuint tile_texture;

		// we currently only render last ground in loaded fields
		canvas::Ground last_gnd;
	} ground;

	struct {
		GLProgram program;
	} clouds;

	struct {
		GLProgram program;

		mu::Vec<canvas::GndPic> list;
	} gnd_pics;

	struct {
		GLProgram program;
		GLBuf gl_buf;

		mu::Vec<canvas::ZLPoint> list;
		mu::Vec<canvas::Lights> list_lights;
	} zlpoints;

	struct {
		GLfloat line_width = 5.0f; // pixels
		bool on_top = true;

		mu::Vec<canvas::Axis> list;
	} axes;

	struct {
		GLProgram program;
		GLBuf gl_buf;
		GLuint texture;

		mu::Arr<canvas::Glyph, 128> glyphs;

		mu::Vec<canvas::Text> list_world;
		mu::Vec<canvas::hud::Text> list_hud;
	} text;

	// lines, and all other shapes of one color
	struct {
		GLProgram program;
		GLBuf gl_buf;
		GLfloat line_width = 2.0f; // pixels

		mu::Vec<canvas::Line> list;
	} lines;

	struct {
		mu::Vec<canvas::hud::Circle> list_circles;
		mu::Vec<canvas::hud::Line> list_lines;
		mu::Vec<canvas::hud::LineStrip> list_line_strips;
		mu::Vec<canvas::hud::FilledArc> list_filled_arcs;
		mu::Vec<canvas::hud::FilledTriangle> list_filled_triangles;
		mu::Vec<canvas::hud::StrokeText> list_texts;
		mu::Vec<canvas::hud::Layer> list_layers; // where all but the first begin, see canvas_hud_layer_begin()
	} hud_geoms;
};

// Where the thing is around the camera, still with the axes of the world. Floats are too coarse to draw something small
// that is far away from the origin of the world.
glm::mat4 canvas_around_camera(const World& world, const glm::mat4& model);

// the matrix that takes vertices of a thing to the picture
glm::mat4 canvas_projection_view_model(const World& world, const glm::mat4& model);

// How much of the height of the picture the box takes, 0 if nobody can see it: outside, too far or lost in the fog.
// Above 1 if the camera is next to it.
float canvas_size_on_screen(const World& world, const glm::mat4& projection_view_model, const AABB& box);

enum class CanvasMeshKind { MODEL, COCKPIT, SCENERY };

// Add a mesh of a model without its children. around_camera: see canvas_around_camera(), of Mesh::transformation or of
// where else to draw it. brightness: of its colors, lamps of what is burnt (less than 1) don't shine.
void canvas_add_mesh(World& world, const Mesh& mesh, const glm::mat4& around_camera, CanvasMeshKind kind = CanvasMeshKind::MODEL,
	float brightness = 1);

// The matrix that moves everything, which is around the camera, along the light to a plane. False if the light comes from
// below it. point: any of the plane, in the world
bool canvas_shadow_matrix(const World& world, const glm::vec3& point, const glm::vec3& normal, glm::mat4& out);

// The texture array of SPRITE_* pictures: from misc/particle_tile.png of the user, or made up without it. See sprites.cpp
GLuint sprites_texture_new();

canvas::Atmosphere canvas_atmosphere(const World& world);

inline void canvas_add(Canvas& self, canvas::Text&& t) {
	self.text.list_world.push_back(std::move(t));
}

inline void canvas_add(Canvas& self, canvas::hud::Text&& t) {
	self.text.list_hud.push_back(std::move(t));
}

inline void canvas_add(Canvas& self, canvas::hud::Circle&& c) {
	self.hud_geoms.list_circles.push_back(std::move(c));
}

inline void canvas_add(Canvas& self, canvas::hud::Line&& l) {
	self.hud_geoms.list_lines.push_back(std::move(l));
}

inline void canvas_add(Canvas& self, canvas::hud::LineStrip&& l) {
	self.hud_geoms.list_line_strips.push_back(std::move(l));
}

inline void canvas_add(Canvas& self, canvas::hud::FilledArc&& a) {
	self.hud_geoms.list_filled_arcs.push_back(std::move(a));
}

inline void canvas_add(Canvas& self, canvas::hud::FilledTriangle&& t) {
	self.hud_geoms.list_filled_triangles.push_back(std::move(t));
}

inline void canvas_add(Canvas& self, canvas::hud::StrokeText&& t) {
	self.hud_geoms.list_texts.push_back(std::move(t));
}

// Of one layer lines and texts are above all that is filled. What comes after this is above all that was drawn before.
inline void canvas_hud_layer_begin(Canvas& self) {
	auto& geoms = self.hud_geoms;
	geoms.list_layers.push_back({
		geoms.list_circles.size(), geoms.list_lines.size(), geoms.list_line_strips.size(),
		geoms.list_filled_arcs.size(), geoms.list_filled_triangles.size(), geoms.list_texts.size(),
	});
}

inline void canvas_add(Canvas& self, canvas::Axis&& a) {
	self.axes.list.push_back(std::move(a));
}

inline void canvas_add(Canvas& self, canvas::ZLPoint&& z) {
	self.zlpoints.list.push_back(std::move(z));
}

inline void canvas_add(Canvas& self, canvas::Line&& l) {
	self.lines.list.push_back(std::move(l));
}

inline void canvas_add(Canvas& self, canvas::Box&& b) {
	const auto min = b.translation;
	const auto max = b.translation + b.scale;
	const glm::vec4 color{b.color, 1.0f};

	const glm::vec3 c000 = min;
	const glm::vec3 c001{min.x, min.y, max.z};
	const glm::vec3 c010{min.x, max.y, min.z};
	const glm::vec3 c011{min.x, max.y, max.z};
	const glm::vec3 c100{max.x, min.y, min.z};
	const glm::vec3 c101{max.x, min.y, max.z};
	const glm::vec3 c110{max.x, max.y, min.z};
	const glm::vec3 c111 = max;

	canvas_add(self, canvas::Line{c000, c001, color});
	canvas_add(self, canvas::Line{c010, c011, color});
	canvas_add(self, canvas::Line{c100, c101, color});
	canvas_add(self, canvas::Line{c110, c111, color});

	canvas_add(self, canvas::Line{c000, c010, color});
	canvas_add(self, canvas::Line{c001, c011, color});
	canvas_add(self, canvas::Line{c100, c110, color});
	canvas_add(self, canvas::Line{c101, c111, color});

	canvas_add(self, canvas::Line{c000, c100, color});
	canvas_add(self, canvas::Line{c001, c101, color});
	canvas_add(self, canvas::Line{c010, c110, color});
	canvas_add(self, canvas::Line{c011, c111, color});
}

inline void canvas_add(Canvas& self, canvas::Mesh&& m) {
	self.meshes.list_regular.push_back(std::move(m));
}

inline void canvas_add(Canvas& self, canvas::Lights&& l) {
	self.zlpoints.list_lights.push_back(std::move(l));
}

inline void canvas_add(Canvas& self, canvas::Shadow&& s) {
	self.shadows.list.push_back(std::move(s));
}

inline void canvas_add(Canvas& self, canvas::Sprite&& s) {
	self.sprites.list.push_back(std::move(s));
}

inline void canvas_add(Canvas& self, canvas::Spot&& s) {
	self.list_spots.push_back(std::move(s));
}

inline void canvas_add(Canvas& self, canvas::GradientMesh&& m) {
	self.meshes.list_gradient.push_back(std::move(m));
}

inline void canvas_add(Canvas& self, canvas::Ground&& g) {
	self.ground.last_gnd = g;
}

inline void canvas_add(Canvas& self, canvas::GndPic&& p) {
	self.gnd_pics.list.push_back(std::move(p));
}

inline void canvas_add(Canvas& self, const canvas::Vector& v) {
	canvas_add(self, canvas::Line {
		.p0 = v.p,
		.p1 = v.p + v.dir * v.len,
		.color = v.color
	});
	canvas_add(self, canvas::Text {
		.text = v.label,
		.p = v.p + v.dir * v.len,
		.scale = 0.02f,
		.color = v.color
	});
}
