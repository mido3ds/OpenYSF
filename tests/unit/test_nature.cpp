#include <SDL3/SDL.h>

#include "src/nature.h"
#include "tests/airfield.h"
#include "tests/test.h"

// The land of tests/fixtures/nature: 24 km wide, with a runway from z=-1000 to 1000, a road at x=6000, a tank and a start on a meadow.
static void _init(World& world) {
	fixture_world_init(world);
	world.scenery.scenery_template.fld = fixture_path("nature/country.fld");
	world.scenery.scenery_template.stp = fixture_path("nature/country.stp");
	sim_load(world);
}

template<typename F>
static void _trees_foreach(World& world, glm::vec2 min, glm::vec2 max, F f) {
	const glm::ivec2 first = glm::floor(min / NATURE_CHUNK), last = glm::floor(max / NATURE_CHUNK);
	for (int z = first.y; z <= last.y; z++) {
		for (int x = first.x; x <= last.x; x++) {
			for (const auto& tree : nature_chunk(world.scenery, {x, z}).trees) {
				if (const auto at = tree.position + glm::vec3(x, 0, z) * NATURE_CHUNK; at.x >= min.x && at.z >= min.y && at.x <= max.x && at.z <= max.y) {
					f(at, tree);
				}
			}
		}
	}
}

static int _trees_count(World& world, glm::vec2 min, glm::vec2 max) {
	int count = 0;
	_trees_foreach(world, min, max, [&](const glm::vec3&, const Nature::Tree&) { count++; });
	return count;
}

// where a forest is all around for some hundred metres
static glm::vec3 _tree_in_forest(World& world) {
	for (int z = -40; z < 40; z++) {
		for (int x = -40; x < 40; x++) {
			if (nature_chunk(world.scenery, {x, z}).trees.size() > 900 && nature_chunk(world.scenery, {x, z + 1}).trees.size() > 900) {
				return nature_chunk(world.scenery, {x, z}).trees[500].position + glm::vec3(x, 0, z) * NATURE_CHUNK;
			}
		}
	}
	mu_test(!"a forest");
	return {};
}

TEST_SUITE(test_nature_forests) {
	World world {};
	_init(world);

	// the land came after a road, but it's far too big to be grass beside it
	for (const auto& primitive : world.scenery.root_fld.pictures[0].primitives) {
		mu_test(primitive.is_in_map == primitive.is_land);
	}

	// Open land is a third forest. A grid with one tree in each 8 m square is a full one
	const int count = _trees_count(world, {-11500, -11500}, {11500, 11500});
	const float part = count / (23000.0f * 23000.0f / 64);
	mu_test(part > 0.2f && part < 0.45f);

	// none in the way of somebody
	mu_test(_trees_count(world, {-130, -1100}, {130, 1100}) == 0);                               // runway
	mu_test(_trees_count(world, {-30, -5000}, {30, 5000}) == 0);                                 // who comes down to it
	mu_test(_trees_count(world, {6000 - 30, -9000}, {6000 + 30, 9000}) == 0);                    // road
	mu_test(_trees_count(world, {-5030, 2970}, {-4970, 3030}) == 0);                             // tank
	mu_test(_trees_count(world, {-8200, -8200}, {-7800, -7800}) == 0);                           // start
	const auto& start = world.scenery.start_infos[1];
	const auto ahead = start.position + 1500.0f * glm::vec3(transformation_matrix({}, start.attitude)[2]);
	mu_test(_trees_count(world, glm::vec2(ahead.x, ahead.z) - 150.0f, glm::vec2(ahead.x, ahead.z) + 150.0f) == 0); // and ahead of it

	// the edges of what stays open aren't straight, and nowhere nearer than that
	float nearest = INFINITY, farthest = 0;
	for (int i = 0; i <= 40; i++) {
		float x = 0;
		while (x < 1000 && land_map_allowed(world.scenery.land_map, {i % 2 == 0 ? x : -x, i * 50 - 1000}) < 0.5f) {
			x += 10;
		}
		nearest = std::min(nearest, x);
		farthest = std::max(farthest, x);
	}
	mu_test(nearest > 130 && farthest > nearest + 100 && farthest < 600);

	// they stand on land, away from the water
	_trees_foreach(world, {-14000, -14000}, {14000, 14000}, [&](const glm::vec3& at, const Nature::Tree&) {
		mu_test(at.y == 0 && scenery_surface_at(world.scenery, at.x, at.z).area == AreaKind::LAND);
	});
}

// Computers of a network game make them on their own, in any order.
TEST_SUITE(test_nature_is_the_same_everywhere) {
	World one {}, other {};
	_init(one);
	_init(other);
	other.settings.rendering.detail = 0;
	for (int x = 20; x >= -20; x--) {
		nature_chunk(other.scenery, {x, 3});
	}
	for (int x = -20; x <= 20; x++) {
		const auto &a = nature_chunk(one.scenery, {x, 3}), &b = nature_chunk(other.scenery, {x, 3});
		mu_test(a.trees.size() == b.trees.size() && a.count_round == b.count_round);
		for (size_t i = 0; i < a.trees.size(); i++) {
			mu_test(a.trees[i].position == b.trees[i].position && a.trees[i].shape == b.trees[i].shape);
		}
	}
	const auto &a = one.scenery.nature.villages, &b = other.scenery.nature.villages;
	mu_test(!a.empty() && a.size() == b.size());
	for (size_t i = 0; i < a.size(); i++) {
		mu_test(a[i].center == b[i].center && a[i].houses.size() == b[i].houses.size());
	}
}

TEST_SUITE(test_nature_villages) {
	World world {};
	_init(world);
	const auto& villages = world.scenery.nature.villages;
	mu_test(villages.size() >= 3 && villages.size() <= 36); // one in 5 km at most
	for (const auto& village : villages) {
		mu_test(village.houses.size() >= 10 && village.houses.size() <= 40);
		mu_test(glm::distance(village.center, glm::clamp(village.center, {-30, -1000}, {30, 1000})) >= 2000);
		mu_test(std::abs(village.center.x - 6000) > 300); // the road
		mu_test(village.count_streets > 0 && village.count_streets < (int) village.roads.size());
		for (const auto& house : village.houses) {
			const auto at = village.center + glm::vec2(house.position.x, house.position.z);
			mu_test(scenery_surface_at(world.scenery, at.x, at.y).area == AreaKind::LAND);
			for (const auto& other : village.houses) {
				mu_test(&house == &other || glm::distance(house.position, other.position) > 8);
			}
		}
		// only fields are around it
		mu_test(_trees_count(world, village.center - 300.0f, village.center + 300.0f) < 150);
	}

	// no place for one
	World small {};
	fixture_world_init(small);
	small.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	small.scenery.scenery_template.stp = fixture_path("scenery/hills.stp");
	sim_load(small);
	for (const auto& village : small.scenery.nature.villages) {
		mu_test(glm::length(village.center) >= 2000);
	}
}

TEST_SUITE(test_nature_makes_room) {
	World world {};
	_init(world);
	const auto tree = _tree_in_forest(world);
	const glm::vec2 at(tree.x, tree.z);
	mu_test(_trees_count(world, at - 20.0f, at + 20.0f) > 10);

	// a tank that a mission has put there
	auto& tank = world.ground_objs.emplace_back(ground_obj_new(world.ground_obj_templates["TEST_TANK"], transformation_matrix({tree.x, 0, tree.z}, {})));
	ground_obj_load(tank);
	sim_load(world);
	mu_test(_trees_count(world, at - 15.0f, at + 15.0f) == 0);
	mu_test(_trees_count(world, at + glm::vec2(60, 0), at + glm::vec2(120, 60)) > 20);
	mu_test(world.scenery.nature.clearings.size() == 1);
	sim_load(world);
	mu_test(world.scenery.nature.clearings.size() == 1);

	// an aircraft that is parked in the woods can take off
	const auto beside = glm::vec3(tree.x, 0, tree.z + 100);
	aircraft_set_start(world.aircrafts[0], StartInfo { .position = beside, .landing_gear_is_out = true });
	sim_load(world);
	mu_test(_trees_count(world, {beside.x - 10, beside.z - 10}, {beside.x + 10, beside.z + 1000}) == 0);

	// houses too
	const auto village = world.scenery.nature.villages[0];
	const auto house = village.center + glm::vec2(village.houses[0].position.x, village.houses[0].position.z);
	nature_clear(world.scenery.nature, house, house, 5);
	mu_test(world.scenery.nature.villages[0].houses.size() < village.houses.size());

	// another flight begins with all of them
	world.scenery.should_be_loaded = true;
	sim_load(world);
	mu_test(world.scenery.nature.villages[0].houses.size() == village.houses.size());
}

// One who stands beside a road is in no wood, but takes off into one.
TEST_SUITE(test_nature_makes_room_ahead) {
	World world {};
	_init(world);
	const glm::vec3 beside {5985, 0, -8900};
	aircraft_set_start(world.aircrafts[0], StartInfo { .position = beside, .attitude = {RADIANS_MAX / 4, 0, 0}, .landing_gear_is_out = true });
	sim_load(world);
	const auto front = aircraft_transformation(world.aircrafts[0])[2];
	mu_test(std::abs(front.x) > 0.99f);
	const auto end = beside + 1000.0f * glm::vec3(front);
	mu_test(_trees_count(world, {std::min(beside.x, end.x), beside.z - 10}, {std::max(beside.x, end.x), beside.z + 10}) == 0);
	const auto count = world.scenery.nature.clearings.size();
	mu_test(count > 0);

	// on a runway there is nothing to do, and who flies another aircraft clears its way himself
	aircraft_set_start(world.aircrafts[0], StartInfo { .landing_gear_is_out = true });
	sim_load(world);
	mu_test(world.scenery.nature.clearings.size() == count);
	world.aircrafts[0].is_remote = true;
	aircraft_set_start(world.aircrafts[0], StartInfo { .position = beside, .landing_gear_is_out = true });
	sim_load(world);
	mu_test(world.scenery.nature.clearings.size() == count);
}

// a file can have a vertex or a ground object anywhere
TEST_SUITE(test_nature_absurd_numbers) {
	World world {};
	_init(world);
	auto model = world.aircrafts[0].collision_model;
	glm::vec3 point;
	for (const float radius : {2e4f, 1e30f, INFINITY, NAN}) {
		model.radius = radius;
		mu_test(nature_touched(world.scenery, model, glm::mat4(1), glm::mat4(1), point) == NatureKind::NONE);
	}
	mu_test(world.scenery.nature.chunks.size() < 100);

	World far {};
	_init(far);
	auto& map = far.scenery.land_map;
	map.corner = {-1e7f, -1e7f};
	map.spacing = 2e7f / map.size.x;
	nature_make(far.scenery);
	mu_test(far.scenery.nature.villages.size() < 5000);
}

// Turquoise is as green as a meadow. No village stands in it
TEST_SUITE(test_nature_not_in_shallow_water) {
	const glm::vec3 turquoise {0.33f, 0.6f, 0.56f}, meadow {0.3f, 0.6f, 0.2f};
	mu_test(terrain_is_water(turquoise) > 0.5f && !terrain_is_fertile(turquoise));
	mu_test(terrain_is_water(meadow) < 0.5f && terrain_is_fertile(meadow));
}

TEST_SUITE(test_nature_is_forgotten) {
	World world {};
	_init(world);
	for (int i = 0; i < 2300; i++) {
		nature_chunk(world.scenery, {i % 50, 200 + i / 50}); // sea
	}
	sim_load(world);
	mu_test(world.scenery.nature.chunks.size() >= 2300); // somebody has just asked for them
	sim_load(world);
	mu_test(world.scenery.nature.chunks.size() < 2300);
	const auto before = nature_chunk(world.scenery, {-20, -20}).trees;
	for (int i = 0; i < 2300; i++) {
		nature_chunk(world.scenery, {i % 50, 300 + i / 50});
	}
	sim_load(world);
	sim_load(world);
	mu_test(nature_chunk(world.scenery, {-20, -20}).trees.size() == before.size());
}

// flies to the north through what is at z=0 of this place
static void _fly_through(World& world, glm::vec3 place, float altitude) {
	auto& self = world.aircrafts[0];
	self.weapons.guns = {};
	airfield_put_in_air(self, {place.x, -altitude, place.z - 12}, 0, 120);
	sim_advance(world, 0.3f);
}

TEST_SUITE(test_nature_aircraft_crash) {
	World world {};
	_init(world);
	auto& self = world.aircrafts[0];
	const auto tree = _tree_in_forest(world);

	_fly_through(world, tree, 60);
	mu_test(!self.damage.destroyed && self.damage.taken == 0);
	world.settings.handle_collision = false;
	_fly_through(world, tree, 6);
	mu_test(!self.damage.destroyed);
	world.settings.handle_collision = true;
	_fly_through(world, tree, 6);
	mu_test(self.damage.destroyed && self.damage.cause == DamageCause::TREE);

	// it falls down where it is, and so does what was shot down before
	const auto test_falls = [](World& world) {
		const auto& self = world.aircrafts[0];
		mu_test(aircraft_has_crashed(self) && self.velocity.x == 0 && self.velocity.z == 0);
		const auto place = self.translation;
		sim_advance(world, 10);
		mu_test(glm::length(glm::vec2(self.translation.x - place.x, self.translation.z - place.z)) < 0.01f);
		mu_test(self.velocity == glm::vec3(0, 0, 0) && self.crash.wreck == Wreck::LIES);
	};
	test_falls(world);
	World shot {};
	_init(shot);
	_tree_in_forest(shot);
	airfield_put_in_air(shot.aircrafts[0], {tree.x, -9, tree.z - 30}, 0, 120);
	aircraft_damage(shot, 0, 1e6f, DamageCause::WEAPON, shot.aircrafts[0].translation);
	mu_test(!aircraft_has_crashed(shot.aircrafts[0]));
	sim_advance(shot, 0.4f);
	test_falls(shot);
	mu_test(shot.aircrafts[0].translation.z < tree.z + 5);

	World other {};
	_init(other);
	const auto& village = other.scenery.nature.villages[0];
	const auto house = glm::vec3(village.center.x, 0, village.center.y) + village.houses[0].position;
	for (auto& it : other.scenery.nature.villages) {
		it.trees.clear();
	}
	_fly_through(other, house, 3);
	mu_test(other.aircrafts[0].damage.destroyed && other.aircrafts[0].damage.cause == DamageCause::HOUSE);
	test_falls(other);

	// somebody else decides what happens to his
	World remote {};
	_init(remote);
	remote.aircrafts[0].is_remote = true;
	const auto from = transformation_matrix(tree, {});
	glm::vec3 point;
	mu_test(nature_touched(remote.scenery, remote.aircrafts[0].collision_model, from, from, point) == NatureKind::TREE);
	remote.aircrafts[0].translation = tree;
	sys::collisions_begin_step(remote);
	sys::models_handle_collision(remote);
	mu_test(!remote.aircrafts[0].damage.destroyed);

	// no number is too big
	for (const float far : {1e8f, 1e30f, INFINITY, NAN}) {
		const auto there = transformation_matrix({far, 0, -far}, {});
		mu_test(nature_touched(remote.scenery, remote.aircrafts[0].collision_model, there, there, point) == NatureKind::NONE);
	}
}

// Trees are only in the way of aircraft and vehicles.
TEST_SUITE(test_nature_weapons_pass) {
	World world {};
	_init(world);
	const auto tree = _tree_in_forest(world);
	SegmentHit hit;
	mu_test(!world_segment_hit(world, tree + glm::vec3(-60, -5, 0), tree + glm::vec3(60, -5, 0), -1, hit));
}

// The picture of the ground from afar has its forests where the trees are.
TEST_SUITE(test_nature_picture_agrees_with_the_simulation) {
	TEST_NEEDS_GPU();
	mu_test(fixture_gpu_init());
	World world {};
	_init(world);
	LandPictures pictures {};
	mu_defer(land_pictures_free(pictures));
	const auto tree = _tree_in_forest(world);
	const auto read = [&](glm::vec2 camera) {
		gpu_frame_begin();
		land_pictures_update(pictures, world.scenery.land_map, camera, 2);
		gpu_frame_split();
		gpu_frame_end(nullptr, {});
		mu::Vec<uint8_t> bytes;
		gpu_frame_begin();
		mu_test(gpu_frame_end_and_read(pictures.shore.handle, {pictures.pixels, pictures.pixels}, bytes));
		return bytes;
	};
	auto shore = read({tree.x, tree.z});
	const auto& level = pictures.levels[0];
	const auto pixel = [&](glm::vec2 at, int channel) {
		const glm::ivec2 p = (at - level.center + level.size / 2) * (pictures.pixels / level.size);
		return shore[(size_t(p.y) * pictures.pixels + p.x) * 4 + channel] / 255.0f;
	};
	int trees = 0, wrong = 0;
	const float half = level.size / 2 - 10;
	_trees_foreach(world, level.center - half, level.center + half, [&](const glm::vec3& at, const Nature::Tree&) {
		trees++;
		wrong += pixel({at.x, at.z}, 3) < 0.5f;
	});
	mu_test(trees > 2000 && wrong < trees / 100); // those of villages stand between fields
	int forest = 0;
	for (float z = -half; z < half; z += 8) {
		for (float x = -half; x < half; x += 8) {
			forest += pixel(level.center + glm::vec2(x, z), 3) > 0.9f;
		}
	}
	mu_test(std::abs(forest - trees) < 0.15f * trees);

	// a strip between land and water has its coast where the simulation has it, and not in its middle
	shore = read({12400, 3000});
	wrong = 0;
	int count = 0;
	for (float x = 12010; x < 12790; x += 10) {
		for (float z = 2500; z < 3500; z += 50) {
			count++;
			wrong += (pixel({x, z}, 0) > 0.5f) != (scenery_surface_at(world.scenery, x, z).area == AreaKind::LAND);
		}
	}
	mu_test(count > 1000 && wrong < count / 50);
}

// What a mission places moves no coast: others may be in the same scenery without it.
TEST_SUITE(test_nature_missions_change_no_coast) {
	World world {}, with_mission {};
	_init(world);
	_init(with_mission);
	auto& mission = with_mission.mission;
	mission.data.ground_objs.push_back(GroundObjSpawn { .name = "TEST_TANK", .pos = {11900, 0, 5000} });
	mission.should_be_placed = true;
	with_mission.scenery.should_be_loaded = true;
	sys::scenery_update(with_mission);
	mu_test(!with_mission.scenery.root_fld.gobs.empty() && with_mission.scenery.root_fld.gobs[0].name == "TEST_TANK");
	for (float x = 10000; x < 13000; x += 90) {
		for (float z = 3000; z < 7000; z += 90) {
			mu_test(land_map_in_file(world.scenery.land_map, {x, z}) == land_map_in_file(with_mission.scenery.land_map, {x, z}));
		}
	}
	mu_test(world.scenery.nature.villages.size() == with_mission.scenery.nature.villages.size());
}

TEST_SUITE(test_nature_vehicle_crashes) {
	World world {};
	fixture_world_init(world);
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	_ground_obj_templates_from_lst_file(fixture_path("modes/ground_modes.lst"), world.ground_obj_templates);
	world.scenery.scenery_template.fld = fixture_path("nature/country.fld");
	world.scenery.scenery_template.stp = fixture_path("nature/country.stp");
	sim_load(world);
	const auto tree = _tree_in_forest(world);
	mu_test(vehicle_place(world, "TEST_FLAK", tree));
	sim_advance(world, 1);
	const auto id = world.vehicle.id;
	auto index = world_find_ground_obj(world, id);
	mu_test(index != -1 && !world.ground_objs[index].damage.destroyed); // there is room around it
	world.ground_objs[index].translation = tree; // as if it had driven on
	for (const auto& it : nature_chunk(world.scenery, glm::floor(glm::vec2(tree.x, tree.z) / NATURE_CHUNK)).trees) {
		const auto corner = glm::floor(tree / NATURE_CHUNK) * NATURE_CHUNK;
		world.ground_objs[index].translation = {corner.x + it.position.x, 0, corner.z + it.position.z};
	}
	sim_advance(world, SIM_DT);
	mu_test(world.ground_objs[index].damage.destroyed && world.ground_objs[index].damage.cause == DamageCause::TREE);
}
