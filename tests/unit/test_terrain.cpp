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
