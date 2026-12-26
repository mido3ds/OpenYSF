#include <cmath>

#include "tests/fixtures.h"
#include "tests/test.h"

// 4x4 cells of 500 m. A mountain of 600 m in the middle, everything around it is at 0
static TerrMesh _mountain() {
	TerrMesh self { .scale = {500, 500} };
	for (int z = 0; z <= 4; z++) {
		auto& row = self.nodes_height.emplace_back();
		for (int x = 0; x <= 4; x++) {
			row.push_back(x == 0 || z == 0 || x == 4 || z == 4 ? 0 : x == 2 && z == 2 ? 600 : 250);
		}
	}
	const glm::vec4 green {0, 1, 0, 1};
	self.blocks.resize(4);
	for (auto& row : self.blocks) {
		row.resize(4, Block { Block::RIGHT, {green, green} });
	}
	return self;
}

static float _height(const TerrMesh& self, glm::vec2 p, bool is_refined = true) {
	float y = NAN;
	glm::vec3 normal;
	mu_test(terr_mesh_surface_at(self, p, y, normal, is_refined));
	mu_test(std::abs(glm::length(normal) - 1) < 1e-4f && normal.y < 0);
	return -y;
}

TEST_SUITE(test_terrain_keeps_the_heights_of_the_file) {
	auto mesh = _mountain();
	terrain_shape_make(mesh, {});
	mu_test(mesh.shape.quads >= 4 && terrain_is_refined(mesh, 1, 1) && terrain_is_refined(mesh, 0, 0));

	for (int z = 0; z <= 4; z++) {
		for (int x = 0; x <= 4; x++) {
			mu_test(std::abs(_height(mesh, glm::vec2{x, z} * 500.0f) - mesh.nodes_height[z][x]) < 0.1f);
		}
	}
	float most = 0;
	for (float along = 0; along <= 2000; along += 7) {
		for (const auto& p : {glm::vec2{along, 0}, {along, 2000}, {0, along}, {2000, along}}) {
			mu_test(std::abs(_height(mesh, p)) < 0.01f); // where it meets the rest of the ground
		}
		for (float across = 0; across <= 2000; across += 7) {
			const float height = _height(mesh, {along, across});
			most = std::max(most, std::abs(height - _height(mesh, {along, across}, false)));
			mu_test(height >= -0.01f);
			const auto limits = mesh.shape.cell_heights[std::min(int(across / 500), 3) * 4 + std::min(int(along / 500), 3)];
			mu_test(height >= limits.x - 0.01f && height <= limits.y + 0.01f);
		}
	}
	mu_test(most > 10 && most < 200); // gullies, and still the same mountain
}

TEST_SUITE(test_terrain_has_no_steps) {
	auto mesh = _mountain();
	terrain_shape_make(mesh, {glm::vec2{700, 1200}}); // next to a cell that isn't refined too
	mu_test(!terrain_is_refined(mesh, 1, 2) && terrain_is_refined(mesh, 2, 2));
	for (const float edge : {500.0f, 1000.0f, 1500.0f}) {
		for (float along = 1; along < 2000; along += 3) {
			mu_test(std::abs(_height(mesh, {edge - 0.01f, along}) - _height(mesh, {edge + 0.01f, along})) < 0.2f);
			mu_test(std::abs(_height(mesh, {along, edge - 0.01f}) - _height(mesh, {along, edge + 0.01f})) < 0.2f);
		}
	}
}

TEST_SUITE(test_terrain_what_stays_as_it_is) {
	// what something stands on
	auto mesh = _mountain();
	terrain_shape_make(mesh, {glm::vec2{1200, 700}});
	for (float x = 1001; x < 1500; x += 31) {
		for (float z = 501; z < 1000; z += 31) {
			mu_test(_height(mesh, {x, z}) == _height(mesh, {x, z}, false));
		}
	}

	// flat land
	mesh = _mountain();
	for (int z : {0, 1}) {
		for (int x : {0, 1}) {
			mesh.nodes_height[z][x] = 100;
		}
	}
	terrain_shape_make(mesh, {});
	mu_test(!terrain_is_refined(mesh, 0, 0));
	mu_test(_height(mesh, {250, 100}) == 100);

	// what somebody has built
	mesh = _mountain();
	mesh.scale = {20, 500};
	terrain_shape_make(mesh, {});
	mu_test(mesh.shape.quads == 0 && !terrain_is_refined(mesh, 1, 1));

	// a hole
	mesh = _mountain();
	mesh.blocks[1][1].faces_color[0].a = 0;
	terrain_shape_make(mesh, {});
	mu_test(!terrain_is_refined(mesh, 1, 1));

	// nothing at all, and what no computer can draw
	TerrMesh empty {};
	terrain_shape_make(empty, {glm::vec2{0, 0}});
	mesh = _mountain();
	mesh.nodes_height[2][2] = INFINITY;
	terrain_shape_make(mesh, {glm::vec2{NAN, 0}, {-1e30f, 1e30f}});
	mu_test(!terrain_is_refined(mesh, 1, 1) && !terrain_is_refined(mesh, 2, 2));
}

TEST_SUITE(test_terrain_ground_objects_of_missions) {
	World world {};
	fixture_world_init(world);
	sim_load(world);
	auto& scenery = world.scenery;
	scenery.root_fld = {};
	scenery.root_fld.terr_meshes.push_back(_mountain());
	scenery.root_fld.should_be_transformed = true;
	const auto& mesh = scenery.root_fld.terr_meshes[0];
	terrain_shape_make(scenery.root_fld.terr_meshes[0], {});
	sim_load(world);

	int moved = 0;
	for (float x = 520; x < 1500; x += 90) {
		const float in_file = _height(mesh, {x, 830}, false), refined = _height(mesh, {x, 830});
		const float raised = scenery_raised_at(scenery, {x, -in_file, 830});
		mu_test(std::abs(raised - (in_file - refined)) < 0.01f);
		moved += std::abs(raised) > 1;
		// one that was saved on the finer mountains
		mu_test(scenery_raised_at(scenery, {x, -refined, 830}) == 0 || std::abs(in_file - refined) < 0.01f);
	}
	mu_test(moved > 0);
}

// A mountain that stands in the sea has bays, its feet are below the water.
TEST_SUITE(test_terrain_in_the_sea) {
	auto mesh = _mountain(), on_land = _mountain();
	terrain_shape_make(on_land, {});
	terrain_shape_make(mesh, {}, [](glm::vec2) { return true; });
	int below = 0, above = 0;
	for (float along = 1; along < 2000; along += 7) {
		for (const auto& p : {glm::vec2{along, 30}, {along, 1970}, {30, along}, {1970, along}}) {
			(_height(mesh, p) < 0 ? below : above)++;
			mu_test(_height(on_land, p) >= -0.01f);
		}
	}
	mu_test(below > 100 && above > 0);
	mu_test(std::abs(_height(mesh, {1000, 1000}) - 600) < 0.1f);

	// with land on one side these feet stay where they are
	terrain_shape_make(mesh, {}, [](glm::vec2 at) { return at.x > 0; });
	for (float along = 0; along <= 2000; along += 100) {
		mu_test(std::abs(_height(mesh, {0, along})) < 0.01f);
	}
}

// The files have cells of which only one half is there, to leave out what is level.
TEST_SUITE(test_terrain_half_cells) {
	TerrMesh mesh { .scale = {500, 500} };
	mesh.nodes_height = {{0, 0, 0}, {0, 400, 0}, {0, 0, 0}};
	const glm::vec4 green {0, 1, 0, 1}, none {0, 1, 0, 0};
	// a pyramid without its four corners
	mesh.blocks = {
		{Block { Block::LEFT, {green, none} }, Block { Block::RIGHT, {green, none} }},
		{Block { Block::RIGHT, {none, green} }, Block { Block::LEFT, {none, green} }},
	};
	const auto is_sea = [](glm::vec2) { return false; };
	terrain_shape_make(mesh, {});
	mu_test(!terrain_is_refined(mesh, 0, 0)); // it isn't at sea level, what goes below 0 would be a new ground
	terrain_shape_make(mesh, {}, is_sea);
	for (int i = 0; i < 4; i++) {
		mu_test(terrain_is_refined(mesh, i % 2, i / 2));
	}
	mu_test(std::abs(_height(mesh, {500, 500}) - 400) < 0.1f);
	mu_test(_height(mesh, {5, 5}) < 0 && _height(mesh, {995, 5}) < 0 && _height(mesh, {5, 995}) < 0 && _height(mesh, {995, 995}) < 0);

	// one that ends at a wall has to stay as it is
	mesh.nodes_height[0][1] = 100;
	terrain_shape_make(mesh, {}, is_sea);
	mu_test(!terrain_is_refined(mesh, 0, 0) && !terrain_is_refined(mesh, 1, 0));
}

TEST_SUITE(test_terrain_absurd_sizes) {
	auto mesh = _mountain();
	for (const float size : {3e38f, 1e30f, 1e9f, NAN, -500.0f}) {
		mesh.scale = {size, size};
		terrain_shape_make(mesh, {});
		mu_test(!terrain_is_refined(mesh, 1, 1));
		terr_mesh_load_to_gpu(mesh);
	}
	TerrMesh row { .scale = {200, 200} };
	row.nodes_height.resize(2, mu::Vec<float>(20001, 0));
	row.nodes_height[1][3] = 100;
	row.blocks.resize(1, mu::Vec<Block>(20000, Block { Block::RIGHT, {glm::vec4(1), glm::vec4(1)} }));
	terrain_shape_make(row, {});
	mu_test(!terrain_is_refined(row, 3, 0)); // no texture is as wide as that
}

// Pictures of a big map stay small, and a flight over it draws a little of them now and then.
TEST_SUITE(test_terrain_window) {
	TerrMesh mesh { .scale = {500, 500} };
	mesh.nodes_height.resize(601, mu::Vec<float>(601, 0));
	for (size_t i = 0; i < 601 * 601; i++) {
		mesh.nodes_height[i / 601][i % 601] = i * 7919 % 1000;
	}
	const glm::vec4 green {0, 1, 0, 1};
	mesh.blocks.resize(600, mu::Vec<Block>(600, Block { Block::RIGHT, {green, green} }));
	terrain_shape_make(mesh, {});
	const auto& shape = mesh.shape;
	mu_test(shape.quads == 16 && std::pow(600 * shape.quads_far + 1, 2) < 4e6);

	const auto ready_around = [&](glm::vec2 camera) { // metres to the nearest place without the finest picture, along x or z
		float least = INFINITY;
		const auto& window = shape.window;
		const int side = std::sqrt(window.pages.size());
		const float page = window.page_cells * 500;
		for (int i = 0; i < 40 * 40; i++) {
			const auto at = glm::ivec2(camera / page) + glm::ivec2{i % 40, i / 40} - 20;
			const auto& there = window.pages[at.y % side * side + at.x % side];
			if (there.at != at || !there.is_ready) {
				const auto away = glm::max(glm::vec2(at) * page - camera, camera - glm::vec2(at + 1) * page);
				least = std::min(least, std::max(away.x, away.y));
			}
		}
		return least;
	};
	for (const int detail : {0, 2}) {
		glm::vec2 camera {100e3, 90e3};
		mu_test(terrain_window_move(mesh, camera, detail) > 100); // all at once
		mu_test(terrain_window_end(mesh) >= (detail == 0 ? 12e3f : 28e3f) && ready_around(camera) >= terrain_window_end(mesh));
		mu_test(terrain_window_move(mesh, camera, detail) == 0);
		int most = 0, count = 0;
		for (int i = 0; i < 60 * 60; i++) { // 20 km in a minute
			camera += glm::vec2{4.8f, 2.7f};
			const int pages = terrain_window_move(mesh, camera, detail);
			most = std::max(most, pages);
			count += pages;
			mu_test(i % 100 != 0 || ready_around(camera) > terrain_window_end(mesh) - 100);
		}
		mu_test(most <= 4 && count > 20 && count < 600);
		// back and forth over the end of a page
		terrain_window_move(mesh, {100e3 - 1, 90e3}, detail, true);
		terrain_window_move(mesh, {100e3 + 1, 90e3}, detail, true);
		mu_test(terrain_window_move(mesh, {100e3 - 1, 90e3}, detail, true) == 0);
	}
	terrain_window_move(mesh, {-1e9, NAN}, 0); // a lost camera

	auto small = _mountain();
	terrain_shape_make(small, {});
	mu_test(small.shape.quads_far == small.shape.quads && terrain_window_move(small, {0, 0}, 0) == 0);

	// long and narrow: few pixels, but a side that phones don't allow
	mesh.nodes_height.resize(3);
	mesh.blocks.resize(2);
	terrain_shape_make(mesh, {});
	mu_test(shape.quads == 16 && 600 * shape.quads_far < TEXTURE_SIDE_MAX && 2 * 600 * shape.quads_far >= TEXTURE_SIDE_MAX);
}
