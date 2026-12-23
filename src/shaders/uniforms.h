// What the CPU tells the shaders. Both C++ (as namespace uniforms, in canvas.cpp) and GLSL read this file, so a vec3 always
// has a float after it and a vec2 another vec2, and the size of each struct is a multiple of 16. That's how both lay it out the same.

const int SPOTS_MAX = 4; // landing lights

// one for each view. Places and directions are around the camera with the axes of the world, unless they say something else
struct Frame {
	mat4 projection_rotation; // from there to clip space
	mat4 view_inverse;        // from view_position() to there
	vec2 view_center;         // PerspectiveProjection::center
	vec2 view_scale;          // from clip space around view_center to metres
	vec3 camera_pos;          // in the world
	float near_plane;
	vec3 haze_color;
	float fog_density;
	vec3 sky_color;
	float haze_density;
	vec3 sun_dir;             // to it
	float spots_count;
	vec3 ambient;
	float _unused0;
	vec3 sunlight;
	float _unused1;
	vec3 glint_dir;           // of view_position()
	float _unused2;
	vec3 glint_light;
	float _unused3;
	vec4 spots_position[SPOTS_MAX], spots_direction[SPOTS_MAX]; // of view_position()
};

// for all vertex shaders of things in the world
struct Placement {
	mat4 projection_view_model;
	mat4 model; // turns normals, and is where a picture lies
};

struct MeshLook {
	vec3 gradient_bottom_color;
	float gradient_bottom_y;
	vec3 gradient_top_color;
	float gradient_top_y; // same as the bottom without a gradient
	float brightness;
	float _unused0, _unused1, _unused2;
};

struct ShadowLook {
	float strength;
	float _unused0, _unused1, _unused2;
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
	vec3 color;
	float altitude_y;
	float coverage;
	float _unused0, _unused1, _unused2;
};

struct LightsLook {
	vec2 picture_size;        // pixels
	float pixels, pixels_min; // width at one metre, and of far lights
	float strength_min;
	float _unused0, _unused1, _unused2;
};
