// spreads it: a little far away, and more of it near by
#include "uniforms.h"

layout(set = 2, binding = 0) uniform sampler2D source;

layout(location = 0) out vec4 out_light;

// a smooth surface over the pixels of a smaller version, by a cubic B-spline. Between four pixels at once, the texture mixes them
vec3 smooth_at(vec2 uv, int level) {
	vec2 size = vec2(textureSize(source, level)), at = uv * size - 0.5, f = fract(at), g = 1.0 - f;
	vec2 w0 = g * g * g / 6.0, w1 = 2.0 / 3.0 - 0.5 * f * f * (2.0 - f), w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;
	vec2 low = w0 + w1, high = w2 + w3, a = (floor(at) - 0.5 + w1 / low) / size, b = (floor(at) + 1.5 + w3 / high) / size;
	float lod = float(level);
	return low.y * (low.x * textureLod(source, a, lod).rgb + high.x * textureLod(source, vec2(b.x, a.y), lod).rgb)
		+ high.y * (low.x * textureLod(source, vec2(a.x, b.y), lod).rgb + high.x * textureLod(source, b, lod).rgb);
}

void main() {
	vec2 uv = gl_FragCoord.xy / vec2(textureSize(source, 0));
	// shortcut: as many pixels wide on any screen, so less of the picture on a big one. Take other levels there when somebody has one
	const float PARTS[GLOW_LEVELS] = float[](0.40, 0.27, 0.18, 0.15);
	vec3 sum = vec3(0.0);
	for (int i = 0; i < GLOW_LEVELS; i++) {
		sum += PARTS[i] * smooth_at(uv, i + 1);
	}
	out_light = vec4(sum, 1.0);
}
