// sweeps over all the sceneries of the user

#include "src/parser.h"
#include "src/world.h"
#include "tests/log_counter.h"
#include "tests/test.h"

// calls f(name, world) after each of them is loaded and placed
template<typename Function>
static void _foreach_scenery(Function f) {
	const auto templates = scenery_templates_from_dir(assets_path("scenery"));
	mu_test(!templates.empty());
	for (const auto& [name, scenery_template] : templates) {
		World world {};
		world.settings.realistic_flight = test_is_realistic;
		signal_listen(world.signals.scenery_loaded);
		world.scenery = scenery_new(scenery_template);
		sys::scenery_update(world);
		f(name, world);
		memory_reset_tmp();
	}
}

TEST_SUITE(test_assets_scenery_nothing_is_skipped) {
	TEST_NEEDS_ASSETS();
	LogCounter logs;
	_foreach_scenery([&](const mu::Str& name, World& world) {
		fmt::print(stderr, "{}\n", name);
		mu_test(logs.warnings == 0 && logs.errors == 0);
		mu_test(!world.scenery.start_infos.empty());
		mu_test(!world.scenery.root_fld.pictures.empty() || !world.scenery.root_fld.subfields.empty());
	});
}

TEST_SUITE(test_assets_scenery_starts_are_above_ground) {
	TEST_NEEDS_ASSETS();
	_foreach_scenery([&](const mu::Str& name, World& world) {
		for (const auto& start : world.scenery.start_infos) {
			const auto ground = scenery_surface_at(world.scenery, start.position.x, start.position.z);
			fmt::print(stderr, "{} {} {} over {}\n", name, start.name, start.position, ground.y);
			mu_test(start.position.y < ground.y);
			// Planes that stand don't float, but carriers do. And the ELEVATED_RUNWAY of crescent.fld is a ground object,
			// their decks aren't solid yet.
			if (start.speed == 0 && start.carrier.empty() && start.name != "ELEVATED_RUNWAY") {
				mu_test(ground.y - start.position.y < 1.1f);
				mu_test(ground.area != AreaKind::WATER);
			}
		}
	});
}

TEST_SUITE(test_assets_scenery_seas_are_water) {
	TEST_NEEDS_ASSETS();
	int seas = 0, silent = 0;
	_foreach_scenery([&](const mu::Str& name, World& world) {
		const bool looks_like_sea = world.scenery.land_map.around.color.a == 0;
		fmt::print(stderr, "{} {}\n", name, looks_like_sea);
		mu_test((scenery_surface_at(world.scenery, 4e5, -3e5).area == AreaKind::WATER) == looks_like_sea);
		seas += looks_like_sea;
		silent += looks_like_sea && world.scenery.root_fld.default_area == AreaKind::NOAREA;
		if (name == "HAWAII") { // its AREA LAND goes out to the sea there
			mu_test(scenery_surface_at(world.scenery, 39820, -8540).area == AreaKind::WATER);
		}
	});
	mu_test(seas > silent && silent >= 3); // NAHA_AIRPORT and others have no DEFAREA
}

static double _double_area(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) {
	return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

static double _polygon_area(const mu::Vec<glm::vec2>& polygon) {
	double area = 0;
	for (size_t i = 2; i < polygon.size(); i++) {
		area += _double_area(polygon[0], polygon[i-1], polygon[i]) / 2;
	}
	return area;
}

// some are two shapes that touch in one vertex and turn different ways, so their areas don't add up
static double _area_of_two_polygons(const mu::Vec<glm::vec2>& polygon) {
	for (size_t i = 0; i < polygon.size(); i++) {
		for (size_t j = i+1; j < polygon.size(); j++) {
			if (polygon[i] == polygon[j]) {
				const mu::Vec<glm::vec2> inner(polygon.begin()+i, polygon.begin()+j);
				mu::Vec<glm::vec2> outer(polygon.begin(), polygon.begin()+i);
				outer.insert(outer.end(), polygon.begin()+j, polygon.end());
				return std::abs(_polygon_area(inner)) + std::abs(_polygon_area(outer));
			}
		}
	}
	return std::abs(_polygon_area(polygon));
}

static bool _crosses_itself(const mu::Vec<glm::vec2>& polygon) {
	const size_t n = polygon.size();
	for (size_t i = 0; i < n; i++) {
		for (size_t j = i+1; j < n; j++) {
			const auto a = polygon[i], b = polygon[(i+1)%n], c = polygon[j], d = polygon[(j+1)%n];
			if (_double_area(a, b, c) * _double_area(a, b, d) < 0 && _double_area(c, d, a) * _double_area(c, d, b) < 0) {
				return true;
			}
		}
	}
	return false;
}

TEST_SUITE(test_assets_scenery_polygons_are_filled) {
	TEST_NEEDS_ASSETS();
	int polygons = 0, crossed = 0;
	const auto files = mu::dir_list_files_with(assets_path("scenery"), [](mu::StrView name) { return name.ends_with(".fld"); });
	for (const auto& file : files) {
		auto parser = parser_from_file(file);
		while (!parser_finished(parser)) {
			if (!parser_accept(parser, "PLG\n")) {
				parser_skip_after(parser, '\n');
				continue;
			}

			mu::Vec<glm::vec2> polygon;
			while (!parser_accept(parser, "ENDO\n")) {
				if (parser_accept(parser, "VER ")) {
					const float x = parser_token_float(parser);
					parser_expect(parser, ' ');
					polygon.push_back({x, parser_token_float(parser)});
				}
				parser_skip_after(parser, '\n');
			}

			const double area = std::abs(_polygon_area(polygon));
			const double margin = 1e-6 * area + 1e-3;
			double area_of_triangles = 0;
			const auto triangles = polygons2d_to_triangles(polygon);
			mu_test(triangles.size() % 3 == 0);
			for (size_t i = 0; i < triangles.size(); i += 3) {
				area_of_triangles += std::abs(_double_area(polygon[triangles[i]], polygon[triangles[i+1]], polygon[triangles[i+2]])) / 2;
			}

			polygons++;
			if (_crosses_itself(polygon)) {
				crossed++;
				mu_test(area_of_triangles >= area - margin);
			} else if (std::abs(area_of_triangles - area) > margin && std::abs(area_of_triangles - _area_of_two_polygons(polygon)) > margin) {
				fmt::print(stderr, "{}:{} has an area of {}, but its triangles have {}\n", file, parser.curr_line, area, area_of_triangles);
				mu_test(!"a polygon isn't filled exactly");
			}
		}
	}
	fmt::print(stderr, "{} polygons, {} cross themselves\n", polygons, crossed);
	mu_test(polygons > 0);
	mu_test(crossed <= 2); // both in n-kyusyu.fld, of 6 vertices and few square metres
}

// also the bounding boxes, that of the turned STATION of HEATHROW didn't fit once
TEST_SUITE(test_assets_scenery_ground_objects) {
	TEST_NEEDS_ASSETS();
	const auto templates = ground_obj_templates_from_dir(assets_path("ground"));
	int stations = 0;
	_foreach_scenery([&](const mu::Str& name, World& world) {
		for (const Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
			for (const auto& gob : field->gobs) {
				if (!templates.contains(gob.name)) {
					fmt::print(stderr, "{} has '{}'\n", name, gob.name);
				}
				mu_test(templates.contains(gob.name));
			}
		}
		if (name != "HEATHROW") {
			return;
		}

		world.ground_obj_templates = templates;
		sys::ground_objs_load(world);
		sys::ground_objs_update(world);
		for (const auto& gro : world.ground_objs) {
			const auto box = aabb_from_meshes(gro.model.meshes);
			mu_test(glm::all(glm::lessThanEqual(gro.current_aabb.min, box.min + 0.01f)));
			mu_test(glm::all(glm::greaterThanEqual(gro.current_aabb.max, box.max - 0.01f)));
			stations += gro.ground_obj_template.short_name == "STATION";
		}
	});
	mu_test(stations == 2);
}
