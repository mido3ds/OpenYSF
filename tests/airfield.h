#pragma once

#include "tests/fixtures.h"

// The airfield of tests/fixtures/pilots: a runway from z=-1600 to 1600 with an ILS for who comes from the south, a ridge 600 m
// high at x=16000, a road, a ship that sails north, and one aircraft that flies the route TEST_ROUTE.
inline void airfield_world_init(World& world, bool traffic = false) {
	fixture_world_init(world);
	assets_dir_set(OPENYSF_FIXTURES_DIR); // .dat files name others by their path in there
	const auto add = [&world](const char* name, const char* dat, const char* srf, const char* coll_srf) {
		auto& ground_obj_template = world.ground_obj_templates[name];
		ground_obj_template.short_name = name;
		ground_obj_template.dat = fixture_path(dat);
		ground_obj_template.main = fixture_path(srf);
		ground_obj_template.coll_srf = coll_srf[0] ? fixture_path(coll_srf) : mu::Str();
	};
	add("TEST_ILS", "pilots/ils.dat", "aircraft/tetra.srf", "");
	add("TEST_TRUCK", "pilots/truck.dat", "aircraft/tetra.srf", "");
	add("TEST_SHIP", "pilots/ship.dat", "crash/ship.srf", "crash/ship.srf");

	SceneryTemplate scenery_template;
	scenery_template.name = "TEST_AIRFIELD";
	scenery_template.fld = fixture_path("pilots/airfield.fld");
	scenery_template.stp = fixture_path("scenery/starts.stp");
	world.scenery = scenery_new(scenery_template);
	world.settings.traffic = traffic;
	sim_advance(world, SIM_DT);
}

// it flies there with the speed that its nose points to. heading: degrees, clockwise from north
inline void airfield_put_in_air(Aircraft& self, glm::vec3 position, float heading, float speed) {
	self.translation = position;
	self.orientation = glm::quat_cast(glm::mat3(transformation_matrix({}, {glm::radians(-heading), 0, 0})));
	self.velocity = aircraft_angles(self).front * speed;
	self.angular_velocity = {};
	self.step_start = {self.translation, self.velocity, self.orientation};
	self.controls.gear = self.controls.flap = {};
	self.controls.throttle = self.engine.speed_percent = 0.7f;
	self.controls.wheel_brake = false;
	self.forces.ground = {}; // of the step before
}

inline int airfield_add_plane(World& world, int iff, glm::vec3 position, float heading, float speed, const char* name = "TEST_PLANE") {
	aircraft_add(world, world.aircraft_templates[name]);
	const int index = world.aircrafts.size() - 1;
	sim_load(world);
	world.aircrafts[index].iff = iff;
	airfield_put_in_air(world.aircrafts[index], position, heading, speed);
	return index;
}

inline void airfield_load_gun(Aircraft& self, int rounds) {
	self.weapons.guns = {{0, 0, 3}};
	self.weapons.gun_interval = 0.075f;
	self.weapons.gun_power = 1;
	self.weapons.gun_rounds = rounds;
}
