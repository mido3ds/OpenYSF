#include "tests/fixtures.h"
#include "tests/test.h"

TEST_SUITE(test_scenery_surface_flat) {
	Scenery scenery {};
	scenery.root_fld.default_area = AreaKind::WATER;

	const auto ground = scenery_surface_at(scenery, 1234, -5678);
	mu_test(ground.y == 0);
	mu_test(ground.normal == glm::vec3(0, -1, 0)); // +y is down
	mu_test(ground.area == AreaKind::WATER);
}

// field.fld has its tower in a subfield
TEST_SUITE(test_scenery_places_subfields) {
	World world {};
	fixture_world_init(world);

	sim_advance(world, SIM_DT);
	mu_test(world.scenery.root_fld.subfields.size() == 1);
	mu_test(world.camera.tower_viewpoints.size() == 1);
	mu_test(world.camera.tower_viewpoints[0] == glm::vec3(105, -30, 200));

	// load it again, as the debug UI does
	world.scenery.should_be_loaded = true;
	sim_advance(world, SIM_DT);
	mu_test(world.camera.tower_viewpoints.size() == 1);
	mu_test(world.camera.tower_viewpoints[0] == glm::vec3(105, -30, 200));
	mu_test(world.ground_objs.size() == 1);
}

// starts.stp has one start
TEST_SUITE(test_scenery_more_aircrafts_than_starts) {
	World world {};
	fixture_world_init(world);
	world.aircrafts.push_back(world.aircrafts[0]);
	world.camera.aircraft = &world.aircrafts[0];

	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts.size() == 2);
	mu_test(world.aircrafts[1].should_be_loaded == false);
	mu_test(glm::length(world.aircrafts[1].translation) < 2);
}
