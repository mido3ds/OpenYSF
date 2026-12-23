// Vertices of a house of a village, see nature_render.cpp
#include "uniforms.h"
#include "terrain.h"
#include "nature.h"

layout(location = 0) in vec4 position; // x and z in widths and depths, y in heights of the walls, w in heights of the roof above that
layout(location = 1) in vec3 normal;   // of a roof it's 0, -1 and the side
layout(location = 2) in float part;    // 0 for walls, 1 for the roof, 2 for the chimney
layout(location = 3) in vec3 instance_position;
layout(location = 4) in float instance_shape;
layout(location = 5) in float instance_heading;

vec3 house_turned(vec3 v) {
	float s = sin(instance_heading), c = cos(instance_heading);
	return vec3(v.x * c + v.z * s, v.y, v.z * c - v.x * s);
}

// around the middle of its ground, y is up
vec3 house_vertex(vec4 size) {
	return vec3(position.x * size.x, position.y * size.z + position.w * size.w, position.z * size.y);
}
