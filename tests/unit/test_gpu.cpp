#include <functional>

#include "tests/fixtures.h"
#include "tests/test.h"

#include "shaders.gen.h" // of the build, needs gpu.h

// What all drawing relies on, whoever is behind gpu.h.

constexpr int SIZE = 64;
constexpr glm::vec4 RED {1, 0, 0, 1}, GREEN {0, 1, 0, 1}, BLUE {0, 0, 1, 1};

struct Vertex {
	glm::vec4 position, color;
};

// a rectangle of clip space so far away that near / distance is its depth
static mu::Vec<Vertex> _rectangle(glm::vec2 from, glm::vec2 to, const glm::vec4& color, float distance = 1) {
	constexpr float NEAR = 0.01f;
	const auto at = [&](float x, float y) { return Vertex { {x * distance, y * distance, NEAR, distance}, color }; };
	return {at(from.x, from.y), at(to.x, from.y), at(to.x, to.y), at(from.x, from.y), at(to.x, to.y), at(from.x, to.y)};
}

struct Picture {
	GpuTexture color, depth;
	mu::Vec<uint8_t> pixels;

	glm::ivec3 at(int x, int y) const {
		const auto pixel = &pixels[(y * SIZE + x) * 4];
		return {pixel[0], pixel[1], pixel[2]};
	}
};

static Picture _draw(const std::function<void()>& draw, int samples = 1) {
	Picture self {
		.color = gpu_texture_new({ .size = {SIZE, SIZE}, .is_target = true }),
		.depth = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT, .size = {SIZE, SIZE}, .samples = samples, .is_target = true }),
	};
	GpuTexture with_samples {};
	if (samples > 1) {
		with_samples = gpu_texture_new({ .size = {SIZE, SIZE}, .samples = samples, .is_target = true });
	}
	gpu_frame_begin();
	gpu_pass_begin({ .color = samples > 1 ? with_samples.handle : self.color.handle, .resolve = samples > 1 ? self.color.handle : nullptr,
		.depth = self.depth.handle, .samples = samples, .clears_color = true, .clears_depth = true });
	draw();
	gpu_pass_end();
	mu_test(gpu_frame_end_and_read(self.color.handle, {SIZE, SIZE}, self.pixels));
	gpu_texture_free(self.color);
	gpu_texture_free(self.depth);
	gpu_texture_free(with_samples);
	return self;
}

static void _use(GpuDepth depth, GpuBlend blend = GpuBlend::NONE) {
	gpu_pipeline_use({ .vertex = &shaders::LINES_VERT, .fragment = &shaders::LINES_FRAG, .blend = blend, .depth = depth });
}

TEST_SUITE(test_gpu_first_row_is_the_upper_one) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const auto picture = _draw([] {
		_use(GpuDepth::NONE);
		gpu_draw_stream(_rectangle({-1, 0}, {0, 1}, RED));
		gpu_viewport_set({32, 40}, {32, 24});
		gpu_draw_stream(_rectangle({-1, -1}, {1, 1}, GREEN));
	});
	mu_test(picture.at(5, 5) == glm::ivec3(255, 0, 0));
	mu_test(picture.at(40, 5) == glm::ivec3(0, 0, 0) && picture.at(5, 60) == glm::ivec3(0, 0, 0));
	mu_test(picture.at(33, 41) == glm::ivec3(0, 255, 0) && picture.at(62, 62) == glm::ivec3(0, 255, 0));
	mu_test(picture.at(33, 38) == glm::ivec3(0, 0, 0) && picture.at(30, 41) == glm::ivec3(0, 0, 0));
}

// 50 km away, 10 m behind each other
TEST_SUITE(test_gpu_depth_is_exact_far_away) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const auto picture = _draw([] {
		_use(GpuDepth::TEST_AND_WRITE);
		gpu_draw_stream(_rectangle({-1, -1}, {0, 1}, RED, 50'000));
		gpu_draw_stream(_rectangle({-1, -1}, {1, 1}, GREEN, 50'010));
		gpu_draw_stream(_rectangle({0, -1}, {1, 1}, BLUE, 50'000));
		_use(GpuDepth::TEST);
		gpu_draw_stream(_rectangle({-1, 0}, {1, 1}, GREEN, 49'990)); // in front of all, but leaves no depth
		gpu_draw_stream(_rectangle({-1, 0}, {1, 1}, RED, 49'995));
	});
	mu_test(picture.at(5, 60) == glm::ivec3(255, 0, 0));
	mu_test(picture.at(60, 60) == glm::ivec3(0, 0, 255));
	mu_test(picture.at(5, 5) == glm::ivec3(255, 0, 0) && picture.at(60, 5) == glm::ivec3(255, 0, 0));
}

// the sky comes last, and covers nothing, however near its triangles are
TEST_SUITE(test_gpu_draws_behind_all) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const int samples = gpu_samples_supported(4);
	for (const int count : {1, samples}) {
		const auto picture = _draw([] {
			_use(GpuDepth::TEST_AND_WRITE);
			gpu_draw_stream(_rectangle({-1, -1}, {0, 1}, RED, 50'000));
			gpu_viewport_set({0, 0}, {SIZE, SIZE}, true);
			_use(GpuDepth::BEHIND);
			gpu_draw_stream(_rectangle({-1, -1}, {1, 1}, GREEN));
			gpu_draw_stream(_rectangle({-1, 0}, {1, 1}, BLUE, 1000)); // the last one wins, it leaves no depth
			gpu_viewport_set({0, 0}, {SIZE, SIZE});
			_use(GpuDepth::TEST_AND_WRITE);
			gpu_draw_stream(_rectangle({0.5f, -1}, {1, 1}, RED, 50'000));
		}, count);
		mu_test(picture.at(5, 5) == glm::ivec3(255, 0, 0) && picture.at(5, 60) == glm::ivec3(255, 0, 0));
		mu_test(picture.at(40, 5) == glm::ivec3(0, 0, 255) && picture.at(40, 60) == glm::ivec3(0, 255, 0));
		mu_test(picture.at(60, 5) == glm::ivec3(255, 0, 0) && picture.at(60, 60) == glm::ivec3(255, 0, 0));
	}
}

TEST_SUITE(test_gpu_culls_what_is_seen_from_behind) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const auto picture = _draw([] {
		const auto use = [](bool culls_back) {
			gpu_pipeline_use({ .vertex = &shaders::LINES_VERT, .fragment = &shaders::LINES_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE, .culls_back = culls_back });
		};
		use(true);
		gpu_draw_stream(_rectangle({-1, 0}, {0, 1}, RED));    // counterclockwise
		gpu_draw_stream(_rectangle({1, 0}, {0, 1}, GREEN));   // clockwise
		use(false); // the next one doesn't cull anymore
		gpu_draw_stream(_rectangle({-1, -1}, {0, 0}, GREEN));
		gpu_draw_stream(_rectangle({1, -1}, {0, 0}, BLUE));
	});
	mu_test(picture.at(5, 5) == glm::ivec3(255, 0, 0) && picture.at(60, 5) == glm::ivec3(0, 0, 0));
	mu_test(picture.at(5, 60) == glm::ivec3(0, 255, 0) && picture.at(60, 60) == glm::ivec3(0, 0, 255));
}

TEST_SUITE(test_gpu_colors_are_mixed) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const auto picture = _draw([] {
		_use(GpuDepth::NONE);
		gpu_draw_stream(_rectangle({-1, -1}, {1, 1}, RED));
		_use(GpuDepth::NONE, GpuBlend::ALPHA);
		gpu_draw_stream(_rectangle({-1, -1}, {0, 1}, {0, 1, 0, 0.2f}));
		_use(GpuDepth::NONE, GpuBlend::PREMULTIPLIED);
		gpu_draw_stream(_rectangle({0, -1}, {1, 1}, {0, 1, 0, 0.2f}));
	});
	const auto alpha = picture.at(5, 5), premultiplied = picture.at(60, 5);
	mu_test(std::abs(alpha.r - 204) <= 1 && std::abs(alpha.g - 51) <= 1);
	mu_test(std::abs(premultiplied.r - 204) <= 1 && premultiplied.g == 255);
}

TEST_SUITE(test_gpu_samples_make_edges_smooth) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const int samples = gpu_samples_supported(4);
	mu_test(samples > 1);
	const auto picture = _draw([] {
		_use(GpuDepth::TEST_AND_WRITE);
		gpu_draw_stream(mu::Vec<Vertex> {{{-1, -1, 0.5f, 1}, RED}, {{1, -1, 0.5f, 1}, RED}, {{-1, 0.9f, 0.5f, 1}, RED}});
	}, samples);
	int between = 0;
	for (int y = 0; y < SIZE; y++) {
		for (int x = 0; x < SIZE; x++) {
			between += picture.at(x, y).r > 20 && picture.at(x, y).r < 235;
		}
	}
	mu_test(picture.at(2, 60).r == 255 && picture.at(60, 2).r == 0);
	mu_test(between > SIZE / 2);
}

// a scenery may go while it's in the frame
TEST_SUITE(test_gpu_draws_what_is_freed_in_the_same_frame) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	const auto picture = _draw([] {
		_use(GpuDepth::NONE);
		auto buf = gpu_buf_new(_rectangle({-1, -1}, {1, 1}, BLUE));
		gpu_draw(buf.handle, 0, buf.len);
		gpu_buf_free(buf);
		auto other = gpu_buf_new(_rectangle({0, -1}, {1, 1}, GREEN));
		gpu_draw(other.handle, 0, other.len);
		gpu_buf_free(other);
	});
	mu_test(picture.at(5, 5) == glm::ivec3(0, 0, 255));
	mu_test(picture.at(60, 5) == glm::ivec3(0, 255, 0));
}
