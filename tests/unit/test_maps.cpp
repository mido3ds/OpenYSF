// maps/ of the repository. Without YSFLIGHT files its buildings and ILS are missing, the land and the runways aren't.
#include "tests/fixtures.h"

TEST_SUITE(test_maps_are_found) {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	SDL_setenv_unsafe("OPENYSF_MAPS_DIR", fixture_path("maps").c_str(), 1);
	World world {};
	sys::scenery_init(world);
	SDL_unsetenv_unsafe("OPENYSF_MAPS_DIR");

	mu_test(world.scenery_templates.at("TEST_MAP").fld == fixture_path("maps/scenery/map.fld"));
	mu_test(world.scenery_templates.at("TEST_MAP").stp == fixture_path("maps/scenery/map.stp"));
	mu_test(world.scenery_templates.at("TEST_FIELD").fld == fixture_path("scenery/field.fld")); // the one of the user wins
}

static void _nice_load(World& world) {
	fixture_world_init(world);
	world.scenery = scenery_new(scenery_templates_from_dir(maps_dir() + "/scenery").at("NICE"));
	sim_load(world);
}

// see Projection of tools/make_map.py
static glm::vec2 _place(double lat, double lon) {
	lat = glm::radians(lat);
	lon = glm::radians(lon - 7.25);
	return {6371000 * std::atanh(std::cos(lat) * std::sin(lon)), 6371000 * (std::atan2(std::tan(lat), std::cos(lon)) - glm::radians(44.015))};
}

TEST_SUITE(test_maps_nice_runways) {
	World world {};
	_nice_load(world);

	// both ends by OurAirports, whose length of a runway is up to 160 m less than from one to the other
	const struct { const char* name; double lat[2], lon[2]; float width, height; } RUNWAYS[] {
		{"NICE04L-22R",      {43.651798, 43.669498}, {7.20404, 7.22851},   45, 0},
		{"NICE04R-22L",      {43.646702, 43.665600}, {7.20249, 7.22844},   45, 0},
		{"CANNES17-35",      {43.554501, 43.540298}, {6.95042, 6.95294},   45, 0},
		{"CANNES04-22",      {43.543900, 43.548103}, {6.95411, 6.959872},  18, 0},
		{"LEVALDIGI03-21",   {44.539600, 44.555599}, {7.61619, 7.63045},   45, 378.6},
	};
	for (const auto& runway : RUNWAYS) {
		const auto from = _place(runway.lat[0], runway.lon[0]), to = _place(runway.lat[1], runway.lon[1]);
		const auto along = glm::normalize(to - from), across = glm::vec2{along.y, -along.x};
		fmt::print(stderr, "{} {:.0f} m\n", runway.name, glm::distance(from, to));
		for (float z = 80; z < glm::distance(from, to) - 80; z += 25) {
			for (const float side : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
				const auto at = from + along * z + across * (side * (runway.width / 2 - 4));
				const auto surface = scenery_surface_at(world.scenery, at.x, at.y);
				mu_test(std::abs(-surface.y - runway.height) < 0.05f && surface.normal.y < -0.9999f);
				mu_test(surface.area == AreaKind::LAND && surface.region == FieldID::RUNWAY);
			}
			for (const float side : {-1.0f, 1.0f}) { // who leaves it doesn't fall
				const auto at = from + along * z + across * (side * (runway.width / 2 + 30));
				mu_test(std::abs(-scenery_surface_at(world.scenery, at.x, at.y).y - runway.height) < 0.05f);
			}
		}
	}
}

TEST_SUITE(test_maps_nice_land) {
	World world {};
	_nice_load(world);
	const auto at = [&](double lat, double lon) {
		const auto place = _place(lat, lon);
		return scenery_surface_at(world.scenery, place.x, place.y);
	};

	mu_test(at(43.62, 7.27).area == AreaKind::WATER);  // Baie des Anges
	mu_test(at(43.695, 7.32).area == AreaKind::WATER); // bay of Villefranche
	mu_test(at(43.532, 7.04).area == AreaKind::WATER); // between Cannes and its islands
	mu_test(at(43.40, 7.50).area == AreaKind::WATER);
	mu_test(at(43.688, 7.333).area == AreaKind::LAND); // Cap Ferrat
	mu_test(at(43.556, 7.13).area == AreaKind::LAND);  // Cap d'Antibes
	mu_test(at(43.519, 7.045).area == AreaKind::LAND); // Sainte-Marguerite
	mu_test(at(43.70, 7.25).area == AreaKind::LAND);
	mu_test(at(45.30, 7.25).area == AreaKind::LAND);   // it goes on behind the end of the map

	float highest = 0;
	for (double lat = 44.165; lat < 44.19; lat += 0.001) {
		for (double lon = 7.295; lon < 7.325; lon += 0.001) {
			highest = std::max(highest, -at(lat, lon).y);
		}
	}
	fmt::print(stderr, "Argentera {:.0f} m, valley of the Vesubie {:.0f} m, plain at Cuneo {:.0f} m\n", highest, -at(43.98, 7.3153).y, -at(44.50, 7.55).y);
	mu_test(std::abs(highest - 3297) < 150);
	mu_test(std::abs(-at(43.98, 7.3153).y - 457) < 150);
	mu_test(std::abs(-at(44.50, 7.55).y - 450) < 50);
}

TEST_SUITE_TWICE(test_maps_nice_starts) {
	World world {};
	_nice_load(world);
	int on_ground = 0;
	for (const auto& start : world.scenery.start_infos) {
		const auto ground = scenery_surface_at(world.scenery, start.position.x, start.position.z);
		if (start.speed > 0) {
			mu_test(ground.y - start.position.y > 100);
			continue;
		}
		on_ground++;
		mu_test(ground.region == FieldID::RUNWAY && ground.y - start.position.y < 1.1f);

		auto& self = world.aircrafts[0];
		aircraft_set_start(self, start);
		sim_advance(world, 2);
		mu_test(aircraft_on_ground(self) && glm::distance(self.translation, start.position) < 5);
		self.controls.throttle = 1;
		self.controls.wheel_brake = false;
		for (int i = 0; i < 60 * 10; i++) {
			fixture_hold_pedals(self);
			sim_advance(world, SIM_DT);
		}
		mu_test(glm::distance(self.translation, start.position) > 50 && self.damage.taken == 0);
	}
	mu_test(on_ground == 10);
}
