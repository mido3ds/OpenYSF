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
	mu_test(glm::vec3(world.scenery.root_fld.subfields[0].transformation[3]) == glm::vec3(100, -30, 200));
	mu_test(world.camera.tower_viewpoints.size() == 1);
	mu_test(world.camera.tower_viewpoints[0] == glm::vec3(105, -30, 200));
	mu_test(world.ground_objs.size() == 1);
	mu_test(world.ground_objs[0].translation == glm::vec3(0, 0, 0));

	// load it again, as the debug UI does
	world.scenery.should_be_loaded = true;
	sim_advance(world, SIM_DT);
	mu_test(world.camera.tower_viewpoints.size() == 1);
	mu_test(world.camera.tower_viewpoints[0] == glm::vec3(105, -30, 200));
	mu_test(world.ground_objs.size() == 1);
}

// turned.fld has a tank and a tower in a subfield that is turned by 90 degrees to the left
TEST_SUITE(test_scenery_places_what_is_in_subfields) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/turned.fld");
	world.scenery.scenery_template.stp = fixture_path("scenery/turned.stp");
	sim_load(world);
	sim_advance(world, SIM_DT);

	mu_test(world.camera.tower_viewpoints.size() == 1);
	mu_test(almost_equal(world.camera.tower_viewpoints[0], glm::vec3(100, -30, 205)));

	mu_test(world.ground_objs.size() == 2);
	const auto& west = world.ground_objs[0]; // of the root field
	mu_test(almost_equal(west.translation, glm::vec3(0, 0, 50)));
	mu_test(almost_equal(west.angles.front, glm::vec3(-1, 0, 0)));
	mu_test(almost_equal(west.angles.up, glm::vec3(0, -1, 0)));

	const auto& south_west = world.ground_objs[1];
	mu_test(almost_equal(south_west.translation, glm::vec3(100, -35, 210)));
	mu_test(almost_equal(south_west.angles.front, glm::vec3(-std::sqrt(0.5f), 0, -std::sqrt(0.5f))));
	mu_test(almost_equal(south_west.angles.up, glm::vec3(0, -1, 0)));
	mu_test(almost_equal(glm::vec3(south_west.model.meshes[0].transformation[3]), south_west.translation));

	// starts turn too: heading, pitch and bank in degrees
	const auto& starts = world.scenery.start_infos;
	mu_test(starts.size() == 2);
	auto& plane = world.aircrafts[0];
	mu_test(almost_equal(aircraft_angles(plane).front, glm::vec3(1, 0, 0))); // it took the first, to the east
	mu_test(almost_equal(aircraft_angles(plane).up, glm::vec3(0, -1, 0)));
	aircraft_set_start(plane, starts[1]);
	mu_test(almost_equal(plane.velocity, 100.0f * glm::vec3(-std::sqrt(0.75f), -0.5f, 0)));
}

// only the ground of the root field is endless
TEST_SUITE(test_scenery_ground_color) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/turned.fld");
	sim_load(world);

	sys::scenery_prepare_render(world);
	mu_test(world.canvas.ground.last_gnd.color == world.scenery.root_fld.ground_color);
	mu_test(world.scenery.root_fld.ground_color == glm::vec3(0, 128/255.0f, 0));
}

TEST_SUITE(test_scenery_malformed_files) {
	mu_test(field_from_fld_file("/no/such/file.fld").subfields.empty());
	mu_test(start_info_from_stp_file("/no/such/file.stp").empty());
	mu_test(datmap_from_dat_file("/no/such/file.dat").map.empty());
	mu_test(start_info_from_stp_file(fixture_path("aircraft/plane.dat")).empty());

	const auto fld = mu::file_content_str(fixture_path("scenery/turned.fld").c_str());
	for (size_t i = 0; i < fld.size(); i++) {
		auto garbage = fld;
		garbage[i] = '9';
		for (const auto& str : {fld.substr(0, i), garbage}) {
			auto parser = parser_from_str(str);
			try {
				_field_from_fld_str(parser);
			} catch (const ParserError&) {}
		}
	}

	auto parser = parser_from_str(
		"FIELD\nGND 0 0 0\nSKY 0 0 0\nPCK \"a.ter\" 9\nTerrMesh\nNBL 99999999 99999999\nTMS 1 1\n");
	try {
		_field_from_fld_str(parser);
		mu_test(!"a terrain bigger than its file");
	} catch (const ParserError&) {}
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
