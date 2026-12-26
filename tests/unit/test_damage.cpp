#include <bit>
#include <limits>

#include "tests/fixtures.h"
#include "tests/test.h"

// The plane of tests/fixtures/crash far from everything: wheels 1 m under it, belly 0.5 m, tail 6 m behind it,
// wings of 5 m, STRENGTH 20.
static Aircraft& _plane(World& world) {
	fixture_world_init(world);
	auto& aircraft_template = world.aircrafts[0].aircraft_template;
	aircraft_template.dat = fixture_path("crash/plane.dat");
	aircraft_template.collision = fixture_path("crash/body.srf");
	world.camera.aircraft = nullptr; // nobody holds the stick, so it stays where a test puts it
	sim_advance(world, SIM_DT);
	world.ground_objs[0].should_be_removed = true;

	auto& plane = world.aircrafts[0];
	mu_test(plane.damage.strength == 20);
	mu_test(plane.damage.taken == 0);
	plane.translation = {0, -1, 500};
	return plane;
}

// what remains of it after it comes to the ground like that. Attitude: degrees of heading, pitch, bank.
static Damage _land(World& world, glm::vec3 velocity, glm::vec3 attitude = {0, 0, 0}, float gear = 1) {
	auto& plane = _plane(world);
	plane.controls.gear = {gear, gear};
	plane.orientation = glm::quat_cast(transformation_matrix({}, glm::radians(attitude)));
	plane.velocity = velocity;
	plane.translation.y = -1.02f - 1.5f * velocity.y * (float) SIM_DT; // wheels touch in the second step
	plane.controls.wheel_brake = false;
	plane.crash.was_on_ground = false;
	for (int i = 0; i < 120 && !plane.damage.destroyed && !plane.crash.was_on_ground; i++) {
		plane.orientation = glm::quat_cast(transformation_matrix({}, glm::radians(attitude)));
		plane.angular_velocity = {};
		sim_advance(world, SIM_DT);
	}
	mu_test(plane.crash.was_on_ground);
	return plane.damage;
}

TEST_SUITE(test_damage_adds_up_to_strength) {
	World world {};
	auto& plane = _plane(world);
	const auto nan = std::numeric_limits<float>::quiet_NaN();

	aircraft_damage(world, 0, 0, DamageCause::WEAPON, {});
	aircraft_damage(world, 0, -5, DamageCause::WEAPON, {});
	aircraft_damage(world, 0, nan, DamageCause::WEAPON, {});
	mu_test(plane.damage.taken == 0 && plane.damage.cause == DamageCause::NONE);
	mu_test(world.damage_events.empty());

	aircraft_damage(world, 0, 12, DamageCause::WEAPON, {1, 2, 3});
	mu_test(plane.damage.taken == 12 && !plane.damage.destroyed);
	mu_test(world.damage_events.size() == 1);
	mu_test(world.damage_events[0].kind == DamageEventKind::HIT);
	mu_test(world.damage_events[0].position == glm::vec3(1, 2, 3));

	aircraft_damage(world, 0, 8, DamageCause::AIRCRAFT, {});
	mu_test(plane.damage.destroyed);
	mu_test(world.damage_events.size() == 2);
	mu_test(world.damage_events[1].kind == DamageEventKind::DESTROYED);

	// it only dies once
	aircraft_damage(world, 0, 100, DamageCause::WEAPON, {});
	mu_test(world.damage_events.size() == 2);
	mu_test(plane.damage.cause == DamageCause::AIRCRAFT);
}

TEST_SUITE(test_damage_of_ground_objects) {
	World world {};
	fixture_world_init(world);
	world.ground_obj_templates["TEST_TANK"].dat = fixture_path("crash/wall.dat");
	sim_advance(world, SIM_DT);
	auto& wall = world.ground_objs[0];
	wall.speed = 10;
	mu_test(wall.damage.strength == 5 && wall.min_damage == 1);

	// as a gun on a bridge
	for (int i = 0; i < 100; i++) {
		ground_obj_damage(world, 0, 1, DamageCause::WEAPON, {});
	}
	mu_test(wall.damage.taken == 0);

	ground_obj_damage(world, 0, 3, DamageCause::WEAPON, {});
	mu_test(!wall.damage.destroyed);
	ground_obj_damage(world, 0, 3, DamageCause::WEAPON, {});
	mu_test(wall.damage.destroyed);
	mu_test(world.damage_events.size() == 2);
	mu_test(!world.damage_events[1].is_aircraft && world.damage_events[1].kind == DamageEventKind::DESTROYED);

	const auto place = wall.translation;
	wall.speed = 10;
	sim_advance(world, 1);
	mu_test(wall.translation == place);
}

TEST_SUITE(test_damage_events_of_one_advance) {
	World world {};
	_plane(world);
	aircraft_damage(world, 0, 1, DamageCause::WEAPON, {});
	mu_test(world.damage_events.size() == 1);
	sim_advance(world, SIM_DT / 100); // no step at all, but a new frame
	mu_test(world.damage_events.size() == 1); // whoever reads them after sim_advance() didn't see it yet
	sim_advance(world, SIM_DT / 100);
	mu_test(world.damage_events.empty());
}

TEST_SUITE(test_crash_sink_rate) {
	World soft {}, hard {}, harder {}, fatal {};
	mu_test(_land(soft, {0, 2, 60}).taken == 0);

	const auto damage = _land(hard, {0, 6.5f, 60});
	mu_test(damage.taken > 1 && damage.taken < 15);
	mu_test(!damage.destroyed && damage.cause == DamageCause::HARD_LANDING);
	mu_test(_land(harder, {0, 8, 60}).taken > damage.taken);

	mu_test(_land(fatal, {0, 15, 60}).destroyed);

	// only once, not as long as it rolls
	sim_advance(hard, 5);
	mu_test(hard.aircrafts[0].damage.taken == damage.taken);
}

TEST_SUITE(test_crash_without_gear) {
	World flying {}, slow {}, fixed {}, folding {};
	const auto damage = _land(flying, {0, 1, 60}, {0, 0, 0}, 0);
	mu_test(damage.destroyed && damage.cause == DamageCause::GEAR_UP);
	mu_test(_land(folding, {0, 1, 60}, {0, 0, 0}, 0.2f).destroyed);

	// only if wheels would have helped
	for (const auto& [velocity, attitude] : {std::pair{glm::vec3{0, 80, 100}, glm::vec3{0, -35, 0}}, {{0, 2, 60}, {0, 0, 180}}, {{0, 2, 60}, {0, 0, 60}}}) {
		World world {};
		const auto damage = _land(world, velocity, attitude, 0);
		mu_test(damage.destroyed && damage.cause == DamageCause::GROUND);
	}

	// as if someone folds the gear while it is parked
	mu_test(_land(slow, {0, 0, 0}, {0, 0, 0}, 0).destroyed == false);

	// its .dat says that it can't
	auto& plane = _plane(fixed);
	plane.has.retractable_gear = false;
	plane.controls.gear.command = 0;
	plane.velocity = {0, 0, 60};
	sim_advance(fixed, 1);
	mu_test(plane.damage.taken == 0);
}

TEST_SUITE(test_crash_tail_strike) {
	World allowed {}, strict {}, flat {}, falling {};
	mu_test(_land(allowed, {0, 1, 60}, {0, 20, 0}).taken == 0); // the option is on, as in the original

	strict.settings.no_tail_strike = false;
	const auto damage = _land(strict, {0, 1, 60}, {0, 20, 0});
	mu_test(damage.destroyed && damage.cause == DamageCause::TAIL_STRIKE);

	flat.settings.no_tail_strike = false;
	mu_test(_land(flat, {0, 1, 60}, {0, 3, 0}).taken == 0); // the tail is still above the ground

	// the option doesn't make a rocket of it
	mu_test(_land(falling, {0, 60, 0}, {0, 60, 0}).destroyed);
}

TEST_SUITE(test_crash_body) {
	for (const auto attitude : {glm::vec3{0, 0, 40}, {0, 0, -40}, {0, -30, 0}, {0, 0, 180}, {30, 10, 50}}) {
		World fast {}, off {};
		const auto damage = _land(fast, {0, 1, 60}, attitude);
		mu_test(damage.destroyed && damage.cause == DamageCause::GROUND);

		off.settings.handle_collision = false;
		_plane(off);
		off.aircrafts[0].orientation = glm::quat_cast(transformation_matrix({}, glm::radians(attitude)));
		off.aircrafts[0].velocity = {0, 1, 60};
		sim_advance(off, 1);
		mu_test(off.aircrafts[0].damage.taken == 0);
	}
}

// 11 m in a step, so the ground is passed between two of them
TEST_SUITE(test_crash_dive) {
	World world {};
	auto& plane = _plane(world);
	plane.translation = {0, -300, 0};
	plane.orientation = glm::quat_cast(transformation_matrix({}, {0, glm::radians(-90.0f), 0}));
	plane.velocity = {0, 330, 0};
	sim_advance(world, 2);
	mu_test(plane.damage.destroyed);
	mu_test(plane.translation.y <= 0 && plane.translation.y > -10);
	sim_advance(world, 10); // doesn't stay on its nose
	mu_test(plane.velocity == glm::vec3(0, 0, 0));
	mu_test(aircraft_angles(plane).up.y < -0.99f);
}

TEST_SUITE(test_crash_no_landing) {
	const auto roll = [](World& world, bool anywhere, AreaKind area, float speed) {
		auto& plane = _plane(world);
		world.settings.can_land_anywhere = anywhere;
		world.scenery.root_fld.default_area = area;
		plane.controls.wheel_brake = false;
		plane.velocity = {0, 0, speed};
		sim_advance(world, 0.1);
		return plane.damage;
	};
	World land {}, water {}, no_area {}, anywhere {}, standing {}, runway {}, beside {};
	mu_test(roll(land, false, AreaKind::LAND, 60).taken == 0);
	mu_test(roll(water, false, AreaKind::WATER, 60).destroyed);
	mu_test(water.aircrafts[0].damage.cause == DamageCause::NO_LANDING);
	mu_test(roll(no_area, false, AreaKind::NOAREA, 60).destroyed);
	mu_test(roll(anywhere, true, AreaKind::WATER, 60).taken == 0);
	mu_test(roll(standing, false, AreaKind::WATER, 0).taken == 0);

	// a runway from west to east at 0,500, whatever is around it
	const auto add_runway = [](World& world, glm::vec3 position) {
		fixture_world_init(world);
		sim_load(world);
		world.scenery.root_fld.regions.push_back(FieldRegion {
			.min = {-1000, -30}, .max = {1000, 30},
			.transformation = transformation_matrix(position, {glm::radians(90.0f), 0, 0}), .id = FieldID::RUNWAY,
		});
		world.scenery.root_fld.should_be_transformed = true;
		world.scenery.root_fld.default_area = AreaKind::WATER;
		world.settings.can_land_anywhere = false;
		world.ground_objs[0].should_be_removed = true;
		world.aircrafts[0].translation = {0, -1, 500};
		world.aircrafts[0].velocity = {0, 0, 60};
		sim_advance(world, 0.1);
		return world.aircrafts[0].damage.destroyed;
	};
	mu_test(add_runway(runway, {0, 0, 0}) == false);
	mu_test(add_runway(beside, {40, 0, 0}));
}

TEST_SUITE(test_crash_overstress) {
	const auto pull = [](World& world, bool overstress, float speed) {
		world.settings.overstress = overstress;
		auto& plane = _plane(world);
		plane.translation.y = -1000;
		plane.velocity = {0, 0, speed};
		plane.controls.gear = {0, 0};
		plane.controls.elevator = -1;
		sim_advance(world, 1);
		return plane.damage;
	};
	World off {}, slow {}, fast {}, too_fast {};
	mu_test(pull(off, false, 300).taken == 0);
	mu_test(pull(slow, true, 60).taken == 0);
	mu_test(pull(fast, true, 300).taken == 0); // no pilot pulls that much

	// but something else can turn it so fast
	const auto turned = [](World& world, bool overstress) {
		world.settings.overstress = overstress;
		auto& plane = world.aircrafts[0];
		plane.velocity = {0, 0, 300};
		plane.orientation = glm::angleAxis(glm::radians(15.0f), glm::vec3{1, 0, 0});
		sim_advance(world, SIM_DT);
		return plane.damage;
	};
	mu_test(turned(off, false).taken == 0);
	const auto damage = turned(fast, true);
	mu_test(damage.destroyed && damage.cause == DamageCause::OVERSTRESS);

	// UTILITY: 4.4 g, and half more until it breaks
	mu_test(almost_equal(fast.aircrafts[0].crash.load_max, 6.6f));
	mu_test(almost_equal(fast.aircrafts[0].crash.load_min, -2.64f));

	// a wing without any lift in a dive
	too_fast.settings.overstress = true;
	auto& plane = _plane(too_fast);
	plane.translation.y = -5000;
	plane.velocity = {0, 0, 200};
	plane.crash.speed_max = 170 / 0.9f;
	sys::aircrafts_handle_crashes(too_fast);
	mu_test(plane.damage.destroyed);

	// it's the air that breaks it, not the ground that goes by
	World tail_wind {}, head_wind {};
	const auto fly = [](World& world, float wind) {
		world.settings.overstress = true;
		world.wind = {0, 0, wind};
		auto& plane = _plane(world);
		plane.translation.y = -5000;
		plane.velocity = {0, 0, 200};
		plane.crash.speed_max = 210;
		sim_advance(world, SIM_DT);
		return plane.damage.destroyed;
	};
	mu_test(fly(tail_wind, 30) == false);
	mu_test(fly(head_wind, -30));

	// wheels carry a firm landing, not the wings
	World landing {};
	landing.settings.overstress = true;
	mu_test(_land(landing, {0, 4.5f, 60}).taken == 0);
	mu_test(aircraft_load_factor(landing.aircrafts[0]) > landing.aircrafts[0].crash.load_max);
}

TEST_SUITE(test_damage_events_in_a_pause) {
	World world {};
	_plane(world);
	world.sim.paused = true;
	aircraft_damage(world, 0, 5, DamageCause::WEAPON, {});
	sim_advance(world, SIM_DT);
	mu_test(world.damage_events.size() == 1);
	sim_advance(world, SIM_DT);
	mu_test(world.damage_events.empty());
}

TEST_SUITE(test_wreck_falls_and_stays) {
	World world {};
	auto& plane = _plane(world);
	plane.translation = {0, -400, 0};
	plane.velocity = {0, 0, 150};
	plane.controls.throttle = plane.engine.speed_percent = 1;
	sim_advance(world, SIM_DT);
	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, plane.translation);
	mu_test(plane.engine.speed_percent == 0 && plane.engine.cutoff);

	int destroyed = 0, landed = 0;
	for (int i = 0; i < 60 * 60; i++) {
		plane.controls.throttle = 1; // nobody can start it again
		sim_advance(world, SIM_DT);
		for (const auto& event : world.damage_events) {
			if (event.kind == DamageEventKind::DESTROYED) {
				destroyed++;
				continue;
			}
			mu_test(event.kind == DamageEventKind::WRECK_LANDED);
			mu_test(event.position.y > -1 && event.position.y < 2);
			mu_test(event.velocity.y > 40);
			landed++;
		}
	}
	mu_test(destroyed == 1 && landed == 1);
	mu_test(plane.velocity == glm::vec3(0, 0, 0));
	mu_test(plane.translation.z > 300 && plane.translation.z < 3000);
	mu_test(plane.engine.speed_percent == 0);

	// it lies on the ground, not in it
	float lowest = -1000;
	for (const auto& v : plane.collision_model.vertices) {
		lowest = std::max(lowest, (aircraft_transformation(plane) * glm::vec4(v, 1)).y);
	}
	mu_test(std::abs(lowest) < 0.2f);
	mu_test(std::isfinite(plane.current_aabb.min.x));
}

// whatever way it hits the ground it lies there on its belly or its back in the end
TEST_SUITE(test_wreck_falls_over) {
	int i = 0;
	for (const auto degrees : {glm::vec3{0, -60, 0}, {0, -20, 0}, {0, 0, 70}, {0, 10, 170}, {30, 80, 0}}) {
		World world {};
		auto& plane = _plane(world);
		plane.translation = {0, -100, 0};
		plane.orientation = glm::quat_cast(transformation_matrix({}, glm::radians(degrees)));
		plane.controls.gear = {0, 0};
		plane.velocity = i < 2 ? aircraft_angles(plane).front * 100.0f : glm::vec3{0, 30, 50};
		glm::vec3 hit {};
		for (int step = 0; step < 60 * 40; step++) {
			sim_advance(world, SIM_DT);
			if (plane.damage.destroyed && hit == glm::vec3{}) {
				hit = plane.translation;
			}
		}
		mu_test(plane.damage.destroyed);
		mu_test(plane.velocity == glm::vec3(0, 0, 0) && plane.angular_velocity == glm::vec3(0, 0, 0));
		mu_test(std::abs(aircraft_angles(plane).up.y) > 0.99f);
		mu_test((aircraft_angles(plane).up.y > 0) == (degrees.z == 170));
		mu_test(glm::length(glm::vec2(plane.translation.x - hit.x, plane.translation.z - hit.z)) < 5); // of the last step
		i++;
	}
}

TEST_SUITE(test_respawn) {
	World world {};
	auto& plane = _plane(world);
	world.camera.aircraft = &plane;
	aircraft_add(world, plane.aircraft_template);
	sim_load(world);
	auto& player = world.aircrafts[0];
	const float fuel = player.mass.fuel;

	player.translation = {0, -300, 0};
	player.orientation = glm::quat_cast(transformation_matrix({}, {0, glm::radians(-90.0f), 0}));
	player.velocity = {0, 200, 0};
	player.mass.fuel = 1;
	sim_advance(world, 5);
	mu_test(player.damage.destroyed);

	player.iff = 2;
	aircraft_respawn(world, 0);
	mu_test(player.iff == 2);
	// a frame may come before the next step
	sys::camera_update(world);
	sys::cached_matrices_recalc(world);
	mu_test(world.camera.position != world.camera.target_pos);
	mu_test(glm::distance(world.camera.target_pos, player.translation) < 1);
	mu_test(std::isfinite(world.mats.projection_rotation[0][0]) && std::isfinite(world.mats.view[0][0]));

	sim_advance(world, 1);
	mu_test(world.aircrafts.size() == 2);
	mu_test(player_index(world) == 0);
	mu_test(player.damage.destroyed == false && player.damage.taken == 0);
	mu_test(player.damage.strength == 20);
	mu_test(player.mass.fuel > fuel - 5);
	mu_test(glm::length(player.translation - glm::vec3(0, -1, 0)) < 0.5f); // PARKED of starts.stp
	mu_test(player.velocity == glm::vec3(0, 0, 0));
	mu_test(aircraft_angles(player).front.z > 0.99f);

	// also the ones that never had a start
	mu_test(world.aircrafts[1].has_start == false);
	aircraft_respawn(world, 1);
	sim_load(world);
	mu_test(world.aircrafts[1].has_start);

	// a start alone repairs too
	aircraft_damage(world, 0, 100, DamageCause::WEAPON, {});
	aircraft_set_start(player, world.scenery.start_infos[0]);
	player.controls.throttle = 1;
	sim_advance(world, 1);
	mu_test(player.damage.destroyed == false);
	mu_test(player.engine.speed_percent > 0);
}

// how deep (m) its highest point is
static float _top_depth(const Aircraft& self) {
	float top = 1000;
	for (const auto& v : self.collision_model.vertices) {
		top = std::min(top, (aircraft_transformation(self) * glm::vec4(v, 1)).y);
	}
	return top;
}

// it has crashed: from now on it doesn't go anywhere but down
static void _test_stays_there(World& world, float secs) {
	auto& plane = world.aircrafts[0];
	const auto place = plane.translation;
	for (int i = 0; i < secs / SIM_DT; i++) {
		const float before = plane.translation.y;
		sim_advance(world, SIM_DT);
		mu_test(glm::length(glm::vec2(plane.translation.x - place.x, plane.translation.z - place.z)) < 0.01f);
		mu_test(plane.velocity.x == 0 && plane.velocity.z == 0);
		mu_test(plane.translation.y > before - 1); // falls over, but doesn't bounce
	}
	mu_test(plane.velocity == glm::vec3(0, 0, 0) && plane.angular_velocity == glm::vec3(0, 0, 0));
}

static void _fly_until_crash(World& world, float secs = 60) {
	for (int i = 0; i < secs / SIM_DT && !aircraft_has_crashed(world.aircrafts[0]); i++) {
		sim_advance(world, SIM_DT);
	}
	mu_test(aircraft_has_crashed(world.aircrafts[0]));
}

TEST_SUITE(test_crash_on_land_stops) {
	for (const auto velocity : {glm::vec3{0, 5, 150}, {40, 30, 100}, {0, 200, 50}}) {
		World world {};
		auto& plane = _plane(world);
		plane.controls.gear = {0, 0};
		plane.translation = {0, -20, 0};
		plane.velocity = velocity;
		_fly_until_crash(world);
		_test_stays_there(world, 10);
		mu_test(std::abs(aircraft_angles(plane).up.y) > 0.99f);
		mu_test(plane.crash.wreck == Wreck::LIES && aircraft_on_ground(plane));
	}
}

// Wheels that break, and somebody who shoots at what rolls: it falls on its belly where it is.
TEST_SUITE(test_crash_on_wheels_stops) {
	World hard {}, shot {};
	mu_test(_land(hard, {0, 11, 60}).destroyed && hard.aircrafts[0].crash.wreck != Wreck::FLIES);
	_test_stays_there(hard, 5);

	auto& plane = _plane(shot);
	plane.velocity = {0, 0, 60};
	plane.controls.wheel_brake = false;
	sim_advance(shot, 0.1);
	mu_test(aircraft_on_ground(plane) && plane.velocity.z > 50);
	aircraft_damage(shot, 0, 1000, DamageCause::WEAPON, plane.translation);
	mu_test(aircraft_has_crashed(plane));
	_test_stays_there(shot, 5);
}

TEST_SUITE(test_crash_in_water_sinks) {
	for (const bool was_shot : {false, true}) {
		for (const float pitch : {0.0f, -80.0f}) {
			World world {};
			auto& plane = _plane(world);
			world.scenery.root_fld.default_area = AreaKind::WATER;
			plane.controls.gear = {0, 0};
			plane.translation = {0, was_shot ? -200 : -30, 0};
			plane.orientation = glm::quat_cast(transformation_matrix({}, {0, glm::radians(pitch), 0}));
			plane.velocity = aircraft_angles(plane).front * 100.0f + glm::vec3{0, 10, 0};
			if (was_shot) {
				sim_advance(world, SIM_DT); // it stood on the ground before
				aircraft_damage(world, 0, 1000, DamageCause::WEAPON, plane.translation);
			}
			_fly_until_crash(world);
			mu_test(plane.crash.wreck == Wreck::IN_WATER);
			mu_test(_top_depth(plane) < 1); // not at once
			_test_stays_there(world, 20);
			mu_test(_top_depth(plane) > 1 && _top_depth(plane) < 5);
			mu_test(std::abs(aircraft_angles(plane).up.y) > 0.99f);
			mu_test(!aircraft_on_ground(plane));

			// a new one flies again
			aircraft_respawn(world, 0);
			mu_test(!aircraft_has_crashed(world.aircrafts[0]) && world.aircrafts[0].crash.wreck == Wreck::FLIES);
		}
	}
}

// a runway is land, whatever is around it
TEST_SUITE(test_crash_on_a_runway_in_the_sea) {
	World world {};
	auto& plane = _plane(world);
	world.scenery.root_fld.default_area = AreaKind::WATER;
	world.scenery.root_fld.regions.push_back(FieldRegion {
		.min = {-1000, -1000}, .max = {1000, 1000}, .transformation = glm::mat4(1), .id = FieldID::RUNWAY,
	});
	world.scenery.root_fld.should_be_transformed = true;
	plane.controls.gear = {0, 0};
	plane.translation = {0, -20, 0};
	plane.velocity = {0, 20, 60};
	_fly_until_crash(world);
	mu_test(plane.crash.wreck == Wreck::LIES);
}

// Nothing but gravity and the air: it goes on in its direction.
TEST_SUITE(test_wreck_flies_on) {
	World world {};
	auto& plane = _plane(world);
	plane.translation = {0, -2000, 0};
	plane.velocity = {20, 0, 150};
	sim_advance(world, SIM_DT);
	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, plane.translation);
	mu_test(!aircraft_has_crashed(plane));
	auto position = plane.translation, velocity = plane.velocity;
	for (int i = 0; i < 5 * 60; i++) {
		sim_advance(world, SIM_DT);
		const float speed = glm::length(velocity);
		velocity += (glm::vec3{0, GRAVITY, 0} - velocity * (GRAVITY * speed / (100.0f * 100.0f))) * (float) SIM_DT;
		position += velocity * (float) SIM_DT;
		mu_test(!aircraft_has_crashed(plane) && glm::length(plane.angular_velocity) > 1);
	}
	mu_test(glm::distance(plane.translation, position) < 0.5f && glm::distance(plane.velocity, velocity) < 0.1f);
	mu_test(plane.translation.z > 400 && plane.translation.x > 50);
}

static int _parts_broken(const Damage& self) { return std::popcount(self.broken); }

TEST_SUITE(test_damage_breaks_nothing_without_realism) {
	World world {};
	auto& plane = _plane(world);
	aircraft_damage(world, 0, 19, DamageCause::WEAPON, plane.translation);
	mu_test(!plane.damage.destroyed && plane.damage.broken == 0 && damage_parts_text(plane.damage).empty());
}

TEST_SUITE_REALISTIC(test_damage_breaks_parts) {
	World world {};
	auto& plane = _plane(world);
	world.camera.aircraft = &plane;
	const auto hit = [&](float damage, glm::vec3 place, DamageCause cause = DamageCause::WEAPON) { // place: parts of the size, y is down
		const auto& box = plane.initial_aabb;
		const auto local = (box.min + box.max) / 2.0f + place * (box.max - box.min) / 2.0f;
		aircraft_damage(world, 0, damage, cause, glm::vec3(aircraft_transformation(plane) * glm::vec4(local, 1)));
	};
	const auto repair = [&] {
		plane.damage = {.strength = 20};
		world.instruments.messages.clear();
	};
	const struct { glm::vec3 place; AircraftPart part; } PLACES[] {
		{{0, 0, -0.55f}, AircraftPart::ENGINE}, {{0, 0, -1}, AircraftPart::ELEVATOR}, {{1, 0, -0.1f}, AircraftPart::AILERONS},
		{{-1, 0, -0.1f}, AircraftPart::AILERONS}, {{0, 0, 0.1f}, AircraftPart::FUEL_TANK}, {{0, 0, 1}, AircraftPart::GEAR},
	};
	plane.orientation = glm::quat_cast(transformation_matrix({}, {1, 0.3f, 2})); // however it flies
	for (const auto& [place, part] : PLACES) {
		repair();
		hit(4.9f, place);
		mu_test(plane.damage.broken == 0);
		hit(0.2f, place);
		mu_test(plane.damage.broken == (uint8_t) part);
		mu_test(world.instruments.messages.size() == 1);
		hit(4, place);
		mu_test(_parts_broken(plane.damage) == 1);
		hit(1, place);
		mu_test(_parts_broken(plane.damage) == 2 && damage_broke(plane.damage, part));
	}
	repair();
	hit(6, {0, 0, -1}, DamageCause::HARD_LANDING);
	mu_test(plane.damage.broken == (uint8_t) AircraftPart::GEAR && damage_parts_text(plane.damage) == "GEAR");
	hit(12, {0, 0, -1}); // much at once
	mu_test(_parts_broken(plane.damage) == 3 && !plane.damage.destroyed);

	// another one is a new aircraft
	aircraft_set_start(plane, {.position = {0, -1, 0}});
	mu_test(plane.damage.broken == 0 && plane.damage.taken == 0 && plane.damage.strength == 20);
}

TEST_SUITE_REALISTIC(test_damaged_parts_do_less) {
	World world {};
	auto& plane = _plane(world);
	const auto broken = [&plane](AircraftPart part) { plane.damage.broken = (uint8_t) part; };
	const float aoa_max = aircraft_aoa_max(plane), roll_rate = aircraft_turning(plane).roll_rate, stall_speed = aircraft_stall_speed(plane, 1.2f);
	broken(AircraftPart::ELEVATOR);
	mu_test(aircraft_aoa_max(plane) < 0.8f * aoa_max && aircraft_stick_aoa(plane, 1) == aircraft_aoa_max(plane));
	mu_test(aircraft_stall_speed(plane, 1.2f) >= stall_speed);
	mu_test(aircraft_turning(plane).roll_rate == roll_rate);
	broken(AircraftPart::AILERONS);
	mu_test(aircraft_turning(plane).roll_rate <= 0.5f * roll_rate && aircraft_aoa_max(plane) == aoa_max);

	// some seconds high up, with all levers moved
	const auto fly = [&](AircraftPart part, float gear) {
		plane.damage = {.strength = 20, .broken = (uint8_t) part};
		plane.translation = {0, -3000, 0};
		plane.velocity = {0, 0, 150};
		plane.orientation = {1, 0, 0, 0};
		plane.forces.ground = 0; // of the step before
		plane.mass.fuel = 1000;
		plane.controls.throttle = plane.engine.speed_percent = 1;
		plane.controls.gear = {1 - gear, gear};
		plane.controls.flap = {1, 0};
		sim_advance(world, 10);
		mu_test(!plane.damage.destroyed);
	};
	fly({}, 1);
	const float burnt = 1000 - plane.mass.fuel;
	mu_test(plane.engine.speed_percent == 1 && plane.controls.flap.actual == 1 && plane.controls.gear.actual == 0);
	fly(AircraftPart::ENGINE, 1);
	mu_test(plane.engine.speed_percent > 0.5f && plane.engine.speed_percent < 0.7f && plane.controls.throttle == 1);
	fly(AircraftPart::FUEL_TANK, 1);
	mu_test(1000 - plane.mass.fuel > burnt + 20 && plane.mass.fuel > 900);
	fly(AircraftPart::FLAPS, 1);
	mu_test(plane.controls.flap.actual == 0);
	fly(AircraftPart::GEAR, 1);
	mu_test(plane.controls.gear.actual == 1);
	fly(AircraftPart::GEAR, 0);
	mu_test(plane.controls.gear.actual == 1); // it goes down
}
