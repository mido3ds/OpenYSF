#include "world.h"

// AOB of the scenery
static void _traffic_spawn(World& world) {
	for (const Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
		for (const auto& spawn : field->aircraft_spawns) {
			const auto it = world.aircraft_templates.find(spawn.name);
			if (it == world.aircraft_templates.end()) {
				mu::log_warning("'{}' has traffic of '{}', which isn't there, ignore it", world.scenery.scenery_template.name, spawn.name);
				continue;
			}
			auto& aircraft = aircraft_add(world, it->second);
			aircraft.is_traffic = true;
			aircraft.iff = spawn.iff;
			aircraft.tag = spawn.tag;

			const auto m = field->transformation * transformation_matrix(spawn.pos, spawn.rotation);
			aircraft_set_start(aircraft, {
				.position = glm::vec3(m[3]), .speed = spawn.speed, .throttle = spawn.speed > 0 ? 0.7f : 0.0f,
				// what stands on the ground needs wheels, whatever the file says
				.landing_gear_is_out = spawn.landing_gear_is_out || spawn.speed == 0,
			});
			aircraft.orientation = glm::quat_cast(glm::mat3(m));
			aircraft.velocity = aircraft_angles(aircraft).front * spawn.speed;
			aircraft.step_start = {aircraft.translation, aircraft.velocity, aircraft.orientation};
			aircraft_load(aircraft, world.is_realistic);
			float capacity = aircraft.mass.fuel;
			datmap_get_floats(aircraft.dat, "WEIGFUEL", {&capacity});
			aircraft.mass.fuel = capacity * clamp(spawn.fuel, 0.0f, 1.0f);

			auto task = PilotTask::NONE; // the others stay parked
			if (spawn.action == "FLYAIRROUTE") {
				task = PilotTask::ROUTE;
			} else if (spawn.action == "CIRCLE") {
				task = PilotTask::CIRCLE;
			}
			aircraft.pilot = pilot_new({.task = task, .name = spawn.air_route});
			aircraft.pilot.ignores_radio = true;
			aircraft.pilot.returns_to_base = false; // it flies forever, see below
		}
	}
}

namespace sys {

	void airports_load(World& world) {
		DEF_SYSTEM

		if (!world.airports.should_be_loaded) {
			return;
		}
		world.airports = airports_from_scenery(world);

		for (auto& aircraft : world.aircrafts) {
			if (aircraft.is_traffic) {
				aircraft.should_be_removed = true;
			}
		}
		const bool practices = world.mode.should_be_placed && world.mode.settings.kind == ModeKind::LANDING; // nobody shall be in the way
		if (world.settings.traffic && !practices && (!world.mission.is_running || world.mission.data.has_scenery_traffic)) {
			_traffic_spawn(world);
		}
	}

} // namespace sys
