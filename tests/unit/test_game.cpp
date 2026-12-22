#include <SDL.h>

#include "tests/test.h"
#include "src/world.h"

static void _game_init_headless(World& world) {
	SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
	world.headless = true;
	game_init(world);
}

TEST_SUITE(test_game_runs_and_draws) {
	TEST_NEEDS_ASSETS();
	World world {};
	_game_init_headless(world);
	mu_defer(game_free(world));

	mu_test(world.aircrafts.size() == 1);
	mu_test(world.aircrafts[0].model.meshes.size() > 0);
	mu_test(world.scenery.start_infos.size() > 0);

	world.events.throttle_increase = true; // CTLBRAKE of the file starts it without brakes
	for (int i = 0; i < 60; i++) {
		sim_advance(world, 1.0 / 30);
		render_frame(world);
		sys::aircrafts_update_audio(world);
	}
	mu_test(glm::length(world.aircrafts[0].velocity) > 0);
	mu_test(world.aircrafts[0].audio_playback_id != 0);

	// drawing alone doesn't move the world
	const auto pos = world.aircrafts[0].translation;
	const auto time = world.sim.time;
	render_frame(world);
	mu_test(world.aircrafts[0].translation == pos);
	mu_test(world.sim.time == time);
}

// github issue 29: cockpits are open meshes seen from inside, and culling that was left enabled after
// the cockpit or the HUD hid paint and propellers in the next frame
TEST_SUITE(test_game_no_face_culling) {
	TEST_NEEDS_ASSETS();
	World world {};
	_game_init_headless(world);
	mu_defer(game_free(world));

	render_frame(world);
	mu_test(glIsEnabled(GL_CULL_FACE) == GL_FALSE);

	world.events.cockpit_cycle = true;
	render_frame(world);
	mu_test(world.camera.mode == CameraMode::Cockpit);
	mu_test(glIsEnabled(GL_CULL_FACE) == GL_FALSE);

	// also if something else enables it
	glEnable(GL_CULL_FACE);
	render_frame(world);
	mu_test(glIsEnabled(GL_CULL_FACE) == GL_FALSE);
}
