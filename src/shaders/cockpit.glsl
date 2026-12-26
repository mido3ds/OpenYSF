// Light inside of a cockpit: the sun comes in through the open canopy, and only what the cockpit consists of hides it. For the fragment
// shader of meshes, after world.glsl.

// shortcut: a part of the sun everywhere, for Detail Low and what the picture below doesn't reach
const float SUN_WITHOUT_SHADOWS = 0.35;

TEXTURE(1) sampler2DShadow cockpit_shadow; // depth of the cockpit as the sun sees it, see _cockpit_shadow_draw()

// how much of the sun nothing of the cockpit hides, 0 to 1
float _sun_in_cockpit(vec3 place, vec3 facing) {
	const float TEXEL = 2.0 * COCKPIT_SHADOW_RADIUS / COCKPIT_SHADOW_SIZE;
	// Above the surface by as much as the samples reach to the side, or it would be in its own shadow. Not towards the sun, because a floor
	// would be outside of a thin wall there
	vec3 at = (frame.cockpit_shadow * vec4(place + facing * 3.0 * TEXEL, 1.0)).xyz;
	vec2 uv = vec2(at.x, -at.y) * 0.5 + 0.5;
	float depth = max(at.z, 0.0), light = 0.0; // see sunlit()
	for (int i = 0; i < 9; i++) { // weights 1, 2, 1 along both axes, and the texture filters each of them
		vec2 to = vec2(i % 3, i / 3) - 1.0;
		light += (2.0 - abs(to.x)) * (2.0 - abs(to.y)) / 16.0 * textureLod(cockpit_shadow, vec3(uv + to / COCKPIT_SHADOW_SIZE, depth), 0.0);
	}
	return mix(light, SUN_WITHOUT_SHADOWS, smoothstep(0.9, 1.0, max(abs(at.x), abs(at.y))));
}

// How much of the sun a surface gets, and what of it comes from everywhere, because lit walls and the canopy scatter it
vec2 cockpit_sun(vec3 place, vec3 facing, float open, bool has_shadows) {
	const float SCATTERED = 0.12; // guessed
	float slanted = max(dot(facing, frame.light_dir), 0.0);
	float sun = !has_shadows ? SUN_WITHOUT_SHADOWS * open * slanted : slanted > 0.0 ? slanted * _sun_in_cockpit(place, facing) : 0.0;
	return vec2(sun, SCATTERED) * sun_through_clouds(place);
}
