#pragma once

#include "src/world.h"

inline mu::Str fixture_path(mu::StrView relative) {
	return mu::str_format("{}/{}", OPENYSF_FIXTURES_DIR, relative);
}

// A World that simulates one plane, one field and one ground object of tests/fixtures.
// Needs no YSFLIGHT files, window or sound.
inline void fixture_world_init(World& world) {
	signal_listen(world.signals.scenery_loaded); // aircrafts
	signal_listen(world.signals.scenery_loaded); // ground objects

	world.ground_obj_templates["TEST_TANK"] = GroundObjTemplate {
		.short_name = "TEST_TANK",
		.dat = fixture_path("tank.dat"),
		.main = fixture_path("tetra.srf"),
	};

	auto& scenery_template = world.scenery_templates["TEST_FIELD"];
	scenery_template.name = "TEST_FIELD";
	scenery_template.fld = fixture_path("field.fld");
	scenery_template.stp = fixture_path("starts.stp");
	world.scenery = scenery_new(scenery_template);

	auto& aircraft_template = world.aircraft_templates["TEST_PLANE"];
	aircraft_template.short_name = "TEST_PLANE";
	aircraft_template.dat = fixture_path("plane.dat");
	aircraft_template.dnm = fixture_path("plane.dnm");
	aircraft_template.cockpit = fixture_path("tetra.srf");
	world.aircrafts.push_back(aircraft_new(aircraft_template));
	world.camera.aircraft = &world.aircrafts[0];
}
