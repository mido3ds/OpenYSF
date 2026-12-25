#include "tests/fixtures.h"
#include "tests/test.h"

static void _add_plane(World& world, glm::vec3 position, glm::vec3 velocity, float heading_degrees = 0) {
	AircraftTemplate aircraft_template;
	aircraft_template.short_name = "TEST_PLANE_CRASH";
	aircraft_template.dat = fixture_path("crash/plane.dat");
	aircraft_template.dnm = fixture_path("aircraft/plane.dnm");
	aircraft_template.collision = fixture_path("crash/body.srf");
	aircraft_template.cockpit = fixture_path("aircraft/tetra.srf");

	auto& plane = aircraft_add(world, aircraft_template);
	plane.translation = position;
	plane.orientation = glm::quat_cast(transformation_matrix({}, {glm::radians(heading_degrees), 0, 0}));
	plane.velocity = velocity;
	plane.controls.wheel_brake = false;
	plane.should_be_parked = false;
}

// a square of 100 m without any thickness
static GroundObj& _add_wall(World& world, glm::vec3 position, float heading_degrees = 0) {
	GroundObjTemplate ground_obj_template;
	ground_obj_template.short_name = "TEST_WALL";
	ground_obj_template.dat = fixture_path("crash/wall.dat");
	ground_obj_template.main = ground_obj_template.coll_srf = fixture_path("crash/wall.srf");
	world.ground_objs.push_back(ground_obj_new(ground_obj_template, transformation_matrix(position, {glm::radians(heading_degrees), 0, 0})));
	return world.ground_objs.back();
}

// nothing but flat ground
static void _init_empty(World& world) {
	fixture_world_init(world);
	sim_load(world);
	world.aircrafts[0].should_be_removed = true;
	world.ground_objs[0].should_be_removed = true;
	sim_load(world);
	mu_test(world.aircrafts.empty() && world.ground_objs.empty());
}

TEST_SUITE(test_collision_wall_at_high_speed) {
	World world {};
	_init_empty(world);
	_add_plane(world, {0, -500, -20}, {0, 0, 1600}); // almost 27 m in a step
	const auto& wall = _add_wall(world, {0, -500, 0});
	sim_load(world);
	const auto& plane = world.aircrafts[0];
	mu_test(plane.collision_model.vertices.size() == 5 * 3);
	mu_test(plane.collision_model.radius > 6); // more than its HTRADIUS
	mu_test(wall.damage.strength == 5);

	sim_advance(world, SIM_DT);
	mu_test(world.collisions.size() == 1);
	const auto& collision = world.collisions[0];
	mu_test(collision.aircraft == 0 && collision.other == 0 && !collision.other_is_aircraft && collision.began);
	mu_test(collision.speed > 1500);
	mu_test(std::abs(collision.point.z) < 0.1f);
	mu_test(plane.damage.destroyed);
	mu_test(plane.damage.cause == DamageCause::GROUND_OBJECT);
	mu_test(plane.translation.z < 0); // stopped by it
	mu_test(wall.damage.taken == 0);

	mu_test(world.damage_events.size() == 1);
	const auto& event = world.damage_events[0];
	mu_test(event.kind == DamageEventKind::DESTROYED && event.cause == DamageCause::GROUND_OBJECT);
	mu_test(event.is_aircraft && event.index == 0);
	mu_test(event.position == collision.point);
	mu_test(event.velocity.z > 1500);
	mu_test(std::abs(event.time) < 1e-6);

	// a wreck doesn't collide anymore
	sim_advance(world, 1);
	mu_test(world.collisions.empty());
}

// It falls down beside a wall, and stays on a roof.
TEST_SUITE(test_collision_buildings_stop_aircraft) {
	const auto fly = [](World& world, glm::vec3 position, glm::vec3 velocity, bool is_wreck, bool is_roof) {
		_init_empty(world);
		_add_plane(world, position, velocity);
		auto& building = _add_wall(world, {0, -50, 0});
		if (is_roof) {
			building = ground_obj_new(building.ground_obj_template, transformation_matrix({0, -30, 0}, {0, glm::radians(90.0f), 0}));
		}
		sim_load(world);
		auto& plane = world.aircrafts[0];
		plane.controls.gear = {0, 0};
		if (is_wreck) {
			aircraft_damage(world, 0, 1000, DamageCause::WEAPON, plane.translation);
			mu_test(!aircraft_has_crashed(plane));
			plane.angular_velocity = {};
		}
		for (int i = 0; i < 5 * 60 && !aircraft_has_crashed(plane); i++) {
			sim_advance(world, SIM_DT);
		}
		mu_test(aircraft_has_crashed(plane) && plane.translation.y < -20);
		const auto place = plane.translation;
		for (int i = 0; i < 10 * 60; i++) {
			sim_advance(world, SIM_DT);
			mu_test(glm::length(glm::vec2(plane.translation.x - place.x, plane.translation.z - place.z)) < 0.01f);
		}
		mu_test(plane.velocity == glm::vec3(0, 0, 0) && plane.crash.wreck == Wreck::LIES);
		mu_test(std::abs((plane.orientation * glm::vec3{0, 1, 0}).y) > 0.99f); // flat, not on its nose
		return plane.translation;
	};
	for (const bool is_wreck : {false, true}) {
		World wall {}, roof {};
		const auto below = fly(wall, {0, -60, -100}, {0, 0, 200}, is_wreck, false);
		mu_test(below.z < -5 && below.z > -12 && below.y > -2);
		const auto above = fly(roof, {0, -80, 0}, {0, 60, 0}, is_wreck, true);
		mu_test(above.y < -30 && above.y > -37);
	}
}

TEST_SUITE(test_collision_only_on_the_way) {
	const auto fly = [](World& world, glm::vec3 position, glm::vec3 velocity, float wall_heading) {
		_init_empty(world);
		_add_plane(world, position, velocity);
		_add_wall(world, {0, -500, 0}, wall_heading);
		sim_advance(world, SIM_DT);
		return world.aircrafts[0].damage.destroyed;
	};
	World hit {}, beside {}, along {}, turned {}, away {};
	mu_test(fly(hit, {40, -500, -8}, {0, 0, 300}, 0));
	mu_test(fly(beside, {60, -500, -8}, {0, 0, 300}, 0) == false);
	mu_test(fly(along, {6, -500, -52}, {0, 0, 300}, 90) == false); // the wall stands from south to north
	mu_test(fly(turned, {4, -500, -52}, {0, 0, 300}, 90)); // but the left wing gets it
	mu_test(fly(away, {0, -500, -8}, {0, 0, -300}, 0) == false);
}

TEST_SUITE(test_collision_place_into_something) {
	World world {};
	_init_empty(world);
	_add_plane(world, {0, -500, 0}, {0, 0, 200});
	const auto& plane = world.aircrafts[0];
	_add_wall(world, {0, -500, 0});
	sim_advance(world, SIM_DT);
	mu_test(world.collisions.size() == 1);
	mu_test(world.collisions[0].began == false);
	mu_test(plane.damage.taken == 0);
	mu_test(plane.translation.z > 3); // goes its way

	// neither is it a collision to be put on the other side
	sim_advance(world, 1);
	mu_test(world.collisions.empty());
	world.aircrafts[0].translation = {0, -500, -20};
	sim_advance(world, SIM_DT);
	mu_test(world.collisions.empty());
	mu_test(plane.damage.taken == 0);
}

// taxies into it with full power: stops there and survives, nothing gets through
TEST_SUITE(test_collision_slow) {
	World world {};
	_init_empty(world);
	_add_plane(world, {0, -1, -9}, {0, 0, 0.5f});
	const auto& plane = world.aircrafts[0];
	_add_wall(world, {0, 0, 0});
	sim_load(world);
	world.aircrafts[0].controls.throttle = 1;
	bool touched = false;
	for (int i = 0; i < 10 * 60; i++) {
		sim_advance(world, SIM_DT);
		touched = touched || !world.collisions.empty();
		mu_test(plane.translation.z < -5.9f);
	}
	mu_test(touched);
	mu_test(plane.damage.destroyed == false);

	// a vehicle that is not so slow
	auto& wall = _add_wall(world, {0, 0, 30});
	wall.angles.front = {0, 0, -1};
	wall.angles.up = {0, -1, 0};
	wall.speed = 30;
	world.ground_objs[0].should_be_removed = true;
	sim_advance(world, 1);
	mu_test(plane.damage.destroyed);
	mu_test(plane.damage.cause == DamageCause::GROUND_OBJECT);
}

TEST_SUITE(test_collision_mid_air) {
	const auto meet = [](World& world, float speed_a, float speed_b, float heading_b) {
		_init_empty(world);
		_add_plane(world, {0, -500, 0}, {0, 0, speed_a});
		_add_plane(world, {0, -500, 12.5f}, {0, 0, speed_b}, heading_b);
		sim_advance(world, 0.5);
	};

	World head_on {};
	meet(head_on, 300, -300, 180);
	const auto& planes = head_on.aircrafts;
	mu_test(planes[0].damage.destroyed && planes[1].damage.destroyed);
	mu_test(planes[0].damage.cause == DamageCause::AIRCRAFT && planes[1].damage.cause == DamageCause::AIRCRAFT);
	mu_test(head_on.damage_events.size() == 2);
	mu_test(glm::length(planes[0].velocity) < 20); // what is left of two opposite speeds

	World off {};
	off.settings.mid_air_collision = false;
	meet(off, 300, -300, 180);
	mu_test(off.aircrafts[0].damage.taken == 0 && off.aircrafts[1].damage.taken == 0);
	mu_test(off.aircrafts[0].translation.z > 100);

	// a formation that is too close: 3 m/s are 2 points of 20, and they go on together
	World formation {};
	meet(formation, 203, 200, 0);
	for (const auto& plane : formation.aircrafts) {
		mu_test(plane.damage.taken > 1.5f && plane.damage.taken < 2.5f);
		mu_test(plane.damage.destroyed == false);
		mu_test(plane.velocity.z > 190);
	}
	mu_test(formation.aircrafts[1].translation.z - formation.aircrafts[0].translation.z > 11.9f);

	// Wings that touch don't stick together: both can turn, else they would go straight on into the ground.
	World touching {};
	meet(touching, 200.8f, 200, 0);
	auto& behind = touching.aircrafts[0];
	int touched = 0;
	for (int i = 0; i < 3 * 60; i++) {
		behind.velocity.z = std::max(behind.velocity.z, touching.aircrafts[1].velocity.z + 0.2f); // it pushes on
		behind.controls.aileron = 1;
		sim_advance(touching, SIM_DT);
		touched += !touching.collisions.empty();
	}
	mu_test(touched > 0 && touched < 3 * 60 / 2);
	mu_test(std::abs((behind.orientation * glm::vec3{1, 0, 0}).y) > 0.2f);
	mu_test(!behind.damage.destroyed);

	World nothing {};
	nothing.settings.handle_collision = false;
	meet(nothing, 300, -300, 180);
	mu_test(nothing.collisions.empty() && nothing.damage_events.empty());
}

// the way of a bullet of 1000 m/s in one step is 17 m
TEST_SUITE(test_collision_segment_hits_what_moves) {
	World world {};
	_init_empty(world);
	_add_plane(world, {0, -500, 0}, {0, 0, 300});
	_add_plane(world, {0, -500, 100}, {0, 0, 0});
	const auto& plane = world.aircrafts[0];
	sim_advance(world, SIM_DT);
	mu_test(plane.step_start.translation.z == 0);
	mu_test(plane.translation.z > 4);

	SegmentHit hit;
	// through the right wing from above, where the wing is in the middle of the step
	const float middle = plane.translation.z / 2;
	mu_test(world_segment_hit(world, {3, -508, middle}, {3, -492, middle}, -1, hit));
	mu_test(hit.is_aircraft && hit.index == 0);
	mu_test(std::abs(hit.t - 0.5f) < 0.02f);
	mu_test(std::abs(hit.point.y - -500) < 0.3f);
	mu_test(almost_equal(hit.normal, {0, -1, 0}));

	// not where it was when the bullet is far, nor if it's its own
	mu_test(world_segment_hit(world, {3, -492, 2.2f + plane.translation.z}, {3, -508, 1.2f + plane.translation.z}, -1, hit) == false);
	mu_test(world_segment_hit(world, {3, -508, middle}, {3, -492, middle}, 0, hit) == false);

	// the first of many
	_add_wall(world, {0, -500, 50});
	_add_wall(world, {0, -500, 70});
	sim_load(world);
	sys::collisions_begin_step(world);
	mu_test(world_segment_hit(world, {4.5f, -500.1f, 20}, {4.5f, -500.1f, 200}, 0, hit));
	mu_test(!hit.is_aircraft && hit.index == 0);
	mu_test(almost_equal(hit.point, {4.5f, -500.1f, 50}));
	mu_test(almost_equal(hit.normal, {0, 0, -1}));
	mu_test(world_segment_hit(world, {4.5f, -500.1f, 200}, {4.5f, -500.1f, 20}, 0, hit));
	mu_test(!hit.is_aircraft && hit.index == 1);

	// what is destroyed or invisible lets it through
	ground_obj_damage(world, 0, 100, DamageCause::WEAPON, hit.point);
	world.ground_objs[1].visible = false;
	mu_test(world_segment_hit(world, {4.5f, -500.1f, 20}, {4.5f, -500.1f, 80}, 0, hit) == false);
}

// files without a collision model collide as the box around them
TEST_SUITE(test_collision_without_model) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	mu_test(world.aircrafts[0].aircraft_template.collision.empty());
	mu_test(world.aircrafts[0].collision_model.vertices.size() == 12 * 3);
	mu_test(world.aircrafts[0].collision_model.aabb.min == world.aircrafts[0].initial_aabb.min);
	mu_test(world.ground_objs[0].collision_model.vertices.size() == 12 * 3);
}

// 300 m long, the deck is 20 m above the sea, with a mast at the right side of its north end
static void _add_ship(World& world, glm::vec3 position, float heading_degrees = 0) {
	assets_dir_set(OPENYSF_FIXTURES_DIR); // .dat files name others by their path in there
	GroundObjTemplate ground_obj_template;
	ground_obj_template.short_name = "TEST_SHIP";
	ground_obj_template.dat = fixture_path("crash/ship.dat");
	ground_obj_template.main = ground_obj_template.coll_srf = fixture_path("crash/ship.srf");
	world.ground_objs.push_back(ground_obj_new(ground_obj_template, transformation_matrix(position, {glm::radians(heading_degrees), 0, 0})));
	sim_load(world);
	mu_test(world.ground_objs.back().deck.vertices.size() == 2 * 3);
}

TEST_SUITE(test_collision_deck_surface) {
	World world {};
	_init_empty(world);
	_add_ship(world, {1000, 0, 0}, 90); // from west to east

	const auto deck = world_surface_at(world, {1140, -25, 29});
	mu_test(almost_equal(deck.y, -20));
	mu_test(almost_equal(deck.normal, {0, -1, 0}));
	mu_test(deck.area == AreaKind::LAND);

	mu_test(world_surface_at(world, {1140, -25, 31}).y == 0); // beside it
	mu_test(world_surface_at(world, {1140, -5, 29}).y == 0); // under the deck
	mu_test(almost_equal(world_surface_at(world, {1140, -19.5f, 29}).y, -20)); // a wheel that is pressed into it
	mu_test(world_surface_at(world, {1140, -20'000, 29}).y < -19.9f);

	// what is destroyed doesn't carry anything
	ground_obj_damage(world, 0, 1000, DamageCause::WEAPON, {});
	mu_test(world_surface_at(world, {1140, -25, 29}).y == 0);
}

// starts of a scenery are loaded together with its ships
TEST_SUITE(test_collision_deck_parking) {
	World world {};
	_init_empty(world);
	_add_plane(world, {1140, -20.7f, 5}, {}, 90);
	world.aircrafts[0].should_be_parked = true;
	_add_ship(world, {1000, 0, 0}, 90);

	const auto& plane = world.aircrafts[0];
	mu_test(almost_equal(plane.translation, {1140, -21, 5}));
	mu_test(aircraft_on_ground(plane));
	const auto start = plane.translation;
	world.aircrafts[0].controls.wheel_brake = true;
	sim_advance(world, 5);
	mu_test(glm::distance(plane.translation, start) < 0.01f);
	mu_test(plane.velocity == glm::vec3{});
	mu_test(plane.damage.taken == 0);

	// beside it there is only the sea
	world.aircrafts[0].translation.z = 40;
	sim_advance(world, 5);
	mu_test(plane.translation.y > -3);
	mu_test(plane.damage.destroyed);
}

TEST_SUITE(test_collision_deck_landing) {
	const auto land = [](World& world, glm::vec3 position, glm::vec3 velocity, float gear) {
		_init_empty(world);
		_add_ship(world, {0, 0, 0});
		_add_plane(world, position, velocity);
		sim_load(world);
		world.aircrafts[0].controls.gear = {gear, gear};
		world.aircrafts[0].controls.wheel_brake = true;
	};

	World good {};
	land(good, {-15, -21.5f, -140}, {0, 1, 30}, 1);
	sim_advance(good, 2);
	const auto& plane = good.aircrafts[0];
	mu_test(plane.damage.taken == 0);
	mu_test(aircraft_on_ground(plane));
	sim_advance(good, 20);
	mu_test(plane.velocity == glm::vec3(0, 0, 0));
	mu_test(almost_equal(plane.translation.y, -21));
	mu_test(plane.translation.z > -140 && plane.translation.z < 0);

	// takes off over the bow, without a jump to the sea
	good.aircrafts[0].velocity = {0, 0, 100};
	good.aircrafts[0].controls.wheel_brake = false;
	while (plane.translation.z < 160) {
		mu_test(plane.translation.y < -20);
		sim_advance(good, SIM_DT);
	}
	mu_test(plane.damage.taken == 0);

	World belly {}, hard {}, dive {}, mast {}, stern {}, below {};
	land(belly, {-15, -21.5f, -140}, {0, 1, 60}, 0);
	sim_advance(belly, 2);
	mu_test(belly.aircrafts[0].damage.cause == DamageCause::GEAR_UP);

	land(hard, {-15, -21.5f, -140}, {0, 15, 30}, 1);
	sim_advance(hard, 1);
	mu_test(hard.aircrafts[0].damage.cause == DamageCause::HARD_LANDING);

	land(dive, {-15, -100, 0}, {0, 330, 10}, 1); // more than a metre in each step
	sim_advance(dive, 0.5);
	mu_test(dive.aircrafts[0].damage.destroyed);
	mu_test(dive.aircrafts[0].translation.y < -15);

	for (int i = 0; i < 8; i++) { // reaches the deck in another part of a step each time
		World wreck {};
		land(wreck, {-15, -60 - i * 0.2f, 0}, {0, 100, 0}, 1);
		aircraft_damage(wreck, 0, 1000, DamageCause::WEAPON, {});
		sim_advance(wreck, 3);
		mu_test(wreck.aircrafts[0].velocity == glm::vec3(0, 0, 0));
		mu_test(wreck.aircrafts[0].translation.y < -20 && wreck.aircrafts[0].translation.y > -25);
	}

	land(mast, {20, -21, 100}, {0, 0, 60}, 1);
	sim_advance(mast, 1);
	mu_test(mast.aircrafts[0].damage.cause == DamageCause::GROUND_OBJECT);

	land(stern, {-15, -10, -200}, {0, 0, 100}, 1);
	sim_advance(stern, 1);
	mu_test(stern.aircrafts[0].damage.cause == DamageCause::GROUND_OBJECT);

	land(below, {0, -10, 0}, {0, 0, 10}, 1); // inside of it, not lifted to the deck
	sim_advance(below, SIM_DT);
	mu_test(below.aircrafts[0].translation.y > -11);
}
