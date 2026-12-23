// How dense clouds are. Whoever includes it has read terrain.h and clouds.h and declares cloud_map and cloud_billows.

const float EXTINCTION = 0.04; // in a metre of a dense cloud, one sees some 80 m

// How dense a layer is at a place that moves with the clouds: x and z in metres, y the altitude. 0 to 1.
// If there is nothing, out_away is how far it is to the next cloud at least.
float cloud_density(vec3 layer, vec3 at, bool is_fine, out float out_away) {
	out_away = 0.0;
	if (at.y <= layer.x || at.y >= layer.y) {
		return 0.0;
	}
	float cover = textureLod(cloud_map, (at.xz + cloud_shift(layer)) / CLOUDS_PERIOD, 0.0).r;
	float depth = cloud_depth(layer, cover, at.y);
	float size = min((layer.y - layer.x) * 0.6, 300.0); // of the biggest billows
	// It changes by not more than that for each metre
	float thickness = layer.y - layer.x, left = 1.05 - (at.y - layer.x) / thickness;
	float steepest = 1.2 + (layer.z > CLOUDS_OVERCAST ? 0.0006 * thickness : 126.0 / (thickness * left * left));
	out_away = max((-depth - size * 0.7) / steepest, 0.0);
	if (out_away > 0.0) {
		return 0.0;
	}
	// Turned against the grid of the noise, by whole numbers so that it still repeats after CLOUDS_PERIOD. 1830 and 570 m wide
	float billow = textureLod(cloud_billows, vec3(2.0 * at.x + at.z, 2.2 * at.y, 2.0 * at.z - at.x) / 4096.0, 0.0).r;
	depth += (billow - 0.5) * size;
	if (is_fine) {
		depth += (textureLod(cloud_billows, vec3(3.0 * at.x - 2.0 * at.z, 3.6 * at.y, 3.0 * at.z + 2.0 * at.x) / 2048.0 + 0.3, 0.0).r - 0.5) * size * 0.4;
	}
	depth = min(depth, (at.y - layer.x) * 1.5 - billow * size * 0.3); // the bottom of a cloud is nearly flat
	return clamp(depth / cloud_edge(layer), 0.0, 1.0);
}
