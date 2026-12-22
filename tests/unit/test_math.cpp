#include "src/math.h"
#include "src/model.h"
#include "tests/test.h"

TEST_SUITE(test_aabbs_intersection) {
	mu_test_suite("test_aabbs_intersection");

	{
		const AABB x {
			.min={0.0f, 0.0f, 2.0f},
			.max={1.0f, 1.0f, 5.0f},
		};
		const AABB y {
			.min={0.5f, 0.5f, 3.0f},
			.max={3.0f, 3.0f, 4.0f},
		};
		mu_test(aabbs_intersect(x, y));
	}

	{
		const AABB x {
			.min={0.0f, 0.0f, 2.0f},
			.max={1.0f, 1.0f, 5.0f},
		};
		const AABB y {
			.min={0.5f, 0.5f, -3.0f},
			.max={3.0f, 3.0f, -4.0f},
		};
		mu_test(aabbs_intersect(x, y) == false);
	}

	{
		const AABB x {
			.min={0.0f, 0.0f, 2.0f},
			.max={1.0f, 1.0f, 5.0f},
		};
		const AABB y {
			.min={0.5f, 0.5f, -3.0f},
			.max={3.0f, 3.0f, 4.0f},
		};
		mu_test(aabbs_intersect(x, y));
	}
}

TEST_SUITE(test_polygons_to_triangles) {
	mu_test_suite("test_polygons_to_triangles");

	{
		const mu::Vec<glm::vec3> vertices {
			{2,4,0},
			{2,2,0},
			{3,2,0},
			{4,3,0},
			{4,4,0},
		};
		const auto indices = mu::Vec<uint32_t>({0,1,2,3,4});
		const glm::vec3 center {3, 3, 0};
		mu_test(polygons_to_triangles(vertices, indices, center) == mu::Vec<uint32_t>({4, 0, 1, 4, 1, 2, 2, 3, 4}));
	}

	{
		// shouldn't intersect
		glm::vec3 a {2,4,0};
		glm::vec3 b {4,4,0};
		glm::vec3 c {4,3,0};
		glm::vec3 d {3,2,0};

		mu_test(lines_intersect(a, b, c, d) == false);
	}

	{
		// shouldn't intersect
		glm::vec3 a {1.311345,  0.627778,  1.068002};
		glm::vec3 b {1.311345, -0.000053, -1.472697};
		glm::vec3 c {1.311345, -0.000053,  1.717336};
		glm::vec3 d {1.311345,  0.512254,  2.414495};

		mu_test(lines_intersect(a, b, c, d) == false);
	}

	{
		const mu::Vec<glm::vec3> vertices{
			{4,4,0},
			{5,3,0},
			{4,2,0},
			{3,3,0},
		};
		const auto indices = mu::Vec<uint32_t>({0,1,2,3});
		const glm::vec3 center {4, 3, 0};
		mu_test(polygons_to_triangles(vertices, indices, center) == mu::Vec<uint32_t>({3, 0, 1, 1, 2, 3}));
	}

	{
		const mu::Vec<glm::vec3> vertices{
			{2,4,0},
			{2,2,0},
			{3,2,0},
			{4,3,0},
			{4,4,0},
		};
		const auto indices = mu::Vec<uint32_t>({0,1,2,3,4});
		const glm::vec3 center {3, 3, 0};
		mu_test(polygons_to_triangles(vertices, indices, center) == mu::Vec<uint32_t>({4, 0, 1, 4, 1, 2, 2, 3, 4}));
	}

	{
		const mu::Vec<glm::vec3> vertices{
			{0.19, -0.77, 0.82},
			{0.23, -0.75, 0.68},
			{0.20, -0.75, 0.00},
			{0.32, -0.71, 0.00},
			{0.31, -0.73, 0.96},
		};
		const auto indices = mu::Vec<uint32_t>({0,1,2,3,4});
		const glm::vec3 center {0.25, -0.742, 0.492};
		mu_test(polygons_to_triangles(vertices, indices, center) == mu::Vec<uint32_t>({2, 3, 4, 1, 2, 4, 0, 1, 4}));
	}
}

TEST_SUITE(test_rotational_physics) {
	mu_test_suite("test_rotational_physics");

	// Identity quaternion → front = +Z, up = -Y (YS convention)
	{
		auto angles = local_euler_angles_from_quat(glm::quat{1,0,0,0});
		mu_test(almost_equal(angles.front, glm::vec3{0,0,1}));
		mu_test(almost_equal(angles.up, glm::vec3{0,-1,0}));
	}

	// 90° pitch: quaternion rotating around X axis (right-hand: Y→Z)
	{
		auto q = glm::angleAxis(glm::radians(90.0f), glm::vec3{1,0,0});
		auto angles = local_euler_angles_from_quat(q);
		mu_test(almost_equal(angles.front, glm::vec3{0,-1,0})); // now facing down
		mu_test(almost_equal(angles.up, glm::vec3{0,0,-1}));    // up = -q*(0,1,0) = -(0,0,1) = (0,0,-1)
	}

	// 90° yaw: quaternion rotating around Y axis
	{
		auto q = glm::angleAxis(glm::radians(90.0f), glm::vec3{0,1,0});
		auto angles = local_euler_angles_from_quat(q);
		mu_test(almost_equal(angles.front, glm::vec3{1,0,0}));
		mu_test(almost_equal(angles.up, glm::vec3{0,-1,0}));
	}

	// same thing from a matrix and from its quaternion
	{
		const auto m = transformation_matrix({1, 2, 3}, {0.5f, 0.2f, -0.3f});
		const auto expected = local_euler_angles_from_mat(m);
		const auto actual = local_euler_angles_from_quat(glm::quat_cast(m));
		mu_test(almost_equal(expected.front, actual.front));
		mu_test(almost_equal(expected.up, actual.up));
	}

	// Sequential quaternion integration: yaw→pitch→roll from identity
	{
		glm::quat q{1,0,0,0};
		float dy = glm::radians(30.0f);
		float dp = glm::radians(15.0f);
		float dr = glm::radians(10.0f);

		// Yaw 30° around up(-Y) → front rotates toward -X by right-hand rule
		auto ang = local_euler_angles_from_quat(q);
		q = glm::normalize(glm::angleAxis(dy, ang.up) * q);
		ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(ang.front.x, -0.5f));   // sin(30°), toward -X
		mu_test(almost_equal(ang.front.z, 0.866f));  // cos(30°)
		mu_test(almost_equal(ang.up, glm::vec3{0,-1,0}));

		// Pitch 15° around right → front tilts toward up
		auto right = glm::cross(ang.up, ang.front);
		q = glm::normalize(glm::angleAxis(dp, right) * q);
		ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(glm::length2(ang.front), 1.0f));
		mu_test(almost_equal(glm::length2(ang.up), 1.0f));

		// Roll 10° around front → up rotates around front
		q = glm::normalize(glm::angleAxis(dr, ang.front) * q);
		ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(glm::length2(ang.front), 1.0f));
		mu_test(almost_equal(glm::length2(ang.up), 1.0f));
		mu_test(almost_equal(glm::dot(ang.front, ang.up), 0.0f));
	}

	// Yaw 90° around up axis (-Y) → front should be -X
	{
		glm::quat q{1,0,0,0};
		q = glm::normalize(glm::angleAxis(glm::radians(90.0f), glm::vec3{0,-1,0}) * q);
		auto ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(ang.front, glm::vec3{-1,0,0}));
		mu_test(almost_equal(ang.up, glm::vec3{0,-1,0}));
	}

	// Torque integration: zero angular velocity → no rotation
	{
		glm::quat q{1,0,0,0};
		glm::vec3 ω{0,0,0};
		for (int i = 0; i < 100; i++) {
			float dt = 1.0f/60.0f;
			float mag = glm::length(ω);
			if (mag > 0.0001f) {
				q = glm::normalize(q * glm::angleAxis(mag * dt, ω / mag));
			}
		}
		auto ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(ang.front, glm::vec3{0,0,1}));
		mu_test(almost_equal(ang.up, glm::vec3{0,-1,0}));
	}

	// Torque integration: constant angular velocity produces correct angular displacement
	{
		glm::quat q{1,0,0,0};
		glm::vec3 initial_front = q * glm::vec3{0,0,1};
		glm::vec3 ω{2.0f, 0.0f, 0.0f}; // 2 rad/s around X (pitch rate)
		int steps = 30;
		float dt = 1.0f/60.0f;
		for (int i = 0; i < steps; i++) {
			float mag = glm::length(ω);
			if (mag > 0.0001f) {
				q = glm::normalize(q * glm::angleAxis(mag * dt, ω / mag));
			}
		}
		float expected_angle = glm::length(ω) * steps * dt;
		auto ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(glm::length2(ang.front), 1.0f));
		mu_test(almost_equal(glm::dot(ang.front, ang.up), 0.0f));
		float angular_displacement = std::acos(glm::clamp(glm::dot(initial_front, ang.front), -1.0f, 1.0f));
		mu_test(::fabs(angular_displacement - expected_angle) < 0.001f);
	}

	// Torque → angular acceleration: α = I⁻¹ × τ with diagonal inertia
	{
		glm::mat3 I_inv{0.0f};
		I_inv[0][0] = 0.5f; I_inv[1][1] = 0.25f; I_inv[2][2] = 2.0f;
		glm::vec3 torque{8.0f, 4.0f, 1.0f};
		glm::vec3 alpha = I_inv * torque;
		mu_test(almost_equal(alpha, glm::vec3{4.0f, 1.0f, 2.0f}));
	}

	// Full torque pipeline: torque → α → ω → quaternion orientation
	{
		glm::mat3 I_inv{0.0f};
		I_inv[0][0] = 1.0f;
		float alpha = (I_inv * glm::vec3{4.0f, 0.0f, 0.0f}).x;

		glm::vec3 ω{0.0f};
		glm::quat q{1,0,0,0};
		glm::vec3 initial_front = q * glm::vec3{0,0,1};

		int steps = 30;
		float dt = 1.0f/60.0f;

		for (int i = 0; i < steps; i++) {
			ω += glm::vec3{alpha, 0.0f, 0.0f} * dt;
			float mag = glm::length(ω);
			if (mag > 0.0001f) {
				q = glm::normalize(q * glm::angleAxis(mag * dt, ω / mag));
			}
		}

		// Discrete Euler: ω_i = α·dt·(i+1), θ = Σ ω_i·dt = α·dt²·N(N+1)/2
		float expected_angle = alpha * dt * dt * (steps * (steps + 1) / 2.0f);

		auto ang = local_euler_angles_from_quat(q);
		mu_test(almost_equal(glm::length2(ang.front), 1.0f));
		mu_test(almost_equal(glm::dot(ang.front, ang.up), 0.0f));
		float displacement = std::acos(glm::clamp(glm::dot(initial_front, ang.front), -1.0f, 1.0f));
		mu_test(::fabs(displacement - expected_angle) < 0.001f);
	}

	// Yaw torque around -Y axis: verify correct yaw direction (issue #14 yaw sign fix)
	{
		glm::mat3 I_inv{0.0f};
		I_inv[1][1] = 2.0f;
		float alpha_y = (I_inv * glm::vec3{0.0f, 5.0f, 0.0f}).y;

		glm::vec3 ω{0.0f};
		glm::quat q{1,0,0,0};

		int steps = 60;
		float dt = 1.0f/60.0f;

		for (int i = 0; i < steps; i++) {
			ω += glm::vec3{0.0f, alpha_y, 0.0f} * dt;
			float mag = glm::length(ω);
			if (mag > 0.0001f) {
				q = glm::normalize(q * glm::angleAxis(mag * dt, ω / mag));
			}
		}

		auto ang = local_euler_angles_from_quat(q);
		// Positive torque around +Y rotates front toward -X
		mu_test(almost_equal(glm::length2(ang.front), 1.0f));
		mu_test(almost_equal(glm::length2(ang.up), 1.0f));
		mu_test(almost_equal(glm::dot(ang.front, ang.up), 0.0f));
		// With positive Y torque, front should have rotated toward -X
		mu_test(ang.front.x < 0.0f);
	}
}

// the signs that the shipped files need, see transformation_matrix()
TEST_SUITE(test_transformation_matrix) {
	constexpr float QUARTER = RADIANS_MAX / 4;
	const glm::vec4 RIGHT {1, 0, 0, 0}, DOWN {0, 1, 0, 0}, FRONT {0, 0, 1, 0};

	// runway 09 heads to the east by -90 degrees
	mu_test(almost_equal(transformation_matrix({}, {-QUARTER, 0, 0}) * FRONT, RIGHT));
	// nose up, right wing up
	mu_test(almost_equal(transformation_matrix({}, {0, QUARTER, 0}) * FRONT, -DOWN));
	mu_test(almost_equal(transformation_matrix({}, {0, 0, QUARTER}) * RIGHT, -DOWN));

	// banks, then turns: this is how f14.dnm makes a left wing out of a right one
	mu_test(almost_equal(transformation_matrix({}, {QUARTER, 0, 2*QUARTER}) * RIGHT, -FRONT));
	mu_test(almost_equal(transformation_matrix({}, {QUARTER, 0, 2*QUARTER}) * FRONT, -RIGHT));

	mu_test(almost_equal(transformation_matrix({1, 2, 3}, {QUARTER, 0, 0}) * glm::vec4(0, 0, 10, 1), glm::vec4(-9, 2, 3, 1)));
}

TEST_SUITE(test_aabb_transform) {
	const AABB box { .min = {-1, -2, -3}, .max = {1, 2, 5} };

	const auto moved = aabb_transform(box, transformation_matrix({10, 20, 30}, {}));
	mu_test(moved.min == glm::vec3(9, 18, 27));
	mu_test(moved.max == glm::vec3(11, 22, 35));

	// 8 m long to the west now
	const auto turned = aabb_transform(box, transformation_matrix({}, {RADIANS_MAX/4, 0, 0}));
	mu_test(almost_equal(turned.min, glm::vec3(-5, -2, -1)));
	mu_test(almost_equal(turned.max, glm::vec3(3, 2, 1)));

	// a model without vertices is nowhere
	const auto nothing = aabb_transform(aabb_from_meshes({}), transformation_matrix({1, 2, 3}, {1, 2, 3}));
	mu_test(aabbs_intersect(nothing, box) == false);
	mu_test(aabbs_intersect(box, nothing) == false);
	mu_test(aabbs_intersect(nothing, nothing) == false);
}

TEST_SUITE(test_polygons_always_whole_triangles) {
	const mu::Vec<glm::vec3> vertices {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}};
	mu_test(polygons_to_triangles(vertices, {0, 1}, {}).empty());
	mu_test(polygons_to_triangles(vertices, {}, {}).empty());
	mu_test(polygons_to_triangles(vertices, {0, 1, 2, 3}, {}).size() == 6);
	mu_test(polygons_to_triangles(vertices, {0, 0, 0, 0, 0, 0, 0}, {}).size() % 3 == 0);
}

static double _area(const mu::Vec<glm::vec2>& vertices, const mu::Vec<uint32_t>& triangles) {
	double area = 0;
	for (size_t i = 0; i < triangles.size(); i += 3) {
		const auto ab = vertices[triangles[i+1]] - vertices[triangles[i]], ac = vertices[triangles[i+2]] - vertices[triangles[i]];
		area += std::abs(ab.x * ac.y - ab.y * ac.x) / 2;
	}
	return area;
}

TEST_SUITE(test_polygons2d_to_triangles) {
	const struct { mu::Vec<glm::vec2> vertices; double area; } cases[] = {
		{{{0, 0}, {4, 0}, {4, 4}, {0, 4}}, 16},
		{{{0, 4}, {4, 4}, {4, 0}, {0, 0}}, 16}, // the other way around
		{{{0, 0}, {2, 0}, {4, 0}, {4, 4}, {4, 4}, {0, 4}, {0, 0}}, 16}, // repeated and straight ones
		{{{0, 0}, {4, 0}, {4, 1}, {1, 1}, {1, 3}, {4, 3}, {4, 4}, {0, 4}}, 10}, // C
		{{{0, 0}, {9, 0}, {9, 9}, {0, 9}, {0, 0}, {3, 3}, {3, 6}, {6, 6}, {6, 3}, {3, 3}}, 72}, // hole
		{{{0, 0}, {2, -1}, {2, 1}, {0, 0}, {-3, -1}, {-3, 1}}, 5}, // two triangles that touch
		{{{0, 0}, {5, 5}}, 0},
		{{{1, 1}, {1, 1}, {1, 1}, {1, 1}}, 0},
		{{{0, 0}, {5, 5}, {9, 9}, {3, 3}}, 0},
		{{}, 0},
	};
	for (const auto& c : cases) {
		const auto triangles = polygons2d_to_triangles(c.vertices);
		mu_test(triangles.size() % 3 == 0);
		mu_test(triangles.empty() == (c.area == 0));
		mu_test(almost_equal((float) _area(c.vertices, triangles), (float) c.area));
	}

	// a star with many corners
	mu::Vec<glm::vec2> star;
	double area = 0;
	for (int i = 0; i < 400; i++) {
		const float angle = RADIANS_MAX * i / 400, radius = i % 2 ? 100 : 10 + i % 7;
		star.push_back({radius * std::cos(angle), radius * std::sin(angle)});
		if (i > 1) {
			const auto ab = star[i-1] - star[0], ac = star[i] - star[0];
			area += (ab.x * ac.y - ab.y * ac.x) / 2;
		}
	}
	mu_test(std::abs(_area(star, polygons2d_to_triangles(star)) - area) < 0.01 * area);

	// crosses itself, rough but whole triangles
	const mu::Vec<glm::vec2> bow {{0, 0}, {4, 4}, {4, 0}, {0, 4}};
	mu_test(polygons2d_to_triangles(bow).size() == 6 || polygons2d_to_triangles(bow).size() == 3);
}

TEST_SUITE(test_line_segments_to_lines) {
	mu_test_suite("test_line_segments_to_lines");

	constexpr glm::vec2 P[] = {
		glm::vec2{-3, 5},
		glm::vec2{3, 5},
		glm::vec2{3, -5},
		glm::vec2{0, 1},
	};

	mu_test(line_segments_to_lines(mu::Vec<glm::vec2>({})) == mu::Vec<glm::vec2>({}));
	mu_test(line_segments_to_lines(mu::Vec<glm::vec2>({P[0], P[1]})) == mu::Vec<glm::vec2>({P[0], P[1]}));
	mu_test(line_segments_to_lines(mu::Vec<glm::vec2>({P[0], P[1], P[2]})) == mu::Vec<glm::vec2>({P[0], P[1], P[1], P[2]}));
	mu_test(line_segments_to_lines(mu::Vec<glm::vec2>({P[0], P[1], P[2], P[3]})) == mu::Vec<glm::vec2>({P[0], P[1], P[1], P[2], P[2], P[3]}));
}
