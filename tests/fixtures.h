#pragma once

#include "src/world.h"
#include "tests/test.h"

inline mu::Str fixture_path(mu::StrView relative) {
	return mu::str_format("{}/{}", OPENYSF_FIXTURES_DIR, relative);
}

// A GPU that draws to pictures, also on a computer without a display. Closed by the end of the process
inline bool fixture_gpu_init() {
	return (SDL_Init(SDL_INIT_VIDEO) || (SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen") && SDL_Init(SDL_INIT_VIDEO))) && gpu_init(nullptr).empty();
}

// A World that simulates one plane, one field and one ground object of tests/fixtures.
// Needs no YSFLIGHT files, window or sound.
inline void fixture_world_init(World& world) {
	world.settings.realistic_flight = test_is_realistic;
	signal_listen(world.signals.scenery_loaded); // aircrafts
	signal_listen(world.signals.scenery_loaded); // ground objects

	world.ground_obj_templates["TEST_TANK"] = GroundObjTemplate {
		.short_name = "TEST_TANK",
		.dat = fixture_path("ground/tank.dat"),
		.main = fixture_path("aircraft/tetra.srf"),
	};

	auto& scenery_template = world.scenery_templates["TEST_FIELD"];
	scenery_template.name = "TEST_FIELD";
	scenery_template.fld = fixture_path("scenery/field.fld");
	scenery_template.stp = fixture_path("scenery/starts.stp");
	world.scenery = scenery_new(scenery_template);

	auto& aircraft_template = world.aircraft_templates["TEST_PLANE"];
	aircraft_template.short_name = "TEST_PLANE";
	aircraft_template.dat = fixture_path("aircraft/plane.dat");
	aircraft_template.dnm = fixture_path("aircraft/plane.dnm");
	aircraft_template.cockpit = fixture_path("aircraft/tetra.srf");
	world.aircrafts.push_back(aircraft_new(aircraft_template));
	world.camera.aircraft = &world.aircrafts[0];
}

// The pedals of a pilot who wants to fly straight on, against the pull of the propeller. Without a realistic flight there is none.
inline void fixture_hold_pedals(Aircraft& self) {
	self.controls.rudder = clamp(-self.forces.propeller_pull, -1.0f, 1.0f);
}
