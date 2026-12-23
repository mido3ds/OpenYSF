#pragma once

#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

// What the tests of weapons share: fighters, bombers and guns of tests/fixtures/weapons, in a world without anything else.

inline World& weapons_world_init(World& world) {
	fixture_world_init(world);
	sim_load(world);
	world.aircrafts.clear();
	world.ground_objs.clear();
	world.camera.aircraft = nullptr;
	return world;
}

// file: of tests/fixtures/weapons
inline Aircraft& weapons_add(World& world, mu::StrView file, glm::vec3 position, int iff = 0, float speed = 200, float heading_degrees = 0) {
	AircraftTemplate aircraft_template {
		.short_name = mu::Str(file),
		.dat = fixture_path(mu::str_format("weapons/{}", file)),
		.dnm = fixture_path("aircraft/plane.dnm"),
		.collision = fixture_path("crash/body.srf"),
		.cockpit = fixture_path("aircraft/tetra.srf"),
	};
	auto& self = aircraft_add(world, aircraft_template);
	aircraft_set_start(self, StartInfo {
		.position = position, .attitude = {-glm::radians(heading_degrees), 0, 0}, .speed = speed, .throttle = 0.5f,
		.landing_gear_is_out = false, .iff = iff,
	});
	const auto orientation = self.orientation;
	sim_load(world);
	world.aircrafts.back().orientation = orientation; // the nose isn't above the path of flight, see weapons_run()
	return world.aircrafts.back();
}

inline GroundObj& weapons_add_ground(World& world, mu::StrView file, glm::vec3 position, int iff = 0) {
	world.ground_objs.push_back(ground_obj_new(GroundObjTemplate {
		.short_name = mu::Str(file),
		.dat = fixture_path(mu::str_format("weapons/{}", file)),
		.main = fixture_path("weapons/aaa.dnm"),
	}, transformation_matrix(position, {})));
	world.ground_objs.back().spawn.iff = iff;
	sim_load(world);
	return world.ground_objs.back();
}

// Simulate, but all aircraft fly straight on as if nothing pulled them.
template<typename Function>
inline void weapons_run(World& world, float seconds, Function every_step) {
	for (int i = 0; i < std::round(seconds / SIM_DT); i++) {
		for (auto& aircraft : world.aircrafts) {
			if (!aircraft.damage.destroyed) {
				const auto front = aircraft_angles(aircraft).front;
				aircraft.velocity = front * glm::length(aircraft.velocity);
				aircraft.angular_velocity = {};
			}
		}
		every_step();
		struct Pose { ObjectId id; glm::vec3 translation, velocity; glm::quat orientation; };
		mu::Vec<Pose> before;
		for (const auto& aircraft : world.aircrafts) {
			before.push_back({aircraft.id, aircraft.translation, aircraft.velocity, aircraft.orientation});
		}
		sim_advance(world, SIM_DT);
		for (const auto& pose : before) { // by id, some may be gone now
			const int j = world_find_aircraft(world, pose.id);
			if (j != -1 && !world.aircrafts[j].damage.destroyed) {
				auto& aircraft = world.aircrafts[j];
				aircraft.translation = pose.translation + pose.velocity * (float) SIM_DT;
				aircraft.velocity = pose.velocity;
				aircraft.orientation = pose.orientation;
			}
		}
	}
}

inline void weapons_run(World& world, float seconds) {
	weapons_run(world, seconds, [] {});
}

inline int weapons_count(const Aircraft& self, WeaponKind kind) {
	return self.weapons.counts[(int) kind];
}

inline int weapons_projectiles(const World& world, WeaponKind kind) {
	int count = 0;
	for (const auto& projectile : world.projectiles) {
		count += projectile.kind == kind;
	}
	return count;
}
