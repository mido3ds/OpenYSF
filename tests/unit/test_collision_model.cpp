#include <limits>
#include <random>

#include "src/collision_model.h"
#include "tests/fixtures.h"
#include "tests/test.h"

static CollisionModel _box(glm::vec3 half_size) {
	return collision_model_from_box(AABB { .min = -half_size, .max = half_size });
}

static glm::mat4 _at(float x, float y, float z) {
	return transformation_matrix({x, y, z}, {});
}

static bool _touch(const CollisionModel& a, const CollisionModel& b, const glm::mat4& from, const glm::mat4& to) {
	glm::vec3 point, point_back;
	const bool touch = collision_models_touch(a, b, from, to, point);
	// it's the same for the other one
	mu_test(touch == collision_models_touch(b, a, glm::inverse(from), glm::inverse(to), point_back));
	return touch;
}

static bool _touch(const CollisionModel& a, const CollisionModel& b, const glm::mat4& at) {
	return _touch(a, b, at, at);
}

TEST_SUITE(test_collision_model_standing) {
	const auto big = _box({5, 5, 5}), small = _box({1, 1, 1});
	mu_test(big.vertices.size() == 12 * 3);
	mu_test(almost_equal(small.radius, std::sqrt(3.0f)));

	mu_test(_touch(small, big, _at(5, 0, 0)));
	mu_test(_touch(small, big, _at(5.9f, 5.9f, 5.9f)));
	mu_test(_touch(small, big, _at(6.1f, 0, 0)) == false);
	mu_test(_touch(small, big, _at(0, 0, 0)) == false); // inside of it, as in a hangar
	mu_test(_touch(big, big, _at(3, 2, 1)));

	// boxes around both overlap, but not the boxes that are turned with them
	const auto stick = _box({10, 0.1f, 0.1f});
	const auto turned = transformation_matrix({3, 0, -3}, {glm::radians(45.0f), 0, 0});
	mu_test(_touch(stick, stick, turned));
	mu_test(_touch(stick, stick, transformation_matrix({0, 0, 5}, {glm::radians(20.0f), 0, 0})) == false);
	mu_test(_touch(stick, _box({1, 1, 1}), transformation_matrix({4, 0, 4}, {glm::radians(-45.0f), 0, 0})) == false);
}

TEST_SUITE(test_collision_model_never_touches_nothing) {
	const auto nothing = collision_model_new({});
	const auto box = _box({1, 1, 1});
	glm::vec3 point, normal;
	float t;
	mu_test(collision_models_touch(nothing, box, _at(0, 0, 0), _at(0, 0, 0), point) == false);
	mu_test(collision_models_touch(box, nothing, _at(0, 0, -10), _at(0, 0, 10), point) == false);
	mu_test(collision_models_touch(nothing, nothing, _at(0, 0, 0), _at(0, 0, 0), point) == false);
	mu_test(collision_model_segment_hit(nothing, {0, 0, -5}, {0, 0, 5}, t, normal) == false);

	// a model that couldn't be loaded has a box with min > max
	mu_test(collision_model_from_box(aabb_from_meshes({})).vertices.empty());

	// flat triangles, and numbers that aren't
	const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
	for (const float bad : {0.0f, nan, inf}) {
		const auto broken = collision_model_new({{0, 0, 0}, {bad, bad, bad}, {bad, 0, bad}});
		collision_models_touch(broken, box, _at(0, 0, -10), _at(0, 0, 10), point);
		collision_models_touch(box, broken, _at(0, 0, -10), _at(0, 0, 10), point);
		collision_model_segment_hit(broken, {0, 0, -5}, {0, 0, 5}, t, normal);
	}
}

// the wall has no thickness at all, and in one step the box is before it and then far behind it
TEST_SUITE(test_collision_model_no_tunneling) {
	const auto wall = collision_model_new({{-10, -10, 0}, {10, -10, 0}, {10, 10, 0}, {-10, -10, 0}, {10, 10, 0}, {-10, 10, 0}});
	const auto box = _box({1, 1, 1});
	mu_test(_touch(box, wall, _at(0, 0, -50)) == false);
	mu_test(_touch(box, wall, _at(0, 0, 50)) == false);

	glm::vec3 point;
	mu_test(collision_models_touch(box, wall, _at(3, 4, -50), _at(3, 4, 50), point));
	mu_test(std::abs(point.z) < 0.01f && std::abs(point.x - 3) <= 1.01f && std::abs(point.y - 4) <= 1.01f);

	mu_test(_touch(box, wall, _at(3, 4, 5000), _at(3, 4, -5000)));
	mu_test(_touch(box, wall, _at(-60, 0, -50), _at(60, 0, 50))); // diagonal
	mu_test(_touch(box, wall, _at(12, 0, -50), _at(12, 0, 50)) == false); // beside it
	mu_test(_touch(box, wall, _at(-50, 0, 1.1f), _at(50, 0, 1.1f)) == false); // along it
	mu_test(_touch(box, wall, _at(-60, 0, -50), _at(0, 0, -50)) == false); // around the corner
	mu_test(_touch(box, wall, _at(0, 0, -50), _at(0, 0, -1.1f)) == false); // stops before it
	mu_test(_touch(box, wall, _at(0, 0, -50), _at(0, 0, -0.9f)));

	// also things that are much smaller than the triangles, or much bigger
	mu_test(_touch(_box({0.01f, 0.01f, 0.01f}), wall, _at(5, 5.5f, -50), _at(5, 5.5f, 50)));
	mu_test(_touch(wall, _box({0.01f, 0.01f, 0.01f}), _at(5, 5.5f, -50), _at(5, 5.5f, 50)));

	// a bar that is as thin, across the way of the box: no vertex of one gets into a face of the other, only edges meet
	const auto blade_x = collision_model_new({{-10, 0.3f, 0}, {10, 0.3f, 0}, {0, 0.3f, 1}});
	const auto blade_y = collision_model_new({{0.5f, -10, 0}, {0.5f, 10, 0}, {0.5f, 0, 1}});
	mu_test(_touch(blade_x, blade_y, _at(0, 0, -20)) == false);
	mu_test(_touch(blade_x, blade_y, _at(0, 0, 20)) == false);
	mu_test(_touch(blade_x, blade_y, _at(0, 0, -20), _at(0, 0, 20)));
	mu_test(_touch(blade_x, blade_y, _at(0, 11, -20), _at(0, 11, 20)) == false);

	// a wing that rolls into a pole which is above it before, and under it after
	const auto wing = _box({10, 0.05f, 1}), pole = _box({0.05f, 0.05f, 5});
	const auto before = transformation_matrix({0, 0, 0}, {0, 0, glm::radians(-8.0f)});
	const auto after  = transformation_matrix({0, 0, 0}, {0, 0, glm::radians(8.0f)});
	const auto place_pole = _at(-8, 0, 0);
	mu_test(_touch(wing, pole, place_pole * before) == false);
	mu_test(_touch(wing, pole, place_pole * after) == false);
	mu_test(_touch(wing, pole, place_pole * before, place_pole * after));
}

// the same as if the way was cut in very many pieces
TEST_SUITE(test_collision_model_same_as_many_small_steps) {
	std::mt19937 rng(1);
	const auto random = [&](float limit) { return std::uniform_real_distribution<float>(-limit, limit)(rng); };
	const auto random_vec = [&](float limit) { return glm::vec3{random(limit), random(limit), random(limit)}; };
	const auto random_model = [&] {
		mu::Vec<glm::vec3> vertices;
		for (int i = 0; i < 4; i++) {
			const auto center = random_vec(3);
			for (int j = 0; j < 3; j++) {
				vertices.push_back(center + random_vec(3));
			}
		}
		return collision_model_new(std::move(vertices));
	};

	constexpr int STEPS = 400;
	int touched = 0, missed = 0, invented = 0;
	for (int i = 0; i < 300; i++) {
		const auto a = random_model(), b = random_model();
		const auto rotation = random_vec(3), from = random_vec(15), to = random_vec(15);
		const auto at = [&](float t) { return transformation_matrix(glm::mix(from, to, t), rotation); };

		bool expected = false;
		for (int step = 0; step <= STEPS && !expected; step++) {
			glm::vec3 point;
			expected = collision_models_touch(a, b, at(step / float(STEPS)), at(step / float(STEPS)), point);
		}
		const bool found = _touch(a, b, at(0), at(1));
		touched += found;
		missed += expected && !found;
		invented += found && !expected;
	}
	mu_test(touched > 50 && touched < 250);
	mu_test(missed == 0);
	mu_test(invented <= 2); // touched only between two of the small steps
}

TEST_SUITE(test_collision_model_segment) {
	const auto box = _box({1, 2, 3});
	float t;
	glm::vec3 normal;

	mu_test(collision_model_segment_hit(box, {0.3f, 0.2f, -10}, {0.3f, 0.2f, 10}, t, normal));
	mu_test(almost_equal(t, 7 / 20.0f)); // the first side, not the last
	mu_test(almost_equal(normal, {0, 0, -1}));
	mu_test(collision_model_segment_hit(box, {0.3f, 0.2f, 10}, {0.3f, 0.2f, -10}, t, normal));
	mu_test(almost_equal(t, 7 / 20.0f));
	mu_test(almost_equal(normal, {0, 0, 1}));
	mu_test(collision_model_segment_hit(box, {5, 0.2f, 0.1f}, {0, 0.2f, 0.1f}, t, normal)); // ends inside
	mu_test(almost_equal(t, 4 / 5.0f));
	mu_test(almost_equal(normal, {1, 0, 0}));
	mu_test(collision_model_segment_hit(box, {0, 0.2f, 0.1f}, {5, 0.2f, 0.1f}, t, normal)); // comes from inside
	mu_test(almost_equal(normal, {-1, 0, 0}));

	mu_test(collision_model_segment_hit(box, {1.1f, 0, -10}, {1.1f, 0, 10}, t, normal) == false);
	mu_test(collision_model_segment_hit(box, {0, 0, -10}, {0, 0, -3.1f}, t, normal) == false); // too short
	mu_test(collision_model_segment_hit(box, {0, 0, 4}, {0, 0, 10}, t, normal) == false); // away from it
	mu_test(collision_model_segment_hit(box, {0, 0, 0}, {0.5f, 0.5f, 0.5f}, t, normal) == false); // stays inside
	mu_test(collision_model_segment_hit(box, {3, 0, -3}, {0, 0, -6}, t, normal) == false); // boxes overlap, it doesn't
	mu_test(collision_model_segment_hit(box, {1, 0, 0}, {1, 0, 0}, t, normal) == false); // no segment

	// no gaps where triangles meet: every ray to the middle hits, also exactly through edges and corners
	for (int x = -4; x <= 4; x++) {
		for (int y = -4; y <= 4; y++) {
			for (int z = -4; z <= 4; z++) {
				if (std::abs(x) > 1 || std::abs(y) > 2 || std::abs(z) > 3) {
					mu_test(collision_model_segment_hit(box, glm::vec3(x, y, z), glm::vec3(0, 0, 0), t, normal));
				}
			}
		}
	}
}

TEST_SUITE(test_collision_model_from_file) {
	const auto tetra = collision_model_from_file(fixture_path("aircraft/tetra.srf"));
	mu_test(tetra.vertices.size() == 4 * 3);
	mu_test(tetra.aabb.min == glm::vec3(-3, -2, -2)); // +y is up in files
	mu_test(tetra.aabb.max == glm::vec3(3, 0, 4));
	mu_test(almost_equal(tetra.radius, 4));

	// parts of a .dnm are where the file puts them: the gear is 1 m under the body
	const auto plane = collision_model_from_file(fixture_path("aircraft/plane.dnm"));
	mu_test(plane.vertices.size() == 8 * 3);
	mu_test(plane.aabb.max.y == 1);

	mu_test(collision_model_from_file(fixture_path("aircraft/nothing.srf")).vertices.empty());
	mu_test(collision_model_from_file(fixture_path("aircraft/plane.dat")).vertices.empty());
	mu_test(collision_model_from_file("").vertices.empty());
}
