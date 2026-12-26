#include <cstring>
#include <numeric>
#include <random>

#include <SDL3/SDL.h>

#include "tests/fixtures.h"
#include "tests/test.h"

static void _hills_init(World& world) {
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	world.scenery.scenery_template.stp = fixture_path("scenery/hills.stp");
	sim_load(world);
}

TEST_SUITE(test_land_map_bends_coasts) {
	World world {};
	_hills_init(world);
	const auto& map = world.scenery.land_map;
	const auto moved = [&](glm::vec2 at) { return glm::distance(land_map_in_file(map, at), at); };

	// nothing moves near what somebody has built, and near mountains
	mu_test(moved({1150, 580}) == 0 && moved({1890, 900}) == 0 && moved({-900, 100}) == 0);
	for (const auto& start : world.scenery.start_infos) {
		mu_test(moved({start.position.x, start.position.z}) == 0);
	}

	float most = 0, sum = 0;
	int count = 0, folded = 0;
	for (float x = -20000; x <= 20000; x += 317) {
		for (float z = -20000; z <= 20000; z += 317) {
			const glm::vec2 at(x, z);
			most = std::max(most, moved(at));
			sum += moved(at);
			count++;
			// where the map is folded there is a mirrored coast beside the coast
			const auto here = land_map_in_file(map, at);
			const auto along_x = land_map_in_file(map, at + glm::vec2(4, 0)) - here, along_z = land_map_in_file(map, at + glm::vec2(0, 4)) - here;
			folded += along_x.x * along_z.y - along_x.y * along_z.x <= 0;
		}
	}
	mu_test(folded < count / 50);
	mu_test(sum / count > 30 && most > 100);
	mu_test(most < 448 * std::sqrt(2.0f));

	for (const auto& nowhere : {glm::vec2(NAN, 0), {INFINITY, -INFINITY}, {1e30f, -3e38f}}) {
		mu_test(scenery_surface_at(world.scenery, nowhere.x, nowhere.y).y == 0);
	}
}

// Some files draw a sea and have no word about it, or say that it's land: what one sees counts.
TEST_SUITE(test_land_map_water_is_what_one_sees) {
	Scenery scenery {};
	auto& field = scenery.root_fld;
	field.ground_color = {0, 0, 160 / 255.0f};
	field.transformation = glm::mat4(1);
	Picture2D picture { .translation = {}, .rotation = {} };
	const auto add = [&](float size, glm::vec3 color, bool is_land) {
		picture.primitives.push_back(Primitive2D {
			.kind = Primitive2D::Kind::TRIANGLES, .color = color, .is_land = is_land,
			.vertices = {{-size, -size}, {size, -size}, {size, size}, {-size, -size}, {size, size}, {-size, size}},
		});
	};
	add(3000, {0, 0.5f, 0}, true);             // an island
	add(1000, {0, 0, 0.6f}, true);             // with a lake
	picture.primitives.push_back(Primitive2D { // and a road that goes out to the sea
		.kind = Primitive2D::Kind::TRIANGLES, .color = {0.3f, 0.3f, 0.3f}, .is_land = false,
		.vertices = {{-10, -9000}, {10, -9000}, {10, 0}, {-10, -9000}, {10, 0}, {-10, 0}},
	});
	field.pictures.push_back(picture);
	const auto area_at = [&](float x, float z) { return scenery_surface_at(scenery, x, z).area; };
	mu_test(area_at(9000, 9000) == AreaKind::NOAREA); // there is no map yet

	land_map_make(scenery.land_map, {&field}, {}, [&](glm::vec2) { return field.default_area; });
	mu_defer(land_map_free(scenery.land_map));
	mu_test(area_at(9000, 9000) == AreaKind::WATER && area_at(-4000, 0) == AreaKind::WATER);
	mu_test(area_at(300, 300) == AreaKind::WATER);
	mu_test(area_at(2000, 0) == AreaKind::NOAREA);
	mu_test(area_at(0, -8000) == AreaKind::NOAREA && area_at(0, -500) == AreaKind::NOAREA);

	field.default_area = AreaKind::LAND;
	mu_test(area_at(9000, 9000) == AreaKind::WATER && area_at(300, 300) == AreaKind::WATER);
	mu_test(area_at(2000, 0) == AreaKind::LAND && area_at(0, -8000) == AreaKind::LAND);
	field.default_area = AreaKind::NOAREA;
	field.ground_color = {0.5f, 0.5f, 0}; // a desert
	land_map_make(scenery.land_map, {&field}, {}, [&](glm::vec2) { return field.default_area; });
	mu_test(area_at(9000, 9000) == AreaKind::NOAREA && area_at(300, 300) == AreaKind::WATER);
}

// LandMap::near only saves time: the answer is the same as when all triangles are searched.
TEST_SUITE(test_land_map_near_misses_nothing) {
	std::mt19937 random {1};
	const auto number = [&](float from, float to) { return from + (to - from) * (random() / 4294967296.0f); };
	constexpr float STRANGE[] {NAN, INFINITY, -INFINITY, 1e8f, -1e8f, 1e30f, -3.4e38f, 0};
	const auto strange = [&] { return STRANGE[random() % std::size(STRANGE)]; };

	struct Kind { int count; float middle, area, size; int strange_every; }; // metres
	size_t checked = 0, water = 0;
	for (const auto& kind : {Kind {0, 0, 0, 0, 0}, {300, 0, 10e3, 2000, 0}, {300, 0, 10e3, 2000, 10}, {30, 0, 10e3, 5000, 1}, {200, 5e6, 1e6, 1e6, 0}, {200, 0, 5e6, 3e6, 20}}) {
		Field field { .transformation = glm::mat4(1) };
		Picture2D picture {};
		for (int i = 0; i < kind.count; i++) {
			const glm::vec2 a = kind.middle + glm::vec2(number(-kind.area, kind.area), number(-kind.area, kind.area));
			const auto beside = [&] { return a + glm::vec2(number(-kind.size, kind.size), number(-kind.size, kind.size)); };
			auto b = beside(), c = beside();
			switch (random() % 4) { // many edges are along the axes, some triangles are thin or lines
			case 0: b.y = a.y; break;
			case 1: c.x = a.x; break;
			case 2: c = glm::mix(a, b, number(-0.5f, 1.5f)); break;
			}
			auto vertices = mu::Vec<glm::vec2> {a, b, c};
			if (kind.strange_every && i % kind.strange_every == 0) {
				for (int k = random() % 3; k >= 0; k--) {
					vertices[random() % 3][random() % 2] = strange();
				}
			}
			const bool is_paved = i % 7 == 0;
			picture.primitives.push_back(Primitive2D { .kind = Primitive2D::Kind::TRIANGLES,
				.color = random() % 2 ? glm::vec3{0, 0.5f, 0} : glm::vec3{0, 0, 0.6f}, .is_land = !is_paved, .vertices = vertices });
		}
		field.pictures.push_back(picture);
		LandMap map {};
		land_map_make(map, {&field}, {}, [](glm::vec2) { return AreaKind::NOAREA; });

		LandMap all = map; // each cell has all triangles
		for (auto& near : all.near) {
			near.shapes.resize(map.shapes.size());
			std::iota(near.shapes.begin(), near.shapes.end(), 0);
			near.paved.resize(map.paved.size());
			std::iota(near.paved.begin(), near.paved.end(), 0);
		}
		int wrong = 0;
		const auto check = [&](glm::vec2 at) {
			const bool is_water = land_map_shows_water(map, at);
			wrong += is_water != land_map_shows_water(all, at);
			water += is_water;
			checked++;
		};
		const auto check_around = [&](glm::vec2 at) { // the next numbers of a float too
			for (const float x : {std::nextafter(at.x, -INFINITY), at.x, std::nextafter(at.x, INFINITY)}) {
				for (const float y : {std::nextafter(at.y, -INFINITY), at.y, std::nextafter(at.y, INFINITY)}) {
					check({x, y});
				}
			}
		};
		for (const auto& primitive : field.pictures[0].primitives) {
			const auto& v = primitive.vertices;
			for (int i = 0; i < 3; i++) {
				check_around(v[i]);
				check_around(glm::mix(v[i], v[(i+1) % 3], 0.5f));
				check_around(glm::mix(v[i], v[(i+1) % 3], number(-0.1f, 1.1f)));
			}
			check((v[0] + v[1] + v[2]) / 3.0f);
		}
		for (int i = -1; i <= map.near_size + 1; i++) { // edges of cells
			const auto edge = map.near_corner + float(i) * map.near_spacing;
			check_around(edge);
			check_around({edge.x, kind.middle + number(-kind.area, kind.area)});
			check_around({kind.middle + number(-kind.area, kind.area), edge.y});
		}
		for (int i = 0; i < 5000; i++) {
			check(kind.middle + 1.5f * glm::vec2(number(-kind.area, kind.area), number(-kind.area, kind.area)));
			check({strange(), i % 2 ? strange() : number(-kind.area, kind.area)});
		}
		mu_test(wrong == 0);
	}
	mu_test(water > checked / 10 && water < checked * 9 / 10);
}

// What of the pictures of the files is land or water, and what is a picture on top of that.
TEST_SUITE(test_land_map_primitives) {
	World world {};
	_hills_init(world);
	int in_map = 0, others = 0;
	for (const auto* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
		for (const auto& picture : field->pictures) {
			for (const auto& primitive : picture.primitives) {
				(primitive.is_in_map ? in_map : others)++;
				mu_test(!primitive.is_in_map || primitive.is_land);
			}
		}
	}
	mu_test(in_map > 0 && others > 0); // the island, the runway
	mu_test(world.scenery.land_map.around.color.a == 0); // the sea around it
}

// Reads all of the upper level of a texture whose pixels have 4 bytes
template<typename T>
static mu::Vec<T> _read(const GpuTexture& texture, glm::ivec2 size) {
	static_assert(sizeof(T) == 4);
	mu::Vec<uint8_t> bytes;
	gpu_frame_begin();
	mu_test(gpu_frame_end_and_read(texture.handle, size, bytes));
	mu::Vec<T> out(bytes.size() / 4);
	std::memcpy(out.data(), bytes.data(), bytes.size());
	return out;
}

// Aircraft touch what one sees: the GPU makes the same ground as the CPU.
TEST_SUITE(test_land_map_picture_agrees_with_the_simulation) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());

	World world {};
	_hills_init(world);
	const auto& map = world.scenery.land_map;
	LandPictures pictures {};
	mu_defer(land_pictures_free(pictures));
	const auto draw = [&](glm::vec2 camera) {
		gpu_frame_begin();
		const bool is_new = land_pictures_update(pictures, map, camera, 2);
		gpu_frame_split();
		gpu_frame_end(nullptr, {});
		return is_new;
	};
	// the east coast is far away from all that is built
	const glm::vec2 camera(4000, -3000);
	mu_test(draw(camera));
	mu_test(!draw(camera + glm::vec2(20, -20))); // still there
	const auto& level = pictures.levels[0];
	mu_test(std::abs(level.center.x - camera.x) < level.size / 4 && std::abs(level.center.y - camera.y) < level.size / 4);

	const int size = pictures.pixels;
	const auto shore = _read<mu::Arr<uint8_t, 4>>(pictures.shore, {size, size});
	int land = 0, water = 0, wrong = 0;
	for (int z = 3; z < size; z += 7) {
		for (int x = 3; x < size; x += 7) {
			const auto at = level.center + (glm::vec2(x, z) + 0.5f) * (level.size / size) - level.size / 2;
			const bool is_land = scenery_surface_at(world.scenery, at.x, at.y).area == AreaKind::LAND;
			const auto& pixel = shore[z * size + x];
			(is_land ? land : water)++;
			wrong += (pixel[0] > 127) != is_land;
			const float metres = pixel[1] / 127.5f - 1; // see land_map.frag
			wrong += std::abs(metres) > 0.15f && (metres > 0) != is_land;
		}
	}
	mu_test(land > 5000 && water > 5000);
	mu_test(wrong < (land + water) / 500); // pixels right at the coast

	// a mountain
	TerrMesh mesh { .scale = {700, 500} };
	mesh.nodes_height = {{0, 0, 0, 0}, {0, 300, 500, 0}, {0, 200, 350, 0}, {0, 0, 0, 0}};
	const glm::vec4 green {0, 1, 0, 1};
	mesh.blocks.resize(3, mu::Vec<Block>(3, Block { Block::LEFT, {green, green} }));
	terrain_shape_make(mesh, {});
	mu_defer(terrain_textures_free(mesh));
	gpu_frame_begin();
	terrain_textures_make(mesh);
	gpu_frame_split();
	gpu_frame_end(nullptr, {});
	const int quads = mesh.shape.quads, width = 3 * quads + 1;
	const auto heights = _read<float>(mesh.shape.heights, {width, width});
	float most = 0;
	for (int z = 0; z < width; z++) {
		for (int x = 0; x < width; x++) {
			const auto cell = glm::min(glm::ivec2(x, z) / quads, 2);
			most = std::max(most, std::abs(heights[z * width + x] - terrain_height_at(mesh, cell.x, cell.y, glm::vec2(x, z) / float(quads) - glm::vec2(cell))));
		}
	}
	mu_test(most < 0.05f);
	mu_test(*std::max_element(heights.begin(), heights.end()) > 400);
}

// Whenever the camera has left the middle of a level, only what of the map is inside of it is drawn. Else that frame would take longer with each
// cell of a bigger map.
TEST_SUITE(test_land_map_draws_what_is_near) {
	constexpr int CELLS = 300;
	constexpr float SCALE = 500;
	// each cell has another color than the next one, or they would be one rectangle
	const glm::vec4 colors[] {{0, 1, 0, 1}, {0.5f, 0.4f, 0, 1}};
	TerrMesh mesh { .scale = {SCALE, SCALE}, .visible = true };
	mesh.nodes_height.resize(CELLS + 1, mu::Vec<float>(CELLS + 1, 0));
	mesh.blocks.resize(CELLS, mu::Vec<Block>(CELLS));
	for (int i = 0; i < CELLS * CELLS; i++) {
		const auto& color = colors[(i / CELLS + i % CELLS) % 2];
		mesh.blocks[i / CELLS][i % CELLS] = Block { Block::LEFT, {color, color} };
	}
	Field field { .transformation = glm::mat4(1), .visible = true };
	field.terr_meshes.push_back(mesh);
	LandMap map {};
	land_map_make(map, {&field}, {}, [](glm::vec2) { return AreaKind::NOAREA; });

	const auto all = land_map_runs(map, glm::vec2(CELLS * SCALE / 2), 1e6);
	mu_test(all.size() == 1 && all[0].first == 0 && all[0].count == CELLS * CELLS * 6);
	const glm::vec2 center(70e3, 42e3);
	const float size = 3000;
	const auto runs = land_map_runs(map, center, size);
	size_t count = 0, missing = 0;
	for (const auto& run : runs) {
		count += run.count;
	}
	for (int z = 0; z < CELLS; z++) {
		for (int x = 0; x < CELLS; x++) {
			const auto from = glm::abs((glm::vec2(x, z) + 0.5f) * SCALE - center);
			const size_t vertex = (z * CELLS + x) * 6;
			if (std::max(from.x, from.y) < (size + SCALE) / 2) {
				missing += std::none_of(runs.begin(), runs.end(), [&](const auto& run) { return run.first <= vertex && vertex + 6 <= run.first + run.count; });
			}
		}
	}
	mu_test(missing == 0);
	mu_test(count < all[0].count / 20);
	mu_test(land_map_runs(map, {-1e6, 0}, size).empty());
}

// The window of a big map has what all of it would have around the camera, also after it has moved there.
TEST_SUITE(test_land_map_terrain_window) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());

	const glm::vec4 green {0, 1, 0, 1};
	TerrMesh big { .scale = {500, 500} };
	big.nodes_height.resize(301, mu::Vec<float>(301, 0));
	for (size_t i = 0; i < 301 * 301; i++) {
		big.nodes_height[i / 301][i % 301] = i * 7919 % 1000;
	}
	big.blocks.resize(300, mu::Vec<Block>(300, Block { Block::LEFT, {green, green} }));
	terrain_shape_make(big, {});
	mu_defer(terrain_textures_free(big));
	glm::vec2 camera {1000, 40e3}; // a part of the window is outside of the map
	for (int i = 0; i < 400; i++) {
		gpu_frame_begin();
		terrain_window_move(big, camera, 0);
		terrain_textures_make(big);
		gpu_frame_split();
		gpu_frame_end(nullptr, {});
		camera.y += i < 300 ? 60 : 0;
	}
	const auto& shape = big.shape;
	const int size = shape.window.size, finest = shape.quads, far = finest / shape.quads_far;
	const auto near = _read<float>(shape.window.heights, {size, size}), whole = _read<float>(shape.heights, glm::ivec2(300 * shape.quads_far + 1));
	const auto near_normals = _read<uint32_t>(shape.window.normals, {size, size});
	const auto byte = [](uint32_t color, int i) { return int(color >> (8 * i) & 255); };
	const glm::ivec2 at = camera / 500.0f * float(finest);
	const int reach = terrain_window_end(big) / 500 * finest;
	mu_test(far > 1 && reach >= 380);
	int wrong_normals = 0, normals = 0;
	float most = 0;
	for (int z = at.y - reach; z <= at.y + reach; z++) {
		for (int x = std::max(at.x - reach, 0); x <= at.x + reach; x++) {
			const auto cell = glm::ivec2(x, z) / finest;
			const auto height_at = [&](int x, int z) { return near[z % size * size + x % size]; };
			const float height = height_at(x, z);
			if (x % 3 == 0 && z % 5 == 0) {
				most = std::max(most, std::abs(height - terrain_height_at(big, cell.x, cell.y, glm::vec2(x, z) / float(finest) - glm::vec2(cell))));
			}
			if (x % far == 0 && z % far == 0) {
				most = std::max(most, std::abs(height - whole[z / far * (300 * shape.quads_far + 1) + x / far]));
			}
			if (x > at.x - reach && x > 0 && x < at.x + reach && z > at.y - reach && z < at.y + reach) {
				const float width = 500.0f / finest * 2;
				const auto normal = glm::normalize(glm::vec3{height_at(x - 1, z) - height_at(x + 1, z), -width, height_at(x, z - 1) - height_at(x, z + 1)});
				const auto color = near_normals[z % size * size + x % size];
				wrong_normals += std::abs(byte(color, 0) - (normal.x * 0.5f + 0.5f) * 255) > 1.5f || std::abs(byte(color, 1) - (normal.z * 0.5f + 0.5f) * 255) > 1.5f;
				normals++;
			}
		}
	}
	fmt::print(stderr, "{} m, {} of {} normals\n", most, wrong_normals, normals);
	mu_test(most < 0.1f && wrong_normals == 0 && normals > 100000);
}

// A level that the camera has left only a little is drawn again bit by bit. Nobody sees a part of it, and in the end it's as if it was
// drawn at once.
TEST_SUITE(test_land_map_picture_moves_with_the_camera) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());

	World world {};
	_hills_init(world);
	auto& map = world.scenery.land_map;
	LandPictures pictures {}, at_once {};
	mu_defer(land_pictures_free(pictures));
	mu_defer(land_pictures_free(at_once));
	const auto draw = [&](LandPictures& self, glm::vec2 camera) {
		gpu_frame_begin();
		const bool is_new = land_pictures_update(self, map, camera, 2);
		gpu_frame_split();
		gpu_frame_end(nullptr, {});
		return is_new;
	};
	const auto first_layer = [](const LandPictures& self) {
		return std::pair {_read<uint32_t>(self.colors, glm::ivec2(self.pixels)), _read<uint32_t>(self.shore, glm::ivec2(self.pixels))};
	};
	// all levels are of this map, around the camera and in layers of their own, whether they are the nearest ones or those of before
	const auto is_right = [&](glm::vec2 camera, float steps_away) {
		int layers = 1 << pictures.next.layer;
		for (const auto& level : pictures.levels) {
			const auto away = glm::abs(camera - level.center) / (level.size / 8);
			if (level.version != map.version || std::max(away.x, away.y) > steps_away + 0.01f) {
				return false;
			}
			layers |= 1 << level.layer;
		}
		return layers == 0b111111;
	};
	int wrong = 0;
	const auto frames_until_done = [&](glm::vec2 camera) {
		int frames = 0;
		while (frames < 100 && draw(pictures, camera)) {
			wrong += !is_right(camera, 1.5f);
			frames++;
		}
		return frames;
	};

	// to the east, the next levels stay where they are
	const auto& level = pictures.levels[0];
	mu_test(draw(pictures, {4000, -3000}) && level.center == glm::vec2(4096, -3072) && level.layer == 0);
	const auto before = first_layer(pictures);
	for (int i = 0; i < 5; i++) {
		mu_test(draw(pictures, {4300, -3000}));
		mu_test(level.center == glm::vec2(4096, -3072) && level.layer == 0);
	}
	mu_test(first_layer(pictures) == before);
	mu_test(frames_until_done({4300, -3000}) > 0);
	mu_test(level.center == glm::vec2(4352, -3072) && level.layer != 0);
	mu_test(frames_until_done({4550, -3000}) > 0);
	mu_test(level.center == glm::vec2(4608, -3072) && level.layer == 0);
	draw(at_once, {4550, -3000});
	mu_test(at_once.levels[0].center == level.center);
	mu_test(first_layer(pictures) != before && first_layer(pictures) == first_layer(at_once));

	// it turns around before the next one is ready
	mu_test(draw(pictures, {4300, -3000}) && draw(pictures, {4300, -3000}) && draw(pictures, {4780, -3000}));
	mu_test(frames_until_done({4780, -3000}) > 0 && is_right({4780, -3000}, 0.5f));

	// a jump away from the first level, while the second one is drawn for where it goes to
	frames_until_done({5500, -3000});
	for (int i = 0; i < 100 && (pictures.next_level != 1 || pictures.next_step < 3); i++) {
		draw(pictures, {5640, -3000});
	}
	mu_test(pictures.next_level == 1 && pictures.next_step == 3);
	mu_test(draw(pictures, {6200, -3000}) && is_right({6200, -3000}, 0.5f));
	mu_test(!draw(pictures, {6200, -3000}));

	// after a jump, and in another scenery, all is there at once
	mu_test(draw(pictures, {6400, -3000}) && draw(pictures, {6400, -3000}));
	mu_test(draw(pictures, {-20000, 9000}) && is_right({-20000, 9000}, 0.5f));
	mu_test(!draw(pictures, {-20000, 9000}));
	mu_test(draw(pictures, {-20200, 9000}) && draw(pictures, {-20200, 9000}));
	map.version++;
	mu_test(draw(pictures, {-20200, 9000}) && is_right({-20200, 9000}, 0.5f));
	mu_test(!draw(pictures, {-20200, 9000}));

	// curves at any speed
	glm::vec2 camera(-20200, 9000);
	for (const float metres : {5, 25, 120, 700}) {
		for (int i = 0; i < 60; i++) {
			camera += metres * glm::vec2(std::cos(i * 0.1f), std::sin(i * 0.1f));
			draw(pictures, camera);
			wrong += !is_right(camera, 1.5f);
		}
	}
	mu_test(wrong == 0);
	frames_until_done(camera);
	mu_test(is_right(camera, 0.5f));
}
