#pragma once

// GLSL of canvas.cpp

// Uniforms and functions that all shaders of things in the world share, _program_use() in canvas.cpp sets them.
//
// The depth buffer is logarithmic: it separates things that are a millimetre apart in a cockpit and a centimetre apart at
// ten kilometres. With the usual depth the same buffer had steps of metres at a kilometre, so faces flickered.
#define GLSL_WORLD_FUNCTIONS R"GLSL(
	#version 330 core

	uniform float depth_scale; // 1 / log2(1 + far)
	uniform vec2 view_center;  // PerspectiveProjection::center
	uniform vec2 view_scale;   // from clip space around view_center to metres
	uniform float fog_density;
	uniform vec3 haze_color;

	// w: metres in front of the camera
	float depth_at(float w) {
		return log2(1.0 + max(w, 0.0)) * depth_scale;
	}

	// where it is seen from the camera, z is to the back. clip: x, y and w of gl_Position
	vec3 view_position(vec3 clip) {
		return vec3((clip.xy - view_center * clip.z) * view_scale, -clip.z);
	}

	// how much of a thing the fog leaves
	float fog_visible(vec3 clip) {
		float d = length(view_position(clip)) * fog_density;
		return exp(-d * d);
	}

	// landing lights, in the coordinates of view_position()
	const int SPOTS_MAX = 4;
	uniform int spots_count;
	uniform vec3 spots_position[SPOTS_MAX], spots_direction[SPOTS_MAX];

	// what they add to the light, the slope of the surface doesn't matter
	float spot_light(vec3 position) {
		const float RANGE = 800.0; // metres
		float light = 0.0;
		for (int i = 0; i < spots_count; i++) {
			vec3 way = position - spots_position[i];
			float d = length(way);
			float left = clamp(1.0 - d / RANGE, 0.0, 1.0);
			light += smoothstep(0.94, 0.99, dot(way, spots_direction[i]) / max(d, 0.01)) * left * left;
		}
		return min(light, 1.0);
	}

	// the sun that level water mirrors to the camera. place: in the coordinates of view_position()
	uniform vec3 glint_dir, glint_light;
	vec3 glint(vec3 place) {
		return glint_light * pow(max(dot(normalize(place), glint_dir), 0.0), 30.0); // waves make it wide
	}
)GLSL"

constexpr const char* MESHES_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec3 attr_position;
	layout (location = 1) in vec4 attr_color;
	layout (location = 2) in vec3 attr_normal;    // zero -> bright, light and night don't change it
	layout (location = 3) in vec2 attr_uv;
	layout (location = 4) in float attr_one_sided; // not zero -> only seen from where the normal points to
	layout (location = 5) in float attr_layer;     // the higher ones lie on others in the same plane

	uniform mat4 projection_view_model;
	uniform mat3 model_normal;

	out float vs_vertex_y;
	out vec4 vs_color;
	out vec3 vs_normal;
	centroid out vec3 vs_clip; // see the fragment shader
	out vec2 vs_uv;
	flat out float vs_one_sided;
	flat out float vs_layer;

	void main() {
		gl_Position = projection_view_model * vec4(attr_position, 1.0);
		vs_clip = gl_Position.xyw;
		vs_layer = attr_layer;
		vs_color = attr_color;
		vs_vertex_y = attr_position.y;
		vs_normal = model_normal * attr_normal;
		vs_uv = attr_uv;
		vs_one_sided = attr_one_sided;
	}
)GLSL";

constexpr const char* MESHES_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in float vs_vertex_y;
	in vec4 vs_color;
	in vec3 vs_normal;
	centroid in vec3 vs_clip; // depth of the middle of a pixel that a face only touches may be nearer than all of that face
	in vec2 vs_uv;
	flat in float vs_one_sided;
	flat in float vs_layer;

	out vec4 out_fragcolor;

	uniform bool gradient_enabled;
	uniform float gradient_bottom_y, gradient_top_y;
	uniform vec3 gradient_bottom_color, gradient_top_color;

	uniform bool lighting_enabled;
	uniform vec3 sun_dir, ambient, sunlight;
	uniform float brightness;

	uniform sampler2D color_texture;

	void main() {
		if (vs_color.a == 0.0 || (vs_one_sided != 0.0 && !gl_FrontFacing)) {
			discard;
		}

		vec4 color = vs_color;
		if (gradient_enabled) {
			float alpha = (vs_vertex_y - gradient_bottom_y) / (gradient_top_y - gradient_bottom_y);
			color = vec4(mix(gradient_bottom_color, gradient_top_color, clamp(alpha, 0.0, 1.0)), 1.0);
		}
		color *= texture(color_texture, vs_uv);
		color.rgb *= brightness;

		if (lighting_enabled) {
			if (dot(vs_normal, vs_normal) > 0.0) {
				// everything is drawn from both sides
				vec3 normal = normalize(gl_FrontFacing ? vs_normal : -vs_normal);
				color.rgb *= ambient + sunlight * max(dot(normal, sun_dir), 0.0) + spot_light(view_position(vs_clip));
			}
		}

		out_fragcolor = vec4(mix(haze_color, color.rgb, fog_visible(vs_clip)), color.a);
		gl_FragDepth = depth_at(vs_clip.z * (1.0 - 2e-5 * vs_layer));
	}
)GLSL";

// flattened aircraft
constexpr const char* SHADOWS_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec3 attr_position;

	uniform mat4 projection_view_model;

	out vec3 vs_clip;

	void main() {
		gl_Position = projection_view_model * vec4(attr_position, 1.0);
		vs_clip = gl_Position.xyw;
	}
)GLSL";

constexpr const char* SHADOWS_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec3 vs_clip;

	out vec4 out_fragcolor;

	uniform float strength;

	void main() {
		out_fragcolor = vec4(0.0, 0.0, 0.0, strength * fog_visible(vs_clip));
		gl_FragDepth = depth_at(vs_clip.z * 0.999); // above the ground that it lies on
	}
)GLSL";

constexpr const char* GND_PICS_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec2 attr_position;
	layout (location = 1) in vec2 attr_uv;

	uniform mat4 projection_view_model;
	uniform mat4 model;

	uniform vec3 primitive_color[2];
	uniform bool gradient_enabled;

	out vec3 vs_clip;
	out vec3 vs_color;
	out vec2 vs_uv;
	out vec2 vs_tile_uv;

	const int color_indices[6] = int[] (
		0, 1, 1,
		0, 0, 1
	);

	void main() {
		vec4 position = vec4(attr_position.x, 0.0, attr_position.y, 1.0);
		gl_Position = projection_view_model * position;
		vs_clip = gl_Position.xyw;
		vs_color = primitive_color[gradient_enabled ? color_indices[gl_VertexID % 6] : 0];
		vs_uv = attr_uv;
		vs_tile_uv = (model * position).xz / 600.0;
	}
)GLSL";

constexpr const char* GND_PICS_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec3 vs_clip;
	in vec3 vs_color;
	in vec2 vs_uv;
	in vec2 vs_tile_uv;

	out vec4 out_fragcolor;

	uniform bool tex_enabled;
	uniform sampler2D color_texture;
	uniform sampler2D tile_texture;
	uniform vec3 light;
	uniform bool specular;

	void main() {
		vec3 place = view_position(vs_clip);
		vec4 color = vec4(vs_color * (light + spot_light(place)) + (specular ? glint(place) : vec3(0.0)), 1.0);
		if (tex_enabled) {
			color *= texture(color_texture, vs_uv);
		} else {
			color.rgb *= texture(tile_texture, vs_tile_uv).r;
		}
		out_fragcolor = vec4(mix(haze_color, color.rgb, fog_visible(vs_clip)), color.a);
		gl_FragDepth = depth_at(vs_clip.z * 0.9999 - 0.1); // above the terrain that it lies on
	}
)GLSL";

// a quad that covers the picture, vs_ray goes from the camera through the pixel, one metre to the front
constexpr const char* RAYS_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec2 attr_position;

	uniform mat3 view_inverse;

	out vec3 vs_ray;
	out vec3 vs_view_ray; // the same one in the coordinates of view_position()

	void main() {
		gl_Position = vec4(attr_position, 0.0, 1.0);
		vs_view_ray = view_position(vec3(attr_position, 1.0));
		vs_ray = view_inverse * vs_view_ray;
	}
)GLSL";

constexpr const char* GROUND_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec3 vs_ray;
	in vec3 vs_view_ray;

	out vec4 out_fragcolor;

	uniform vec3 camera_pos;
	uniform vec3 ground_color, ground_light, sky_color;
	uniform bool specular;
	uniform float haze_density;
	uniform sampler2D tile_texture;

	const float HAZE_TOP = 2000.0; // metres, above is clear air

	void main() {
		vec3 dir = normalize(vs_ray);

		// the ground is at y=0, and +y is down
		float t = dir.y == 0.0 ? 0.0 : -camera_pos.y / dir.y;
		vec3 pos = camera_pos + dir * max(t, 0.0);
		vec3 tile = texture(tile_texture, pos.xz / 600.0).rrr; // not in the branch, derivatives are undefined there

		if (t > 0.0) {
			float d = t * fog_density;
			vec3 light = ground_light + spot_light(vs_view_ray * (t / length(vs_ray)));
			out_fragcolor = vec4(mix(haze_color, (ground_color * light + (specular ? glint(vs_view_ray) : vec3(0.0))) * tile, exp(-d * d)), 1.0);
		} else {
			// the lower the sky the longer the way through the haze
			float d = HAZE_TOP / max(-dir.y, 0.0001) * haze_density;
			out_fragcolor = vec4(mix(haze_color, sky_color, exp(-d * d)), 1.0);
		}
	}
)GLSL";

// one side of a cloud layer
constexpr const char* CLOUDS_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec3 vs_ray;

	out vec4 out_fragcolor;

	uniform vec3 camera_pos;
	uniform vec3 color;
	uniform float altitude_y, coverage;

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
		float t = (altitude_y - camera_pos.y) / vs_ray.y;
		if (!(t > 0.0 && t < 1.0e6)) {
			discard;
		}

		vec2 pos = (camera_pos.xz + vs_ray.xz * t) / 1500.0;
		float density = (noise(pos) * 8.0 + noise(pos * 2.0) * 4.0 + noise(pos * 4.0) * 2.0 + noise(pos * 8.0)) / 15.0;
		// noise is between 0.2 and 0.8 nearly everywhere
		float alpha = smoothstep(-0.08, 0.08, density - mix(0.8, 0.1, coverage));
		if (alpha == 0.0) {
			discard;
		}

		float d = length(vs_ray) * t * fog_density;
		out_fragcolor = vec4(mix(haze_color, color * (0.85 + 0.3 * density), exp(-d * d)), alpha);
		gl_FragDepth = depth_at(t);
	}
)GLSL";

// round lights that always face the camera
constexpr const char* LIGHTS_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec3 attr_position;
	layout (location = 1) in vec3 attr_color;

	uniform mat4 projection_view_model;
	uniform float pixels, pixels_min; // width at one metre, and of far lights
	uniform float strength_min;

	out vec3 vs_clip;
	out vec3 vs_color;
	out float vs_strength;

	void main() {
		gl_Position = projection_view_model * vec4(attr_position, 1.0);
		vs_clip = gl_Position.xyw;
		vs_color = attr_color;

		// far ones get darker as they can't get smaller
		float size = pixels / max(gl_Position.w, 0.01);
		gl_PointSize = clamp(size, pixels_min, 64.0);
		vs_strength = clamp(size / pixels_min, strength_min, 1.0);
	}
)GLSL";

constexpr const char* LIGHTS_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec3 vs_clip;
	in vec3 vs_color;
	in float vs_strength;

	out vec4 out_fragcolor;

	void main() {
		float alpha = 1.0 - smoothstep(0.4, 1.0, length(gl_PointCoord * 2.0 - 1.0));
		if (alpha == 0.0) {
			discard;
		}
		out_fragcolor = vec4(vs_color, alpha * vs_strength * fog_visible(vs_clip));
		gl_FragDepth = depth_at(vs_clip.z * 0.998 - 0.3); // in front of the lamp
	}
)GLSL";

// smoke, fire, trails and clouds
constexpr const char* SPRITES_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec3 attr_position;
	layout (location = 1) in vec4 attr_color;
	layout (location = 2) in vec3 attr_uv;
	layout (location = 3) in float attr_glow;

	uniform mat4 projection_view_model;

	out vec3 vs_clip;
	out vec4 vs_color;
	out vec3 vs_uv;
	out float vs_glow;

	void main() {
		gl_Position = projection_view_model * vec4(attr_position, 1.0);
		vs_clip = gl_Position.xyw;
		vs_color = attr_color;
		vs_uv = attr_uv;
		vs_glow = attr_glow;
	}
)GLSL";

// Colors are multiplied by their alpha already, so what shines and what covers can be drawn together.
constexpr const char* SPRITES_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec3 vs_clip;
	in vec4 vs_color;
	in vec3 vs_uv;
	in float vs_glow;

	out vec4 out_fragcolor;

	uniform sampler2DArray pictures;
	uniform vec3 light;

	void main() {
		float alpha = vs_color.a * texture(pictures, vs_uv).r;
		if (alpha < 0.002) {
			discard;
		}

		float visible = fog_visible(vs_clip);
		vec3 smoke = mix(haze_color, vs_color.rgb * light, visible);
		out_fragcolor = vec4(mix(smoke, vs_color.rgb * visible, vs_glow) * alpha, alpha * (1.0 - vs_glow));
		gl_FragDepth = depth_at(vs_clip.z);
	}
)GLSL";

// vertices of these two are in clip space already

constexpr const char* LINES_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec4 attr_position;
	layout (location = 1) in vec4 attr_color;

	out vec4 vs_color;
	out float vs_w;

	void main() {
		gl_Position = attr_position;
		vs_color = attr_color;
		vs_w = attr_position.w;
	}
)GLSL";

constexpr const char* LINES_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec4 vs_color;
	in float vs_w;

	out vec4 out_fragcolor;

	void main() {
		out_fragcolor = vs_color;
		gl_FragDepth = depth_at(vs_w);
	}
)GLSL";

constexpr const char* TEXT_VERTEX_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	layout (location = 0) in vec4 attr_position;
	layout (location = 1) in vec4 attr_color;
	layout (location = 2) in vec2 attr_uv;

	out vec4 vs_color;
	out vec2 vs_uv;
	out float vs_w;

	void main() {
		gl_Position = attr_position;
		vs_color = attr_color;
		vs_uv = attr_uv;
		vs_w = attr_position.w;
	}
)GLSL";

constexpr const char* TEXT_FRAGMENT_SHADER = GLSL_WORLD_FUNCTIONS R"GLSL(
	in vec4 vs_color;
	in vec2 vs_uv;
	in float vs_w;

	out vec4 out_fragcolor;

	uniform sampler2D glyphs_texture;

	void main() {
		out_fragcolor = vec4(vs_color.rgb, vs_color.a * texture(glyphs_texture, vs_uv).r);
		gl_FragDepth = depth_at(vs_w);
	}
)GLSL";
