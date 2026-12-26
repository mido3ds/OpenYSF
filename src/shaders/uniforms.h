// What the CPU tells the shaders. Both C++ (in namespace uniforms) and GLSL read this file, so a vec3 always has a float after it
// and a vec2 another vec2, and the size of each struct is a multiple of 16. That's how both lay it out the same.
//
// `place` is around the camera with the axes of the world: +y is down. Light is linear, 1 makes a white surface as bright as the
// picture can show.

const int SPOTS_MAX = 4; // landing lights
const int LAND_MAP_LEVELS = 5; // see land_map.h
const int CLOUD_LAYERS_MAX = 4; // that are drawn
const float CLOUDS_PERIOD = 65536.0f; // metres, the sky repeats after that along x and z
const int SHADOWS_MAX = 4; // cells of the shadow texture, two rows of two. The first ones are finer and nearer

// The sun sees so much around the eye of the pilot (metres), in a picture of so many pixels
const float COCKPIT_SHADOW_RADIUS = 2.0f, COCKPIT_SHADOW_SIZE = 2048.0f;

// one for each view
struct Frame {
	mat4 projection_rotation; // from a place to clip space
	mat4 view_inverse;        // from the axes of the picture to those of the world
	vec2 view_center;         // PerspectiveProjection::center
	vec2 view_scale;          // from clip space around view_center to metres
	vec3 camera_pos;          // in the world
	float near_plane;
	vec3 light_dir;           // to the sun, or to the moon
	float spots_count;
	vec3 sunlight;            // on a surface that faces it
	float haze_density;       // near the sea, 1 / distance where a third of the light is left
	vec3 ambient;             // on what looks up, and on what looks down
	float clouds_count;       // layers
	vec3 ambient_below;
	float altitude;           // kilometres
	vec3 sun_dir;             // even if it's below the horizon
	float shadows_count;
	vec3 sky_scale;           // from the table of the sky to light
	float stars;              // how bright
	vec3 sky_night;           // light of the sky that doesn't come from the sun
	float detail;             // 0 to 2, see GraphicsQuality
	vec3 sunlight_ground;     // same as sunlight and ambient, but at the ground and not at the camera
	float time;               // seconds, for waves
	vec3 ambient_ground;
	float trees_end;          // metres, forests farther away are only a picture on the ground
	vec3 tile_origin;         // where the camera is in a cube of 16384 m, so that patterns are exact far away from the origin too
	float _unused1;
	vec3 clouds_ambient;      // same as ambient, where clouds hide the whole sky
	float clouds_hide;        // how much of the sky they hide from the camera
	vec4 clouds[CLOUD_LAYERS_MAX]; // bottom and top in metres, coverage, and how much of the sky it hides from what is below, the lowest first
	vec2 clouds_origin;       // where the camera is in the air that moves with the clouds, see clouds.h
	vec2 clouds_slope;        // to the sun: metres along x and z for each metre up
	vec4 clouds_view;         // the view in clouds_light: its first pixel in the picture, and 1 / its size
	vec4 spots_position[SPOTS_MAX], spots_direction[SPOTS_MAX];
	mat4 shadows[SHADOWS_MAX]; // from a place to -1..1 in x and y, and to its depth in z
	vec4 shadows_texel;       // metres that a texel of each is wide
	vec4 land_map[LAND_MAP_LEVELS]; // where the camera is from the middle of each level (x, z), how wide it is, in metres, and its layer in the pictures
	mat4 cockpit_shadow;      // same as shadows, for the inside of the cockpit
	vec4 corners_view;        // the view in the pictures of corners.h: its first pixel in the picture, 1 if there are some, and how wide a pixel of them is at 1 m
};

struct Placement {
	mat4 model; // to a place
};

struct MeshLook {
	vec3 gradient_bottom_color;
	float gradient_bottom_y;
	vec3 gradient_top_color;
	float gradient_top_y; // same as the bottom without a gradient
	float brightness;
	float is_inside; // of the cockpit, 2 if cockpit_shadow has it
	float gloss;     // 1 is new paint, 0 is bare stone
	float ground_y;  // around the camera, what stands there is dirty near it. Far below without a ground
	float water_y;   // around the camera, surface of the water that it's in. Far below without one
	float down_x, down_y, down_z; // of a cockpit, unit
	float is_flame; // all of it shines, see glow.h
	float _unused0, _unused1, _unused2;
};

const int SOOT_MAX = 8, HOLES_MAX = 7;

// The surface of an aircraft, a vehicle or a ship, see paint.glsl. Places are in the model at rest: x to the right, y down, z to the nose
struct Paint {
	vec4 soot[SOOT_MAX]; // where smoke comes out, and how wide it is there
	float soot_count;
	float panel;         // metres, 0 for what has none
	float dirt;          // that the air blows back, 1 for what flies
	float holes_count;
	vec4 holes[HOLES_MAX]; // where it was hit, and how far around that something is missing
	vec3 eye;            // where the camera is in the model
	float _unused0;
};

struct PictureColors {
	vec4 colors[2]; // of the odd and the even vertices along a gradient
};

struct PictureLook {
	float has_texture;
	float is_land; // see Primitive2D
	float _unused0, _unused1;
};

// of the refined cells of a terrain, see terrain.h
struct TerrainLook {
	vec2 cell_size;
	float quads; // of a cell along each side, in the picture of the heights
	float wave;
	vec2 cells;  // along x and z
	vec2 first;  // of the quads that are drawn to that picture, in place of the one at its corner
	float quads_finest; // see TerrainShape::quads
	float wraps; // after so many quads the picture begins again, 0 if it has the whole terrain
	float _unused0, _unused1;
};

struct TerrainFaces {
	mat4 turn; // from the axes of the terrain to those of the world
	vec3 gradient_bottom_color;
	float gradient_bottom_y;
	vec3 gradient_top_color;
	float gradient_top_y; // same as the bottom without a gradient
	float has_picture;
	float is_land; // else somebody has built it, and it's as in the file
	float near_quads; // of a cell along each side, in the finer picture of what is near. 0 without one
	float near_end;   // metres, how far that goes
};

// a level of the map, see land_map.h
struct LandMapLook {
	vec2 center;       // x and z in the world
	float size;        // metres
	float size_in_file; // same, of the picture of what the file has there
	vec2 cells_corner, cells_size; // where LandMap::cells are in the world
	float kind;        // of the file: 0 for the color of the land, 1 for shallow water. Of the map: 0 for LandPictures::colors, 1 for its shore
	float _unused0, _unused1, _unused2;
};

// Layers of the pictures that land_texture.frag makes, see land.glsl
const int LAND_GRASS = 0, LAND_DRY = 1, LAND_SOIL = 2, LAND_SAND = 3, LAND_ROCK = 4, LAND_SNOW = 5, LAND_PAVED = 6, LAND_NOISE = 7,
	LAND_WAVES = 8, LAND_FOREST = 9;
const int LAND_LAYERS = 10;

struct LandTexture {
	float layer;
	float is_bumps; // else its colors
	float _unused0, _unused1;
};

// trees of a square of the ground, or houses of a village
struct NatureLook {
	vec3 place;  // where their middle or their corner is
	float _unused0;
	vec3 right;  // leaves are pictures that face this way. Of a shadow it's how the sun sees them
	float end;   // metres, no trees are farther away
	vec3 up;
	float _unused1;
	mat4 to_clip; // from a place
};

struct CloudView {
	vec2 size; // pixels of the picture that have clouds
	float _unused0, _unused1;
};

// how exact clouds are
struct CloudLook {
	float range;               // metres, none are farther away
	float steps, light_steps;  // at most along a ray, and from each of them to the sun
	float step_min, step_part; // metres, and more by that part of the distance
	float _unused0, _unused1, _unused2;
};

struct CloudShadow {
	vec4 layers[CLOUD_LAYERS_MAX]; // same as Frame::clouds
	vec2 slope;                    // same as Frame::clouds_slope
	float count;
	float _unused0;
};

struct LightsLook {
	vec2 picture_size;        // pixels
	float pixels, pixels_min; // width at one metre, and of far lights
	float strength_min;
	float _unused0, _unused1, _unused2;
};

// Half floats are too coarse for the light of the sky at night, so its table has more of it.
const float SKY_TABLE_SCALE = 1024.0f;

// what the tables of the sky are about, see atmosphere.h
struct SkyTables {
	float haze;
	float sun_up;   // sine of its elevation
	float altitude; // kilometres
	float _unused0;
};

// Windows and doors on the walls of buildings, see facade.cpp. uv of MeshVertex counts cells along the wall and up from the ground
const float FACADE_CELL = 3.0f, FACADE_STOREY = 3.2f; // metres, how wide and how high a cell is
const float FACADE_ROWS = 256.0f; // uv.y is the kind times that, and the storey, of which the lowest one is 1
const int FACADE_WINDOWS = 1, FACADE_OFFICES = 2, FACADE_GLASS = 3, FACADE_HALL = 4, FACADE_ENTRANCE = 5, FACADE_GATE = 6;

const float CORNERS_END = 1000.0f; // metres, farther away nobody sees that they are darker

// see corners.h
struct CornerLook {
	vec2 first; // ray to the middle of the upper left pixel, in the axes of the view, where z is -1
	vec2 step;  // from one pixel to the next
	vec2 size;  // pixels of the view
	vec2 _unused0;
};

const int GLOW_LEVELS = 4; // smaller versions of what shines, each half as big
const float WINDOW_GLOW = 0.12f; // of a lamp, windows are big and many

// see glow.h
struct GlowLook {
	vec2 picture_size; // pixels
	float strength;
	float _unused0;
};
