#pragma once

#include <functional>

#include <mu/utils.h>

#include "gpu.h"
#include "math.h"

struct Parser;

// Is another face at the same place? Nobody can say which of the two is in front, so they flicker.
enum class FaceTwin {
	NONE,
	BACK, // it faces the other way, like the lining of the nose of concorde.dnm: each is seen from its side only
	COPY, // an earlier one of the same mesh faces the same way: draw only that one
};

struct Face {
	mu::Vec<uint32_t> vertices_ids;
	glm::vec4 color;
	glm::vec3 center, normal; // normal is zero if the face has no side that is the front
	bool bright; // shines by itself, sun and night don't change its color
	FaceTwin twin; // set by meshes_find_twins()
	bool is_glass; // set by meshes_find_glass() and meshes_correct_glass()
};

// faces of a mesh that aren't opaque have to be drawn one by one
struct TransparentFace {
	glm::vec3 center;
	uint32_t first, len; // vertices in Mesh::gpu_buf
};

// what Mesh::gpu_buf consists of
struct MeshVertex {
	glm::vec3 position;
	glm::vec4 color;
	glm::vec3 normal;  // zero if bright
	glm::vec2 uv;      // models have no textures
	float one_sided;   // 1 if there is another face at the same place that is seen from behind, 0 otherwise
	float layer;       // on how many bigger faces it lies, like a marking on a wing or a dial on a panel
	float glass;       // 1 if it mirrors like a window
	glm::vec3 at_rest; // where it is in the model when nothing is animated
};

// CLA: class of animation (aircraft or ground object or player controled ground vehicles)
// The CLA animation, possibly standing for class,
// defines what aircraft system an .srf is animated to
// (for example, landing gear, or thrust reverser).
// There are two different animation channel types, aircraft, and ground objects.
// Aircraft animations include all flight oriented animations, as well as lights and turrets.
// Ground object animations are far more simplistic as there are far fewer visual tasks ground objects perform.
// The CLA is applied to the .srf by the "CLA" line in the .dnm footer.
// See https://ysflightsim.fandom.com/wiki/CLA
enum class AnimationClass {
	AIRCRAFT_LANDING_GEAR = 0,
	AIRCRAFT_VARIABLE_GEOMETRY_WING = 1,
	AIRCRAFT_AFTERBURNER_REHEAT = 2,
	AIRCRAFT_SPINNER_PROPELLER = 3,
	AIRCRAFT_AIRBRAKE = 4,
	AIRCRAFT_FLAPS = 5,
	AIRCRAFT_ELEVATOR = 6,
	AIRCRAFT_AILERONS = 7,
	AIRCRAFT_RUDDER = 8,
	AIRCRAFT_BOMB_BAY_DOORS = 9,
	AIRCRAFT_VTOL_NOZZLE = 10,
	AIRCRAFT_THRUST_REVERSE = 11,
	AIRCRAFT_THRUST_VECTOR_ANIMATION_LONG = 12, // long time delay (a.k.a. TV-interlock)
	AIRCRAFT_THRUST_VECTOR_ANIMATION_SHORT = 13, // short time delay (a.k.a. High-speed TV-interlock)
	AIRCRAFT_GEAR_DOORS_TRANSITION = 14, // open only for transition, close when gear down
	AIRCRAFT_INSIDE_GEAR_BAY = 15, // shows only when gear is down
	AIRCRAFT_BRAKE_ARRESTER = 16,
	AIRCRAFT_GEAR_DOORS = 17, // open when down
	AIRCRAFT_LOW_THROTTLE = 18, // static object (a.k.a low speed propeller)
	AIRCRAFT_HIGH_THROTTLE = 20, // static object (a.k.a high speed propeller)
	AIRCRAFT_TURRET_OBJECTS = 21,
	AIRCRAFT_ROTATING_WHEELS = 22,
	AIRCRAFT_STEERING = 23,
	AIRCRAFT_SPINNER_PROPELLER_Z = 24, // rotates around Z instead of X (cessna172r.dnm)
	AIRCRAFT_NAV_LIGHTS = 30,
	AIRCRAFT_ANTI_COLLISION_LIGHTS = 31,
	AIRCRAFT_STROBE_LIGHTS = 32,
	AIRCRAFT_LANDING_LIGHTS = 33,
	AIRCRAFT_LANDING_GEAR_LIGHTS = 34, // off with gear up

	GROUND_DEFAULT = 0,
	GROUND_ANTI_AIRCRAFT_GUN_HORIZONTAL_TRACKING = 1, // i.e. the turret
	GROUND_ANTI_AIRCRAFT_GUN_VERTICAL_TRACKING = 2, // i.e. the barrel
	GROUND_SAM_LAUNCHER_HORIZONTAL_TRACKING = 3,
	GROUND_SAM_LAUNCHER_VERTICAL_TRACKING = 4,
	GROUND_ANTI_GROUND_OBJECT_HORIZONTAL_TRACKING = 5, // e.g. those default ground object tanks will shoot at other objects, this is the turret
	GROUND_ANTI_GROUND_OBJECT_VERTICAL_TRACKING = 6,
	GROUND_SPINNING_RADAR_SLOW = 10, // 3 seconds per revolution
	GROUND_SPINNING_RADAR_FAST = 11, // 2 seconds per revolution
	// 12: tracking radar that turns up when it's active (gepard.dnm), 16: brake lights, and wheels and steering as in aircraft

	PLAYER_GROUND_LEFT_DOOR = 40,
	PLAYER_GROUND_RIGHT_DOOR = 41,
    PLAYER_GROUND_REAR_DOOR = 42,
    PLAYER_GROUND_CARGO_DOOR = 43, // in jeep.dnm it's the cargo and not a door

	UNKNOWN,
};

namespace fmt {
	template<>
	struct formatter<AnimationClass> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const AnimationClass &c, FormatContext &ctx) {
			mu::StrView s {};
			switch (c) {
			case AnimationClass::AIRCRAFT_LANDING_GEAR /*| AnimationClass::GROUND_DEFAULT*/:
				s = "(AIRCRAFT_LANDING_GEAR||GROUND_DEFAULT)";
				break;
			case AnimationClass::AIRCRAFT_VARIABLE_GEOMETRY_WING /*| AnimationClass::GROUND_ANTI_AIRCRAFT_GUN_HORIZONTAL_TRACKING*/:
				s = "(AIRCRAFT_VARIABLE_GEOMETRY_WING||GROUND_ANTI_AIRCRAFT_GUN_HORIZONTAL_TRACKING)";
				break;
			case AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT /*| AnimationClass::GROUND_ANTI_AIRCRAFT_GUN_VERTICAL_TRACKING*/:
				s = "(AIRCRAFT_AFTERBURNER_REHEAT||GROUND_ANTI_AIRCRAFT_GUN_VERTICAL_TRACKING)";
				break;
			case AnimationClass::AIRCRAFT_SPINNER_PROPELLER /*| AnimationClass::GROUND_SAM_LAUNCHER_HORIZONTAL_TRACKING*/:
				s = "(AIRCRAFT_SPINNER_PROPELLER||GROUND_SAM_LAUNCHER_HORIZONTAL_TRACKING)";
				break;
			case AnimationClass::AIRCRAFT_AIRBRAKE /*| AnimationClass::GROUND_SAM_LAUNCHER_VERTICAL_TRACKING*/:
				s = "(AIRCRAFT_AIRBRAKE||GROUND_SAM_LAUNCHER_VERTICAL_TRACKING)";
				break;
			case AnimationClass::AIRCRAFT_FLAPS /*| AnimationClass::GROUND_ANTI_GROUND_OBJECT_HORIZONTAL_TRACKING*/:
				s = "(AIRCRAFT_FLAPS||GROUND_ANTI_GROUND_OBJECT_HORIZONTAL_TRACKING)";
				break;
			case AnimationClass::AIRCRAFT_ELEVATOR /*| AnimationClass::GROUND_ANTI_GROUND_OBJECT_VERTICAL_TRACKING*/:
				s = "(AIRCRAFT_ELEVATOR||GROUND_ANTI_GROUND_OBJECT_VERTICAL_TRACKING)";
				break;
			case AnimationClass::AIRCRAFT_VTOL_NOZZLE /*| AnimationClass::GROUND_SPINNING_RADAR_SLOW*/:
				s = "(AIRCRAFT_VTOL_NOZZLE||GROUND_SPINNING_RADAR_SLOW)";
				break;
			case AnimationClass::AIRCRAFT_THRUST_REVERSE /*| AnimationClass::GROUND_SPINNING_RADAR_FAST*/:
				s = "(AIRCRAFT_THRUST_REVERSE||GROUND_SPINNING_RADAR_FAST)";
				break;

			case AnimationClass::AIRCRAFT_AILERONS: s = "AIRCRAFT_AILERONS"; break;
			case AnimationClass::AIRCRAFT_RUDDER: s = "AIRCRAFT_RUDDER"; break;
			case AnimationClass::AIRCRAFT_BOMB_BAY_DOORS: s = "AIRCRAFT_BOMB_BAY_DOORS"; break;
			case AnimationClass::AIRCRAFT_THRUST_VECTOR_ANIMATION_LONG: s = "AIRCRAFT_THRUST_VECTOR_ANIMATION_LONG"; break;
			case AnimationClass::AIRCRAFT_THRUST_VECTOR_ANIMATION_SHORT: s = "AIRCRAFT_THRUST_VECTOR_ANIMATION_SHORT"; break;
			case AnimationClass::AIRCRAFT_GEAR_DOORS_TRANSITION: s = "AIRCRAFT_GEAR_DOORS_TRANSITION"; break;
			case AnimationClass::AIRCRAFT_INSIDE_GEAR_BAY: s = "AIRCRAFT_INSIDE_GEAR_BAY"; break;
			case AnimationClass::AIRCRAFT_BRAKE_ARRESTER: s = "AIRCRAFT_BRAKE_ARRESTER"; break;
			case AnimationClass::AIRCRAFT_GEAR_DOORS: s = "AIRCRAFT_GEAR_DOORS"; break;
			case AnimationClass::AIRCRAFT_LOW_THROTTLE: s = "AIRCRAFT_LOW_THROTTLE"; break;
			case AnimationClass::AIRCRAFT_HIGH_THROTTLE: s = "AIRCRAFT_HIGH_THROTTLE"; break;
			case AnimationClass::AIRCRAFT_TURRET_OBJECTS: s = "AIRCRAFT_TURRET_OBJECTS"; break;
			case AnimationClass::AIRCRAFT_ROTATING_WHEELS: s = "AIRCRAFT_ROTATING_WHEELS"; break;
			case AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z: s = "AIRCRAFT_SPINNER_PROPELLER_Z"; break;
			case AnimationClass::AIRCRAFT_STEERING: s = "AIRCRAFT_STEERING"; break;
			case AnimationClass::AIRCRAFT_NAV_LIGHTS: s = "AIRCRAFT_NAV_LIGHTS"; break;
			case AnimationClass::AIRCRAFT_ANTI_COLLISION_LIGHTS: s = "AIRCRAFT_ANTI_COLLISION_LIGHTS"; break;
			case AnimationClass::AIRCRAFT_STROBE_LIGHTS: s = "AIRCRAFT_STROBE_LIGHTS"; break;
			case AnimationClass::AIRCRAFT_LANDING_LIGHTS: s = "AIRCRAFT_LANDING_LIGHTS"; break;
			case AnimationClass::AIRCRAFT_LANDING_GEAR_LIGHTS: s = "AIRCRAFT_LANDING_GEAR_LIGHTS"; break;

			case AnimationClass::PLAYER_GROUND_LEFT_DOOR: s = "PLAYER_GROUND_LEFT_DOOR"; break;
			case AnimationClass::PLAYER_GROUND_RIGHT_DOOR: s = "PLAYER_GROUND_RIGHT_DOOR"; break;
			case AnimationClass::PLAYER_GROUND_REAR_DOOR: s = "PLAYER_GROUND_REAR_DOOR"; break;
			case AnimationClass::PLAYER_GROUND_CARGO_DOOR: s = "PLAYER_GROUND_CARGO_DOOR"; break;

			case AnimationClass::UNKNOWN:
			default:
				return fmt::format_to(ctx.out(), "AnimationClass::UNKNOWN({})", (int)c);
			}
			return fmt::format_to(ctx.out(), "AnimationClass::{}", s);
		}
	};
}

// STA
// STA's provide boundary conditions for animations to function in YS Flight.
// For most animations they provide minimum and maximum positions for
// srf files to be in based on inputs from the user.
// For example, the flaps require two STAs. One for up, and the other for fully deployed.
// If the user deploys the flaps to 50%, then YS Flight will display the
// animation as 50% of the way between the translation of the two STAs.
// STA's can also be used to keep certain elements of the aircraft model from
// being rendered when not being used. This reduces the lag that can be
// generated by detailed models. Toggling the visible, non-visible option will keep the srf at that STA visible, or invisible.
// See https://ysflightsim.fandom.com/wiki/STA
struct AnimationState {
	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible;
};

// from YSFLIGHT SCENERY EDITOR 2009
// ???
enum class FieldID {
	NONE=0,
	RUNWAY=1,
	TAXIWAY=2,
	AIRPORT_AREA=4,
	ENEMY_TANK_GENERATOR=6,
	FRIENDLY_TANK_GENERATOR=7,
	TOWER=10, // ???? not sure (from small.fld)
	FIX=11, // of an air route, by tag
	VIEW_POINT=20,
};

namespace fmt {
	template<>
	struct formatter<FieldID> {
		template <typename ParseContext>
		constexpr auto parse(ParseContext &ctx) { return ctx.begin(); }

		template <typename FormatContext>
		auto format(const FieldID &v, FormatContext &ctx) {
			switch (v) {
			case FieldID::NONE:                    return fmt::format_to(ctx.out(), "FieldID::NONE");
			case FieldID::RUNWAY:                  return fmt::format_to(ctx.out(), "FieldID::RUNWAY");
			case FieldID::TAXIWAY:                 return fmt::format_to(ctx.out(), "FieldID::TAXIWAY");
			case FieldID::AIRPORT_AREA:            return fmt::format_to(ctx.out(), "FieldID::AIRPORT_AREA");
			case FieldID::ENEMY_TANK_GENERATOR:    return fmt::format_to(ctx.out(), "FieldID::ENEMY_TANK_GENERATOR");
			case FieldID::FRIENDLY_TANK_GENERATOR: return fmt::format_to(ctx.out(), "FieldID::FRIENDLY_TANK_GENERATOR");
			case FieldID::TOWER:                   return fmt::format_to(ctx.out(), "FieldID::TOWER");
			case FieldID::FIX:                     return fmt::format_to(ctx.out(), "FieldID::FIX");
			case FieldID::VIEW_POINT:              return fmt::format_to(ctx.out(), "FieldID::VIEW_POINT");
			default: mu::log_error("found unknown ID = {}", (int) v);
			}
			return fmt::format_to(ctx.out(), "FieldID::????");
		}
	};
}

// SURF
struct Mesh {
	FieldID id;

	bool is_light_source = false;
	AnimationClass animation_type = AnimationClass::UNKNOWN;

	// CNT = contra-position, see https://forum.ysfhq.com/viewtopic.php?p=94793&sid=837b2845906af55fe13e82afcc183d2f#p94793
	// Basically for modders: you can make your full model with all parts in the place where they are located on the plane.
	// for instance you draw the left main gear at -1,45 meters on the x-axis, and -1 meter to the back on z-axis (in Gepolyx).
	//
	// Then you cut the part from the mesh and save it.
	// In DNM now, you add the gear SRF, but it rotates on 0,0,0 middle point, which gives a wrong animation.
	// So, you enter the exact coordinates of the SRF you just made in the CNT line (I think it means Counter or contra-location), in above example x=-1,45 y=0 z=-1
	// In DNM viewer the part has now moved to the middle of the plane.
	//
	// Then you locate the part again on the place where it should be.
	// Result, the animation is seamless.
	//
	// especially with geardoors and bombdoors this is very important as they close exact and you wont see any cracks.
	// Flaps and ailerons and the like are also easily made (in the wing) and they move much better.
	glm::vec3 cnt;

	mu::Str name; // name in SRF (not FIL)
	mu::Vec<glm::vec3> vertices;
	mu::Vec<bool> vertices_has_smooth_shading; // light it as if the faces around it were one round surface
	bool is_smooth_by_angle; // no mesh of the model says which are, so what is nearly flat is. Set by _model_adjust_after_loading()
	mu::Vec<Face> faces;
	mu::Vec<uint64_t> gfs; // ???
	mu::Vec<uint64_t> zls; // ids of faces to create a light sprite at the center of them
	mu::Vec<uint64_t> zzs; // ???
	mu::Vec<Mesh> children;
	mu::Vec<AnimationState> animation_states; // STA
	AnimationState initial_state; // POS, should be kept const after init
	glm::mat4 animation {1.0f};   // where the STAs put it now, relative to POS
	glm::mat4 at_rest {1.0f};     // from its vertices to the model when nothing is animated, never changes

	// set by mesh_load_to_gpu()
	GpuBuf gpu_buf;
	GpuBuf facade;              // of a building: its opaque faces again, with windows and doors. Set by facade_load_to_gpu()
	size_t num_opaque_vertices; // they come first in gpu_buf
	GpuBuf round_buf;           // the opaque ones again with more triangles where it's round, see round.h. Often empty
	AABB bounds;                // of the vertices of this mesh, without its children
	mu::Vec<TransparentFace> transparent_faces;
	float wheel_radius; // metres, around the x axis through CNT, 0 if it isn't a wheel

	// physics
	glm::mat4 transformation; // set by meshes_transform()
	glm::vec3 translation;
	glm::vec3 rotation; // heading, pitch, bank. See transformation_matrix()
	bool visible;

	bool render_pos_axis;
	bool render_cnt_axis;
};

// Set Face::twin of all faces, by where they are when nothing is animated.
void meshes_find_twins(mu::Vec<Mesh>& meshes);

// set Face::is_glass
void meshes_find_glass(mu::Vec<Mesh>& meshes);

// The same for the few aircraft whose colors say something wrong. Only the picture knows about glass
void meshes_correct_glass(mu::Vec<Mesh>& meshes, mu::StrView aircraft);

// The opaque triangles, round ones if there are any
inline GpuBuf mesh_opaque(const Mesh& self, bool is_round) {
	return is_round && self.round_buf.len > 0 ? self.round_buf : GpuBuf { self.gpu_buf.handle, self.num_opaque_vertices };
}

// triangles of all faces, also sets num_opaque_vertices and transparent_faces
mu::Vec<MeshVertex> mesh_vertices(Mesh& self);

void mesh_load_to_gpu(Mesh& self);

void mesh_unload_from_gpu(Mesh& self);

// every mesh before its children, f returns false to skip the children of the mesh
void meshes_foreach(mu::Vec<Mesh>& meshes, std::function<bool(Mesh&)> f);

void meshes_foreach(const mu::Vec<Mesh>& meshes, std::function<bool(const Mesh&)> f);

// Put the mesh between two of its STAs, alpha: 0 is at `from`, 1 is at `to`. Does nothing if it doesn't have them.
// It turns around one axis all the way. On the way it's visible if it is at any of the two ends.
void mesh_animate(Mesh& self, size_t from, size_t to, float alpha);

// For what is only there when it's on, like lights: at STA 1 if it has one, and hidden when it's off, whatever STA 0 says.
void mesh_animate_switch(Mesh& self, bool on);

// place the meshes and their children, parent is where the model is
void meshes_transform(mu::Vec<Mesh>& meshes, const glm::mat4& parent);

AABB aabb_from_meshes(const mu::Vec<Mesh>& meshes);

// DNM See https://ysflightsim.fandom.com/wiki/DynaModel_Files
struct Model {
	mu::Vec<Mesh> meshes;
	bool has_round_bufs = false; // see round.h
};

Mesh _mesh_from_srf_str(Parser& parser, mu::StrView name);

void _model_adjust_after_loading(Model& self);

Model _model_from_dnm_str(Parser& parser);

// empty if the file is malformed
Model model_from_dnm_file(mu::StrView dnm_file_abs_path);

// empty if the file is malformed
Model model_from_srf_file(mu::StrView srf_file_abs_path);
