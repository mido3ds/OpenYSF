#include <SDL3/SDL.h>
#include <glm/gtc/packing.hpp>

#include "src/clouds.h"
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
}

// The shadows of clouds from straight above show where the shaders think that they are.
TEST_SUITE(test_weather_picture_of_clouds_agrees_with_the_simulation) {
	mu_test(SDL_Init(SDL_INIT_VIDEO));
	mu_test(gpu_init(nullptr).empty());
	CloudPictures pictures {};
	const auto shadows_of = [&](const mu::Arr<glm::vec4, 4>& layers, int count) {
		gpu_frame_begin();
		cloud_pictures_update(pictures, layers, count, {0, 0}, {64, 64}, 0);
		gpu_frame_split();
		gpu_frame_end(nullptr, {});
		mu::Vec<uint8_t> bytes;
		gpu_frame_begin();
		mu_test(gpu_frame_end_and_read(pictures.shadow.handle, {1024, 1024}, bytes, 8));
		return bytes;
	};
	// red, green and blue, see clouds_shadow.frag
	const auto pixel = [](const mu::Vec<uint8_t>& bytes, int x, int y) {
		uint16_t halves[4];
		memcpy(halves, &bytes[(y * 1024 + x) * 8], 8);
		return glm::vec3{glm::unpackHalf1x16(halves[0]), glm::unpackHalf1x16(halves[1]), glm::unpackHalf1x16(halves[2])};
	};

	World world {};
	world.environment.clouds.push_back(CloudLayer { .coverage = 0.5f, .bottom = 1000, .top = 2000 });
	const auto shadows = shadows_of({glm::vec4{1000, 2000, 0.5f, 0.25f}}, 1);
	int same = 0, count = 0, clouds = 0;
	for (int y = 5; y < 1024; y += 37) {
		for (int x = 5; x < 1024; x += 37) {
			const glm::vec2 at = (glm::vec2(x, y) + 0.5f) * 64.0f;
			const bool is_cloud = cloud_density_at(world, {at.x, -1150, at.y}) > 0.5f;
			same += is_cloud == (pixel(shadows, x, y).r > 0.5f);
			clouds += is_cloud;
			count++;
		}
	}
	mu_test(clouds > 0.2f * count && clouds < 0.8f * count);
	mu_test(same > 0.85f * count);

	// the upper one of two takes the sun, so there is none between them
	const auto both = shadows_of({glm::vec4{500, 1000, 1, 1}, glm::vec4{6000, 7000, 1, 1}}, 2);
	const auto middle = pixel(both, 300, 700);
	mu_test(middle.r > 0.95f && middle.g > 6 && middle.b < 1);

	cloud_pictures_free(pictures);
	gpu_free();
}
