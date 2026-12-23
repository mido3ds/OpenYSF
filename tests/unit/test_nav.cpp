#include "tests/fixtures.h"
#include "tests/test.h"

// Radio navigation. Heights of the world are negative, z is north and x is east.

static bool _near(float a, float b, float tolerance = 0.01f) {
	return std::abs(a - b) <= tolerance;
}

static float _degrees(float radians) {
	return glm::degrees(radians);
}

TEST_SUITE(test_nav_angles) {
	mu_test(_near(_degrees(nav_bearing({}, {0, 0, 5})), 0));
	mu_test(_near(_degrees(nav_bearing({}, {5, -100, 0})), 90)); // the height doesn't matter
	mu_test(_near(_degrees(nav_bearing({}, {0, 0, -5})), 180));
	mu_test(_near(_degrees(nav_bearing({1, 0, 1}, {0, 0, 1})), 270));

	mu_test(_near(_degrees(angle_wrap(glm::radians(-10.0f))), 350));
	mu_test(_near(_degrees(angle_wrap(glm::radians(730.0f))), 10));
	mu_test(_near(_degrees(angle_between(glm::radians(350.0f), glm::radians(10.0f))), 20));
	mu_test(_near(_degrees(angle_between(glm::radians(10.0f), glm::radians(350.0f))), -20));
}

TEST_SUITE(test_nav_vor) {
	const NavStation station { .kind = NavKind::VOR, .pos = {0, 0, 0}, .range = 40000 };
	const auto reading = [&](glm::vec3 pos, float course) { return nav_reading(station, pos, glm::radians(course)); };

	// south of it, to the north
	auto r = reading({0, 0, -10000}, 0);
	mu_test(r.received && r.to && _near(r.deviation, 0) && _near(_degrees(r.bearing), 0));
	mu_test(!r.distance && !r.glide_slope);

	// 5 degrees to the left of the course, so the needle is half way to the right
	const float side = 10000 * std::tan(glm::radians(5.0f));
	r = reading({-side, 0, -10000}, 0);
	mu_test(r.to && _near(r.deviation, 0.5f));
	r = reading({side, 0, -10000}, 0);
	mu_test(r.to && _near(r.deviation, -0.5f));

	// behind the station it's still on the same side
	r = reading({-side, 0, 10000}, 0);
	mu_test(!r.to && _near(r.deviation, 0.5f));
	r = reading({side, 0, 10000}, 0);
	mu_test(!r.to && _near(r.deviation, -0.5f));

	// who sets the other course sees the other side
	r = reading({-side, 0, -10000}, 180);
	mu_test(!r.to && _near(r.deviation, -0.5f));

	mu_test(reading({10000, 0, -10000}, 0).deviation == -1); // not more than the scale
	mu_test(_near(_degrees(reading({10000, 0, 0}, 0).bearing), 270));
	mu_test(!reading({0, 0, -40001}, 0).received);
	mu_test(reading({0, 0, 0}, 0).received); // right above it
}

TEST_SUITE(test_nav_dme) {
	const NavStation station { .kind = NavKind::VOR, .pos = {0, 0, 0}, .range = 1e6, .has_dme = true };
	mu_test(_near(*nav_reading(station, {0, 0, -10 * NAUTICAL_MILE}, 0).distance, 10));
	mu_test(_near(*nav_reading(station, {0, -2 * NAUTICAL_MILE, 0}, 0).distance, 2)); // not over the ground
	mu_test(_near(*nav_reading(station, {3 * NAUTICAL_MILE, -4 * NAUTICAL_MILE, 0}, 0).distance, 5));
}

TEST_SUITE(test_nav_ils) {
	// aircraft fly to the east and come down by 3 degrees
	const NavStation station { .kind = NavKind::ILS, .pos = {0, 0, 0}, .range = 30000, .has_dme = true,
		.course = glm::radians(90.0f), .slope = glm::radians(3.0f) };
	const auto at = [&](float side_degrees, float up_degrees, float distance = 10000) {
		const glm::vec3 pos {-distance, -distance * std::tan(glm::radians(up_degrees)), distance * std::tan(glm::radians(side_degrees))};
		return nav_reading(station, pos, 0); // whatever the OBS is
	};
	auto r = at(0, 3);
	mu_test(r.received && r.to && _near(_degrees(r.course), 90) && _near(r.deviation, 0) && _near(*r.glide_slope, 0));

	// to the north is to the left, so the runway is on the right
	mu_test(_near(at(1.25f, 3).deviation, 0.5f) && _near(at(-1.25f, 3).deviation, -0.5f));
	mu_test(at(5, 3).deviation == 1);

	// a full scale is 0.72 degrees
	mu_test(_near(*at(0, 3 - 0.36f).glide_slope, 0.5f) && _near(*at(0, 3 + 0.36f).glide_slope, -0.5f));
	mu_test(*at(0, 0).glide_slope == 1 && *at(0, 10).glide_slope == -1);

	mu_test(!at(0, 3, 31000).received);
	mu_test(at(30, 3).received && !at(40, 3).received); // only near the beam
	mu_test(!nav_reading(station, {10000, -500, 0}, 0).received); // nor behind the runway
}

static NavAid _aid(const char* file) {
	return nav_aid_from_dat(datmap_from_dat_file(fixture_path(file)));
}

TEST_SUITE(test_nav_aid_files) {
	assets_dir_set(OPENYSF_FIXTURES_DIR); // .dat files name others by their path in there

	const auto vor = _aid("instruments/vor.dat");
	mu_test(vor.vor_range == 40000 && vor.ndb_range == 0 && vor.ils_range == 0 && !vor.has_dme);
	const auto both = _aid("instruments/vordme.dat");
	mu_test(both.vor_range == 60000 && both.ndb_range == 30000 && both.has_dme);
	const auto ils = _aid("instruments/ils.dat");
	mu_test(ils.ils_range == 30000 && ils.ils_pos == glm::vec3(0, -10, 100) && _near(_degrees(ils.ils_angles.y), 3));
	const auto tank = _aid("ground/tank.dat");
	mu_test(tank.vor_range == 0 && tank.ndb_range == 0 && tank.ils_range == 0);

	// broken ones have none
	const auto from = [](const char* key, const char* value) {
		DATMap dat;
		dat.map[key] = value;
		return nav_aid_from_dat(dat);
	};
	mu_test(from("VORRANGE", "far").vor_range == 0);
	mu_test(from("CARRIER", "no/such.acp").ils_range == 0);
	mu_test(from("CARRIER", "instruments/panel.ist").ils_range == 0); // no ILS in there
}

// tests/fixtures/instruments/nav.fld
static void _world_with_stations(World& world) {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	fixture_world_init(world);
	for (auto& [name, tmpl] : ground_obj_templates_from_dir(fixture_path("instruments"))) {
		world.ground_obj_templates[name] = tmpl;
	}
	for (auto& [name, tmpl] : scenery_templates_from_dir(fixture_path("instruments"))) {
		world.scenery_templates[name] = tmpl;
	}
	world.scenery = scenery_new(world.scenery_templates.at("TEST_NAV"));
	sim_load(world);
}

TEST_SUITE(test_nav_stations_of_a_scenery) {
	World world {};
	_world_with_stations(world);
	mu_test(world.ground_objs.size() == 3);
	const auto& plane = world.aircrafts[0];
	mu_test(glm::distance(plane.translation, glm::vec3(0, -300, 0)) < 1);

	// the nearest first
	const auto stations = nav_stations(world, plane.translation, false);
	mu_test(stations.size() == 3);
	mu_test(stations[0].name == "RUNWAY" && stations[1].name == "EAST" && stations[2].name == "NORTH");
	mu_test(stations[0].kind == NavKind::ILS && stations[1].kind == NavKind::VOR && stations[1].has_dme && !stations[2].has_dme);
	const auto ndbs = nav_stations(world, plane.translation, true);
	mu_test(ndbs.size() == 1 && ndbs[0].name == "EAST" && ndbs[0].kind == NavKind::NDB && ndbs[0].range == 30000);

	// it stands at z = 10000 and looks to the south, from where aircraft come
	const auto& ils = stations[0];
	mu_test(glm::distance(ils.pos, glm::vec3(0, -10, 9900)) < 0.5f);
	mu_test(_near(_degrees(angle_between(0, ils.course)), 0) && _near(_degrees(ils.slope), 3));

	// one that is destroyed or away sends nothing
	const int index = stations[2].ground_obj;
	mu_test(nav_station(world, index, false).has_value());
	world.ground_objs[index].damage.destroyed = true;
	mu_test(!nav_station(world, index, false) && nav_stations(world, {}, false).size() == 2);
	mu_test(!nav_station(world, -1, false) && !nav_station(world, 99, false));
}

// what the pilot has tuned
TEST_SUITE(test_nav_receivers) {
	World world {};
	_world_with_stations(world);
	auto& self = world.instruments;
	const auto& plane = world.aircrafts[0];
	mu_test(!nav_station_tuned(world, NavSource::NAV1) && !nav_reading_tuned(world, NavSource::NAV1).received);

	const auto stations = nav_stations(world, plane.translation, false);
	const int runway = stations[0].ground_obj, east = stations[1].ground_obj, north = stations[2].ground_obj;

	// a VOR counts from magnetic north, which is 10 degrees east here
	self.stations[0] = north;
	self.obs[0] = 350;
	auto r = nav_reading_tuned(world, NavSource::NAV1);
	mu_test(r.received && r.to && _near(r.deviation, 0));
	self.obs[0] = 0; // that would be 10 degrees more to the right
	r = nav_reading_tuned(world, NavSource::NAV1);
	mu_test(r.to && _near(r.deviation, -1));

	self.stations[2] = east;
	r = nav_reading_tuned(world, NavSource::ADF);
	mu_test(r.received && _near(_degrees(r.bearing), 90));

	// only NAV1 shows a glide slope. 290 m higher and 9900 m away is lower than the slope
	self.stations[0] = self.stations[1] = runway;
	r = nav_reading_tuned(world, NavSource::NAV1);
	mu_test(r.received && _near(r.deviation, 0) && r.glide_slope && *r.glide_slope == 1);
	mu_test(_near(*r.distance, glm::length(glm::vec2(9900, 290)) / NAUTICAL_MILE));
	r = nav_reading_tuned(world, NavSource::NAV2);
	mu_test(r.received && !r.glide_slope);

	// ground objects change their index if others go away, east is out of range then
	self.stations[0] = runway;
	self.stations[1] = north;
	world.ground_objs[east].should_be_removed = true;
	sim_load(world);
	mu_test(nav_station_tuned(world, NavSource::NAV1)->name == "RUNWAY" && nav_station_tuned(world, NavSource::NAV2)->name == "NORTH");
	mu_test(self.stations[2] == -1 && !nav_station_tuned(world, NavSource::ADF));

	// nobody is there to receive it
	world.camera.aircraft = nullptr;
	mu_test(!nav_reading_tuned(world, NavSource::NAV1).received);
}

static void _step(World& world, void (*events)(Events&)) {
	events(world.events);
	sim_advance(world, SIM_DT);
}

static void _digit(World& world, int digit) {
	world.events.menu_digit = digit;
	sim_advance(world, SIM_DT);
}

TEST_SUITE(test_nav_menu) {
	World world {};
	_world_with_stations(world);
	auto& self = world.instruments;
	const auto open = [&] { _step(world, [](Events& events) { events.nav_menu = true; }); };

	// VOR1, VOR2, ADF, heading bug, closed
	mu_test(!self.menu_is_open);
	open();
	mu_test(self.menu_is_open && self.current == NavSource::NAV1);
	auto menu = nav_menu(world);
	mu_test(menu.title == "NAV1" && menu.rows.size() == 4);
	mu_test(menu.rows[0] == "1 RUNWAY ILS 5NM" && menu.rows[1] == "2 EAST VORDME 8NM" && menu.rows[2] == "3 NORTH VOR 11NM");
	open();
	mu_test(self.menu_is_open && self.current == NavSource::NAV2);
	open();
	menu = nav_menu(world);
	mu_test(self.menu_is_open && self.current == NavSource::ADF && menu.rows.size() == 2 && menu.rows[0] == "1 EAST NDB 8NM");
	open();
	mu_test(self.menu_is_open && self.current == NavSource::HEADING_BUG && nav_menu(world).title == "HEADING BUG 360");
	_digit(world, 1);
	mu_test(self.menu_is_open); // digits are for stations
	open();
	mu_test(!self.menu_is_open);

	// choose one
	_digit(world, 1);
	mu_test(self.stations[0] == -1); // nothing is open
	open();
	_digit(world, 5);
	mu_test(self.menu_is_open && self.stations[0] == -1); // there are three
	_digit(world, 9);
	mu_test(self.menu_is_open && self.menu_page == 0); // and one page
	_digit(world, 3);
	mu_test(!self.menu_is_open && nav_station_tuned(world, NavSource::NAV1)->name == "NORTH");
	open();
	_digit(world, 0);
	mu_test(!self.menu_is_open && self.stations[0] == -1);

	_step(world, [](Events& events) { events.adf_menu = true; });
	mu_test(self.menu_is_open && self.current == NavSource::ADF);
	_digit(world, 1);
	mu_test(nav_station_tuned(world, NavSource::ADF)->name == "EAST");
	_step(world, [](Events& events) { events.adf_menu = true; });
	_step(world, [](Events& events) { events.adf_menu = true; });
	mu_test(!self.menu_is_open);

	// nobody there
	open();
	world.camera.aircraft = nullptr;
	mu_test(nav_menu(world).rows.size() == 1);
	_digit(world, 1);
}

TEST_SUITE(test_nav_menu_pages) {
	World world {};
	_world_with_stations(world);
	for (int i = 0; i < 5; i++) { // 8 altogether
		world.ground_objs.push_back(ground_obj_new(world.ground_obj_templates.at("TEST_VOR"),
			transformation_matrix({0, 0, -30000 - 1000 * i}, {})));
	}
	sim_load(world);
	auto& self = world.instruments;
	_step(world, [](Events& events) { events.nav_menu = true; });

	auto menu = nav_menu(world);
	mu_test(menu.title == "NAV1 1/2" && menu.rows.size() == NAV_MENU_ROWS + 2 && menu.rows[NAV_MENU_ROWS] == "9 MORE");
	_digit(world, 9);
	menu = nav_menu(world);
	mu_test(menu.title == "NAV1 2/2" && menu.rows.size() == 2 + 2);
	mu_test(menu.rows[0].starts_with("1 TEST_VOR VOR ")); // has no tag
	_digit(world, 3);
	mu_test(self.menu_is_open);
	_digit(world, 2);
	mu_test(!self.menu_is_open && self.stations[0] == 7);

	// stations go while the last page is open
	_step(world, [](Events& events) { events.nav_menu = true; });
	_digit(world, 9);
	world.ground_objs.clear();
	mu_test(nav_menu(world).title == "NAV1");
	_digit(world, 1);
	_digit(world, 9);
	mu_test(!nav_station_tuned(world, NavSource::NAV1));
}

TEST_SUITE(test_nav_obs_keys) {
	World world {};
	_world_with_stations(world);
	auto& self = world.instruments;
	const auto hold = [&](bool Events::*key, int steps) {
		for (int i = 0; i < steps; i++) {
			world.events.*key = true;
			sim_advance(world, SIM_DT);
		}
		world.events.*key = false;
		sim_advance(world, SIM_DT);
	};

	hold(&Events::obs_right, 1);
	mu_test(self.obs[0] == 1);
	hold(&Events::obs_right, 10); // a slow finger
	mu_test(self.obs[0] == 2);
	hold(&Events::obs_left, 1);
	hold(&Events::obs_left, 1);
	hold(&Events::obs_left, 1);
	mu_test(self.obs[0] == 359);
	hold(&Events::obs_right, 60);
	mu_test(self.obs[0] > 10 && self.obs[0] < 60);

	const int before = self.obs[0];
	_step(world, [](Events& events) { events.nav_switch = true; });
	hold(&Events::obs_right, 1);
	mu_test(self.current == NavSource::NAV2 && self.obs[1] == 1 && self.obs[0] == before);

	self.current = NavSource::HEADING_BUG;
	hold(&Events::obs_left, 1);
	mu_test(self.heading_bug == 359);
	self.current = NavSource::ADF; // has nothing to turn
	hold(&Events::obs_left, 1);
	mu_test(self.obs[0] == before && self.obs[1] == 1 && self.heading_bug == 359);
}

// all the radio stations of the original sceneries
TEST_SUITE(test_nav_original_stations) {
	TEST_NEEDS_ASSETS();

	World world {};
	fixture_world_init(world);
	world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
	int vors = 0, ndbs = 0, ils = 0;
	for (const auto& [name, tmpl] : scenery_templates_from_dir(assets_path("scenery"))) {
		world.scenery = scenery_new(tmpl);
		sim_load(world);
		for (const auto& station : nav_stations(world, {}, false)) {
			if (station.kind == NavKind::VOR) {
				vors++;
				continue;
			}
			ils++;
			mu_test(station.slope > glm::radians(2.0f) && station.slope < glm::radians(6.0f));
			// who comes in on the beam has all needles in the middle
			const glm::vec3 to_aircraft {-std::sin(station.course), -std::tan(station.slope), -std::cos(station.course)};
			const auto reading = nav_reading(station, station.pos + station.range / 2 * to_aircraft, 0);
			mu_test(reading.received && _near(reading.deviation, 0, 0.02f) && _near(*reading.glide_slope, 0, 0.02f));
		}
		ndbs += nav_stations(world, {}, true).size();
	}
	fmt::print(stderr, "{} VOR, {} NDB, {} ILS\n", vors, ndbs, ils);
	mu_test(vors > 0 && ndbs > 0 && ils > 0);
}
