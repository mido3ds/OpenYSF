#include <SDL3/SDL.h>

#include "tests/test.h"
#include "src/world.h"

static void _game_init_headless(World& world) {
	SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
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
		sys::sounds_update(world);
	}
	mu_test(glm::length(world.aircrafts[0].velocity) > 0);
	mu_test(world.aircrafts[0].has_propellers);
	bool engine_is_heard = false;
	for (int i = 0; i < 10; i++) {
		engine_is_heard = engine_is_heard || audio_device_is_playing(world.audio_device, world.audio_buffers.at(mu::str_format("prop{}", i)));
	}
	mu_test(engine_is_heard);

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
