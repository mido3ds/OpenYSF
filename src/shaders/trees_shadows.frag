layout(location = 0) in vec3 uv;

layout(set = 2, binding = 0) uniform sampler2DArray leaves;

void main() {
	if (uv.z > 0.5 && texture(leaves, vec3(uv.xy, uv.z - 1.0)).a < 0.4) {
		discard;
	}
}
