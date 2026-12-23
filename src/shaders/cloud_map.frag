// cloud_cover_at() for the whole sky
#include "uniforms.h"
#include "terrain.h"
#include "clouds.h"

layout(location = 0) out vec4 out_color;

const float SIZE = 1024.0;

void main() {
	out_color = vec4(cloud_cover_at(gl_FragCoord.xy / SIZE * CLOUDS_PERIOD));
}
