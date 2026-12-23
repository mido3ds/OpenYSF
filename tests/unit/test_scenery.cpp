#include <filesystem>
#include <fstream>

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

// hills.fld is a square island with a lake, a slope with a hole in it, and an airport on a plateau. The airport is a
// subfield, and both are turned by 90 degrees to the left.
TEST_SUITE(test_scenery_surface_hills) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	world.scenery.scenery_template.stp = fixture_path("scenery/hills.stp");
	sim_load(world);

	const auto surface = [&](float x, float z) { return scenery_surface_at(world.scenery, x, z); };
	constexpr glm::vec3 UP {0, -1, 0};

	const auto sea = surface(5000, 0);
	mu_test(sea.y == 0 && sea.normal == UP && sea.area == AreaKind::WATER && sea.region == FieldID::NONE);
	const auto land = surface(-3000, 3000);
	mu_test(land.y == 0 && land.normal == UP && land.area == AreaKind::LAND && land.region == FieldID::NONE);
	// where one sees what is at a place in the file, because coasts are bent
	const auto seen_at = [&](glm::vec2 in_file) {
		auto at = in_file;
		for (int i = 0; i < 50; i++) {
			at += in_file - land_map_in_file(world.scenery.land_map, at);
		}
		mu_test(glm::distance(land_map_in_file(world.scenery.land_map, at), in_file) < 0.1f);
		return at;
	};
	const auto lake = seen_at({0, -2000}), beside_lake = seen_at({250, -1750});
	mu_test(surface(lake.x, lake.y).area == AreaKind::WATER);
	mu_test(surface(beside_lake.x, beside_lake.y).area == AreaKind::LAND); // in the box around the lake, but not in it

	// 10 m up in 100 m to the east, its normal leans to the west
	for (const float z : {1.0f, 50.0f, 199.0f}) {
		const auto slope = surface(-975, z);
		mu_test(almost_equal(slope.y, -2.5f));
		mu_test(almost_equal(slope.normal, glm::normalize(glm::vec3(-10, -100, 0))));
		mu_test(slope.area == AreaKind::LAND);
	}
	mu_test(surface(-1001, 100).y == 0);
	mu_test(almost_equal(surface(-820, 190).y, -10.0f));
	mu_test(surface(-880, 10).y == 0); // the hidden half of that block

	// runway, taxiway and grass on the plateau
	for (const auto& [x, z, region] : {
		std::tuple{1150.0f, 580.0f, FieldID::RUNWAY},
		std::tuple{1890.0f, 500.0f, FieldID::RUNWAY}, // both are here, the runway counts
		std::tuple{1890.0f, 900.0f, FieldID::TAXIWAY},
		std::tuple{1500.0f, 700.0f, FieldID::NONE},
	}) {
		const auto plateau = surface(x, z);
		mu_test(almost_equal(plateau.y, -80.0f));
		mu_test(almost_equal(plateau.normal, UP));
		mu_test(plateau.area == AreaKind::LAND);
		mu_test(plateau.region == region);
	}
	mu_test(surface(1500, -1).y == 0);

	const auto nowhere = surface(NAN, INFINITY);
	mu_test(nowhere.y == 0 && nowhere.area == AreaKind::WATER);

	// another scenery doesn't leave the hills behind
	world.scenery.scenery_template.fld = fixture_path("scenery/field.fld");
	world.scenery.should_be_loaded = true;
	sim_load(world);
	mu_test(surface(1500, 500).y == 0);
	mu_test(surface(1500, 500).region == FieldID::NONE);
}

// an aircraft falls on the plateau and stays there
TEST_SUITE(test_scenery_terrain_carries_aircraft) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	world.scenery.scenery_template.stp = fixture_path("scenery/hills.stp");
	sim_load(world);

	auto& plane = world.aircrafts[0];
	plane.translation = {1500, -90, 500};
	plane.velocity = {};
	plane.controls.throttle = plane.engine.speed_percent = 0;
	sim_advance(world, 10);
	mu_test(plane.translation.y < -80 && plane.translation.y > -85);
	mu_test(std::abs(plane.velocity.y) < 0.01f);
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

// ground.yfs has a tank of the other team, a broken line, and a thing that has no template
TEST_SUITE(test_scenery_ground_objects_of_yfs) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.yfs = fixture_path("scenery/ground.yfs");
	sim_load(world);

	mu_test(world.ground_objs.size() == 2); // the first is of field.fld
	const auto& tank = world.ground_objs[1];
	mu_test(almost_equal(tank.translation, glm::vec3(10, -5, -20)));
	mu_test(almost_equal(tank.angles.front, glm::vec3(-1, 0, 0))); // to the left
	mu_test(tank.spawn.iff == 1 && tank.spawn.is_primary_target);

	// only the thing with the malformed line is missing
	const auto dir = std::filesystem::temp_directory_path() / fmt::format("openysf_test_yfs_{}", (long) time_now_millis());
	std::filesystem::create_directories(dir);
	mu_defer(std::filesystem::remove_all(dir));
	const auto file = (dir / "a.yfs").string();
	for (const char* line : {"GNDPOSIT 1m 0m xx", "GNDPOSIT", "GNDATTIT 1deg", "IDENTIFY x", "IDENTIFY 1000"}) {
		std::ofstream(file) << "GROUNDOB TEST_TANK\nGNDPOSIT 100m 0m 0m\n"
			"GROUNDOB TEST_TANK\nGNDPOSIT 200m 0m 0m\n" << line << "\nPRTARGET\nGNDPOSIT 1m 1m 1m\n"
			"GROUNDOB TEST_TANK\nGNDPOSIT 300m 0m 0m";
		world.scenery.scenery_template.yfs = file.c_str();
		world.scenery.should_be_loaded = true;
		sim_load(world);
		mu_test(world.ground_objs.size() == 3);
		mu_test(world.ground_objs[1].translation == glm::vec3(100, 0, 0));
		mu_test(world.ground_objs[1].spawn.is_primary_target == false);
		mu_test(world.ground_objs[2].translation == glm::vec3(300, 0, 0));
	}

	world.scenery.scenery_template.yfs = "/no/such/file.yfs";
	world.scenery.should_be_loaded = true;
	sim_load(world);
	mu_test(world.ground_objs.size() == 1);
}

// only the ground of the root field is endless
TEST_SUITE(test_scenery_ground_color) {
	World world {};
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/turned.fld");
	sim_load(world);

	sys::scenery_prepare_render(world);
	mu_test(glm::vec3(world.scenery.land_map.around.color) == world.scenery.root_fld.ground_color); // of the biggest field, it's endless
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

	// a terrain bigger than its file
	auto parser = parser_from_str(
		"FIELD\nGND 0 0 0\nSKY 0 0 0\nPCK \"a.ter\" 9\nTerrMesh\nNBL 99999999 99999999\nTMS 1 1\nEND\n\nTER\nFIL \"a.ter\"\nPOS 0 0 0 0 0 0\nID 0\nEND\n");
	mu_test(_field_from_fld_str(parser).terr_meshes.empty());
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
