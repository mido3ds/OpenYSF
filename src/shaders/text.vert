layout(location = 0) in vec4 position; // in clip space already
layout(location = 1) in vec4 color;
layout(location = 2) in vec2 uv;

layout(location = 0) out vec4 out_color;
layout(location = 1) out vec2 out_uv;

void main() {
	gl_Position = position;
	out_color = color;
	out_uv = uv;
}
