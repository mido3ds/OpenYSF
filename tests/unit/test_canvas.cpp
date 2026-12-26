#include <filesystem>
#include <fstream>

#include "tests/fixtures.h"
#include "tests/test.h"

// what is on the canvas, no picture of it, so these need no window

static bool _is_near(float a, float b, float tolerance) {
	return std::abs(a - b) <= tolerance;
}

static bool _is_near(glm::vec3 a, glm::vec3 b, float tolerance) {
	return glm::distance(a, b) <= tolerance;
}

static Mesh _mesh(const char* srf) {
	auto parser = parser_from_str(srf);
	return _mesh_from_srf_str(parser, "test");
}

static Model _model(const char* dnm) {
	auto parser = parser_from_str(dnm);
	return _model_from_dnm_str(parser);
}

// a camera in the origin that looks to the north
static void _world_init(World& world) {
	world.headless = true;
	world.headless_size = {640, 480};
	world.projection.aspect = 640 / 480.0f;
	world.camera.aircraft = nullptr;
	world.camera.position = {0, 0, 0};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = world.camera.position + world.camera.front;
	sys::cached_matrices_recalc(world);
	world.canvas.atmosphere = canvas_atmosphere(world);
}

static glm::vec3 _winding_normal(const mu::Vec<MeshVertex>& vertices, size_t triangle) {
	const auto* v = &vertices[triangle * 3];
	return glm::normalize(glm::cross(v[1].position - v[0].position, v[2].position - v[0].position));
}

// files have y up, meshes have y down

TEST_SUITE(test_canvas_mesh_flat_and_bright) {
	// the same triangle in both directions, and N always up
	auto mesh = _mesh(
		"SURF\nV 0 0 0\nV 1 0 0\nV 0 0 1\nV 5 0 0\nV 6 0 0\nV 5 0 1\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2\nE\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 3 5 4\nE\n"
		"F\nC 0 255 0\nB\nN 0 0 0 0 1 0\nV 0 1 5\nE\n"
		"F\nC 0 0 255\nN 0 0 0 0 0 0\nV 0 2 5\nE\nE\n");
	mu_test(!mesh.is_light_source); // not all of it

	const auto vertices = mesh_vertices(mesh);
	mu_test(vertices.size() == 4 * 3);
	mu_test(mesh.num_opaque_vertices == vertices.size());
	const glm::vec3 up {0, -1, 0};
	for (size_t triangle : {0, 1}) {
		mu_test(almost_equal(_winding_normal(vertices, triangle), up));
		for (int i = 0; i < 3; i++) {
			mu_test(almost_equal(vertices[triangle*3 + i].normal, up));
			mu_test(vertices[triangle*3 + i].one_sided == 0);
		}
	}
	mu_test(vertices[2*3].normal == glm::vec3(0, 0, 0)); // bright
	mu_test(vertices[2*3].color == glm::vec4(0, 1, 0, 1));
	mu_test(almost_equal(vertices[3*3].normal, _winding_normal(vertices, 3))); // N says nothing
}

TEST_SUITE(test_canvas_mesh_smooth) {
	// a roof with its ridge along z. The vertices of the ridge are smooth, the others not. The left side is twice as big.
	const char* roof =
		"SURF\nV 0 1 0 R\nV 0 1 1 R\nV 1 0 0\nV 1 0 1\nV -1 0 0\nV -1 0 2\nV -1 0 -2\n"
		"F\nC 9 9 9\nN 0 0 0 1 1 0\nV 0 1 2\nE\n"
		"F\nC 9 9 9\nN 0 0 0 -1 1 0\nV 0 1 4\nE\n%s"
		"E\n";
	auto mesh = _mesh(mu::Str(roof).replace(mu::Str(roof).find("%s"), 2, "").c_str());
	auto vertices = mesh_vertices(mesh);
	mu_test(vertices.size() == 6);
	for (const auto& vertex : vertices) {
		if (vertex.position.x == 0) {
			mu_test(almost_equal(vertex.normal, glm::vec3(0, -1, 0)));
		} else {
			mu_test(almost_equal(std::abs(vertex.normal.x), sqrtf(0.5f)));
		}
	}

	// a face from below has the same vertices but its normal can't be the one of the roof
	mesh = _mesh(mu::Str(roof).replace(mu::Str(roof).find("%s"), 2, "F\nC 9 9 9\nN 0 0 0 0 -1 0\nV 0 1 3\nE\n").c_str());
	vertices = mesh_vertices(mesh);
	for (size_t i = 6; i < 9; i++) {
		mu_test(almost_equal(vertices[i].normal, glm::vec3(0, 1, 0)));
	}
}

TEST_SUITE(test_canvas_mesh_round) {
	// a strip along z that is bent twice, 25 and 60 degrees, each face with vertices of its own
	const auto strip = [](const char* smooth) {
		mu::Str vertices, faces;
		glm::vec2 at {0, 0};
		for (int i = 0; i < 3; i++) {
			const float angle = glm::radians(i == 0 ? 0.0f : i == 1 ? 25.0f : 85.0f);
			const glm::vec2 next = at + glm::vec2{std::cos(angle), -std::sin(angle)};
			vertices += mu::str_format("V {} {} 0{}\nV {} {} 0{}\nV {} {} 1{}\n", at.x, at.y, smooth, next.x, next.y, smooth, next.x, next.y, smooth);
			faces += mu::str_format("F\nC 9 9 {}\nN 0 0 0 {} {} 0\nV {} {} {}\nE\n", 9 + i, std::sin(angle), std::cos(angle), i*3, i*3 + 1, i*3 + 2);
			at = next;
		}
		return mu::str_format("DYNAMODEL\nDNMVER 1\nPCK a.srf 26\nSURF\n{}{}E\n\nSRF \"a\"\nFIL a.srf\nCLA 0\nNST 0\nPOS 0 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\nEND\n", vertices, faces);
	};
	for (const char* smooth : {" R", ""}) {
		auto model = _model(strip(smooth).c_str());
		_model_adjust_after_loading(model);
		mu_test(model.meshes.size() == 1 && model.meshes[0].faces.size() == 3);
		const auto vertices = mesh_vertices(model.meshes[0]);
		mu_test(vertices.size() == 9);
		// both faces have the same normal where they meet, if the edge between them isn't sharp
		const auto normals_at = [&vertices](float x, float y) {
			mu::Vec<glm::vec3> normals;
			for (const auto& vertex : vertices) {
				if (_is_near(vertex.position, glm::vec3(x, -y, 0), 0.001f)) {
					normals.push_back(vertex.normal);
				}
			}
			return normals;
		};
		const auto round = normals_at(1, 0), sharp = normals_at(1 + std::cos(glm::radians(25.0f)), -std::sin(glm::radians(25.0f)));
		mu_test(round.size() == 2 && sharp.size() == 2);
		for (const auto& normal : round) {
			mu_test(_is_near(normal, round[0], 0.001f) && std::abs(normal.x) > 0.2f && std::abs(normal.x) < 0.24f); // 12.5 degrees
		}
		mu_test(!_is_near(sharp.front(), sharp.back(), 0.5f));
	}
}

TEST_SUITE(test_canvas_glass) {
	// a body of 100 m2 and a face of another color and size
	const auto is_glass = [](const char* color, float size) {
		auto model = _model(mu::str_format("DYNAMODEL\nDNMVER 1\nPCK a.srf 20\nSURF\nV 0 0 0\nV 10 0 0\nV 10 0 10\nV 0 0 10\nV 0 5 0\nV {0} 5 0\nV {0} 5 {0}\nV 0 5 {0}\n"
			"F\nC 90 90 90\nN 0 0 0 0 1 0\nV 0 1 2 3\nE\nF\nC {1}\nN 0 5 0 0 1 0\nV 4 5 6 7\nE\nE\n\n"
			"SRF \"a\"\nFIL a.srf\nCLA 0\nNST 0\nPOS 0 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\nEND\n", size, color).c_str());
		_model_adjust_after_loading(model);
		mu_test(!model.meshes[0].faces[0].is_glass);
		const auto vertices = mesh_vertices(model.meshes[0]);
		mu_test(vertices.front().glass == 0 && (vertices.back().glass == 1) == model.meshes[0].faces[1].is_glass);
		return model.meshes[0].faces[1].is_glass;
	};
	mu_test(is_glass("0 0 255", 2) && is_glass("40 40 160", 2));
	mu_test(!is_glass("0 0 255", 9)); // an aircraft that is painted blue
	// a stripe along the whole aircraft, of three faces, and a window of the same color
	auto parser = parser_from_str("SURF\nV 0 0 0\nV 9 0 0\nV 9 0 10\nV 0 0 10\nV 0 1 0\nV 0 1 4\nV 0 1 6\nV 0 1 10\nV 0 1.3 0\nV 0 1.3 4\nV 0 1.3 6\nV 0 1.3 10\n"
		"V 0 2 9\nV 0 2 9.5\nV 0 2.3 9.5\nV 0 2.3 9\n"
		"F\nC 90 90 90\nN 0 0 0 0 1 0\nV 0 1 2 3\nE\n"
		"F\nC 0 0 255\nN 0 0 0 1 0 0\nV 4 5 9 8\nE\nF\nC 0 0 255\nN 0 0 0 1 0 0\nV 5 6 10 9\nE\nF\nC 0 0 255\nN 0 0 0 1 0 0\nV 6 7 11 10\nE\n"
		"F\nC 0 0 255\nN 0 0 0 1 0 0\nV 12 13 14 15\nE\nE\n");
	mu::Vec<Mesh> airliner;
	airliner.push_back(_mesh_from_srf_str(parser, "test"));
	meshes_find_glass(airliner);
	mu_test(airliner[0].faces.size() == 5);
	mu_test(!airliner[0].faces[1].is_glass && !airliner[0].faces[2].is_glass && !airliner[0].faces[3].is_glass && airliner[0].faces[4].is_glass);
	mu_test(!is_glass("0 0 98", 2) && !is_glass("90 160 200", 2) && !is_glass("255 0 0", 2)); // a roundel, light blue and red paint
}

TEST_SUITE(test_canvas_glass_exceptions) {
	// a body, and three blue faces: a canopy, the nose and the tail. A canopy is above and ahead of the middle
	const auto glass_of = [](const char* aircraft, const char* blue, float body) {
		auto parser = parser_from_str(mu::str_format("SURF\nV 0 0 0\nV {0} 0 0\nV {0} 0 {0}\nV 0 0 {0}\nV 0 1 4\nV 0 1.5 4\nV 0 1 5\nV 0 0 8\nV 0 0.5 8\nV 0 0 9\nV 0 1 -8\nV 0 1.5 -8\nV 0 1 -7\n"
			"F\nC 90 90 90\nN 0 0 0 0 1 0\nV 0 1 2 3\nE\nF\nC {1}\nN 0 0 0 1 0 0\nV 4 5 6\nE\nF\nC {1}\nN 0 0 0 1 0 0\nV 7 8 9\nE\nF\nC {1}\nN 0 0 0 1 0 0\nV 10 11 12\nE\nE\n", body, blue).c_str());
		mu::Vec<Mesh> meshes;
		meshes.push_back(_mesh_from_srf_str(parser, "test"));
		meshes_find_glass(meshes);
		meshes_correct_glass(meshes, aircraft);
		mu_test(meshes[0].faces.size() == 4 && !meshes[0].faces[0].is_glass);
		mu::Str glass;
		for (int i = 1; i < 4; i++) {
			glass += meshes[0].faces[i].is_glass ? "g" : "p";
		}
		return glass;
	};
	const char* blue = "0 0 255";
	mu_test(glass_of("F-15C_EAGLE", blue, 10) == "ggg" && glass_of("F-15C_EAGLE", blue, 1) == "ppp"); // all others stay as they are
	mu_test(glass_of("SU-27_FLANKER", blue, 10) == "gpp" && glass_of("SU-27_FLANKER", blue, 1) == "ppp");
	mu_test(glass_of("F-16C_THUNDERBIRDS", blue, 10) == "gpp" && glass_of("F-16C_THUNDERBIRDS", blue, 1) == "gpp"); // painted blue
	mu_test(glass_of("F-16C_THUNDERBIRDS", "255 0 0", 1) == "ppp");
}

// all original aircraft have a canopy or windows, and those that meshes_correct_glass() knows nothing else of glass
TEST_SUITE(test_canvas_original_canopies) {
	TEST_NEEDS_ASSETS();

	int corrected = 0;
	for (const auto& [name, tmpl] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		auto model = model_from_dnm_file(tmpl.dnm);
		int faces = 0, changed = 0;
		AABB box { glm::vec3(INFINITY), glm::vec3(-INFINITY) };
		const auto count_glass = [&](int sign) {
			faces = 0;
			meshes_foreach(model.meshes, [&](Mesh& mesh) {
				for (const auto& face : mesh.faces) {
					if (face.is_glass) {
						faces++;
						changed += sign * (int) face.vertices_ids.size();
						for (const auto vertex : face.vertices_ids) {
							box.min = sign > 0 ? glm::min(box.min, mesh.vertices[vertex]) : box.min;
							box.max = sign > 0 ? glm::max(box.max, mesh.vertices[vertex]) : box.max;
						}
					}
				}
				return true;
			});
		};
		count_glass(-1);
		meshes_correct_glass(model.meshes, name);
		count_glass(1);
		mu_test(faces > 0);
		if (changed != 0) {
			corrected++;
			const auto size = box.max - box.min;
			if (size.x > 1.7f || size.z > 5) {
				fmt::print(stderr, "{}: glass from {} to {}\n", name, box.min, box.max);
			}
			mu_test(size.x <= 1.7f && size.z <= 5);
		}
	}
	mu_test(corrected == 6); // the names are right
}

TEST_SUITE(test_canvas_mesh_transparent_faces) {
	auto mesh = _mesh(
		"SURF\nV 0 0 0\nV 3 0 0\nV 0 0 3\nV 0 9 0\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2\nE\n"
		"F\nC 0 255 0\nN 0 0 0 0 0 1\nV 0 1 3\nE\n"
		"F\nC 0 0 255\nN 0 0 0 1 0 0\nV 0 2 3\nE\nZA 0 100 2 50\n");
	const auto vertices = mesh_vertices(mesh);
	mu_test(vertices.size() == 9);
	mu_test(mesh.num_opaque_vertices == 3);
	mu_test(vertices[0].color == glm::vec4(0, 1, 0, 1));

	mu_test(mesh.transparent_faces.size() == 2);
	const auto& face = mesh.transparent_faces[0];
	mu_test(face.first == 3 && face.len == 3);
	mu_test(almost_equal(face.center, glm::vec3(1, 0, 1)));
	mu_test(vertices[face.first].color.r == 1 && vertices[face.first].color.a < 1);
	mu_test(mesh.transparent_faces[1].first == 6);

	mu_test(mesh_vertices(mesh).size() == 9); // again, as the debug window does
	mu_test(mesh.transparent_faces.size() == 2);
}

TEST_SUITE(test_canvas_mesh_twins) {
	mu::Vec<Mesh> meshes;
	meshes.push_back(_mesh(
		"SURF\nV 0 0 0\nV 1 0 0\nV 0 0 1\nV 0 5 0\nV 0 0 1\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2\nE\n"
		"F\nC 0 255 0\nN 0 0 0 0 1 0\nV 1 4 0\nE\n" // the same one, vertex 4 is at the place of 2
		"F\nC 0 0 255\nN 0 0 0 1 0 0\nV 0 2 3\nE\n"
		"F\nC 9 9 9\nN 0 0 0 -1 0 0\nV 3 2 0\nE\n" // seen from the other side
		"F\nC 9 9 9\nN 0 0 0 0 0 1\nV 0 1 3\nE\nE\n"));
	meshes_find_twins(meshes);
	const auto& faces = meshes[0].faces;
	mu_test(faces[0].twin == FaceTwin::NONE);
	mu_test(faces[1].twin == FaceTwin::COPY);
	mu_test(faces[2].twin == FaceTwin::BACK);
	mu_test(faces[3].twin == FaceTwin::BACK);
	mu_test(faces[4].twin == FaceTwin::NONE);

	const auto vertices = mesh_vertices(meshes[0]);
	mu_test(vertices.size() == 4 * 3);
	mu_test(vertices[0].color.r == 1); // the first one stays
	mu_test(vertices[0].one_sided == 0);
	mu_test(vertices[3].one_sided == 1);
	mu_test(vertices[6].one_sided == 1);
}

// a marking on a wing, a dot on the marking, and a face near them. Which one is first in the file doesn't matter.
TEST_SUITE(test_canvas_mesh_layers) {
	auto mesh = _mesh(
		"SURF\nV 0 0 0\nV 9 0 0\nV 9 0 9\nV 0 0 9\nV 1 0 1\nV 4 0 1\nV 1 0 4\nV 1.5 0 1.5\nV 2 0 1.5\nV 1.5 0 2\n"
		"V 1 0.01 1\nV 4 0.01 1\nV 1 0.01 4\n"
		"F\nC 1 1 1\nN 0 0 0 0 1 0\nV 7 8 9\nE\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2 3\nE\n"
		"F\nC 0 255 0\nN 0 0 0 0 1 0\nV 4 5 6\nE\n"
		"F\nC 0 0 255\nN 0 0 0 0 1 0\nV 10 11 12\nE\nE\n");
	const auto vertices = mesh_vertices(mesh);
	mu_assert(vertices.size() == 3 + 6 + 3 + 3);
	mu_test(vertices[0].layer == 2);
	mu_test(vertices[3].layer == 0 && vertices[8].layer == 0);
	mu_test(vertices[9].layer == 1);
	mu_test(vertices[12].layer == 0);
}

// a cone with a lining of another color, the lining is a child with another pivot
TEST_SUITE(test_canvas_twins_in_other_meshes) {
	const auto model = _model(
		"DYNAMODEL\nDNMVER 1\n"
		"PCK out 9\nSURF\nV 0 0.1 5\nV 1 0.1 5\nV 0 0.1 7\nF\nC 255 255 255\nN 0 0 0 0 1 0\nV 0 1 2\nE\n\n"
		"PCK in 9\nSURF\nV 0 0.1 5\nV 1 0.1 5\nV 0 0.1 7\nF\nC 80 80 80\nN 0 0 0 0 -1 0\nV 0 1 2\nE\n\n"
		"PCK copy 9\nSURF\nV 0 0.1 5\nV 1 0.1 5\nV 0 0.1 7\nF\nC 80 80 80\nN 0 0 0 0 1 0\nV 0 1 2\nE\n\n"
		"SRF \"cone\"\nFIL out\nCLA 0\nNST 0\nPOS 0 0.3 4 0 0 0 1\nCNT 0 0.3 4\nREL DEP\nNCH 1\nCLD \"lining\"\nEND\n"
		"SRF \"lining\"\nFIL in\nCLA 0\nNST 0\nPOS 0 -3.7 0.6 0 0 0 1\nCNT 0 -3.7 0.6\nREL DEP\nNCH 0\nEND\n"
		"SRF \"other\"\nFIL copy\nCLA 0\nNST 0\nPOS 0 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\n"
		"SRF \"far\"\nFIL in\nCLA 0\nNST 0\nPOS 9 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\n"
		"END\n");

	int seen = 0;
	meshes_foreach(model.meshes, [&](const Mesh& mesh) {
		seen++;
		const auto twin = mesh.faces.at(0).twin;
		if (mesh.name == "far") {
			mu_test(twin == FaceTwin::NONE);
		} else {
			mu_test(twin == FaceTwin::BACK); // `other` isn't a copy, it could be hidden or move away
		}
		return true;
	});
	mu_test(seen >= 3);
}

TEST_SUITE(test_canvas_size_on_screen) {
	World world {};
	_world_init(world);
	const AABB box {{-1, -1, -1}, {1, 1, 1}};
	const auto size_at = [&](glm::vec3 position) {
		return canvas_size_on_screen(world, canvas_around_camera(world, glm::translate(position)), box);
	};

	const float at_50 = size_at({0, 0, 50}), at_500 = size_at({0, 0, 500});
	mu_test(at_50 > 0 && at_50 < 0.2f);
	mu_test(_is_near(at_50 / at_500, 10, 0.5f));

	mu_test(size_at({0, 0, 0}) > 1); // around the camera
	mu_test(size_at({0, 0, -50}) == 0); // behind it
	mu_test(size_at({-100, 0, 50}) == 0);
	mu_test(size_at({+100, 0, 50}) == 0);
	mu_test(size_at({0, -100, 50}) == 0);
	mu_test(size_at({0, +100, 50}) == 0);
	mu_test(size_at({-20, 0, 50}) > 0);

	mu_test(canvas_size_on_screen(world, glm::mat4(1), AABB { glm::vec3{+FLT_MAX}, glm::vec3{-FLT_MAX} }) == 0); // no vertices

	// in the fog
	world.environment.visibility = 1000;
	world.canvas.atmosphere = canvas_atmosphere(world);
	mu_test(size_at({0, 0, 900}) > 0);
	mu_test(size_at({0, 0, 1600}) == 0);
	world.settings.rendering.fog_enabled = false;
	world.canvas.atmosphere = canvas_atmosphere(world);
	mu_test(size_at({0, 0, 1600}) > 0);
}

static float _level_light(const canvas::Atmosphere& self) { // green, on level ground
	return self.ambient.g + self.sunlight.g * std::max(-self.light_dir.y, 0.0f);
}

TEST_SUITE(test_canvas_atmosphere) {
	World world {};
	world.camera.position = {0, -100, 0};
	const auto at = [&](float hour) {
		world.environment.hour = hour;
		return canvas_atmosphere(world);
	};

	// level ground has the colors of the files at noon, and things can be seen as far as `visibility`
	const auto day = at(12);
	mu_test(_is_near(_level_light(day), 1, 0.15f));
	mu_test(day.light_dir == day.sun_dir && almost_equal(day.sun_dir, world.settings.rendering.light_dir));
	mu_test(day.stars == 0 && day.sky_night == glm::vec3(0, 0, 0));
	const float d = day.haze_density * world.environment.visibility;
	mu_test(almost_equal(std::exp(-d*d), 0.05f));

	// the sun rises in the east and sets in the west, and evenings are darker and red
	mu_test(at(8).sun_dir.x > 0.5f && at(16).sun_dir.x < -0.5f);
	float before = _level_light(day);
	for (float hour = 12.25f; hour <= 24; hour += 0.25f) {
		const auto now = at(hour);
		mu_test(_level_light(now) < before + 0.01f);
		mu_test(_level_light(now) > 0.02f); // black mountains are visible in front of the sky
		mu_test(now.light_dir.y < 0.07f); // whatever shines isn't far below the horizon
		before = _level_light(now);
	}
	const auto evening = at(17.8f), night = at(0);
	mu_test(evening.sunlight.r > 2 * evening.sunlight.b && day.sunlight.r < 1.5f * day.sunlight.b);
	mu_test(_level_light(night) < 0.15f * _level_light(day));
	mu_test(night.light_dir == -night.sun_dir && night.light_dir.y < -0.8f && night.stars == 1); // the moon
	mu_test(almost_equal(_level_light(at(24)), _level_light(night)));

	// from high up the ground looks the same, and what faces the sun isn't too bright on any evening
	for (const float altitude : {3000.0f, 10000.0f, 200000.0f}) {
		world.camera.position.y = -altitude;
		const auto high = at(12);
		mu_test(_is_near(high.ambient_ground.r, day.ambient_ground.r, 0.1f * day.ambient_ground.r));
		mu_test(_is_near(high.sunlight_ground.r, day.sunlight_ground.r, 0.1f * day.sunlight_ground.r));
		for (float hour = 12; hour < 24; hour += 0.1f) {
			const auto now = at(hour);
			const auto most = glm::max(now.sunlight, now.sunlight_ground);
			mu_test(std::max({most.r, most.g, most.b}) < 5);
		}
	}
	world.camera.position.y = -100;

	world.environment.hour = 12;
	world.environment.clouds.push_back(CloudLayer { .coverage = 1, .bottom = 500, .top = 900 });
	world.environment.clouds.push_back(CloudLayer { .coverage = 0.5f, .bottom = 200, .top = 300 });
	const auto cloudy = canvas_atmosphere(world);
	mu_test(cloudy.clouds_count == 2 && cloudy.clouds[0].x == 200 && cloudy.clouds[1].x == 500); // the lowest first
	mu_test(cloudy.clouds[0].w < cloudy.clouds[1].w && cloudy.clouds[1].w == 1);
	// the shaders know what is below them, so the sun is the same
	mu_test(cloudy.sunlight == day.sunlight && cloudy.sunlight_ground == day.sunlight_ground);
	// it's darker there, but not dark
	mu_test(cloudy.clouds_ambient.g < 0.7f * (day.sunlight_ground.g + day.ambient_ground.g) && cloudy.clouds_ambient.g > day.ambient_ground.g);
	mu_test(cloudy.ambient_below.g < day.ambient_below.g);

	// they go with the wind, and repeat far away
	world.wind = {10, 0, -20};
	world.sim.time = 5;
	const auto later = canvas_atmosphere(world).clouds_origin, sooner = cloudy.clouds_origin;
	mu_test(_is_near(std::fmod(sooner.x - later.x + 65536, 65536), 50, 0.1f) && _is_near(std::fmod(later.y - sooner.y + 65536, 65536), 100, 0.1f));

	// nobody draws what isn't there, and what makes no sense
	world.environment.clouds = {{0, 100, 200}, {1, 300, 300}, {NAN, 100, 200}, {1, NAN, 200}, {2, 100, 200}};
	mu_test(canvas_atmosphere(world).clouds_count == 1 && canvas_atmosphere(world).clouds[0].z == 1);
	world.environment.clouds.assign(9, CloudLayer { 0.5f, 100, 200 });
	mu_test(canvas_atmosphere(world).clouds_count == 4);
	world.settings.rendering.clouds = false;
	mu_test(canvas_atmosphere(world).clouds_count == 0);

	// what the debug window can set
	world.settings.rendering.light_dir = {0, 0, 0};
	world.settings.rendering.fog_enabled = false;
	world.environment.visibility = 0;
	const auto odd = canvas_atmosphere(world);
	mu_test(odd.haze_density == 0);
	mu_test(std::isfinite(_level_light(odd)) && almost_equal(glm::length(odd.sun_dir), 1));
}

TEST_SUITE(test_canvas_coarse_models) {
	World world {};
	fixture_world_init(world);
	auto& tmpl = world.aircraft_templates["TEST_PLANE"];
	tmpl.coarse = fixture_path("aircraft/tetra.srf");
	world.ground_obj_templates["TEST_TANK"].coarse_srf = fixture_path("aircraft/plane.dnm"); // two meshes, main has one
	aircraft_add(world, tmpl);
	sim_load(world);
	world.aircrafts[0].visible = false;
	mu_test(world.aircrafts[1].coarse_model.meshes.size() == 1);
	_world_init(world);

	auto& list = world.canvas.meshes.list_regular;
	const auto count = [&](float distance) {
		world.aircrafts[1].translation = world.ground_objs[0].translation = {0, 0, distance};
		list.clear();
		sys::aircrafts_prepare_render(world);
		const size_t aircraft = list.size();
		sys::ground_objs_prepare_render(world);
		return std::pair { aircraft, list.size() - aircraft };
	};
	mu_test(count(20) == (std::pair<size_t, size_t> { 2, 1 }));
	mu_test(count(1000) == (std::pair<size_t, size_t> { 1, 2 }));
	mu_test(count(-20) == (std::pair<size_t, size_t> { 0, 0 })); // behind the camera
	mu_test(count(15000) == (std::pair<size_t, size_t> { 0, 0 })); // smaller than a pixel

	// the debug window makes other ones of them, which have no coarse model
	world.aircrafts[1].aircraft_template.coarse = {};
	world.ground_objs[0].ground_obj_template.coarse_srf = {};
	world.aircrafts[1].should_be_loaded = world.ground_objs[0].should_be_loaded = true;
	sim_load(world);
	mu_test(world.aircrafts[1].coarse_model.meshes.empty());
	mu_test(world.ground_objs[0].coarse_model.meshes.empty());
	mu_test(count(1000) == (std::pair<size_t, size_t> { 2, 1 }));
	world.text_overlay_list.clear();
}

// Hills with a tunnel are ground objects of the files, with big faces in the brightest green, and so are trees.
TEST_SUITE(test_canvas_green_ground_objects) {
	const auto dir = std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-canvas-{}", test_unique_number()).c_str();
	std::filesystem::create_directories(dir);
	const auto write = [&](const char* name, int width, const char* color) {
		std::ofstream(dir / name) << fmt::format("SURF\nV 0 0 0\nV {0} 0 0\nV {0} 0 {0}\nV 0 0 {0}\nF\nC {1}\nN 0 0 0 0 1 0\nV 0 1 2 3\nE\nE\n", width, color);
		return mu::Str((dir / name).string());
	};
	World world {};
	fixture_world_init(world);
	auto& ground_obj_template = world.ground_obj_templates["TEST_TANK"];
	std::ofstream(dir / "none.dat") << "IDENTIFY NONE\n";
	std::ofstream(dir / "tree.dat") << "IDENTIFY TREE\nGAMEOBJE FALSE\n";
	ground_obj_template.dat = (dir / "none.dat").string();
	sim_load(world);
	_world_init(world);

	const auto color = [&](const mu::Str& model, const char* dat, bool is_land) {
		auto& self = world.ground_objs[0];
		self.ground_obj_template.main = model;
		self.ground_obj_template.dat = (dir / dat).string();
		self.should_be_loaded = true;
		sim_load(world);
		self.translation = {0, 0, 300};
		world.canvas.meshes.list_regular.clear();
		world.canvas.meshes.list_land.clear();
		sys::ground_objs_prepare_render(world);
		mu_test(world.canvas.meshes.list_land.size() == is_land);
		mu_test(world.canvas.meshes.list_regular.size() == !is_land);
		return self.model.meshes[0].faces[0].color;
	};
	color(write("hill.srf", 200, "0 128 0"), "none.dat", true);
	color(write("hut.srf", 20, "0 128 0"), "none.dat", false);
	color(write("hall.srf", 200, "128 128 128"), "none.dat", false);
	mu_test(color(write("wood.srf", 200, "0 255 0"), "tree.dat", false).g < 0.5f);
	std::filesystem::remove_all(dir);
	world.text_overlay_list.clear();
}

TEST_SUITE(test_canvas_shadows) {
	World world {};
	fixture_world_init(world);
	sim_load(world);
	_world_init(world);
	world.camera.position = {0, -1000, -500};
	world.camera.front = glm::normalize(glm::vec3{0, 1000, 500});
	world.camera.target_pos = {0, 0, 0};
	sys::cached_matrices_recalc(world);
	auto& plane = world.aircrafts[0];
	const auto shadow = [&](float altitude) {
		world.canvas.atmosphere = canvas_atmosphere(world);
		canvas_shadows_place(world);
		plane.translation = {0, -altitude, 0};
		meshes_transform(plane.model.meshes, transformation_matrix(plane.translation, {}));
		world.canvas.shadows.list.clear();
		world.canvas.meshes.list_regular.clear();
		sys::aircrafts_prepare_render(world);
		return world.canvas.shadows.list;
	};

	// where the light goes through a point it meets the ground, and the sun sees both at the same place
	const auto high = shadow(300);
	mu_test(high.size() == 2);
	const auto& cascades = world.canvas.shadows.cascades;
	const auto& to_sun = world.canvas.atmosphere.light_dir;
	const auto around_camera = glm::vec3(high[0].model * glm::vec4(plane.model.meshes[0].vertices[0], 1));
	const auto vertex = around_camera + world.camera.position;
	mu_test(_is_near(vertex, glm::vec3(plane.model.meshes[0].transformation * glm::vec4(plane.model.meshes[0].vertices[0], 1)), 0.001f));
	const auto on_ground = vertex - to_sun * (vertex.y / to_sun.y);
	mu_test(on_ground.z > 100); // the sun is in the south
	for (const auto& cascade : cascades) {
		const auto seen = cascade.from_place * glm::vec4(around_camera, 1);
		const auto ground_seen = cascade.from_place * glm::vec4(on_ground - world.camera.position, 1);
		mu_test(_is_near(glm::vec3(seen.x, seen.y, 0), glm::vec3(ground_seen.x, ground_seen.y, 0), 0.001f));
		mu_test(seen.z > ground_seen.z && seen.z < 1 && ground_seen.z > 0); // the greater depth is in front
	}

	const auto look = [&](const glm::vec3& front) {
		world.camera.front = glm::normalize(front);
		world.camera.target_pos = world.camera.position + world.camera.front;
		sys::cached_matrices_recalc(world);
	};
	const auto falls_to = [&](float altitude) { return to_sun * (altitude / to_sun.y) - glm::vec3{0, altitude, 0}; };

	// a shadow of something above the camera, which nobody sees itself. Nothing so small is in the coarsest one
	world.camera.position = {0, -200, 0};
	look(falls_to(300) - world.camera.position);
	const auto behind = shadow(300);
	mu_test(behind.size() == 2 && world.canvas.meshes.list_regular.empty());
	mu_test((behind[0].cascades & 0b1111) != 0 && (behind[0].cascades & 0b1000) == 0);
	mu_test(cascades[0].texel < 0.2f && cascades[3].radius > 5000);

	// The shadow of what is next to the camera is seen from near, although it's not in the picture itself
	plane.coarse_model = model_from_srf_file(fixture_path("aircraft/tetra.srf"));
	mesh_load_to_gpu(plane.coarse_model.meshes[0]);
	world.camera.position = {0, -1000, 0};
	look(falls_to(1010) - world.camera.position);
	mu_test(shadow(1010).size() == 2 && world.canvas.meshes.list_regular.empty());
	mu_test(canvas_model_is_coarse(world, 0, 0b1100) && !canvas_model_is_coarse(world, 0, 0b0100 | 0b0010));
	world.settings.rendering.models = 2; // always the coarse one
	mu_test(shadow(1010).size() == 1);
	world.settings.rendering.models = 0;
	plane.coarse_model = {};

	// It's left out only if nothing on the way of its shadow is in the picture, whatever stands there
	int count_seen = 0, count_left_out = 0;
	world.camera.position = {20, -100, -30};
	for (const float hour : {7.0f, 12.0f, 16.0f, 0.0f}) {
		world.environment.hour = hour;
		for (float heading = 0; heading < 6.2f; heading += 0.3f) {
			for (const float pitch : {-1.5f, -0.6f, 0.0f, 0.6f, 1.5f}) {
				look({std::sin(heading) * std::cos(pitch), -std::sin(pitch), std::cos(heading) * std::cos(pitch)});
				const bool is_drawn = !shadow(150).empty();
				bool is_seen = false;
				for (float way = 0; way <= 1; way += 0.01f) {
					const auto place = glm::mix(plane.translation, falls_to(150), way) - world.camera.position;
					const auto p = world.mats.projection_rotation * glm::vec4(place, 1);
					is_seen |= std::abs(p.x) < p.w && std::abs(p.y) < p.w;
				}
				mu_test(is_drawn || !is_seen);
				count_seen += is_seen;
				count_left_out += !is_drawn;
			}
		}
	}
	mu_test(count_seen > 50 && count_left_out > 100);
	world.environment.hour = 12;
	world.camera.position = {0, -1000, -500};
	look({0, 1000, 500});

	// texels stay at their places in the world when the camera moves
	const auto texel_of = [&](glm::vec3 place) {
		canvas_shadows_place(world);
		const auto at = cascades[1].from_place * glm::vec4(place - world.camera.position, 1);
		return glm::vec2(at) * cascades[1].radius / cascades[1].texel;
	};
	const auto before = texel_of({10, 0, 20});
	world.camera.position += glm::vec3{3.3f, 0.7f, -2.1f};
	const auto moved = texel_of({10, 0, 20}) - before;
	mu_test(glm::length(moved - glm::round(moved)) < 0.05f);

	world.settings.rendering.shadows = false;
	mu_test(shadow(10).empty());
	world.settings.rendering.shadows = true;
	world.environment.hour = 18.2f; // the sun is gone and the moon isn't there yet
	mu_test(shadow(10).empty());
	world.environment.hour = 0;
	mu_test(!shadow(10).empty());
	world.text_overlay_list.clear();
}

TEST_SUITE(test_canvas_draws_between_steps) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& plane = world.aircrafts[0];
	plane.translation = {0, -1000, 0};
	plane.velocity = {0, 0, 60};
	plane.orientation = glm::quat{1, 0, 0, 0};
	sim_advance(world, SIM_DT * 1.25);

	const auto translation = plane.translation;
	const auto transformation = plane.model.meshes[0].transformation;
	mu_test(_is_near(sim_step_shown(world), 0.25f, 0.001f));
	mu_test(almost_equal(plane.step_start.translation, glm::vec3(0, -1000, 0)));
	mu_test(_is_near(aircraft_pose_shown(world, plane).translation.z, 0.25f * translation.z, 0.001f));
	mu_test(translation.z > 0.9f);

	// the camera and the meshes follow the shown pose
	world.camera.mode = CameraMode::Tower;
	world.camera.tower_viewpoints = {glm::vec3{0, -1000, -50}};
	world.camera.camera_index = 0;
	const auto render = [&] {
		world.canvas.meshes.list_regular.clear();
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);
		sys::aircrafts_prepare_render(world);
		return world.canvas.meshes.list_regular.at(0).model;
	};
	const float between = render()[3].z;
	mu_test(_is_near(world.camera.target_pos.z, 0.25f * translation.z, 0.001f));

	// pictures of scripts have what `state` says, and in a pause somebody may move it
	for (bool* exact : {&world.headless, &world.controlled, &world.sim.paused}) {
		*exact = true;
		mu_test(sim_step_shown(world) == 1);
		const float at_step = render()[3].z;
		mu_test(_is_near(at_step - between, 0.75f * translation.z, 0.01f));
		*exact = false;
	}

	// and drawing changed nothing
	mu_test(plane.translation == translation && plane.model.meshes[0].transformation == transformation);
	world.text_overlay_list.clear();
}

// a red square and two yellow lights at (0, 500), the same square on a hill, and one that is only drawn from near
TEST_SUITE(test_canvas_pictures) {
	auto parser = parser_from_str(
		"FIELD\nGND 0 128 0\nSKY 0 0 255\n"
		"PCK \"a.pc2\" 14\nPict2\n"
		"PLG\nCOL 255 0 0\nVER -10 -10\nVER 10 -10\nVER 10 10\nVER -10 10\nENDO\n"
		"PST\nCOL 255 255 0\nVER 0 0\nVER 30 40\nENDO\n"
		"ENDPICT\n\n\n"
		"PCK \"b.pc2\" 9\nPict2\nPLG\nDST 100\nCOL 0 0 255\nVER -10 -10\nVER 10 -10\nVER 10 10\nENDO\nENDPICT\n\n\n"
		"PC2\nFIL \"a.pc2\"\nPOS 0 0 500 0 0 0\nID 0\nEND\n"
		"PC2\nFIL \"b.pc2\"\nPOS 0 60 500 0 0 0\nID 0\nEND\n");
	World world {};
	world.scenery.root_fld = _field_from_fld_str(parser);
	auto& fld = world.scenery.root_fld;
	fld.transformation = glm::mat4{1};
	mu_test(fld.pictures.size() == 2);
	mu_test(fld.pictures[0].primitives[0].max_distance == 0);
	mu_test(fld.pictures[1].primitives[0].max_distance == 100);
	field_load_to_gpu(fld);
	mu_test(fld.pictures[0].bounds.min == glm::vec3(-10, 0, -10));
	mu_test(fld.pictures[0].bounds.max == glm::vec3(30, 0, 40));

	const auto prepare_at = [&](glm::vec3 position) -> const mu::Vec<canvas::GndPic>& {
		_world_init(world);
		world.camera.position = position;
		world.camera.target_pos = {0, 0, 500};
		world.camera.front = glm::normalize(world.camera.target_pos - position);
		sys::cached_matrices_recalc(world);
		world.canvas.gnd_pics.list.clear();
		world.canvas.zlpoints.list_lights.clear();
		sys::scenery_prepare_render(world);
		return world.canvas.gnd_pics.list;
	};

	const auto& pictures = prepare_at({0, -100, 0});
	mu_test(pictures.size() == 2);
	mu_test(pictures[0].list_primitives.size() == 1); // points aren't in it
	mu_test(!pictures[0].on_terrain && pictures[1].on_terrain);
	mu_test(pictures[1].list_primitives.empty()); // too far
	mu_test(world.canvas.zlpoints.list_lights.size() == 1);

	prepare_at({0, -100, 420});
	mu_test(pictures.at(1).list_primitives.size() == 1);

	prepare_at({0, -100, 1000});
	mu_test(pictures.size() == 2); // from the other side
	world.camera.target_pos = {0, 0, 2000};
	sys::cached_matrices_recalc(world);
	world.canvas.gnd_pics.list.clear();
	world.canvas.zlpoints.list_lights.clear();
	sys::scenery_prepare_render(world);
	mu_test(pictures.empty() && world.canvas.zlpoints.list_lights.empty()); // behind the camera
}

// What is far away of a big map costs little, however big it is, and nothing of it is missing.
TEST_SUITE(test_canvas_big_terrain) {
	const auto hills = [](int cells) {
		TerrMesh self { .scale = {500, 500} };
		for (int z = 0; z <= cells; z++) {
			auto& row = self.nodes_height.emplace_back();
			for (int x = 0; x <= cells; x++) {
				row.push_back(1000 + 400 * std::sin(x * 1.3f) * std::cos(z * 0.9f));
			}
		}
		self.blocks.resize(cells);
		for (auto& row : self.blocks) {
			row.resize(cells, Block { Block::RIGHT, {glm::vec4{0, 1, 0, 1}, glm::vec4{0, 1, 0, 1}} });
		}
		terrain_shape_make(self, {{40e3, 41e3}}); // one of them stays as it is
		return self;
	};
	World world {};
	fixture_world_init(world);
	sim_load(world);
	world.settings.rendering.detail = 0;

	size_t most[2] {};
	for (const int cells : {200, 600}) {
		auto mesh = hills(cells);
		for (const float altitude : {1500, 2500, 6000, 12000}) {
			_world_init(world);
			world.camera.position = {cells * 250, -altitude, 20e3};
			world.camera.target_pos = world.camera.position + world.camera.front;
			sys::cached_matrices_recalc(world);
			world.canvas.atmosphere = canvas_atmosphere(world);
			canvas_shadows_place(world);
			world.canvas.list_terrains.clear();
			const auto around_camera = canvas_around_camera(world, glm::mat4(1));
			terrain_window_move(mesh, {world.camera.position.x, world.camera.position.z}, 0);
			terrain_prepare_render(world, world.scenery.root_fld, mesh, around_camera);
			mu_test(world.canvas.list_terrains.size() == 1);

			const auto& chunks = world.canvas.list_terrains[0].chunks;
			size_t triangles = 0;
			mu::Vec<uint8_t> times(cells * cells);
			for (const auto& chunk : chunks) {
				triangles += chunk.is_visible * (2 * chunk.quads * chunk.quads + 8 * chunk.quads);
				for (int z = 0; z < chunk.cells; z++) {
					for (int x = 0; x < chunk.cells; x++) {
						times[(chunk.cell.y + z) * cells + chunk.cell.x + x]++;
					}
				}
			}
			bool is_right = true;
			for (int z = 0; z < cells; z++) {
				for (int x = 0; x < cells; x++) {
					const auto heights = mesh.shape.cell_heights[z * cells + x];
					const AABB box { {x * 500, -heights.y, z * 500}, {(x + 1) * 500, -heights.x, (z + 1) * 500} };
					const bool is_there = terrain_is_refined(mesh, x, z) && canvas_size_on_screen(world, around_camera, box) >= TINY_MODEL_SIZE;
					is_right &= times[z * cells + x] <= int(terrain_is_refined(mesh, x, z)) && (times[z * cells + x] == 1 || !is_there);
				}
			}
			mu_test(is_right);
			const auto below = std::find_if(chunks.begin(), chunks.end(), [&](const auto& chunk) { return chunk.cell == glm::vec2{cells / 2, 40}; });
			mu_test(altitude > 2000 || (below != chunks.end() && below->is_near && below->quads == mesh.shape.quads)); // as the simulation has it
			fmt::print(stderr, "{} km, {} m up: {} pieces, {} triangles\n", cells / 2, altitude, chunks.size(), triangles);
			most[cells == 600] = std::max(most[cells == 600], triangles);
			mu_test(chunks.size() < 600);
		}
	}
	mu_test(most[0] < 100e3 && most[1] < 100e3);
}
