// Vertices of a tree, see nature_render.cpp. For the picture and for the shadow.
#include "uniforms.h"
#include "terrain.h"
#include "nature.h"

layout(location = 0) in vec3 position; // x and z in radii of the crown, y in heights of the tree
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 card;     // how far from there along NatureLook::right and up, in radii
layout(location = 3) in vec3 uv;       // z: 0 is bark, 1 is a ball of leaves and 2 are needles
layout(location = 4) in vec3 instance_position;
layout(location = 5) in float instance_shape;

// where it is
vec3 tree_vertex(NatureLook look, out vec3 turned, out float radius) {
	float random = fract(instance_shape), angle = random * 43.0;
	vec2 size = tree_size(floor(instance_shape));
	mat2 turn = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
	vec3 foot = look.place + instance_position;
	size *= 1.0 - smoothstep(0.85 * look.end, look.end, length(foot)); // nobody sees them come and go
	radius = size.y;
	turned = vec3(turn * normal.xz, normal.y).xzy;
	vec3 at = vec3(turn * position.xz * size.y, position.y * size.x).xzy;
	return foot + at + (look.right * card.x + look.up * card.y) * size.y;
}
