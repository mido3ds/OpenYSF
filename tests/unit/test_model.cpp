#include "src/model.h"
#include "src/parser.h"
#include "tests/fixtures.h"
#include "tests/test.h"

// one of the cockpits of YSFLIGHT is a file of these 4 letters
TEST_SUITE(test_model_srf_with_header_only) {
	auto parser = parser_from_str("Surf");
	const auto mesh = _mesh_from_srf_str(parser, "nothing");
	mu_test(mesh.vertices.empty());
	mu_test(mesh.faces.empty());
}

// an afterburner that is off must hide itself, not the rest of the aircraft
TEST_SUITE(test_model_foreach_skips_only_the_children) {
	const mu::Vec<Mesh> meshes {
		Mesh { .name = "wing" },
		Mesh { .name = "burner", .children = { Mesh { .name = "flame" } } },
		Mesh { .name = "body", .children = { Mesh { .name = "gear" } } },
	};

	mu::Set<mu::Str> visited;
	meshes_foreach(meshes, [&](const Mesh& mesh) {
		visited.insert(mesh.name);
		return mesh.name != "burner";
	});
	mu_test((visited == mu::Set<mu::Str> {"wing", "burner", "body", "gear"}));
}

// one triangle for each name, and what is in the children of each. +y is up in files
static mu::Str _dnm(const std::vector<std::pair<mu::Str, std::vector<mu::Str>>>& nodes) {
	mu::Str str = "DYNAMODEL\nDNMVER 1\n";
	for (const auto& [name, _] : nodes) {
		mu::str_push(str, "PCK {}.srf 9\nSURF\nV 0 0 0\nV 1 0 0\nV 0 1 0\nF\nC 255 0 0\nN 0 0 0 0 0 1\nV 0 1 2\nE\n\n\n", name);
	}
	for (const auto& [name, children] : nodes) {
		mu::str_push(str, "SRF \"{0}\"\nFIL {0}.srf\nCLA 0\nNST 0\nPOS 0 10 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH {1}\n", name, children.size());
		for (const auto& child : children) {
			mu::str_push(str, "CLD \"{}\"\n", child);
		}
		str += "END\n";
	}
	return str + "END\n";
}

// "a(b(c)d)", children in the order of the file
static mu::Str _tree(const mu::Vec<Mesh>& meshes) {
	mu::Str str;
	for (const auto& mesh : meshes) {
		str += mesh.name;
		if (!mesh.children.empty()) {
			str += "(" + _tree(mesh.children) + ")";
		}
	}
	return str;
}

static mu::Str _dnm_tree(const std::vector<std::pair<mu::Str, std::vector<mu::Str>>>& nodes) {
	auto parser = parser_from_str(_dnm(nodes));
	return _tree(_model_from_dnm_str(parser).meshes);
}

// parents that are read before their children, after them, and in between
TEST_SUITE(test_model_dnm_keeps_all_levels) {
	mu_test(_dnm_tree({{"a", {"b", "d"}}, {"b", {"c"}}, {"c", {}}, {"d", {}}}) == "a(b(c)d)");
	mu_test(_dnm_tree({{"d", {}}, {"c", {}}, {"b", {"c"}}, {"a", {"b", "d"}}}) == "a(b(c)d)");
	mu_test(_dnm_tree({{"c", {}}, {"a", {"b", "d"}}, {"d", {}}, {"b", {"c"}}, {"e", {}}}) == "a(b(c)d)e");

	// each level adds its POS
	auto parser = parser_from_str(_dnm({{"b", {"c"}}, {"a", {"b"}}, {"c", {}}}));
	const auto model = _model_from_dnm_str(parser);
	const auto& c = model.meshes.at(0).children.at(0).children.at(0);
	mu_test(almost_equal(glm::vec3(c.transformation[3]), glm::vec3(0, -30, 0)));
}

// names that make no tree lose no mesh, and don't loop forever
TEST_SUITE(test_model_dnm_malformed_tree) {
	mu_test(_dnm_tree({{"a", {"a", "b"}}, {"b", {}}}) == "a(b)");       // its own child
	mu_test(_dnm_tree({{"a", {"nope"}}, {"b", {}}}) == "ab");           // no such child
	mu_test(_dnm_tree({{"a", {"c"}}, {"b", {"c"}}, {"c", {}}}) == "a(c)b"); // two parents
	mu_test(_dnm_tree({{"a", {"b"}}, {"b", {"a"}}}) == "a(b)");         // a circle
	mu_test(_dnm_tree({{"a", {}}, {"a", {}}}) == "a");                  // twice

	std::vector<std::pair<mu::Str, std::vector<mu::Str>>> chain;
	for (int i = 0; i < 3000; i++) {
		chain.push_back({mu::str_format("m{}", i), {mu::str_format("m{}", i+1)}});
	}
	const auto tree = _dnm_tree(chain);
	mu_test(tree.starts_with("m0(m1(m2(") && std::count(tree.begin(), tree.end(), 'm') == 3000);
}

// CNT is the pivot, and the POS of children counts from the same origin as the vertices of the parent
TEST_SUITE(test_model_dnm_pivot) {
	auto parser = parser_from_str(
		"DYNAMODEL\nDNMVER 1\n"
		"PCK wing 9\nSURF\nV 3 0 0\nV 4 0 0\nV 3 1 0\nF\nC 255 0 0\nN 0 0 0 0 0 1\nV 0 1 2\nE\n\n\n"
		"PCK flap 9\nSURF\nV 4 0 -2\nV 5 0 0\nV 3 1 0\nF\nC 255 0 0\nN 0 0 0 0 0 1\nV 0 1 2\nE\n\n\n"
		"SRF \"wing\"\nFIL wing\nCLA 0\nNST 0\nPOS 3 0 0 16384 0 0 1\nCNT 3 0 0\nREL DEP\nNCH 1\nCLD \"flap\"\nEND\n"
		"SRF \"flap\"\nFIL flap\nCLA 0\nNST 0\nPOS 4 0 -1 0 0 0 1\nCNT 4 0 -1\nREL DEP\nNCH 0\nEND\n"
		"END\n");
	const auto model = _model_from_dnm_str(parser);
	const auto& wing = model.meshes.at(0);
	const auto& flap = wing.children.at(0);

	// the wing turned by 90 degrees to the left around x=3
	mu_test(almost_equal(wing.transformation * glm::vec4(wing.vertices[0], 1), glm::vec4(3, 0, 0, 1)));
	mu_test(almost_equal(wing.transformation * glm::vec4(wing.vertices[1], 1), glm::vec4(3, 0, 1, 1)));
	// and took the flap with it, which was 1 m to the right of the pivot and 2 m behind it
	mu_test(almost_equal(flap.transformation * glm::vec4(flap.vertices[0], 1), glm::vec4(5, 0, 1, 1)));
}

// the hangars and the tower of YSFLIGHT spell the keywords out
TEST_SUITE(test_model_srf_long_keywords) {
	auto parser = parser_from_str(
		"SURF\nVER 0 0 0\nVER 1 0 0\nVER 0 2 0\n"
		"FAC\nCOL 16392\nNOR 0 1 0 0 0 1\nVER 0\nVER 1\nVER 2\nEND\n"
		"FAC\nC 0 0 255\nN 0 0 0 0 0 1\nV 2 1 0\nE\nEND\n");
	const auto mesh = _mesh_from_srf_str(parser, "hangar");
	mu_test(mesh.vertices.size() == 3);
	mu_test(mesh.vertices[2] == glm::vec3(0, -2, 0));
	mu_test(mesh.faces.size() == 2);
	mu_test(mesh.faces[0].vertices_ids.size() == 3);
	mu_test(mesh.faces[0].normal == glm::vec3(0, 0, 1));
	mu_test(mesh.faces[1].color == glm::vec4(0, 0, 1, 1));

	// 16392 packs green 16, red 0, blue 8
	mu_test(almost_equal(mesh.faces[0].color, glm::vec4(0, 16/31.0f, 8/31.0f, 1)));
}

TEST_SUITE(test_model_srf_is_visible) {
	const auto model = model_from_srf_file(fixture_path("aircraft/tetra.srf"));
	mu_test(model.meshes.size() == 1);
	mu_test(model.meshes[0].name == "tetra");
	mu_test(model.meshes[0].visible);
}

TEST_SUITE(test_model_malformed_files) {
	mu_test(model_from_srf_file("/no/such/file.srf").meshes.empty());
	mu_test(model_from_dnm_file("/no/such/file.dnm").meshes.empty());
	mu_test(model_from_dnm_file(fixture_path("aircraft/tetra.srf")).meshes.empty()); // another format

	const mu::Str srf = "SURF\nV 0 0 0\nV 1 0 0\nV 0 2 0\nF\nC 255 0 0\nN 0 1 0 0 0 1\nV 0 1 2\nE\nE\nZA 0 100\n";
	const mu::Str dnm = _dnm({{"a", {"b"}}, {"b", {}}});
	for (const auto& [valid, is_dnm] : {std::pair{srf, false}, std::pair{dnm, true}}) {
		// cut at every place, and garbage at every place
		for (size_t i = 0; i < valid.size(); i++) {
			auto garbage = valid;
			garbage[i] = '9';
			for (const auto& str : {valid.substr(0, i), garbage}) {
				auto parser = parser_from_str(str);
				try {
					if (is_dnm) {
						const auto model = _model_from_dnm_str(parser);
						meshes_foreach(model.meshes, [](const Mesh& mesh) {
							auto copy = mesh;
							mesh_vertices(copy);
							return true;
						});
					} else {
						mu::Vec<Mesh> meshes {_mesh_from_srf_str(parser, "malformed")};
						meshes_find_twins(meshes);
						mesh_vertices(meshes[0]);
					}
				} catch (const ParserError&) {}
			}
		}
	}
}

// every SRF of the user's own models is in the tree, and the lights of the wings are red at the left and green at the right
TEST_SUITE(test_model_all_original_dnm) {
	TEST_NEEDS_ASSETS();

	int count = 0;
	for (const char* directory : {"aircraft", "ground"}) {
		for (const auto& path : mu::dir_list_files_with(assets_path(directory), [](const auto& name) { return name.ends_with(".dnm"); })) {
			const auto content = mu::file_content_str(path.c_str());
			size_t expected = 0;
			for (size_t i = content.find("\nSRF "); i != mu::Str::npos; i = content.find("\nSRF ", i+1)) {
				expected++;
			}

			size_t found = 0;
			const auto model = model_from_dnm_file(path);
			meshes_foreach(model.meshes, [&](const Mesh& mesh) {
				found++;
				if (mesh.animation_type == AnimationClass::AIRCRAFT_NAV_LIGHTS) {
					for (const auto& face : mesh.faces) {
						const float x = (mesh.transformation * glm::vec4(face.center, 1)).x;
						if (std::abs(x) > 3 && face.color.b < 0.5f && face.color.r != face.color.g) {
							mu_test((face.color.r > face.color.g) == (x < 0));
						}
					}
				}
				return true;
			});
			if (found != expected) {
				fmt::print(stderr, "{}: {} of {} meshes\n", path, found, expected);
			}
			mu_test(found == expected);
			count++;
		}
	}
	mu_test(count > 100);
}

// further away than an int can say in tenths of a millimetre
TEST_SUITE(test_model_twins_far_away) {
	for (const float place : {1.0f, 3e5f, 1e30f, -3e38f}) {
		mu::Vec<Mesh> meshes(1);
		meshes[0].vertices = {{place, 0, 0}, {place, place, 0}, {0, place, place}};
		meshes[0].faces = {Face { .vertices_ids = {0, 1, 2}, .normal = {0, 0, 1} }, Face { .vertices_ids = {2, 1, 0}, .normal = {0, 0, -1} }};
		meshes_find_twins(meshes);
		mu_test(meshes[0].faces[0].twin == FaceTwin::BACK && meshes[0].faces[1].twin == FaceTwin::BACK);
	}
}
