#include "src/model.h"
#include "src/parser.h"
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
