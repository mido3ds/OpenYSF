// Above the picture, whose colors are for the eye already. It adds less where that is bright, like on a photo
layout(set = 2, binding = 0) uniform sampler2D around;

layout(location = 0) out vec4 out_color;

void main() {
	vec3 light = texture(around, gl_FragCoord.xy / (4.0 * vec2(textureSize(around, 0)))).rgb;
	vec3 color = pow(clamp(light, 0.0, 1.0), vec3(1.0 / 2.2));
	float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
	color = max(color + noise * min(color, 1.0 / 255.0), 0.0); // or one would see steps in the dark
	out_color = vec4(color, max(color.r, max(color.g, color.b)));
}
