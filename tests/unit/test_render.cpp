#include "tests/fixtures.h"
#include "tests/test.h"

// these only fill the lists of the canvas, so need no window

static const canvas::hud::Text& _hud_text(const World& world, mu::StrView word) {
	for (const auto& text : world.canvas.text.list_hud) {
		if (text.text == word || mu::StrView(text.text).starts_with(mu::str_format("{} ", word))) {
			return text;
		}
	}
	mu::panic("no '{}' in the HUD", word);
}

TEST_SUITE(test_render_cockpit_of_the_player_only) {
	World world {};
	fixture_world_init(world);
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

TEST_SUITE(test_render_hud) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& plane = world.aircrafts[0];
	const auto center = world.settings.hud.heading.position;

	sys::hud_prepare_render(world);
	mu_test(_hud_text(world, "ALT").text == "ALT 3.28 ft"); // it stands 1 m high, as `state` says too
	mu_test(_hud_text(world, "N").p.y > center.y); // to the north, y is up
	mu_test(_hud_text(world, "S").p.y < center.y);
	mu_test(_hud_text(world, "E").p.x > center.x);
	mu_test(_hud_text(world, "W").p.x < center.x);

	// east
	plane.orientation = glm::quat_cast(transformation_matrix({}, {-RADIANS_MAX/4, 0, 0}));
	world.canvas.text.list_hud.clear();
	sys::hud_prepare_render(world);
	mu_test(_hud_text(world, "090").p.y < center.y);
	mu_test(_hud_text(world, "E").p.y > center.y);
	mu_test(_hud_text(world, "N").p.x < center.x);
}

// in pixels, whatever the shape of the window
TEST_SUITE(test_render_hud_angles) {
	for (const float aspect : {1.0f, 1.6f, 2.0f, 0.7f}) {
		World world {};
		fixture_world_init(world);
		sim_advance(world, SIM_DT);
		world.projection.aspect = aspect;
		world.aircrafts[0].orientation = glm::angleAxis(glm::radians(60.0f), glm::vec3{0, 0, 1}); // right wing down
		sys::hud_prepare_render(world);

		const auto& adi = world.settings.hud.adi;
		const auto pixels = [&](glm::vec2 p) { return p * glm::vec2{aspect, 1}; };
		int horizons = 0;
		for (const auto& line : world.canvas.hud_geoms.list_lines) {
			const auto along = pixels(line.p1 - line.p0);
			const bool through_center = glm::distance((line.p0 + line.p1) / 2.0f, adi.position) < 0.001f;
			if (through_center && glm::length(along) > 1.8f * adi.radius * aspect) {
				horizons++;
				mu_test(std::abs(glm::degrees(std::atan2(along.y, along.x)) - 60) < 0.1f);
				mu_test(glm::length(along) < 2 * adi.radius * aspect);
			}
		}
		mu_test(horizons == 1);

		// all marks of the compass end at its circle
		const auto& compass = world.settings.hud.heading;
		int marks = 0;
		for (const auto& line : world.canvas.hud_geoms.list_lines) {
			marks += std::abs(glm::length(pixels(line.p1 - compass.position)) - compass.radius * aspect) < 0.0001f;
		}
		mu_test(marks == 36);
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
