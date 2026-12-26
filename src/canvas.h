#pragma once

#include <cstdint>

#include <SDL3/SDL.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/vec2.hpp>
#include <glm/mat4x4.hpp>
#include <glm/mat3x3.hpp>

#include <mu/utils.h>

#include "clouds.h"
#include "corners.h"
#include "glow.h"
#include "gpu.h"
#include "land_map.h"
#include "math.h"
#include "sky.h"

struct World;
struct Mesh;
struct TerrMesh;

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
		SDL_GPUBuffer* buf;
		size_t buf_len;
		glm::mat4 model; // around the camera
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

	// What its surface shows beside its colors, see Paint in uniforms.h. Of an aircraft, a vehicle or a ship
	struct Paint {
		mu::Arr<glm::vec4, 8> soot;
		mu::Arr<glm::vec4, 7> holes;
		size_t soot_count, holes_count;
		glm::vec3 eye;
		float panel, dirt;
	};

	struct Mesh {
		SDL_GPUBuffer* buf;
		size_t buf_len;
		glm::mat4 model; // around the camera

		GpuTexture texture {}; // may be none
		float brightness = 1;  // of its color, less if it's burnt
		float gloss = 0, ground_y = 1e6f, water_y = 1e6f; // see MeshLook in uniforms.h

		// the color by the height, where bottom and top differ
		float gradient_bottom_y = 0, gradient_top_y = 0;
		glm::vec3 gradient_bottom_color {}, gradient_top_color {};

		bool is_on_picture = false; // of list_cockpit: a panel in front of the cockpit, whose shadows aren't for it
		bool is_land = false; // of list_land: grass, rock and so on, else somebody has built it
		bool is_flame = false; // see glow.h
		int paint = -1;       // in Canvas::meshes.list_paints, or none
	};

	// refined cells of a TerrMesh, see terrain.h
	struct Terrain {
		TerrMesh* mesh;
		glm::mat4 model; // around the camera
		GpuTexture picture {}; // may be none

		struct Chunk { // a square of cells
			glm::vec2 cell; // x, z, the first of them
			float cells;    // along each side, a power of 2
			float distance; // to the camera
			float quads;    // along each side, a power of 2
			float skirt;    // metres
			bool is_near;   // see TerrainWindow
			bool is_visible;
			int cascades;   // see Shadow
		};
		mu::Vec<Chunk> chunks;
	};

	// those of a square of the ground, see Nature
	struct Trees {
		SDL_GPUBuffer* buf;        // Nature::Tree
		size_t count_round, count; // the first ones have round crowns
		glm::vec3 place;           // of the corner, around the camera
		float distance;            // to the camera
		int level;                 // 0 is the finest, see NATURE_LEVELS
		bool is_visible;
		int cascades;              // see Shadow
	};

	// those of a village
	struct Houses {
		SDL_GPUBuffer* buf; // Nature::House
		size_t count;
		glm::vec3 place;    // of the center, around the camera
		bool is_visible;
		int cascades;
	};

	// drawn after all that isn't transparent, the farthest first
	struct TransparentFace {
		SDL_GPUBuffer* buf;
		size_t first, buf_len;
		glm::mat4 model; // around the camera
		float brightness = 1;
		float distance; // to the camera
		bool is_inside; // of the cockpit
		float water_y = 1e6f; // see MeshLook in uniforms.h
		bool is_flame = false;
	};

	// what the sun doesn't shine through
	struct Shadow {
		SDL_GPUBuffer* buf;
		size_t buf_len;
		glm::mat4 model; // around the camera
		int cascades;    // see canvas_shadow_cascades()
	};

	// A square that the sun sees, around some place near the camera. Shadows are exact in the small ones, and the big ones
	// reach far.
	struct ShadowCascade {
		glm::mat4 from_place; // see uniforms::Frame::shadows
		float radius, texel;  // metres
	};

	// What smoke, fire and trails consist of: a quadrilateral that whoever adds it turns to the camera.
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

	// 2d picture rendered on ground
	struct GndPic {
		glm::mat4 model; // around the camera
		bool on_terrain; // above y=0, otherwise terrain covers it

		// points, lines, line segments or triangles
		struct Primitive {
			SDL_GPUBuffer* buf;
			size_t first, buf_len;
			SDL_GPUPrimitiveType type;

			glm::vec3 color;
			bool gradient_enabled;
			glm::vec3 gradient_color2;
			bool is_land; // or water, else it's as in the file

			GpuTexture texture {}; // may be none
		};

		mu::Vec<Primitive> list_primitives;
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

	// Light and air of a frame, see Frame in shaders/uniforms.h. A level white surface is about 1 at noon.
	struct Atmosphere {
		glm::vec3 sun_dir;   // to the sun
		glm::vec3 light_dir; // to what shines, which is the moon by night
		glm::vec3 sunlight, ambient, ambient_below; // as if there were no clouds
		glm::vec3 sunlight_ground, ambient_ground; // the others are at the camera
		glm::vec3 clouds_ambient; // light below a sky that is full of clouds
		glm::vec3 sky_scale, sky_night;
		float stars;
		float haze;          // see sky_haze()
		float haze_density;  // near the sea, 0 without fog
		// see Frame in shaders/uniforms.h
		mu::Arr<glm::vec4, 4> clouds;
		int clouds_count;
		glm::vec2 clouds_origin, clouds_slope;
		float clouds_hide;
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


constexpr int NATURE_LEVELS = 3;

struct Canvas {
	mu::memory::Arena arena;

	// Everything is drawn here and copied to the window, if there is one, so anti-aliasing can change at any time.
	struct {
		GpuTexture color, depth; // with all samples
		GpuTexture picture;      // the result
		glm::ivec2 size;
		glm::ivec2 view_corner, view_size; // of what is drawn now, the whole picture or the sub window
		int samples;
	} target;

	canvas::Atmosphere atmosphere;
	GpuTexture white_texture; // for what has no texture, a shader always needs one

	struct {
		mu::Vec<canvas::Mesh> list_land;    // faces of terrains
		mu::Vec<canvas::Mesh> list_scenery;
		mu::Vec<canvas::Mesh> list_regular;
		mu::Vec<canvas::Mesh> list_cockpit;
		mu::Vec<canvas::Mesh> list_in_water; // one sees the water through them, so they need it to be there
		mu::Vec<canvas::TransparentFace> list_transparent;
		mu::Vec<canvas::Paint> list_paints;
	} meshes;

	struct {
		GpuTexture texture; // array of the SPRITE_* pictures

		mu::Vec<canvas::Sprite> list;
	} sprites;

	CloudPictures clouds;
	GlowPictures glow;
	CornerPictures corners;

	mu::Vec<canvas::Spot> list_spots; // only the first uniforms::SPOTS_MAX shine

	SkyTables sky;

	struct {
		GpuTexture texture; // of depths, a cell for each cascade
		int size, texture_size; // in pixels, that it should have and has
		canvas::ShadowCascade cascades[4];
		int count;          // of cascades, 0 without shadows

		mu::Vec<canvas::Shadow> list;
	} shadows;

	// what hides the sun inside of the cockpit, for the view that is drawn
	struct {
		GpuTexture texture; // of depths
		glm::mat4 from_place; // see uniforms::Frame::cockpit_shadow
		bool is_on;
	} cockpit_shadow;

	mu::Vec<canvas::Terrain> list_terrains;

	// pictures of what the ground consists of, made by land_texture.frag
	struct {
		GpuTexture colors, bumps;
		mu::Vec<GpuBuf> grids; // triangles of a cell with 1, 2, 4... quads along each side
		LandPictures map;      // of the scenery around the camera
	} land;

	struct {
		GpuTexture leaves; // made by leaves_texture.frag
		GpuBuf trees, houses;
		struct { size_t first, count; } tree_vertices[2][NATURE_LEVELS]; // with round crowns, with needles
		float trees_end;   // metres

		mu::Vec<canvas::Trees> list_trees;
		mu::Vec<canvas::Houses> list_houses;
	} nature;

	struct {
		mu::Vec<canvas::GndPic> list;
	} gnd_pics;

	struct {
		mu::Vec<canvas::ZLPoint> list;
		mu::Vec<canvas::Lights> list_lights;
	} zlpoints;

	struct {
		float line_width = 5.0f; // pixels
		bool on_top = true;

		mu::Vec<canvas::Axis> list;
	} axes;

	struct {
		GpuTexture texture;

		mu::Arr<canvas::Glyph, 128> glyphs;

		mu::Vec<canvas::Text> list_world;
		mu::Vec<canvas::hud::Text> list_hud;
	} text;

	// lines, and all other shapes of one color
	struct {
		float line_width = 2.0f; // pixels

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
// Above 1 if the camera is next to it. around_camera: see canvas_around_camera()
float canvas_size_on_screen(const World& world, const glm::mat4& around_camera, const AABB& box);

// What it consists of, and when it's drawn. VEHICLE is for ships too, BUILDING for all that stands, and HILL for what grass grows on
// PANEL is in front of the cockpit, at the picture
enum class CanvasMeshKind { AIRCRAFT, VEHICLE, BUILDING, HILL, COCKPIT, PANEL, SCENERY };

// Add a mesh of a model without its children. around_camera: see canvas_around_camera(), of Mesh::transformation or of
// where else to draw it. brightness: of its colors, lamps of what is burnt (less than 1) don't shine.
// ground_y, water_y: around the camera, see MeshLook in uniforms.h. paint: of canvas_add(), or none.
// is_round: draw Mesh::round_buf
void canvas_add_mesh(World& world, const Mesh& mesh, const glm::mat4& around_camera, CanvasMeshKind kind, float brightness = 1, float ground_y = 1e6f, float water_y = 1e6f,
	int paint = -1, bool is_round = false);

// Where the shadow of the box may be seen: a bit for each of Canvas::shadows.cascades, for canvas::Shadow. It may be far outside
// of the picture itself. 0 if its shadow is too.
int canvas_shadow_cascades(const World& world, const glm::mat4& around_camera, const AABB& box);

// Is the coarse model good enough? size: of canvas_size_on_screen(), cascades: of canvas_shadow_cascades(). What is just outside of the
// picture has no size, but one sees its shadow from near.
bool canvas_model_is_coarse(const World& world, float size, int cascades);

// chooses what the cascades of this view cover, before anybody adds shadows
void canvas_shadows_place(World& world);

// The texture array of SPRITE_* pictures: from misc/particle_tile.png of the user, or made up without it. See sprites.cpp
GpuTexture sprites_texture_new();

canvas::Atmosphere canvas_atmosphere(const World& world);

// for all meshes of the same thing, returns which one it is
inline int canvas_add(Canvas& self, canvas::Paint&& p) {
	self.meshes.list_paints.push_back(std::move(p));
	return self.meshes.list_paints.size() - 1;
}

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
	if (s.cascades != 0 && s.buf_len > 0) {
		self.shadows.list.push_back(std::move(s));
	}
}

inline void canvas_add(Canvas& self, canvas::Sprite&& s) {
	self.sprites.list.push_back(std::move(s));
}

inline void canvas_add(Canvas& self, canvas::Spot&& s) {
	self.list_spots.push_back(std::move(s));
}

inline void canvas_add(Canvas& self, canvas::Trees&& t) {
	self.nature.list_trees.push_back(std::move(t));
}

inline void canvas_add(Canvas& self, canvas::Houses&& h) {
	self.nature.list_houses.push_back(std::move(h));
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
