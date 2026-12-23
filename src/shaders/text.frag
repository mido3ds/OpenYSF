layout(location = 0) in vec4 color;
layout(location = 1) in vec2 uv;

layout(set = 2, binding = 0) uniform sampler2D glyphs;

layout(location = 0) out vec4 out_color;

void main() {
	out_color = vec4(color.rgb, color.a * texture(glyphs, uv).r);
}
