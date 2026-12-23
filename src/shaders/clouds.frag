// one side of a cloud layer
#include "world.glsl"

layout(location = 0) in vec3 ray;

UNIFORMS(1, CloudLook, cloud);

layout(location = 0) out vec4 out_color;

float random(vec2 p) {
	return fract(sin(dot(mod(p, 1024.0), vec2(12.9898, 78.233))) * 43758.5453);
}

float noise(vec2 p) {
	vec2 i = floor(p), f = p - i;
	f = f * f * (3.0 - 2.0 * f);
	return mix(
		mix(random(i), random(i + vec2(1, 0)), f.x),
		mix(random(i + vec2(0, 1)), random(i + vec2(1, 1)), f.x), f.y);
}

void main() {
	float t = (cloud.altitude_y - frame.camera_pos.y) / ray.y;
	if (!(t > 0.0 && t < 1.0e6)) {
		discard;
	}

	vec3 place = ray * t;
	vec2 pos = (frame.camera_pos.xz + place.xz) / 1500.0;
	float density = (noise(pos) * 8.0 + noise(pos * 2.0) * 4.0 + noise(pos * 4.0) * 2.0 + noise(pos * 8.0)) / 15.0;
	// noise is between 0.2 and 0.8 nearly everywhere
	float alpha = smoothstep(-0.08, 0.08, density - mix(0.8, 0.1, cloud.coverage));
	if (alpha == 0.0) {
		discard;
	}

	vec3 light = frame.ambient * 1.2 + frame.sunlight * cloud.from_above * 0.7;
	out_color = vec4(shown(through_air(light * (0.85 + 0.3 * density), place)), alpha);
	gl_FragDepth = min(frame.near_plane / t, 1.0);
}
