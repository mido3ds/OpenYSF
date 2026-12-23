// What the CPU tells the shaders. Both C++ (in namespace uniforms) and GLSL read this file, so a vec3 always has a float after it
// and a vec2 another vec2, and the size of each struct is a multiple of 16. That's how both lay it out the same.
//
// `place` is around the camera with the axes of the world: +y is down. Light is linear, 1 makes a white surface as bright as the
// picture can show.

const int SPOTS_MAX = 4; // landing lights
const int SHADOWS_MAX = 4; // cells of the shadow texture, two rows of two. The first ones are finer and nearer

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
	float cloud_density;      // same as haze_density, of the cloud around the camera
	vec3 ambient_below;
	float altitude;           // kilometres
	vec3 sun_dir;             // even if it's below the horizon
	float shadows_count;
	vec3 sky_scale;           // from the table of the sky to light
	float stars;              // how bright
	vec3 sky_night;           // light of the sky that doesn't come from the sun
	float in_cloud;           // 1 if the camera is in the middle of one
	vec3 glint_light;         // sun that water mirrors
	float _unused1;
	vec4 spots_position[SPOTS_MAX], spots_direction[SPOTS_MAX];
	mat4 shadows[SHADOWS_MAX]; // from a place to -1..1 in x and y, and to its depth in z
	vec4 shadows_texel;       // metres that a texel of each is wide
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
	float is_inside; // of the cockpit, no shadow falls on it
	float _unused1, _unused2;
};

struct PictureColors {
	vec4 colors[2]; // of the odd and the even vertices along a gradient
};

struct PictureLook {
	float has_texture, specular;
	float _unused0, _unused1;
};

struct GroundLook {
	vec3 color;
	float specular;
};

struct CloudLook {
	float altitude_y;
	float coverage;
	float from_above;
	float _unused0;
};

struct LightsLook {
	vec2 picture_size;        // pixels
	float pixels, pixels_min; // width at one metre, and of far lights
	float strength_min;
	float _unused0, _unused1, _unused2;
};

// what the tables of the sky are about, see atmosphere.h
struct SkyTables {
	float haze;
	float sun_up;   // sine of its elevation
	float altitude; // kilometres
	float _unused0;
};
