#include <set>

#include "src/facade.h"
#include "src/parser.h"
#include "tests/test.h"

namespace uniforms {
	using glm::vec2, glm::vec3, glm::vec4, glm::mat4;
	#include "src/shaders/uniforms.h"
}
using namespace uniforms;

constexpr const char* GRAY = "200 200 200";

struct Box {
	mu::Str vertices, faces;
	int count = 0;

	// a rectangle that looks to the south, +y is up as in a file
	void wall(float x0, float x1, float y0, float y1, float z, const char* color, int nz = -1) {
		mu::str_push(vertices, "V {0} {2} {4}\nV {1} {2} {4}\nV {1} {3} {4}\nV {0} {3} {4}\n", x0, x1, y0, y1, z);
		face(color, 0, 0, nz);
	}
	void face(const char* color, int nx, int ny, int nz) {
		mu::str_push(faces, "F\nC {}\nN 0 0 0 {} {} {}\nV {} {} {} {}\nE\n", color, nx, ny, nz, count, count + 1, count + 2, count + 3);
		count += 4;
	}
	// four walls and a roof
	void block(float width, float height, float depth, const char* color = GRAY) {
		const float x = width / 2;
		wall(-x, x, 0, height, 0, color);
		wall(-x, x, 0, height, depth, color, 1);
		for (int side : {-1, 1}) {
			mu::str_push(vertices, "V {0} 0 0\nV {0} 0 {2}\nV {0} {1} {2}\nV {0} {1} 0\n", side * x, height, depth);
			face(color, side, 0, 0);
		}
		mu::str_push(vertices, "V {0} {2} 0\nV {1} {2} 0\nV {1} {2} {3}\nV {0} {2} {3}\n", -x, x, height, depth);
		face(color, 0, 1, 0);
	}
	Model model() const {
		auto parser = parser_from_str(mu::str_format("SURF\n{}{}E\n", vertices, faces));
		Model out;
		out.meshes.push_back(_mesh_from_srf_str(parser, "test"));
		return out;
	}
};

static std::set<int> _kinds(const mu::Vec<MeshVertex>& vertices) {
	std::set<int> out;
	for (const auto& vertex : vertices) {
		out.insert(int(vertex.uv.y / FACADE_ROWS));
	}
	out.erase(0); // the walls
	return out;
}

TEST_SUITE(test_facade_windows_fit_on_the_walls) {
	Box box;
	box.block(20, 12, 15);
	auto model = box.model();
	mu_test(facade_is_building(model, {}));

	const auto vertices = facade_vertices(model.meshes[0]);
	mu_test((_kinds(vertices) == std::set<int> {FACADE_WINDOWS, FACADE_ENTRANCE}));
	int entrances = 0;
	for (const auto& vertex : vertices) {
		if (vertex.uv.y < FACADE_ROWS) {
			continue; // the walls
		}
		const auto& p = vertex.position; // y is down
		mu_test(p.y < 0.01f && p.y > -12 && std::abs(p.x) < 10.1f && p.z > -0.1f && p.z < 15.1f);
		const auto cell = vertex.uv - glm::round(vertex.uv);
		mu_test(std::abs(cell.x) < 0.001f && std::abs(cell.y) < 0.001f); // no cell is cut
		mu_test(std::abs(vertex.normal.y) < 0.001f);
		entrances += int(vertex.uv.y / FACADE_ROWS) == FACADE_ENTRANCE;
	}
	mu_test(entrances == 4 * 6);
}

TEST_SUITE(test_facade_halls_and_glass) {
	Box hangar;
	hangar.block(40, 14, 30);
	hangar.wall(-15, 15, 0, 10, 0, "0 0 0");
	auto model = hangar.model();
	mu_test(facade_is_building(model, {}));
	mu_test((_kinds(facade_vertices(model.meshes[0])) == std::set<int> {FACADE_GATE, FACADE_HALL}));

	Box terminal; // the file has its windows already
	terminal.block(40, 14, 30);
	terminal.wall(-20, 20, 4, 8, 0, "60 40 150");
	model = terminal.model();
	mu_test((_kinds(facade_vertices(model.meshes[0])) == std::set<int> {FACADE_GLASS}));
}

TEST_SUITE(test_facade_only_buildings) {
	Box box;
	box.block(20, 12, 15);
	const auto is_building = [](const Model& model, const char* key, const char* value) {
		DATMap dat;
		dat.map[key] = value;
		return facade_is_building(model, dat);
	};
	auto model = box.model();
	mu_test(is_building(model, "STRENGTH", "5"));
	mu_test(!is_building(model, "STRENGTH", "1000"));  // bridges and rocks
	mu_test(!is_building(model, "MAXSPEED", "40km/h"));
	mu_test(!is_building(model, "INITISAM", "4"));
	mu_test(!is_building(model, "CARRIER", "ship.acp"));
	model.meshes.push_back(model.meshes[0]);
	mu_test(!facade_is_building(model, {}));

	Box fence;
	fence.block(20, 12, 1);
	model = fence.model();
	mu_test(_kinds(facade_vertices(model.meshes[0])).empty()); // no room behind it
}
