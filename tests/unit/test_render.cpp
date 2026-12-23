#include <algorithm>

#include "src/hud.h"
#include "tests/fixtures.h"
#include "tests/test.h"

// these only fill the lists of the canvas, so need no window

// where the HUD has it, -1 to 1
static glm::vec2 _hud_text(const World& world, mu::StrView word) {
	for (const auto& text : world.canvas.hud_geoms.list_texts) {
		if (text.text == word) {
			return text.p * 2.0f - 1.0f;
		}
	}
	mu::panic("no '{}' in the HUD", word);
}

static void _draw_hud(World& world) {
	auto& geoms = world.canvas.hud_geoms;
	geoms.list_texts.clear();
	geoms.list_lines.clear();
	world.canvas.text.list_hud.clear();
	sys::camera_update(world);
	sys::cached_matrices_recalc(world);
	sys::hud_prepare_render(world);
}

TEST_SUITE(test_render_cockpit_of_the_player_only) {
	World world {};
	fixture_world_init(world);
	world.headless = true; // draws aircraft where they are, not on the way from the last step
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);

	const auto& meshes = world.canvas.meshes;
	sys::camera_update(world); // what the camera doesn't see isn't drawn
	sys::cached_matrices_recalc(world);
	sys::aircrafts_prepare_render(world);
	mu_test(meshes.list_cockpit.empty());
	mu_test(meshes.list_regular.size() == 3 * 2); // body and gear of each

	world.canvas.meshes.list_regular.clear();
	world.camera.mode = CameraMode::Cockpit;
	world.aircrafts[0].cockpit_pos = {1, -2, 3};
	world.aircrafts[1].translation = world.aircrafts[0].translation + glm::vec3{0, 0, 50};
	sys::camera_update(world);
	sys::cached_matrices_recalc(world);
	sys::aircrafts_prepare_render(world);
	mu_test(meshes.list_cockpit.size() == 1);
	const auto eye = glm::inverse(world.mats.projection_rotation) * meshes.list_cockpit[0].projection_view_model * glm::vec4{1, -2, 3, 1};
	mu_test(glm::length(glm::vec3(eye)) < 0.001f); // COCKPITP of the cockpit is where the camera is
	mu_test(meshes.list_regular.size() == 2 * 2); // the others

	// COCKPITA and SCRNCNTR
	auto& plane = world.aircrafts[0];
	const auto place_in_picture = [&](glm::vec3 seen_from_eye) {
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);
		const auto clip = canvas_projection_view_model(world, glm::mat4{1}) * glm::vec4{world.camera.position + seen_from_eye, 1};
		return glm::vec2(clip) / clip.w;
	};
	mu_test(almost_equal(place_in_picture({0, 0, 100}), glm::vec2{0, 0}));
	plane.screen_center = {0, 0.5f};
	mu_test(almost_equal(place_in_picture({0, 0, 100}), glm::vec2{0, 0.5f})); // more to see below
	plane.cockpit_angles = {0, -0.05f, 0}; // looks down
	mu_test(place_in_picture({0, 0, 100}).y > 0.6f);
	mu_test(almost_equal(place_in_picture({0, 100 * tanf(0.05f), 100}), glm::vec2{0, 0.5f}));
	world.camera.mode = CameraMode::Orbit;
	sys::cached_matrices_recalc(world);
	mu_test(world.projection.center == glm::vec2(0, 0));
	world.text_overlay_list.clear();
}

// view.dat: COCKPITA is to the left and down, SCRNCNTR to the right and up
TEST_SUITE(test_render_view_of_the_dat_file) {
	World world {};
	fixture_world_init(world);
	world.headless = true;
	auto& plane = world.aircrafts[0];
	plane.aircraft_template.dat = fixture_path("aircraft/view.dat");
	sim_load(world);
	mu_test(almost_equal(plane.cockpit_pos, glm::vec3{1, -2, 3}));
	plane.orientation = {1, 0, 0, 0};

	world.camera.mode = CameraMode::Cockpit;
	sys::camera_update(world);
	sys::cached_matrices_recalc(world);
	const float left = glm::radians(10.0f), down = glm::radians(20.0f);
	const glm::vec3 direction {-std::sin(left) * std::cos(down), std::sin(down), std::cos(left) * std::cos(down)};
	mu_test(almost_equal(world.camera.front, direction));
	const auto clip = canvas_projection_view_model(world, glm::mat4{1}) * glm::vec4{world.camera.position + 100.0f * direction, 1};
	mu_test(almost_equal(glm::vec2(clip) / clip.w, glm::vec2{0.1f, 0.5f}));
}

// cameras that can't come nearer make the picture bigger, each remembers how much
TEST_SUITE(test_render_zoom) {
	World world {};
	fixture_world_init(world);
	world.headless = true;
	sim_load(world);
	auto& camera = world.camera;
	mu_test(!camera.tower_viewpoints.empty() && !world.aircrafts[0].excameras.empty());

	const auto zoom = [&](CameraMode mode, bool Events::* event, int times) { // of the height of what is far away
		camera.mode = mode;
		camera.camera_index = 0;
		for (int i = 0; i < times; i++) {
			world.events.*event = true;
			sys::camera_update(world);
		}
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);
		return world.mats.projection[1][1] * std::tan(world.projection.fovy / 2);
	};
	for (const auto mode : {CameraMode::Cockpit, CameraMode::EXCAMERA, CameraMode::Tower}) {
		mu_test(almost_equal(zoom(mode, &Events::zoom_in, 0), 1));
		mu_test(std::abs(zoom(mode, &Events::zoom_in, 20) - std::pow(1.1f, 20.0f)) < 0.01f);
		mu_test(almost_equal(zoom(mode, &Events::zoom_out, 20), 1));
		mu_test(zoom(mode, &Events::zoom_in, 500) < 100);
		mu_test(zoom(mode, &Events::zoom_out, 500) > 0.1f);
	}
	const float distance = camera.zoom_multiplier;
	mu_test(almost_equal(zoom(CameraMode::Orbit, &Events::zoom_in, 5), 1));
	mu_test(camera.zoom_multiplier < distance);
}

TEST_SUITE(test_render_camera_stays_above_the_ground) {
	World world {};
	fixture_world_init(world);
	world.headless = true;
	sim_advance(world, SIM_DT);
	auto& camera = world.camera;
	for (const float altitude : {1.0f, 1000.0f}) {
		world.aircrafts[0].translation.y = -altitude;
		camera.yaw = glm::radians(-80.0f); // from below
		sys::camera_update(world);
		mu_test(altitude == 1 ? camera.position.y < 0 : camera.position.y > -altitude + 5);
		mu_test(std::isfinite(camera_calc_view(camera)[0][0]));
	}
}

TEST_SUITE(test_render_hud) {
	World world {};
	fixture_world_init(world);
	world.headless = true;
	world.camera.mode = CameraMode::Cockpit;
	sim_advance(world, SIM_DT);
	auto& plane = world.aircrafts[0];
	const glm::vec2 center {0, -0.72f}; // of the compass

	_draw_hud(world);
	const auto shown_at = [&](mu::StrView word, float side) { // tapes are left and right, the compass has a 3 too
		const auto& texts = world.canvas.hud_geoms.list_texts;
		return std::any_of(texts.begin(), texts.end(), [&](const auto& text) { return text.text == word && (text.p.x * 2 - 1) * side > 0.4f; });
	};
	mu_test(shown_at("3", 1) && shown_at("0", -1)); // it stands 1 m high, as `state` says too
	mu_test(_hud_text(world, "N").y > center.y); // to the north, y is up
	mu_test(_hud_text(world, "S").y < center.y);
	mu_test(_hud_text(world, "E").x > center.x);
	mu_test(_hud_text(world, "W").x < center.x);

	// east
	plane.orientation = glm::quat_cast(transformation_matrix({}, {-RADIANS_MAX/4, 0, 0}));
	_draw_hud(world);
	mu_test(_hud_text(world, "090").y > center.y); // on top of the compass
	mu_test(_hud_text(world, "E").y > center.y);
	mu_test(_hud_text(world, "N").x < center.x);
}

// in pixels, whatever the shape of the window
TEST_SUITE(test_render_hud_angles) {
	for (const float aspect : {1.0f, 1.6f, 2.0f, 0.7f}) {
		World world {};
		fixture_world_init(world);
		world.headless = true;
		world.camera.mode = CameraMode::Cockpit;
		sim_advance(world, SIM_DT);
		world.projection.aspect = aspect;
		world.aircrafts[0].orientation = glm::angleAxis(glm::radians(60.0f), glm::vec3{0, 0, 1}); // right wing down
		_draw_hud(world);

		// the horizon has a gap in the middle
		const auto pixels = [&](glm::vec2 p) { return (p * 2.0f - 1.0f) * glm::vec2{aspect, 1}; };
		int horizons = 0;
		for (const auto& line : world.canvas.hud_geoms.list_lines) {
			const auto a = pixels(line.p0), b = pixels(line.p1), along = b - a;
			const bool through_center = std::abs(a.x * b.y - a.y * b.x) < 0.0001f;
			if (through_center && glm::length(along) > 0.1f) {
				horizons++;
				const float degrees = glm::degrees(std::atan2(along.y, along.x));
				mu_test(std::abs(degrees - 60) < 0.1f || std::abs(degrees + 120) < 0.1f);
			}
		}
		mu_test(horizons == 2);

		// all marks of the compass end at its circle, the whole layout gets smaller in a narrow picture
		const float scale = std::min(aspect / 1.27f, 1.0f);
		int marks = 0;
		for (const auto& line : world.canvas.hud_geoms.list_lines) {
			const float from = glm::distance(pixels(line.p0), glm::vec2{0, -0.72f} * scale), to = glm::distance(pixels(line.p1), glm::vec2{0, -0.72f} * scale);
			marks += std::abs(from - 0.2f * scale) < 0.0001f && to < 0.95f * from; // the others are the circle
		}
		mu_test(marks == 36);
	}
}

TEST_SUITE(test_render_damage_is_shown) {
	World world {};
	fixture_world_init(world);
	world.camera.mode = CameraMode::Cockpit;
	sim_advance(world, SIM_DT);
	const auto draw = [&] {
		_draw_hud(world);
		sys::input_prepare_render(world);
	};
	const auto shown = [&](mu::StrView start) {
		const auto starts = [&](const auto& text) { return mu::StrView(text.text).starts_with(start); };
		const auto& texts = world.canvas.text.list_hud;
		const auto& hud_texts = world.canvas.hud_geoms.list_texts;
		return std::any_of(texts.begin(), texts.end(), starts) || std::any_of(hud_texts.begin(), hud_texts.end(), starts);
	};
	draw();
	mu_test(!shown("DMG") && !shown("DESTROYED") && !shown("Press Enter"));
	aircraft_damage(world, 0, 4, DamageCause::HARD_LANDING, {});
	draw();
	mu_test(shown("DMG 40% hard landing") && !shown("DESTROYED"));
	aircraft_damage(world, 0, 6, DamageCause::WEAPON, {});
	draw();
	mu_test(shown("DMG 100% weapon") && shown("DESTROYED: weapon") && shown("Press Enter"));

	// also where the HUD isn't, the game begins outside of the aircraft
	for (int mode = 0; mode < (int) CameraMode::COUNT; mode++) {
		world.camera.mode = (CameraMode) mode;
		mu_test(mode == (int) CameraMode::Cockpit || !hud_shown(world).hud);
		draw();
		mu_test(shown("DMG 100% weapon") && shown("DESTROYED: weapon"));
	}
}

// eyes of the original aircraft are inside of their cockpits
TEST_SUITE(test_render_original_cockpits) {
	TEST_NEEDS_ASSETS();

	int count = 0;
	for (const auto& [name, tmpl] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		if (tmpl.cockpit.empty()) {
			continue;
		}
		const auto cockpit = tmpl.cockpit.ends_with(".srf") ? model_from_srf_file(tmpl.cockpit) : model_from_dnm_file(tmpl.cockpit);
		glm::vec3 eye {0, 0, 0};
		datmap_get_floats(datmap_from_dat_file(tmpl.dat), "COCKPITP", {&eye.x, &eye.y, &eye.z});
		eye.y = -eye.y;
		const auto box = aabb_from_meshes(cockpit.meshes);
		if (glm::any(glm::greaterThan(box.min, box.max))) {
			continue; // cessna172_cockpit.srf has nothing in it
		}
		const bool inside = glm::all(glm::lessThanEqual(box.min, eye)) && glm::all(glm::lessThanEqual(eye, box.max));
		if (!inside) {
			fmt::print(stderr, "{}: eye {}, cockpit from {} to {}\n", name, eye, box.min, box.max);
		}
		mu_test(inside);
		count++;
	}
	mu_test(count > 50);
}
