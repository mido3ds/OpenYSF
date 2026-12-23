#include "tests/fixtures.h"
#include "tests/test.h"

TEST_SUITE(test_weather_turbulence) {
	World world {};
	world.wind = {5, 0, -3};
	mu_test(wind_at(world, {100, -500, 7}) == world.wind);

	world.environment.turbulence = 4;
	glm::vec3 sum {}, last {};
	float biggest = 0, biggest_step = 0;
	constexpr int COUNT = 20000;
	for (int i = 0; i < COUNT; i++) {
		const auto gust = wind_at(world, {i * 3.0f, -500, i * 0.5f}) - world.wind;
		sum += gust;
		biggest = std::max(biggest, glm::length(gust));
		if (i > 0) {
			biggest_step = std::max(biggest_step, glm::distance(gust, last));
		}
		last = gust;
	}
	mu_test(glm::length(sum / (float) COUNT) < 0.8f); // it changes the wind, but not on average
	mu_test(biggest > 4 && biggest < 25);
	mu_test(biggest_step < 2); // 3 m away it's nearly the same

	// gusts go with the wind
	const auto gust = wind_at(world, {100, -500, 7});
	world.sim.time = 10;
	mu_test(glm::distance(wind_at(world, {150, -500, -23}), gust) < 0.01f);
	mu_test(glm::distance(wind_at(world, {100, -500, 7}), gust) > 0.01f);
}

TEST_SUITE(test_weather_turbulence_shakes_aircraft) {
	const auto fly = [](float turbulence) {
		World world {};
		fixture_world_init(world);
		world.environment.turbulence = turbulence;
		sim_advance(world, SIM_DT);
		auto& plane = world.aircrafts[0];
		plane.translation = {0, -2000, 0};
		plane.velocity = {0, 0, 200};
		float min = INFINITY, max = -INFINITY;
		for (int i = 0; i < 5 * 60; i++) {
			sim_advance(world, SIM_DT);
			min = std::min(min, plane.acceleration.y);
			max = std::max(max, plane.acceleration.y);
		}
		return std::pair{max - min, plane.translation};
	};
	const auto calm = fly(0), rough = fly(5);
	mu_test(rough.first > calm.first + 1);
	mu_test(fly(5).second == rough.second); // the same each time
}

TEST_SUITE(test_weather_clouds) {
	World world {};
	mu_test(cloud_density_at(world, {0, -700, 0}) == 0);

	auto& clouds = world.environment.clouds;
	clouds.push_back(CloudLayer { .coverage = 1, .bottom = 600, .top = 900 });
	mu_test(cloud_density_at(world, {0, -700, 0}) == 1);
	mu_test(cloud_density_at(world, {0, -599, 0}) == 0);
	mu_test(cloud_density_at(world, {0, -901, 0}) == 0);
	const float edge = cloud_density_at(world, {0, -605, 0});
	mu_test(edge > 0 && edge < 1);

	const auto part_inside = [&](float coverage) {
		clouds[0].coverage = coverage;
		int inside = 0, count = 0;
		for (int x = -20000; x < 20000; x += 500) {
			for (int z = -20000; z < 20000; z += 500) {
				count++;
				inside += cloud_density_at(world, {x, -720, z}) > 0;
			}
		}
		return inside / (float) count;
	};
	const float few = part_inside(0.2f), some = part_inside(0.5f), many = part_inside(0.8f);
	mu_test(part_inside(0) == 0);
	mu_test(few > 0.02f && few < 0.3f);
	mu_test(some > few + 0.1f && some < 0.7f);
	mu_test(many > some + 0.1f);

	// they go with the wind
	clouds[0].coverage = 0.5f;
	glm::vec3 pos {0, -720, 0};
	while (cloud_density_at(world, pos) < 0.5f) {
		pos.x += 100;
	}
	const float density = cloud_density_at(world, pos);
	world.wind = {10, 0, 0};
	world.sim.time = 300;
	mu_test(almost_equal(cloud_density_at(world, pos + glm::vec3{3000, 0, 0}), density));

	// and hide what is around the camera
	world.camera.position = pos + glm::vec3{3000, 0, 0};
	mu_test(canvas_atmosphere(world).cloud_density > 5 * canvas_atmosphere(world).haze_density);
	world.camera.position.y = -5000;
	mu_test(canvas_atmosphere(world).cloud_density == 0);
}

TEST_SUITE(test_weather_clouds_are_sprites) {
	World world {};
	world.headless = true;
	world.projection.aspect = 1;
	world.camera.aircraft = nullptr;
	world.camera.position = {0, -3000, 0};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = world.camera.position + world.camera.front;
	sys::cached_matrices_recalc(world);
	const auto count = [&](float coverage) {
		world.environment.clouds = {CloudLayer { .coverage = coverage, .bottom = 1000, .top = 1500 }};
		world.canvas.sprites.list.clear();
		sys::clouds_prepare_render(world);
		return world.canvas.sprites.list.size();
	};
	mu_test(count(0) == 0);
	mu_test(count(0.5f) > 100);
	mu_test(count(0.9f) < 3000); // a budget too
	mu_test(count(1) == 0); // drawn as a whole

	// some have the camera exactly at their height, or above and below
	for (int y = 1000; y < 1500; y += 2) {
		world.camera.position = {0, -y, 0};
		world.camera.target_pos = world.camera.position + world.camera.front;
		sys::cached_matrices_recalc(world);
		mu_test(count(0.8f) > 0);
		for (const auto& sprite : world.canvas.sprites.list) {
			for (const auto& vertex : sprite.vertices) {
				mu_test(std::isfinite(glm::dot(vertex.position, vertex.position)));
			}
		}
	}

	world.settings.rendering.solid_clouds = false;
	mu_test(count(0.5f) == 0);
}
