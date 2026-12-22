#pragma once

#include <mu/utils.h>

#include "graphics.h"
#include "math.h"
#include "model.h"

struct Parser;

struct Block {
	enum { RIGHT=0, LEFT } orientation;
	glm::vec4 faces_color[2];
};

struct TerrMesh {
	mu::Str name, tag;
	FieldID id;

	// x,z
	glm::vec2 scale = {1,1};

	// [z][x] where (z=0,x=0) is bot-left most
	mu::Vec<mu::Vec<float>> nodes_height;
	mu::Vec<mu::Vec<Block>> blocks;

	struct {
		bool enabled;
		float bottom_y, top_y;
		glm::vec3 bottom_color, top_color;
	} gradient;

	glm::vec4 top_side_color, bottom_side_color, right_side_color, left_side_color;

	GLBuf gl_buf;
	AABB bounds; // set by terr_mesh_load_to_gpu()

	mu::Str tex_name;

	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible = true;
};

void terr_mesh_load_to_gpu(TerrMesh& self);

void terr_mesh_unload_from_gpu(TerrMesh& self);

struct Primitive2D {
	enum class Kind {
		POINTS,                // PST
		LINES,                 // LSQ
		LINE_SEGMENTS,         // PLL
		TRIANGLES,             // TRI
		QUAD_STRIPS,           // QST
		GRADATION_QUAD_STRIPS, // GQS
		QUADRILATERAL,         // QDR
		POLYGON,               // PLG
	} kind;

	glm::vec3 color;
	glm::vec3 gradient_color2; // only for kind=GRADATION_QUAD_STRIPS

	// (X,Z), y=0
	mu::Vec<glm::vec2> vertices;

	mu::Str tex_name;
	mu::Vec<glm::vec2> tex_coords; // one per vertex, same order as vertices

	float max_distance; // metres to the camera, not drawn from farther away. 0 -> always drawn

	// set by primitive2d_load_to_gpu(). POINTS are lights and have {position, color} of canvas.zlpoints, others have {position, uv}
	GLBuf gl_buf;
	AABB bounds;
};

void primitive2d_load_to_gpu(Primitive2D& self);

void primitive2d_unload_from_gpu(Primitive2D& self);

struct Picture2D {
	mu::Str name;
	FieldID id;

	mu::Vec<Primitive2D> primitives;
	AABB bounds; // set by picture2d_load_to_gpu()

	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible = true;
};

void picture2d_load_to_gpu(Picture2D& self);

void picture2d_unload_from_gpu(Picture2D& self);

enum class AreaKind {
	NOAREA=0,
	LAND,
	WATER,
};

namespace fmt {
	template<>
	struct formatter<AreaKind> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const AreaKind &v, FormatContext &ctx) {
			switch (v) {
			case AreaKind::NOAREA: return fmt::format_to(ctx.out(), "AreaKind::NOAREA");
			case AreaKind::LAND:   return fmt::format_to(ctx.out(), "AreaKind::LAND");
			case AreaKind::WATER:  return fmt::format_to(ctx.out(), "AreaKind::WATER");
			default: mu_unreachable();
			}
			return fmt::format_to(ctx.out(), "????????");
		}
	};
}

// runway or viewpoint
struct FieldRegion {
	// (X,Z) y=0
	glm::vec2 min, max;
	glm::mat4 transformation;
	FieldID id;
	mu::Str tag;
};

struct GroundObjSpawn {
	mu::Str name;
	glm::vec3 pos, rotation; // see transformation_matrix()
	FieldID id;
};

// taxiways, runways, parking paths for AI traffic
struct FieldGroundPath {
	bool is_loop;
	AreaKind area = AreaKind::NOAREA; // NOAREA = unspecified
	mu::Vec<glm::vec3> points;
	mu::Str fil;
	glm::vec3 pos, rotation; // see transformation_matrix()
	FieldID id;
	mu::Str tag;
};

mu::Vec<uint8_t> base64_decode(mu::StrView input, mu::memory::Allocator* allocator = mu::memory::default_allocator());

struct Field {
	mu::Str name;
	FieldID id;

	AreaKind default_area;
	glm::vec3 ground_color, sky_color;
	bool ground_specular; // ????

	mu::Vec<TerrMesh> terr_meshes;
	mu::Vec<Picture2D> pictures;
	mu::Vec<FieldRegion> regions;
	mu::Vec<Field> subfields;
	mu::Vec<Mesh> meshes;
	mu::Vec<GroundObjSpawn> gobs;
	mu::Vec<FieldGroundPath> ground_paths;
	mu::Map<mu::Str, uint32_t> textures;

	struct PendingTexture {
		mu::Str name;
		mu::Vec<uint8_t> png_data;
		GLenum filter_min, filter_mag;
	};
	mu::Vec<PendingTexture> pending_textures;

	bool should_be_transformed = true;
	glm::mat4 transformation;

	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible = true;
};

Field _field_from_fld_str(Parser& parser);

Field field_from_fld_file(mu::StrView fld_file_abs_path);

void pending_texture_load_to_gpu(Field& self, Field::PendingTexture& ptex);

void field_load_to_gpu(Field& self);

void field_unload_from_gpu(Field& self);

mu::Vec<Field*> field_list_recursively(Field& self, mu::memory::Allocator* allocator = mu::memory::default_allocator());
