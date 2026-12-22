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
