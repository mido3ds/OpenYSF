#include "tests/fixtures.h"
#include "tests/test.h"

#include "src/round.h"

#include <algorithm>
#include <map>
#include <tuple>

// more triangles for what is round, the picture of it is in tests/e2e/test_rendering.py

// Along z, y up as in files, with a flat end at the front. Every second face takes its vertices from the ones beside it.
struct Tube { int sides = 8; float radius = 1, length = 6; bool is_smooth = true; mu::Str face = ""; mu::Str more_vertices = "", more_faces = ""; };

static Model _tube(const Tube& self) {
	mu::Str vertices, faces, end;
	for (int i = 0; i < self.sides; i++) {
		const float angle = i * RADIANS_MAX / self.sides, next = (i + 1) * RADIANS_MAX / self.sides;
		for (const float z : {0.0f, self.length}) {
			vertices += mu::str_format("V {} {} {}{}\n", self.radius * std::cos(angle), self.radius * std::sin(angle), z, self.is_smooth ? " R" : "");
		}
		const int here = 2 * i, there = 2 * ((i + 1) % self.sides);
		faces += mu::str_format("F\nC 200 200 200\n{}N 0 0 0 {} {} 0\nV {} {} {} {}\nE\n", self.face, std::cos((angle + next) / 2), std::sin((angle + next) / 2), here, here + 1, there + 1, there);
		end += mu::str_format(" {}", here + 1);
	}
	faces += mu::str_format("F\nC 200 200 200\nN 0 0 0 0 0 1\nV{}\nE\n", end);
	const auto body = mu::str_format("SURF\n{}{}{}{}E\n", vertices, self.more_vertices, faces, self.more_faces);
	const auto text = mu::str_format("DYNAMODEL\nDNMVER 1\nPCK a.srf {}\n{}\nSRF \"a\"\nFIL a.srf\nCLA 0\nNST 0\nPOS 0 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\nEND\n",
		std::count(body.begin(), body.end(), '\n'), body);
	auto parser = parser_from_str(text);
	return _model_from_dnm_str(parser);
}

static float _from_axis(const glm::vec3& p) {
	return glm::length(glm::vec2(p));
}

// Edges that have no neighbour in the other direction with the same two places, to the last bit
static int _open_edges(const mu::Vec<MeshVertex>& vertices) {
	using Place = std::tuple<float, float, float>;
	std::map<std::pair<Place, Place>, int> edges;
	const auto place = [](const glm::vec3& p) { return Place { p.x, p.y, p.z }; };
	for (size_t t = 0; t + 2 < vertices.size(); t += 3) {
		for (int i = 0; i < 3; i++) {
			const auto from = place(vertices[t + i].position), to = place(vertices[t + (i + 1) % 3].position);
			if (from != to) {
				edges[{from, to}]++;
				edges[{to, from}]--;
			}
		}
	}
	return std::count_if(edges.begin(), edges.end(), [](const auto& edge) { return edge.second != 0; }) / 2;
}

TEST_SUITE(test_round_tube) {
	auto model = _tube({});
	const auto flat = mesh_vertices(model.meshes[0]);
	const auto round = meshes_round(model.meshes)[0];
	mu_test(round.size() > flat.size() && round.size() < 40 * flat.size());

	// Around the flat end each line is nearly on the circle, those of the file are 8% inside of it. The open end has no neighbour to be round with.
	const auto farthest_inside = [](const mu::Vec<MeshVertex>& vertices) {
		float out = 1;
		for (size_t t = 0; t < vertices.size(); t += 3) {
			for (int i = 0; i < 3; i++) {
				const auto &a = vertices[t + i].position, &b = vertices[t + (i + 1) % 3].position;
				if (a.z == 6 && b.z == 6 && vertices[t + (i + 2) % 3].position.z < 6) {
					out = std::min(out, _from_axis((a + b) / 2.0f));
				}
			}
		}
		return out;
	};
	mu_test(farthest_inside(flat) < 0.93f && farthest_inside(round) > 0.985f);
	for (const auto& vertex : round) {
		mu_test(_from_axis(vertex.position) < 1.01f);
		mu_test(vertex.position.z >= 0 && vertex.position.z <= 6); // it doesn't get longer, its end stays flat
		mu_test(vertex.at_rest == vertex.position);
		mu_test(almost_equal(glm::length(vertex.normal), 1.0f));
	}
	mu_test(_open_edges(flat) == 8 && _open_edges(round) == 8); // only at the end that is open
	for (const auto& vertex : round) {
		mu_test(vertex.color == flat[0].color && vertex.glass == flat[0].glass);
	}
}

TEST_SUITE(test_round_has_no_cracks) {
	// closed bodies, so each edge has a neighbour. A cone, a tube with a bend and one that gets flat at its end
	for (const int sides : {5, 6, 8, 12}) {
		for (const float second : {0.0f, 0.5f, 1.3f}) {
			mu::Str vertices, faces, ends[2];
			const float radius[] = {0.7f, 1, second, 0.4f}, z[] = {0, 1, 3, 4}, y[] = {0, 0, 0.3f, 1};
			for (int ring = 0; ring < 4; ring++) {
				for (int i = 0; i < sides; i++) {
					const float angle = i * RADIANS_MAX / sides;
					vertices += mu::str_format("V {} {} {} R\n", radius[ring] * std::cos(angle), y[ring] + radius[ring] * std::sin(angle) * (ring == 3 ? 0.1f : 1), z[ring]);
					const int here = ring * sides + i, next = ring * sides + (i + 1) % sides;
					if (ring < 3) {
						faces += mu::str_format("F\nC 9 9 9\nN 0 0 0 {} {} 0\nV {} {} {} {}\nE\n", std::cos(angle + 0.1f), std::sin(angle + 0.1f), here, next, next + sides, here + sides);
					}
					if (ring % 3 == 0) {
						ends[ring / 3] += mu::str_format(" {}", here);
					}
				}
			}
			const auto text = mu::str_format("SURF\n{}{}F\nC 9 9 9\nN 0 0 0 0 0 -1\nV{}\nE\nF\nC 9 9 9\nN 0 0 0 0 0 1\nV{}\nE\nE\n", vertices, faces, ends[0], ends[1]);
			auto parser = parser_from_str(text);
			mu::Vec<Mesh> meshes {_mesh_from_srf_str(parser, "closed")};
			const auto flat = mesh_vertices(meshes[0]), round = meshes_round(meshes)[0];
			mu_test(round.size() > flat.size());
			mu_test(_open_edges(flat) == 0 && _open_edges(round) == 0);
		}
	}
}

TEST_SUITE(test_round_leaves_the_rest) {
	const auto stays = [](const Tube& tube) {
		auto model = _tube(tube);
		return meshes_round(model.meshes)[0].empty();
	};
	mu_test(!stays({}));
	mu_test(stays({ .sides = 4 }) && stays({ .sides = 5 })); // a box, whatever the file says about its light
	mu_test(stays({ .is_smooth = false, .more_vertices = "V 0 0 9 R\n" })); // hard edges
	mu_test(stays({ .face = "B\n" })); // shines, so nobody sees a surface
	mu_test(stays({ .sides = 300 })); // is round
	mu::Vec<Mesh> none;
	mu_test(meshes_round(none).empty());

	// a wing: both sides are lit as one round surface, but it's thin, and its edges stay where they are
	auto parser = parser_from_str("SURF\nV 0 0 0 R\nV 0 0.05 1 R\nV 0 0 3 R\nV 5 0 0 R\nV 5 0.05 1 R\nV 5 0 3 R\nV 0 -0.05 1 R\nV 5 -0.05 1 R\n"
		"F\nC 9 9 9\nN 0 0 0 0 1 0\nV 0 1 4 3\nE\nF\nC 9 9 9\nN 0 0 0 0 1 0\nV 1 2 5 4\nE\n"
		"F\nC 9 9 9\nN 0 0 0 0 -1 0\nV 0 6 7 3\nE\nF\nC 9 9 9\nN 0 0 0 0 -1 0\nV 6 2 5 7\nE\nE\n");
	mu::Vec<Mesh> wing {_mesh_from_srf_str(parser, "wing")};
	const auto round_wing = meshes_round(wing)[0];
	for (const auto& vertex : round_wing) {
		mu_test(std::abs(vertex.position.y) < 0.056f && vertex.position.z >= 0 && vertex.position.z <= 3 && vertex.position.x >= 0 && vertex.position.x <= 5);
	}
}

// A ridge of 14 m whose ends go down by 6 degrees. How far does it rise in the middle if its sides are that wide?
static float _ridge_rises(float width) {
	const auto text = mu::str_format("SURF\nV 0 0.01 0 R\nV 14 0.01 0 R\nV 0 0 {0} R\nV 14 0 {0} R\nV 0 0 -{0} R\nV 14 0 -{0} R\nV 24 -1 9 R\nV 24 -1 -9 R\nV -10 -1 9 R\nV -10 -1 -9 R\n"
		"F\nC 9 9 9\nN 0 0 0 0 1 0\nV 0 1 3 2\nE\nF\nC 9 9 9\nN 0 0 0 0 1 0\nV 0 1 5 4\nE\n"
		"F\nC 9 9 9\nN 0 0 0 0.1 1 0\nV 1 6 7\nE\nF\nC 9 9 9\nN 0 0 0 -0.1 1 0\nV 0 8 9\nE\nE\n", width);
	auto parser = parser_from_str(text);
	mu::Vec<Mesh> meshes {_mesh_from_srf_str(parser, "ridge")};
	const auto round = meshes_round(meshes)[0];
	float out = 0;
	for (const auto& vertex : round) {
		out = std::max(out, -vertex.position.y - 0.01f);
	}
	return out;
}

TEST_SUITE(test_round_narrow_strips) {
	mu_test(_ridge_rises(3) > 0.05f);
	mu_test(_ridge_rises(0.2f) < 0.001f); // the front of a fin
}

TEST_SUITE(test_round_markings) {
	// a star on one of the faces, a little above it, and one in the middle of it that is a part of the same surface
	const float middle = std::cos(RADIANS_MAX / 16), up = std::sin(RADIANS_MAX / 16);
	for (const float above : {0.0f, 0.005f}) {
		mu::Str vertices;
		for (const auto& [side, z] : {std::pair{-0.1f, 2}, {0.1f, 2}, {0.1f, 3}, {-0.1f, 3}}) {
			const float out = middle * (1 + above);
			vertices += mu::str_format("V {} {} {}\n", out * middle - side * up, out * up + side * middle, z);
		}
		auto model = _tube({ .more_vertices = vertices, .more_faces = mu::str_format("F\nC 255 0 0\nN 0 0 0 {} {} 0\nV 16 17 18 19\nE\n", middle, up) });
		const auto round = meshes_round(model.meshes)[0];
		mu_test(!round.empty()); // the other faces
		const glm::vec3 out {middle, -up, 0};
		float highest = 0, star = 0;
		for (size_t t = 0; t < round.size(); t += 3) {
			const auto place = (round[t].position + round[t + 1].position + round[t + 2].position) / 3.0f;
			if (round[t].color.r > 0.9f && round[t].color.g < 0.1f) {
				star = glm::dot(place, out);
			} else if (std::abs(place.x * out.y - place.y * out.x) < 0.3f && glm::dot(place, out) > 0 && place.z < 6) {
				highest = std::max(highest, glm::dot(place, out));
			}
		}
		mu_test(star > 0 && highest > 0 && highest < star + 1e-4f); // it's still seen
	}
}

TEST_SUITE(test_round_is_only_a_picture) {
	auto model = _tube({});
	const auto before = model;
	mesh_load_to_gpu(model.meshes[0]);
	const auto bounds = model.meshes[0].bounds;
	model_load_round_to_gpu(model);
	mu_test(model.has_round_bufs);
	const auto &a = before.meshes[0], &b = model.meshes[0];
	mu_test(a.vertices == b.vertices && a.faces.size() == b.faces.size() && a.transformation == b.transformation);
	mu_test(bounds.min == b.bounds.min && bounds.max == b.bounds.max);
	const auto box = aabb_from_meshes(before.meshes), box_after = aabb_from_meshes(model.meshes);
	mu_test(box.min == box_after.min && box.max == box_after.max);
}

TEST_SUITE(test_round_survives_garbage) {
	for (const float bad : {NAN, INFINITY, 1e38f, -1e30f, 0.0f}) {
		auto model = _tube({ .more_vertices = "V 0 0 0 R\nV 0 0 3 R\nV 0 0 0 R\n",
			.more_faces = "F\nC 9 9 9\nN 0 0 0 1 0 0\nV 0 1 16\nE\nF\nC 9 9 9\nN 0 0 0 1 0 0\nV 16 17 18 2\nE\nF\nC 9 9 9\nN 0 0 0 0 0 0\nV 3 3 3\nE\n" });
		model.meshes[0].vertices[16].x = model.meshes[0].vertices[17].y = bad;
		model.meshes[0].vertices[18] = {bad, bad, bad};
		mu_test(meshes_round(model.meshes)[0].size() < 10000);
	}
}

TEST_SUITE(test_round_when_near) {
	World world {};
	fixture_world_init(world);
	world.headless = true;
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);
	world.camera.aircraft = nullptr;
	world.camera.position = {0, 0, 0};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = {0, 0, 1};
	auto& plane = world.aircrafts[0];
	const auto triangles = [&](float distance, int detail) {
		world.settings.rendering.detail = detail;
		plane.translation = glm::vec3{0, 0, distance};
		world.canvas.meshes.list_regular.clear();
		sys::cached_matrices_recalc(world);
		sys::aircrafts_prepare_render(world);
		mu_test(!world.canvas.meshes.list_regular.empty());
		return world.canvas.meshes.list_regular[0].buf_len;
	};
	const size_t as_in_file = plane.model.meshes[0].num_opaque_vertices;
	mu_test(triangles(30, (int) GraphicsQuality::LOW) == as_in_file && !plane.model.has_round_bufs); // phones don't even make them
	mu_test(triangles(2000, (int) GraphicsQuality::HIGH) == as_in_file && !plane.model.has_round_bufs);
	triangles(30, (int) GraphicsQuality::MEDIUM);
	mu_test(plane.model.has_round_bufs);
	plane.model.meshes[0].round_buf = { nullptr, 999 };
	mu_test(triangles(30, (int) GraphicsQuality::MEDIUM) == 999);
	mu_test(triangles(30, (int) GraphicsQuality::LOW) == as_in_file && triangles(2000, (int) GraphicsQuality::HIGH) == as_in_file);
}

// all types of YSFLIGHT: nothing swells, and there is no crack that isn't in the file
TEST_SUITE(test_assets_round) {
	TEST_NEEDS_ASSETS();
	int rounder = 0, types = 0;
	for (const auto& [name, tmpl] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		memory_reset_tmp(); // of the type before
		auto model = tmpl.dnm.ends_with(".srf") ? model_from_srf_file(tmpl.dnm) : model_from_dnm_file(tmpl.dnm);
		const auto round = meshes_round(model.meshes);
		const auto box = aabb_from_meshes(model.meshes);
		size_t i = 0;
		bool is_rounder = false;
		meshes_foreach(model.meshes, [&](Mesh& mesh) {
			const auto& vertices = round[i++];
			if (vertices.empty()) {
				return true;
			}
			is_rounder = true;
			auto flat = mesh_vertices(mesh);
			flat.resize(mesh.num_opaque_vertices);
			mu_test(vertices.size() > flat.size() && _open_edges(vertices) <= 8 * _open_edges(flat));
			glm::vec3 min {FLT_MAX}, max {-FLT_MAX}, new_min {FLT_MAX}, new_max {-FLT_MAX};
			for (const auto& vertex : flat) { min = glm::min(min, vertex.position); max = glm::max(max, vertex.position); }
			for (const auto& vertex : vertices) { new_min = glm::min(new_min, vertex.position); new_max = glm::max(new_max, vertex.position); }
			const float swells = std::max(glm::compMax(new_max - max), glm::compMax(min - new_min));
			if (swells > 0.01f * glm::length(box.max - box.min)) {
				mu::panic("{}: {} swells by {} m", name, mesh.name, swells);
			}
			return true;
		});
		types++;
		rounder += is_rounder;
		mu_test(name != "F-117A_NIGHTHAWK" || !is_rounder); // it has flat faces
	}
	mu::log_info("{} of {} types are rounder", rounder, types);
	mu_test(types > 80 && rounder > types / 2);
}
