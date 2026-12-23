// A triangle that covers the picture. The ray goes from the camera through the pixel, one metre to the front.
#include "world.glsl"

layout(location = 0) out vec3 out_ray;
layout(location = 1) out vec3 out_view_ray; // the same one in the coordinates of view_position()

void main() {
	vec2 corner = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
	gl_Position = vec4(corner, 0.0, 1.0);
	out_view_ray = view_position(vec3(corner, 1.0));
	out_ray = mat3(frame.view_inverse) * out_view_ray;
}
