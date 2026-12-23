// Where clouds are. Both C++ (src/weather.cpp) and GLSL read this file, so floats end with f. It needs uniforms.h and
// terrain.h before it.
//
// Clouds go with the wind and don't change. `at` is a place in the air that moves with them, x and z in metres.
// A layer is its bottom and top in metres, and its coverage from 0 to 1.

// same as in canvas.h
const float CLOUDS_OVERCAST = 0.9f;

// 1 at some points, one of them in each square of a grid that repeats after `count` squares, and 0 one square away from all of them
float _cloud_heaps(vec2 at, float count) {
	vec2 cell = floor(at);
	float nearest = 1.0f;
	for (int i = 0; i < 9; i++) {
		vec2 other = cell + vec2(float(i % 3) - 1.0f, float(i / 3) - 1.0f);
		vec2 way = other + scattered(mod(other, vec2(count)) + count) - at;
		nearest = min(nearest, dot(way, way));
	}
	return 1.0f - sqrt(nearest);
}

// How far a place is in the middle of a cloud, 0 to 1. Each value is about as frequent as any other, so clouds are where it's more
// than 1 - coverage.
float cloud_cover_at(vec2 at) {
	float sum = 0.45f * _cloud_heaps(at / 2048.0f, 32.0f) + 0.2f * _cloud_heaps(at / 1024.0f, 64.0f) + 0.35f * _cloud_heaps(at / 8192.0f, 8.0f);
	return 1.0f / (1.0f + exp((0.586f - sum) * 17.0f));
}

// How far the clouds of a layer are moved, in metres, so that no two layers look the same
float cloud_shift(vec3 layer) {
	return mod(layer.x * 37.0f, CLOUDS_PERIOD);
}

// How deep inside of a cloud without its billows a place is, in metres. Less than 0 is outside, and the bottom isn't there yet.
float cloud_depth(vec3 layer, float cover, float altitude) {
	float thickness = layer.y - layer.x, height = (altitude - layer.x) / thickness;
	if (layer.z > CLOUDS_OVERCAST) {
		return (0.7f + 0.3f * cover - height) * thickness;
	}
	// The higher the smaller they are. Cover changes by 1 in some 600 metres
	return (cover - 1.0f + layer.z - 0.2f * height / (1.05f - height)) * 600.0f;
}

// Over how many metres clouds become dense
float cloud_edge(vec3 layer) {
	return min(max((layer.y - layer.x) * 0.15f, 1.0f), 60.0f);
}
