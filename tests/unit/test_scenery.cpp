#include "src/scenery.h"
#include "tests/test.h"

TEST_SUITE(test_scenery_surface_flat) {
	Scenery scenery {};
	scenery.root_fld.default_area = AreaKind::WATER;

	const auto ground = scenery_surface_at(scenery, 1234, -5678);
	mu_test(ground.y == 0);
	mu_test(ground.normal == glm::vec3(0, -1, 0)); // +y is down
	mu_test(ground.area == AreaKind::WATER);
}
