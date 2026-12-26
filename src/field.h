#pragma once

#include <optional>

#include <mu/utils.h>

#include "gpu.h"
#include "terrain.h"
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
	} gradient; // CBE

	// walls on the edges, none if a=0
	glm::vec4 top_side_color, bottom_side_color, right_side_color, left_side_color;

	bool specular; // SPEC, not used: only pictures of lakes have TRUE

	TerrainShape shape;

	// All are set by terr_mesh_load_to_gpu(). Faces that aren't refined, and the walls
	GpuBuf gpu_buf;
	AABB bounds;
	bool is_land; // and not something that somebody has built

	mu::Str tex_name;

	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible = true;
};

// Height and normal of the mesh at point (x,z), all in the coordinates of the mesh.
// False if there is nothing: outside of the mesh, or in a face that is hidden.
// is_refined: false for the triangles of the file
bool terr_mesh_surface_at(const TerrMesh& self, glm::vec2 point, float& y, glm::vec3& normal, bool is_refined = true);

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
		APPROACH_LIGHTS,       // APL, shortcut: drawn as POINTS. They are lines of dots before runways, let them shine at night
	} kind;

	glm::vec3 color;
	glm::vec3 gradient_color2; // only for kind=GRADATION_QUAD_STRIPS

	float max_distance; // DST, metres. Not drawn when the camera is farther, 0 is without a limit
	bool specular;      // SPEC, mirrors the sun. Not used, all water does
	bool is_land;       // or water, set by primitive2d_load_to_gpu(). Else it's paint, a road or a runway, as in the file
	bool is_in_map;     // drawn with the ground and not as a picture, set by land_map_make()

	// (X,Z), y=0. Whole triangles for all kinds but points and lines, none if the shape has no area
	mu::Vec<glm::vec2> vertices;

	mu::Str tex_name;
	mu::Vec<glm::vec2> tex_coords; // one per vertex, same order as vertices

	// set by primitive2d_load_to_gpu(). POINTS and APPROACH_LIGHTS are lights and have {position, color} of canvas.zlpoints, others have {position, uv}
	GpuBuf gpu_buf;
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

// RGN: runway, taxiway, airport, viewpoint of a tower, fix of an air route...
struct FieldRegion {
	// (X,Z) y=0
	glm::vec2 min, max;
	glm::mat4 transformation;
	FieldID id;
	mu::Str tag;
	bool deadlock_free_airport; // SUB DEADLOCKFREEAP, unknown what it changes
};

// GOB
struct GroundObjSpawn {
	mu::Str name;
	glm::vec3 pos, rotation; // see transformation_matrix()
	FieldID id;
	mu::Str tag; // unique, starts on carriers and air routes refer to it. The runway if it's an ILS
	int iff;     // team, 0 to 3
	uint64_t flags; // FLG: 0, 1, 2, 128 or 896, and GNDFLAGS: 0, 1, 2, 4 or 8. Unknown but for the 8
	mu::Str path_tag; // MPN: moves along the FieldGroundPath with that tag, empty if it doesn't move
	bool mps; // MPS, and MPATHOFS or the TRUE of MOTNPATH: the path is moved to where it stands
	bool is_primary_target; // PMT
	int scenery_index = -1; // see GroundObj::scenery_index

	// only .yfs files have these
	int tag_id;                              // the number of IDANDTAG, unknown
	mu::Vec<glm::vec3> path_points;          // MPATHPNT, of the world, in place of path_tag
	bool path_is_loop;                       // MPATHLOP
	std::optional<float> speed_max;          // GRNDCMND MAXSPEED, m/s, in place of the one of the .dat file
	std::optional<float> turn_rate_max;      // GRNDCMND MAXROTAT, radians/s, the same
};
constexpr uint64_t GROUND_OBJ_TARGETS_ANY = 8; // of GroundObjSpawn::flags, its guns shoot at more than tanks and warships

// AOB: aircraft of the computer
struct AircraftSpawn {
	mu::Str name;
	glm::vec3 pos, rotation; // see transformation_matrix()
	FieldID id;
	mu::Str tag;
	int iff;
	uint64_t flags; // FLG, unknown
	float fuel;     // 0 to 1
	float speed;    // m/s
	float low_fuel; // LOWFUEL, always 0, unknown
	mu::Str action; // FLYAIRROUTE, CIRCLE or empty
	mu::Str air_route; // name of the AirRoute of FLYAIRROUTE
	bool landing_gear_is_out;
};

// PST: taxiways, coasts, roads of vehicles and ships...
// Its ids aren't the ones of regions: 1 and 2 are roads of vehicles and ships, 10 taxiways, 11 the way to a runway,
// which its tag names, 12 patterns around airports, which ILS: of AirRoute refers to by tag.
struct FieldGroundPath {
	bool is_loop;
	AreaKind area = AreaKind::NOAREA; // of what is inside of a loop, NOAREA = unspecified
	mu::Vec<glm::vec3> points;
	mu::Str fil;
	glm::vec3 pos, rotation; // see transformation_matrix()
	FieldID id;
	mu::Str tag;
};

// AIRROUTE
struct AirRoute {
	struct Point {
		enum class Kind { AIRPORT, CARRIER, FIX, VOR, NDB } kind;
		mu::Str label;     // tag of a region (AIRPORT, FIX), or of a ground object (CARRIER, VOR, NDB)
		float altitude;    // metres, to fly there
		mu::Vec<mu::Str> ils; // of an AIRPORT, to land there. Tags of ILS ground objects, or of paths with id 12
		float approach_distance;  // metres, of AIRPORT and CARRIER
		float departure_altitude; // metres, of AIRPORT and CARRIER
	};

	mu::Str name;
	mu::Vec<Point> points;
};

mu::Vec<uint8_t> base64_decode(mu::StrView input, mu::memory::Allocator* allocator = mu::memory::default_allocator());

struct Field {
	mu::Str name;
	FieldID id;

	AreaKind default_area;
	glm::vec3 ground_color, sky_color;
	bool ground_specular; // GNDSPECULAR, mirrors the sun. Not used, all water does

	// Of the whole scenery, so only the ones of the root count. Only race_desert.fld has them, near Reno.
	float base_elevation;     // BASEELV, metres from the sea up to y=0
	float magnetic_variation; // MAGVAR, radians, +ve -> magnetic north is east of true north, a compass shows that much less than the true heading

	uint64_t version; // FLDVERSION, a date like 20150228, or 0
	mu::Str title;    // FLDNAME
	bool can_resume = true; // CANRESUME, unknown, maybe to fly on after a crash

	mu::Vec<TerrMesh> terr_meshes;
	mu::Vec<Picture2D> pictures;
	mu::Vec<FieldRegion> regions;
	mu::Vec<Field> subfields;
	mu::Vec<Mesh> meshes;
	mu::Vec<GroundObjSpawn> gobs;
	mu::Vec<glm::vec3> gobs_of_scenery; // where those of the scenery stand, also when a mission has replaced them
	mu::Vec<FieldGroundPath> ground_paths;
	mu::Vec<AirRoute> air_routes;
	mu::Vec<AircraftSpawn> aircraft_spawns;
	mu::Map<mu::Str, GpuTexture> textures;

	struct PendingTexture {
		mu::Str name;
		mu::Vec<uint8_t> png_data;
		GpuFilter filter;
		float random_noise; // RANDOMNOISE, 0.05 or 0.12. shortcut: unused, it's unknown what is random
	};
	mu::Vec<PendingTexture> pending_textures;

	bool should_be_transformed = true;
	glm::mat4 transformation;

	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible = true;
};

// Throws ParserError if it isn't a field at all. Parts of it that are malformed or unknown are skipped with a warning.
Field _field_from_fld_str(Parser& parser);

Field field_from_fld_file(mu::StrView fld_file_abs_path);

void pending_texture_load_to_gpu(Field& self, Field::PendingTexture& ptex);

void field_load_to_gpu(Field& self);

void field_unload_from_gpu(Field& self);

mu::Vec<Field*> field_list_recursively(Field& self, mu::memory::Allocator* allocator = mu::memory::default_allocator());
