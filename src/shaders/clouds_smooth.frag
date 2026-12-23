// Takes the noise out of what clouds.frag has drawn: its steps begin at another distance in each pixel, and in any square of 3x3 pixels they
// are spread evenly
#include "uniforms.h"

layout(std140, set = 3, binding = 0) uniform Frame_ { Frame frame; }; // not needed, but the next shaders do
layout(std140, set = 3, binding = 1) uniform View_ { CloudView view; };
layout(set = 2, binding = 0) uniform sampler2D light;
layout(set = 2, binding = 1) uniform sampler2D distances;

layout(location = 0) out vec4 out_light;
layout(location = 1) out vec4 out_distance;

void main() {
	ivec2 here = ivec2(gl_FragCoord.xy), last = ivec2(view.size) - 1; // what is outside gets the same as the edge
	vec4 sum = vec4(0.0), far = vec4(0.0);
	float seen = 0.0;
	for (int i = 0; i < 9; i++) {
		ivec2 at = clamp(here + ivec2(i % 3, i / 3) - 1, ivec2(0), last);
		vec4 one = texelFetch(light, at, 0);
		float weight = one.a + 0.0001; // where there is no cloud there is no distance either
		sum += one;
		far += texelFetch(distances, at, 0) * weight;
		seen += weight;
	}
	out_light = sum / 9.0;
	out_distance = far / seen;
}
