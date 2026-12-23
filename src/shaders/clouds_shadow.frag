// What clouds leave of the sun, for each place of the ground that moves with them. red: how much they hide, green and blue: mean and
// deviation of their altitude in kilometres, so that what is above them has none of it
#include "uniforms.h"
#include "terrain.h"
#include "clouds.h"

layout(std140, set = 3, binding = 0) uniform Shadow_ { CloudShadow look; };
layout(set = 2, binding = 0) uniform sampler2D cloud_map;
layout(set = 2, binding = 1) uniform sampler3D cloud_billows;
layout(location = 0) out vec4 out_color;

#include "clouds.glsl"

const float SIZE = 1024.0;

void main() {
	vec2 ground = gl_FragCoord.xy / SIZE * CLOUDS_PERIOD;
	float left = 1.0, mean = 0.0, square = 0.0;
	for (int i = int(look.count) - 1; i >= 0; i--) { // the way that the light takes
		vec3 layer = look.layers[i].xyz;
		const int STEPS = 64;
		float size = (layer.y - layer.x) / float(STEPS), along = size * length(vec3(look.slope, 1.0)), away;
		for (int k = STEPS - 1; k >= 0; k--) {
			float altitude = layer.x + (float(k) + 0.5) * size;
			vec3 at = vec3(ground + look.slope * altitude, altitude).xzy;
			float part = left * (1.0 - exp(-cloud_density(layer, at, false, away) * EXTINCTION * along));
			altitude *= 0.001;
			mean += part * altitude;
			square += part * altitude * altitude;
			left -= part;
		}
	}
	float hidden = 1.0 - left;
	mean /= max(hidden, 0.0001);
	out_color = vec4(hidden, mean, sqrt(max(square / max(hidden, 0.0001) - mean * mean, 0.0)), 1.0);
}
