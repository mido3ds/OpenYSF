#include "tests/fixtures.h"
#include "tests/test.h"

// a player that flies to the north at 100 m/s, and `others` more next to it
static Aircraft& _views_world(World& world, int others = 0) {
	fixture_world_init(world);
	for (int i = 0; i < others; i++) {
		aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	}
	world.headless = true; // cameras see the last step, and not something before it
	sim_load(world);
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		world.aircrafts[i].translation = {i * 200, -1000, 0};
		world.aircrafts[i].orientation = {1, 0, 0, 0};
		world.aircrafts[i].velocity = {0, 0, 100};
	}
	world.loop_timer.delta_time = SIM_DT;
	return world.aircrafts[0];
}

static void _press(World& world, bool Events::* event) {
	world.events.*event = true;
	sys::camera_update(world);
	mu_test(world.events.*event == false);
}

static void _ils_add(World& world, glm::vec3 pos) {
	world.ground_obj_templates["TEST_TANK"].short_name = "ILS";
	world.ground_objs.push_back(ground_obj_new(world.ground_obj_templates["TEST_TANK"], transformation_matrix(pos, {})));
	sim_load(world);
}

TEST_SUITE(test_views_outside_of_the_player) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;

	for (const auto mode : {CameraMode::Chase, CameraMode::Chase, CameraMode::FixedPoint, CameraMode::VariablePoint, CameraMode::FixedPoint, CameraMode::Chase}) {
		world.events.cycle_backward = mode != CameraMode::Chase; // Shift
		_press(world, &Events::outside_cycle);
		mu_test(camera.mode == mode);
		mu_test(almost_equal(camera.target_pos, plane.translation));
	}

	// it flies by, the camera stays where it is
	world.events.cycle_backward = true;
	_press(world, &Events::outside_cycle);
	const auto place = camera.position;
	mu_test(place.z > 300 && place.x > 1);
	mu_test(camera.velocity == glm::vec3(0, 0, 0));
	for (int i = 0; i < 20; i++) {
		plane.translation.z += 100;
		sys::camera_update(world);
	}
	mu_test(camera.position == place && almost_equal(camera.target_pos, plane.translation));

	// or goes ahead after it has passed, but not before
	_press(world, &Events::outside_cycle);
	const auto first = camera.position;
	mu_test(first.z > plane.translation.z);
	plane.translation.z = first.z + 100;
	sys::camera_update(world);
	mu_test(camera.position == first);
	plane.translation.z = first.z + 1000;
	sys::camera_update(world);
	mu_test(camera.position.z > plane.translation.z);
}

// F7: from the other angle at the same place
TEST_SUITE(test_views_outside_angles) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	const auto turn = [&](float degrees) {
		plane.orientation = glm::angleAxis(glm::radians(degrees), glm::vec3{0, 1, 0});
		sys::camera_update(world);
		return camera.position;
	};

	const auto before = turn(30);
	_press(world, &Events::outside_angle_toggle);
	mu_test(camera.mode == CameraMode::FixedAngle);
	mu_test(glm::distance(camera.position, before) < 0.01f);
	mu_test(glm::distance(turn(90), before) < 0.01f);
	_press(world, &Events::outside_angle_toggle);
	mu_test(camera.mode == CameraMode::Orbit);
	mu_test(glm::distance(camera.position, before) < 0.01f);
	mu_test(glm::distance(turn(30), before) > 1);

	// it leaves the others where they were
	camera.pitch = 0;
	turn(-120);
	_press(world, &Events::outside_angle_toggle);
	_press(world, &Events::outside_cycle);
	mu_test(camera.mode == CameraMode::Chase);
	const auto behind = plane.translation - camera.position;
	mu_test(glm::dot(normalize_or_zero(glm::vec3{behind.x, 0, behind.z}), aircraft_angles(plane).front) > 0.99f);
	camera.mode = CameraMode::Orbit;
	camera.pitch = 0;

	// keys turn both
	for (const auto mode : {CameraMode::Orbit, CameraMode::FixedAngle}) {
		camera.mode = mode;
		const auto start = turn(0);
		world.events.camera_tracking_right = true;
		mu_test(glm::distance(turn(0), start) > 0.01f);
		world.events.camera_tracking_right = false;
	}
}

static bool _is_behind_the_tail(const World& world, const Camera& camera) {
	const auto angles = aircraft_angles(world.aircrafts[0]);
	return glm::dot(camera.front, angles.front) > 0.95f && glm::dot(camera.position - camera.target_pos, angles.up) > 0
		&& std::abs(glm::dot(camera.front, glm::cross(angles.up, angles.front))) < 0.001f;
}

// wherever keys, the menu or an earlier flight have turned it before
TEST_SUITE(test_views_outside_begin_behind_the_tail) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	plane.orientation = glm::angleAxis(glm::radians(130.0f), glm::vec3{0, 1, 0});
	for (const auto event : {&Events::outside_angle_toggle, &Events::outside_cycle, &Events::outside_relative}) {
		camera.pitch = 2;
		camera.yaw = 1;
		_press(world, &Events::cockpit_cycle);
		_press(world, event);
		mu_test((camera.mode == CameraMode::Orbit || camera.mode == CameraMode::Chase) && _is_behind_the_tail(world, camera));

		world.events.camera_tracking_right = true;
		for (int i = 0; i < 120; i++) {
			sys::camera_update(world);
		}
		world.events.camera_tracking_right = false;
		mu_test(!_is_behind_the_tail(world, camera));
	}
	_press(world, &Events::outside_relative); // it's there already, and stays as the user has turned it
	mu_test(!_is_behind_the_tail(world, camera));

	// F2 brings it back whenever the user wants
	for (int i = 0; i < 3; i++) {
		_press(world, &Events::outside_cycle);
		mu_test(camera.mode == CameraMode::Chase && _is_behind_the_tail(world, camera));
		camera.pitch = 2;
	}
}

// F2: it turns, climbs and rolls with the aircraft, a moment later
TEST_SUITE(test_views_tail_follows) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	const auto up_together = [&] { return glm::dot(camera.up, aircraft_angles(plane).up); };
	const auto wait = [&](float seconds) {
		for (int i = 0; i < seconds / SIM_DT; i++) {
			sys::camera_update(world);
		}
	};
	plane.orientation = glm::angleAxis(1.0f, glm::vec3{0, 0, 1});
	_press(world, &Events::outside_cycle);
	mu_test(_is_behind_the_tail(world, camera) && up_together() > 0.999f); // at once when it begins

	for (const auto& axis : {glm::vec3{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}) {
		for (int i = 0; i < 2; i++) { // upside down too
			plane.orientation = plane.orientation * glm::angleAxis(glm::radians(90.0f), axis);
			sys::camera_update(world);
			mu_test(axis.y == 1 || up_together() < 0.2f);
			mu_test(!_is_behind_the_tail(world, camera) || axis.z == 1);
			wait(0.2f);
			mu_test(axis.y == 1 || (up_together() > 0.5f && up_together() < 0.99f));
			wait(1.5f);
			mu_test(_is_behind_the_tail(world, camera) && up_together() > 0.999f);
		}
	}

	// never far from the tail in a turn
	for (int i = 0; i < 300; i++) {
		plane.orientation = plane.orientation * glm::angleAxis(glm::radians(20.0f) * (float) SIM_DT, glm::vec3{1, 0, 0});
		sys::camera_update(world);
		mu_test(glm::dot(camera.front, aircraft_angles(plane).front) > 0.93f && up_together() > 0.99f);
	}
}

TEST_SUITE(test_views_crash) {
	for (const auto before : {CameraMode::Cockpit, CameraMode::Chase, CameraMode::Orbit, CameraMode::FixedAngle, CameraMode::Observer, CameraMode::Weapon}) {
		World world {};
		_views_world(world, 1);
		auto& camera = world.camera;
		auto& player = world.aircrafts[0];
		camera.mode = before;
		camera.pitch = 2;
		sys::camera_update(world);

		// nothing changes as long as it flies on
		aircraft_damage(world, 1, 1000, DamageCause::GROUND_OBJECT, {});
		aircraft_damage(world, 0, 1000, DamageCause::WEAPON, player.translation);
		for (int i = 0; i < 60; i++) {
			sim_advance(world, SIM_DT);
			sys::camera_update(world);
			mu_test(camera.mode == before);
		}

		player.translation.y = -20;
		for (int i = 0; i < 10 * 60; i++) {
			sim_advance(world, SIM_DT);
			sys::camera_update(world);
		}
		mu_test(aircraft_has_crashed(player) && camera.mode == CameraMode::FixedAngle && camera.view_target == -1);
		mu_test(camera_viewed_aircraft(world, camera) == &player && almost_equal(camera.target_pos, player.translation));

		// all the way around it, at the same height
		float turned = 0;
		for (int i = 0; i < 60 * 60; i++) {
			const auto last = camera.position - camera.target_pos;
			sys::camera_update(world);
			const auto now = camera.position - camera.target_pos;
			mu_test(almost_equal(last.y, now.y) && now.y < 0 && almost_equal(glm::length(last), glm::length(now)));
			turned += std::acos(clamp(glm::dot(glm::normalize(glm::vec2(last.x, last.z)), glm::normalize(glm::vec2(now.x, now.z))), -1.0f, 1.0f));
		}
		mu_test(turned > RADIANS_MAX);

		aircraft_respawn(world, 0);
		sys::camera_update(world);
		const bool would_stay = before == CameraMode::Observer || before == CameraMode::Weapon;
		mu_test(camera.mode == (would_stay ? CameraMode::Orbit : before));
		mu_test(camera.mode == CameraMode::Cockpit || _is_behind_the_tail(world, camera));
		const auto place = camera.position;
		sys::camera_update(world);
		mu_test(almost_equal(camera.position, place)); // and it stands still again
	}
}

// who looks at something else after a crash goes on with that
TEST_SUITE(test_views_chosen_after_a_crash) {
	World world {};
	_views_world(world);
	auto& camera = world.camera;
	camera.mode = CameraMode::Cockpit;
	aircraft_damage(world, 0, 1000, DamageCause::GROUND_OBJECT, {});
	sys::camera_update(world);
	mu_test(camera.mode == CameraMode::FixedAngle);
	_press(world, &Events::tower_cycle);
	sys::camera_update(world);
	mu_test(camera.mode == CameraMode::Tower);
	aircraft_respawn(world, 0);
	sys::camera_update(world);
	mu_test(camera.mode == CameraMode::Tower);

	// a new flight begins with its own view
	aircraft_damage(world, 0, 1000, DamageCause::GROUND_OBJECT, {});
	sys::camera_update(world);
	flight_view_begin(world);
	aircraft_respawn(world, 0);
	sys::camera_update(world);
	mu_test(camera.mode == CameraMode::Cockpit);
}

TEST_SUITE(test_views_from_other_aircraft) {
	World world {};
	_views_world(world, 3);
	auto& camera = world.camera;
	const auto looks_from = [&](int index) {
		const auto& computer = world.aircrafts[index].translation;
		return camera.mode == CameraMode::Computer && camera.view_target == index && camera.target_pos == world.aircrafts[0].translation
			&& glm::distance(camera.position, computer) < 100 && camera.position.x > computer.x; // from behind it
	};

	for (const int index : {1, 2, 3, 1}) {
		_press(world, &Events::computer_cycle);
		mu_test(looks_from(index));
	}
	world.events.cycle_backward = true;
	_press(world, &Events::computer_cycle);
	mu_test(looks_from(3));
	world.events.cycle_backward = false;

	// wrecks are left out, and in this view the player too
	world.aircrafts[1].damage.destroyed = true;
	_press(world, &Events::view_target_cycle);
	mu_test(looks_from(2));

	// F7 and F8 stay with it, F9 chooses the player too
	_press(world, &Events::outside_angle_toggle);
	mu_test(camera.mode == CameraMode::Orbit && camera.target_pos == world.aircrafts[2].translation);
	mu_test(camera_viewed_aircraft(world, camera) == &world.aircrafts[2] && !camera_shows_hud(camera));
	_press(world, &Events::view_target_cycle);
	_press(world, &Events::view_target_cycle);
	mu_test(camera.view_target == -1 && camera.target_pos == world.aircrafts[0].translation && camera_shows_hud(camera));
	_press(world, &Events::view_target_cycle);
	_press(world, &Events::tower_cycle);
	mu_test(camera.mode == CameraMode::Tower && camera.target_pos == world.aircrafts[2].translation);
	mu_test(player_index(world) == 0); // still the one that keys control

	// it stays the same one when others go
	world.aircrafts[1].should_be_removed = true;
	sim_load(world);
	sys::camera_update(world);
	mu_test(camera.view_target == 1 && camera.target_pos == world.aircrafts[1].translation);
	_press(world, &Events::computer_cycle);
	mu_test(looks_from(1));

	// and if it goes itself, there is still another one
	for (int i = 0; i < 2; i++) {
		world.aircrafts[1].should_be_removed = true;
		sim_load(world);
		mu_test(camera.view_target == -1);
		sys::camera_update(world);
		mu_test(camera.mode == CameraMode::Orbit);
		_press(world, &Events::computer_cycle);
		mu_test(camera.mode == (i == 0 ? CameraMode::Computer : CameraMode::Orbit));
	}
}

TEST_SUITE(test_views_towers_and_ils) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	mu_test(camera.tower_viewpoints.size() == 1);
	_press(world, &Events::ils_cycle);
	mu_test(camera.mode == CameraMode::Orbit); // there is none

	_ils_add(world, {500, 0, 0});
	_ils_add(world, {600, 0, 0});
	const auto sees = [&](CameraMode mode, int index) {
		return camera.mode == mode && camera.camera_index == index && (index == -1 || camera.target_pos == plane.translation);
	};
	const auto cycle = [&](bool Events::* event, std::initializer_list<std::pair<CameraMode, int>> places) {
		for (const auto& [mode, index] : places) {
			_press(world, event);
			mu_test(sees(mode, index));
		}
	};
	cycle(&Events::tower_cycle, {{CameraMode::Tower, 0}, {CameraMode::ILS, 0}, {CameraMode::ILS, 1}, {CameraMode::Orbit, -1}});
	cycle(&Events::ils_cycle, {{CameraMode::ILS, 0}, {CameraMode::ILS, 1}, {CameraMode::Orbit, -1}, {CameraMode::ILS, 0}});
	mu_test(camera.position.x == 500 && camera.position.y < 0);
	world.events.cycle_backward = true;
	cycle(&Events::tower_cycle, {{CameraMode::Tower, 0}, {CameraMode::Orbit, -1}, {CameraMode::ILS, 1}});
	cycle(&Events::ils_cycle, {{CameraMode::ILS, 0}, {CameraMode::Orbit, -1}, {CameraMode::ILS, 1}});

	// the scenery is gone
	world.ground_objs.back().should_be_removed = true;
	sim_load(world);
	sys::camera_update(world);
	mu_test(camera.mode == CameraMode::Orbit);
}

TEST_SUITE(test_views_observer) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	_press(world, &Events::tower_cycle);
	const auto place = camera.position, front = camera.front;

	_press(world, &Events::observer_view);
	mu_test(camera.mode == CameraMode::Observer);
	mu_test(almost_equal(camera.position, place) && almost_equal(camera.front, front)); // begins where the last view was
	plane.translation.x += 500;
	sys::camera_update(world);
	mu_test(almost_equal(camera.front, front));

	const auto hold = [&](bool Events::* event, int frames) {
		world.events.*event = true;
		for (int i = 0; i < frames; i++) {
			sys::camera_update(world);
		}
		world.events.*event = false;
	};
	camera.front = {0, 0, 1};
	hold(&Events::observer_forward, 60);
	mu_test(camera.position.z > place.z + 20 && almost_equal(camera.position.x, place.x));
	const float reached = camera.position.z;
	sys::camera_update(world);
	mu_test(camera.position.z == reached);
	hold(&Events::observer_back, 60);
	mu_test(almost_equal(camera.position.z, place.z));

	hold(&Events::stick_right, 30);
	mu_test(camera.front.x > 0.3f && almost_equal(camera.front.y, 0));
	hold(&Events::stick_back, 30);
	mu_test(camera.front.y < -0.3f);
	world.events.elevator_axis = 1; // all the way back, and it doesn't turn over
	hold(&Events::observer_forward, 1000);
	mu_test(camera.front.y < -0.99f && std::isfinite(camera_calc_view(camera)[0][0]));

	// the stick of the aircraft is left alone
	world.events.aileron_axis = 1;
	plane.controls.aileron = plane.controls.elevator = 0;
	sys::_aircrafts_apply_user_controls(world);
	mu_test(plane.controls.aileron == 0 && plane.controls.elevator == 0);
	camera.mode = CameraMode::Orbit;
	sys::_aircrafts_apply_user_controls(world);
	mu_test(plane.controls.aileron != 0);
}

// whatever the user does, no camera gets into a hill
TEST_SUITE(test_views_stay_above_the_ground) {
	World world {};
	auto& plane = _views_world(world, 1);
	auto& camera = world.camera;
	world.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	world.scenery.should_be_loaded = true;
	sim_load(world);
	float highest = 0;
	glm::vec2 top {};
	for (int x = -2000; x <= 2000; x += 50) {
		for (int z = -2000; z <= 2000; z += 50) {
			const float y = scenery_surface_at(world.scenery, x, z).y;
			if (y < highest) {
				highest = y;
				top = {x, z};
			}
		}
	}
	mu_test(highest < -10);

	const glm::vec3 inside {top.x, highest + 5, top.y};
	camera.tower_viewpoints = {inside};
	_ils_add(world, inside);
	plane.excameras.resize(1);
	plane.excameras[0].inside = false;
	plane.weapons.counts[(int) WeaponKind::B500] = 1;
	world.projectiles.push_back(Projectile { .id = object_id_next(), .kind = WeaponKind::B500, .position = inside, .step_start = inside, .shooter = plane.id });
	for (int mode = 0; mode < (int) CameraMode::COUNT; mode++) {
		camera.mode = (CameraMode) mode;
		camera.camera_index = 0;
		camera.view_target = camera.mode == CameraMode::Computer ? 1 : -1;
		camera.position = inside;
		for (auto& aircraft : world.aircrafts) {
			aircraft.translation = inside;
			aircraft.velocity = {};
		}
		sys::camera_update(world);
		mu_test(camera.mode == (CameraMode) mode);
		const float ground = scenery_surface_at(world.scenery, camera.position.x, camera.position.z).y;
		mu_test(camera.position.y < ground);
		mu_test(std::isfinite(camera_calc_view(camera)[0][0]));
		mu_test(almost_equal(glm::length(camera.front), 1));
	}

	camera.aircraft = nullptr;
	camera.position = inside;
	sys::camera_update(world);
	mu_test(camera.position.y < highest);
}

TEST_SUITE(test_views_of_the_dat_file) {
	const auto dat = datmap_from_dat_file(fixture_path("aircraft/cameras.dat"));
	const auto cameras = datmap_get_excameras(dat);
	mu_test(cameras.size() == 4); // in the order of the file, the malformed one is skipped
	mu_test(cameras[0].name == "ZERO" && cameras[0].inside && cameras[0].has_hud);
	mu_test(cameras[1].name == "BACK SEAT" && cameras[1].inside && !cameras[1].has_hud);
	mu_test(cameras[2].name == "ALPHA" && !cameras[2].inside && cameras[2].has_hud);
	mu_test(cameras[3].name == "BAY" && !cameras[3].inside && !cameras[3].has_hud);

	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	plane.aircraft_template.dat = fixture_path("aircraft/cameras.dat");
	plane.should_be_loaded = true;
	sim_load(world);
	mu_test(almost_equal(plane.initial_zoom, 2.5f));

	// INITZOOM is for the cockpit, and the wheel begins there
	for (const bool sees_cockpit : {true, true, true, false, false}) {
		_press(world, &Events::cockpit_cycle);
		mu_test((camera_eye_in_cockpit(camera) != nullptr) == sees_cockpit);
		mu_test(almost_equal(camera_magnification(camera), sees_cockpit ? 2.5f : 1.0f));
	}
	_press(world, &Events::cockpit_cycle);
	mu_test(camera.mode == CameraMode::Cockpit);
	_press(world, &Events::zoom_in);
	mu_test(almost_equal(camera_magnification(camera), 2.75f));

	// eyes of others see the same cockpit
	_press(world, &Events::cockpit_cycle);
	sys::cached_matrices_recalc(world);
	sys::aircrafts_prepare_render(world);
	const auto& cockpit = world.canvas.meshes.list_cockpit;
	mu_test(cockpit.size() == 1 + plane.cockpit.parts.size() && world.canvas.meshes.list_regular.empty());
	const auto eye = cockpit.back().model * glm::vec4{0.5f, -1, 2, 1};
	mu_test(glm::length(glm::vec3(eye)) < 0.001f);

	// and look around
	world.events.look_right = true;
	sys::camera_update(world);
	mu_test(almost_equal(camera.front, glm::vec3{1, 0, 0}));
	world.text_overlay_list.clear();
}

// F4: whatever is fired is faster than a frame, so it's followed from the last step to this one as aircraft are
TEST_SUITE(test_views_weapon) {
	World world {};
	auto& plane = _views_world(world, 1);
	auto& camera = world.camera;
	const auto fire = [&](WeaponKind kind, ObjectId shooter, glm::vec3 position) {
		world.projectiles.push_back(Projectile {
			.id = object_id_next(), .kind = kind, .position = position, .velocity = {0, 0, 500}, .step_start = position, .shooter = shooter,
		});
		return world.projectiles.back().id;
	};
	const auto follows = [&](glm::vec3 position) {
		sys::camera_update(world);
		return almost_equal(camera.target_pos, position) && camera.position.z < position.z && camera.position.y < position.y
			&& glm::distance(camera.position, position) < 20;
	};

	// there is nothing of the player: rounds and flares don't count
	fire(WeaponKind::AIM9, world.aircrafts[1].id, {0, -2000, 0});
	fire(WeaponKind::GUN, plane.id, {0, -2000, 0});
	fire(WeaponKind::FLR, plane.id, {0, -2000, 0});
	_press(world, &Events::weapon_view);
	mu_test(camera.mode == CameraMode::Weapon && camera.target_pos == plane.translation && camera.position.z < plane.translation.z);

	fire(WeaponKind::AIM9, plane.id, {10, -1000, 500});
	mu_test(follows({10, -1000, 500}) && camera.velocity.z == 500);
	fire(WeaponKind::B500, plane.id, {20, -900, 0});
	mu_test(follows({10, -1000, 500})); // as long as it flies
	_press(world, &Events::weapon_view);
	mu_test(follows({20, -900, 0})); // now the last one

	// what it hit stays in the picture until there is something else to see
	world.projectiles.pop_back();
	world.projectiles.pop_back();
	const auto place = camera.position;
	plane.translation.z += 1000;
	mu_test(follows({20, -900, 0}) && camera.position == place && camera.velocity == glm::vec3(0, 0, 0));
	fire(WeaponKind::RKT, plane.id, {30, -800, 100});
	mu_test(follows({30, -800, 100}));

	// something that doesn't move
	world.projectiles.back().velocity = {};
	mu_test(follows({30, -800, 100}));

	// the explosion of a bomb is seen from outside
	world.projectiles.clear();
	fire(WeaponKind::B500, plane.id, {40, -700, 0});
	world.projectiles.back().blast_radius = 120;
	mu_test(follows({40, -700, 0}));
	world.projectiles.clear();
	for (int i = 0; i < 2; i++) {
		sys::camera_update(world);
		mu_test(camera.target_pos == glm::vec3(40, -700, 0) && almost_equal(glm::distance(camera.position, camera.target_pos), 60.0f));
	}
}

TEST_SUITE(test_views_sub_window) {
	World world {};
	auto& plane = _views_world(world, 2);
	auto& sub = world.sub_window;
	// false if the menu doesn't take it
	const auto key = [&](int digit) {
		const bool taken = menu_takes_digit(world, digit);
		if (taken) {
			world.events.menu_digit = digit;
			sub_window_menu_choose(world);
			mu_test(!world.events.menu_digit);
		}
		sys::camera_update(world);
		return taken;
	};

	mu_test(!key(1) && !sub.is_open && menu_shown(world).rows.empty()); // digits have other jobs
	_press(world, &Events::sub_window_menu);
	mu_test(sub.menu_is_open && !sub.is_open && menu_shown(world).title == "SUB-WINDOW" && menu_shown(world).rows.size() == 7);
	mu_test(key(9) && sub.menu_is_open && !sub.is_open);
	mu_test(key(3) && !sub.menu_is_open && sub.is_open);
	mu_test(sub.camera.mode == CameraMode::Computer && sub.camera.view_target == 1);
	mu_test(world.camera.mode == CameraMode::Orbit && world.camera.view_target == -1);
	mu_test(sub.camera.target_pos == plane.translation && sub.camera.position != world.camera.position);
	mu_test(!key(1));

	// once more is the next one
	_press(world, &Events::sub_window_menu);
	mu_test(key(3) && sub.camera.view_target == 2);

	// it follows the player, whatever happens to the others
	world.aircrafts[1].should_be_removed = true;
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);
	sys::camera_update(world);
	mu_test(sub.camera.aircraft == &world.aircrafts[0] && sub.camera.view_target == 1);
	mu_test(sub.camera.mode == CameraMode::Computer);

	// the keys of the big picture leave it alone
	_press(world, &Events::cockpit_cycle);
	mu_test(world.camera.mode == CameraMode::Cockpit && sub.camera.mode == CameraMode::Computer);

	_press(world, &Events::sub_window_menu);
	_press(world, &Events::sub_window_menu);
	mu_test(!sub.menu_is_open && sub.is_open);
	_press(world, &Events::sub_window_menu);
	mu_test(key(0) && !sub.menu_is_open && !sub.is_open);

	// without a player it has nothing to show
	_press(world, &Events::sub_window_menu);
	mu_test(key(2) && sub.camera.mode == CameraMode::Chase);
	world.camera.aircraft = nullptr;
	sys::camera_update(world);
	mu_test(!sub_window_is_shown(world));
	_press(world, &Events::sub_window_menu);
	mu_test(menu_shown(world).rows.empty() && !key(1));
}

// they share the number keys
TEST_SUITE(test_views_one_menu_at_a_time) {
	World world {};
	_views_world(world);
	const auto title = [&](bool Events::* event) {
		world.events.*event = true;
		sim_advance(world, SIM_DT);
		sys::camera_update(world);
		const int open = world.sub_window.menu_is_open + world.instruments.menu_is_open + (world.pilot_menu.page != PilotMenu::Page::CLOSED);
		mu_test(open == 1);
		return menu_shown(world).title;
	};
	for (int i = 0; i < 2; i++) { // from each to each other one
		mu_test(title(&Events::nav_menu) == "NAV1");
		mu_test(title(&Events::autopilot_menu) == "AUTOPILOT");
		mu_test(title(&Events::sub_window_menu) == "SUB-WINDOW");
		mu_test(title(&Events::radio_menu) == "RADIO: TO");
		mu_test(title(&Events::adf_menu) == "ADF");
		mu_test(title(&Events::sub_window_menu) == "SUB-WINDOW");
		mu_test(title(&Events::autopilot_menu) == "AUTOPILOT");
		mu_test(menu_takes_digit(world, 7) && menu_takes_digit(world, 0));
	}
	mu_test(title(&Events::nav_menu) == "NAV1");
	mu_test(!menu_takes_digit(world, 7) && !menu_takes_digit(world, 8) && menu_takes_digit(world, 9)); // they turn the OBS

	menus_close(world);
	mu_test(menu_shown(world).rows.empty() && !menu_takes_digit(world, 1));
}

// F1 after the cameras of the aircraft, as long as it has bombs
TEST_SUITE(test_views_bombing_aim) {
	World world {};
	auto& plane = _views_world(world);
	auto& camera = world.camera;
	const auto cycle = [&](int presses) {
		for (int i = 0; i < presses; i++) {
			_press(world, &Events::cockpit_cycle);
		}
		return camera.mode;
	};
	mu_test(cycle(2) == CameraMode::EXCAMERA && cycle(1) == CameraMode::Cockpit); // has none
	plane.weapons.counts[(int) WeaponKind::B500HD] = 4;
	mu_test(cycle(2) == CameraMode::Cockpit);
	plane.weapons.counts[(int) WeaponKind::B250] = 4;
	mu_test(cycle(2) == CameraMode::BombingAim);

	// 1000 m high at 100 m/s: a bit less than without air, sqrt(2 * 1000 / g) * 100
	const auto impact = camera.target_pos;
	mu_test(std::abs(impact.y) < 0.1f && impact.z > 1200 && impact.z < 1428);
	mu_test(almost_equal(impact.x, plane.translation.x) && camera.position.y > plane.translation.y);
	const auto ahead = camera_calc_view(camera) * glm::vec4{impact + glm::vec3{0, 0, 100}, 1};
	const auto aside = camera_calc_view(camera) * glm::vec4{impact + glm::vec3{100, 0, 0}, 1};
	mu_test(ahead.y > 1 && almost_equal(ahead.x, 0) && aside.x > 1); // the way of the aircraft is up
	mu_test(!camera_shows_hud(camera));
	sys::bomb_sight_prepare_render(world);
	mu_test(world.canvas.hud_geoms.list_lines.size() == 4);

	// straight down in a dive, and upside down
	for (const auto axis_angle : {glm::vec4{1, 0, 0, -90}, glm::vec4{0, 0, 1, 180}}) {
		plane.orientation = glm::angleAxis(glm::radians(axis_angle.w), glm::vec3{axis_angle});
		plane.velocity = plane.orientation * glm::vec3{0, 0, 100};
		sys::camera_update(world);
		mu_test(camera.mode == CameraMode::BombingAim && std::isfinite(camera_calc_view(camera)[0][0]));
	}

	// the last one is gone
	plane.weapons.counts[(int) WeaponKind::B250] = 0;
	sys::camera_update(world);
	mu_test(camera.mode == CameraMode::Cockpit);
	world.canvas.hud_geoms.list_lines.clear();
	sys::bomb_sight_prepare_render(world);
	mu_test(world.canvas.hud_geoms.list_lines.empty());
}

TEST_SUITE(test_views_of_an_aircraft_without_a_model) {
	World world {};
	fixture_world_init(world);
	world.headless = true;
	auto& plane = world.aircrafts[0];
	plane.aircraft_template.dnm = "";
	sim_load(world);
	mu_test(plane.model.meshes.empty());
	mu_test(plane.initial_aabb.min.x < plane.initial_aabb.max.x && plane.initial_aabb.max.x < 100);
	for (int mode = 0; mode <= (int) CameraMode::Observer; mode++) {
		world.camera.mode = (CameraMode) mode;
		sys::camera_update(world);
		mu_test(glm::length(world.camera.position - plane.translation) < 1e5f); // and not infinite
	}
}

// only the view from the cockpit, and nobody has to
TEST_SUITE_REALISTIC(test_views_shake_in_a_buffet) {
	World world {};
	auto& plane = _views_world(world);
	const auto shaken = [&](CameraMode mode, float buffet) { // degrees at most in a second
		world.camera.mode = mode;
		float most = 0;
		for (int i = 0; i < 60; i++) {
			world.sim.time += SIM_DT;
			plane.forces.buffet = 0;
			sys::camera_update(world);
			const auto calm = world.camera.target_pos - world.camera.position;
			plane.forces.buffet = buffet;
			sys::camera_update(world);
			most = std::max(most, glm::degrees(glm::length(world.camera.target_pos - world.camera.position - calm)));
		}
		return most;
	};
	const float all = shaken(CameraMode::Cockpit, 1), half = shaken(CameraMode::Cockpit, 0.5f);
	mu_test(all > 0.1f && all < 0.5f && half > 0.4f * all && half < 0.6f * all);
	mu_test(shaken(CameraMode::Cockpit, 0) == 0);
	for (const auto mode : {CameraMode::Chase, CameraMode::Orbit, CameraMode::EXCAMERA}) {
		mu_test(shaken(mode, 1) == 0);
	}

	// stands still when the time does
	world.camera.mode = CameraMode::Cockpit;
	plane.forces.buffet = 1;
	sys::camera_update(world);
	const auto target = world.camera.target_pos;
	sys::camera_update(world);
	mu_test(world.camera.target_pos == target);

	world.settings.buffet_shake = false;
	mu_test(shaken(CameraMode::Cockpit, 1) == 0);
}
