// Uniforms and functions that all shaders of things in the world share.
//
// Depth is near_plane / w: 1 at the near plane and 0 at infinity. In a float that separates things that are a millimetre
// apart in a cockpit and a centimetre apart at a hundred kilometres. So the greater one is in front.

#ifdef VERTEX
	#define UNIFORM_SET 1
	#define RESOURCE_SET 0
#endif
#ifdef FRAGMENT
	#define UNIFORM_SET 3
	#define RESOURCE_SET 2
#endif

#include "uniforms.h"

// slot 0 is the Frame, a shader has its own ones after that
#define UNIFORMS(slot, type, name) layout(std140, set = UNIFORM_SET, binding = slot) uniform type##_ { type name; }

UNIFORMS(0, Frame, frame);

// where it is seen from the camera, z is to the back. clip: x, y and w of gl_Position
vec3 view_position(vec3 clip) {
	return vec3((clip.xy - frame.view_center * clip.z) * frame.view_scale, -clip.z);
}

// how much of a thing the fog leaves
float fog_visible(vec3 clip) {
	float d = length(view_position(clip)) * frame.fog_density;
	return exp(-d * d);
}

// what landing lights add to the light, the slope of the surface doesn't matter. position: view_position()
float spot_light(vec3 position) {
	const float RANGE = 800.0; // metres
	float light = 0.0;
	for (int i = 0; i < int(frame.spots_count); i++) {
		vec3 way = position - frame.spots_position[i].xyz;
		float d = length(way);
		float left = clamp(1.0 - d / RANGE, 0.0, 1.0);
		light += smoothstep(0.94, 0.99, dot(way, frame.spots_direction[i].xyz) / max(d, 0.01)) * left * left;
	}
	return min(light, 1.0);
}

// the sun that level water mirrors to the camera. place: view_position()
vec3 glint(vec3 place) {
	return frame.glint_light * pow(max(dot(normalize(place), frame.glint_dir), 0.0), 30.0); // waves make it wide
}
