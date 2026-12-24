// "Realistic flight", see docs/realism.md. test_flight_before.cpp has the flight without it.
#include <cstdio>
#include <filesystem>

#include "tests/airfield.h"
#include "tests/log_counter.h"
#include "tests/test.h"

#include "src/flight_setup.h"
#include "src/realism.h"

static bool _all_are(const World& world, bool is_realistic) {
	return world.is_realistic == is_realistic && !world.aircrafts.empty()
		&& std::all_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const Aircraft& self) { return self.is_realistic == is_realistic; });
}

TEST_SUITE(test_realism_switch) {
	World world {};
	fixture_world_init(world);
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]); // the scenery has only one start, so it stays where it is
	sim_load(world);
	mu_test(_all_are(world, false));
	airfield_put_in_air(world.aircrafts[1], {500, -1500, 0}, 0, 150);
	const auto fuel_set = [&](float fuel) {
		for (auto& self : world.aircrafts) {
			self.mass.fuel = fuel;
		}
	};
	const auto was_loaded = [&](float fuel) {
		mu_test(world.aircrafts.size() == 2 && (world.aircrafts[0].mass.fuel == fuel) == (world.aircrafts[1].mass.fuel == fuel));
		return world.aircrafts[0].mass.fuel != fuel;
	};

	// a flight that goes on stays as it is
	world.settings.realistic_flight = true;
	fuel_set(0);
	sim_advance(world, 1);
	mu_test(_all_are(world, false) && !was_loaded(0));

	// the next one doesn't, for all who are there
	for (const bool wanted : {true, false}) {
		world.settings.realistic_flight = wanted;
		fuel_set(0);
		world.scenery.should_be_loaded = true;
		sim_load(world);
		mu_test(_all_are(world, wanted) && was_loaded(0));
		mu_test(aircraft_on_ground(world.aircrafts[0]) && glm::distance(world.aircrafts[1].translation, {500, -1500, 0}) < 200);

		// and another one of the same kind loads nobody again
		fuel_set(0);
		world.scenery.should_be_loaded = true;
		sim_load(world);
		mu_test(_all_are(world, wanted) && !was_loaded(0));
	}
}

// who has no start in the next scenery goes on as he was, only with other numbers
TEST_SUITE(test_realism_nobody_is_repaired) {
	realism_dir_set(fixture_path("realism"));
	World world {};
	fixture_world_init(world);
	for (int i = 0; i < 2; i++) {
		aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	}
	sim_load(world);
	const auto& pilot = world.aircrafts[1].pilot;
	for (int i = 1; i <= 2; i++) {
		airfield_put_in_air(world.aircrafts[i], {1000 * i, -2000, 0}, 0, 150);
		pilot_command(world.aircrafts[i], {.task = PilotTask::HEADING, .altitude = 2500, .speed = 160, .heading = 1});
	}
	sim_advance(world, 1);
	mu_test(pilot.landing_speed == 60);
	const float cruise_speed = pilot.cruise_speed;
	aircraft_damage(world, 1, 3, DamageCause::WEAPON, {}, 0);
	aircraft_damage(world, 2, 1000, DamageCause::TREE, {}, 0);

	world.settings.realistic_flight = true;
	world.scenery.should_be_loaded = true;
	sim_advance(world, 1);
	mu_test(_all_are(world, true) && world.aircrafts[1].mass.clean == 12000 && world.aircrafts[2].mass.clean == 12000);
	const auto& hit = world.aircrafts[1].damage;
	mu_test(hit.taken == 3 && !hit.destroyed && hit.cause == DamageCause::WEAPON);
	const auto& wreck = world.aircrafts[2].damage;
	mu_test(wreck.taken == 1000 && wreck.destroyed && wreck.cause == DamageCause::TREE);
	mu_test(pilot.landing_speed == 65 && pilot.cruise_speed != cruise_speed);
	mu_test(pilot.order.task == PilotTask::HEADING && pilot.altitude == 2500 && pilot.speed == 160 && pilot.heading == 1);
}

TEST_SUITE(test_realism_begins_with_a_flight) {
	World world {};
	fixture_world_init(world);
	sim_load(world);

	Mission mission {.title = "a test", .scenery = "TEST_FIELD"};
	mission.aircrafts.push_back({.name = "TEST_PLANE", .is_player = true});
	world.settings.realistic_flight = true;
	mu_test(mission_start(world, mission));
	sim_load(world);
	mu_test(_all_are(world, true));

	world.settings.realistic_flight = false;
	mu_test(mode_start(world, {.kind = ModeKind::AIR_COMBAT, .scenery = "TEST_FIELD", .aircraft = "TEST_PLANE"}).empty());
	sim_load(world);
	mu_test(_all_are(world, false) && world.aircrafts.size() > 1);

	world.settings.realistic_flight = true;
	FlightSetup setup;
	setup.scenery = "TEST_FIELD";
	setup.player.aircraft = setup.wingmen[0].aircraft = "TEST_PLANE";
	mu_test(flight_setup_begin(world, setup).empty());
	mu_test(_all_are(world, true) && world.aircrafts.size() == 2);

	// these stay in the same scenery, so the flight stays what it is
	world.settings.realistic_flight = false;
	sim_advance(world, 1);
	aircraft_respawn(world, 1);
	mu_test(_all_are(world, true));
	world.aircrafts[1].should_be_removed = true;
	sim_advance(world, 1);
	mu_test(world.aircrafts.size() == 1 && replay_start(world) && world.aircrafts.size() == 2); // it's added for the replay
	mu_test(_all_are(world, true));
	replay_stop(world);
	flight_demo_begin(world, "TEST_PLANE", 2);
	mu_test(_all_are(world, true) && world.aircrafts.size() == 3);
}

///////////////////////////// numbers laid over the original files /////////////////////////////

// tests/fixtures/realism has files for TEST_PLANE, TEST_JET and TEST_TAIL_WHEEL

static AircraftTemplate _template(mu::StrView dat) {
	return {.short_name = "ANY NAME", .dat = fixture_path(dat)}; // only IDENTIFY counts
}

static bool _is_same(const DATMap& a, const DATMap& b) {
	return a.map == b.map && std::equal(a.lines.begin(), a.lines.end(), b.lines.begin(), b.lines.end(),
		[](const auto& a, const auto& b) { return a.key == b.key && a.value == b.value; });
}

static bool _is_original(const AircraftTemplate& self) {
	return _is_same(aircraft_dat(self, true), datmap_from_dat_file(self.dat));
}

// without this the second runs of all suites that are registered twice would prove nothing
TEST_SUITE_TWICE(test_realism_runs_twice) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	mu_test(world.is_realistic == test_is_realistic && world.aircrafts[0].is_realistic == test_is_realistic);
}

TEST_SUITE(test_realism_files_laid_over) {
	LogCounter logs;
	realism_dir_set(fixture_path("realism"));
	for (const char* file : {"aircraft/jet.dat", "aircraft/tail_wheel.dat", "aircraft/light.dat"}) {
		mu_test(_is_same(aircraft_dat(_template(file), false), datmap_from_dat_file(fixture_path(file))));
	}
	mu_test(_is_original(_template("aircraft/light.dat"))); // nobody has corrected it

	const auto original = datmap_from_dat_file(fixture_path("aircraft/jet.dat"));
	const auto jet = aircraft_dat(_template("aircraft/jet.dat"), true);
	mu_test(datmap_get_str(jet, "WEIGHCLN") == "12t" && datmap_get_all(jet, "WEIGHCLN") == mu::Vec<mu::Str>{"12t"});
	mu_test(datmap_get_str(jet, "THRSTREV") == "0.3" && !original.map.contains("THRSTREV")); // added
	mu_test(datmap_get_str(jet, "CRITAOAP") == "20deg");
	mu_test(jet.lines.size() == original.lines.size() + 1);
	size_t others = 0; // stay in their order, before ours
	for (const auto& line : original.lines) {
		if (jet.lines[others].key == line.key && jet.lines[others].value == line.value) {
			others++;
		} else {
			mu_test(datmap_get_str(jet, line.key) != line.value);
		}
	}
	mu_test(others == original.lines.size() - 9);

	const auto propeller = aircraft_dat(_template("aircraft/tail_wheel.dat"), true);
	mu_test(datmap_get_str(propeller, "REALPROP 0 CD") == "0deg 0.02 20deg 0.3" && datmap_get_all(propeller, "REALPROP 0 CD").size() == 1);
	mu_test(datmap_get_str(propeller, "REALPROP 0 CL") == "0deg 0.2 10deg 1.0");
	mu_test(datmap_get_str(propeller, "WEIGHCLN") == "1000kg");
	mu_test(logs.warnings == 0 && logs.errors == 0);
}

TEST_SUITE(test_realism_aircraft_is_heavier) {
	realism_dir_set(fixture_path("realism"));
	World world {};
	fixture_world_init(world);
	auto& self = world.aircrafts[0];
	for (const bool is_realistic : {false, true, false}) {
		world.settings.realistic_flight = is_realistic;
		world.scenery.should_be_loaded = true;
		sim_load(world);
		mu_test(self.mass.clean == (is_realistic ? 12000 : 10000) && self.wing_area == (is_realistic ? 55 : 50));
		mu_test(std::abs(self.engine.reverser_efficiency - (is_realistic ? 0.3f : 0.0f)) < 1e-6f);
	}
}

TEST_SUITE(test_realism_modes_and_demo) {
	realism_dir_set(fixture_path("realism"));
	World world {};
	fixture_world_init(world);
	sim_load(world);
	const auto near = [](float a, float b) { return std::abs(a - b) < 0.1f; };
	const auto cruise_of_mode = [&](bool wanted) {
		world.settings.realistic_flight = wanted;
		mu_test(mode_start(world, {.kind = ModeKind::AIR_COMBAT, .scenery = "TEST_FIELD", .aircraft = "TEST_PLANE"}).empty());
		mu_test(world.is_realistic != wanted && world.mode.crafts.size() == 1); // the scenery comes later
		const float speed = world.mode.crafts[0].cruise_speed;
		sim_load(world);
		return speed;
	};
	mu_test(near(cruise_of_mode(true), 750 / 3.6f * std::sqrt(air_density_at(6000) / air_density_at(0))));
	world.settings.realistic_flight = false; // the demo loads no scenery, so it flies as before
	flight_demo_begin(world, "TEST_PLANE", 1);
	mu_test(near(world.aircrafts[0].start.speed, 0.8f * 750 / 3.6f) && world.aircrafts[0].mass.clean == 12000);

	mu_test(near(cruise_of_mode(false), 700 / 3.6f * std::sqrt(air_density_at(5000) / air_density_at(0))));
	world.settings.realistic_flight = true;
	flight_demo_begin(world, "TEST_PLANE", 1);
	mu_test(near(world.aircrafts[0].start.speed, 0.8f * 700 / 3.6f) && world.aircrafts[0].mass.clean == 10000);
}

TEST_SUITE(test_realism_mistakes) {
	namespace fs = std::filesystem;
	const auto dir = fs::temp_directory_path() / mu::str_tmpf("openysf-test-realism-{}", SDL_GetPerformanceCounter()).c_str();
	mu_defer(fs::remove_all(dir));
	const auto write = [&](const char* name, mu::StrView content) {
		fs::create_directories(dir / "aircraft");
		FILE* file = fopen((dir / "aircraft" / name).string().c_str(), "wb");
		mu_test(file && fwrite(content.data(), 1, content.size(), file) == content.size());
		fclose(file);
		realism_dir_set(dir.string().c_str());
	};
	const auto plane = _template("aircraft/plane.dat"), light = _template("aircraft/light.dat");

	// no directory, that's said once and not for each aircraft
	{
		LogCounter logs;
		realism_dir_set(dir.string().c_str());
		mu_test(_is_original(plane) && _is_original(light));
		mu_test(logs.warnings == 1);
	}

	const mu::Str name = "IDENTIFY TEST_PLANE\n";
	const mu::Str wings = "WINGAREA 55m^2\nREFVCRUS 750km/h\nREFACRUS 6000m\nREFTCRUS 75%\nREFVLAND 65m/s\nREFAOALD 9deg\nREFTHRLD 0.45\n";
	const auto weightless = wings + "WEIGHCLN 9";
	for (const char* line : {
		"HRDPOINT 1m 0m 0m AIM9", // a weapon
		"WEIGHTCLN 9t", "REALPROP 0 WINGAREA 9m^2", "CD 0deg 0.01 20deg 0.2", // no such keys
		"FUELMILI 1kg\nFUELMILI 1kg",
		"FUELMILI", "FUELMILI 1 kg", "FUELMILI 1kgg", "FUELMILI nan", "FUELMILI 1kg 2kg", "FUELMILI x", "FUELMILI 1e38t",
		"CLBYFLAP 100ft^2", // feet are no area
		"REALPROP 0 CD 0deg 0.01 20deg", "REALPROP x CD 0deg 0.01 20deg 0.2", "REALPROP",
		"AFTBURNR YES", "AFTBURNR", "AFTBURNR 1",
		"IDENTIFY \"\"",
		"AUTOCALC\nHTRADIUS 5m",
		"WEIGHCLN 9t", "WINGAREA 9m^2\nWEIGHCLN 9t", // only a part of what makes the wings
		"FUELMILI 1", "THRMILIT 65", "PROPELLR 900", "PROPVMIN 60", "REFLNRWY 700", "MXIPTAOA 20", "INITFUEL 75", "FUELABRN 0", // no unit
		"REALPROP 0 AREAPERBLADE 1", "REALPROP 0 CD 0 0.01 20 0.2",
		"FUELMILI 1m", "THRMILIT 9kt", "PROPVMIN 60ft", "MXIPTAOA 20m", "CLBYFLAP 0.1deg", "REALPROP 0 CD 0deg 0.01deg 20deg 0.2", // a wrong one
		weightless.c_str(),
	}) {
		LogCounter logs;
		write("a.dat", name + "INITFUEL 50%\n" + line + "\n");
		if (!_is_original(plane) || logs.warnings == 0) {
			fmt::print(stderr, "'{}' is taken\n", line);
			mu_test(false);
		}
	}
	{
		LogCounter logs;
		write("a.dat", "INITFUEL 50%\n"); // for nobody
		mu_test(_is_original(plane) && logs.warnings == 1);
	}

	// others don't suffer from it, and of two files for the same aircraft the first one counts
	LogCounter logs;
	write("a.dat", name + "INITFUEL 50%\nCATEGORY FIGHTER\n");
	write("b.dat", "\r\n# from here\r\n#and there\r\n" + name + "INITFUEL 40% # page 1\r\nCROLLMAN   -.5\r\nREALPROP 1 CL   0deg 0.2  15deg 1.2\n");
	write("c.dat", "IDENTIFY TEST_PLANE_LIGHT\n" + name + "INITFUEL 30%\n");
	const auto dat = aircraft_dat(plane, true);
	mu_test(datmap_get_str(dat, "INITFUEL") == "40%" && datmap_get_str(dat, "CROLLMAN") == "-.5" && dat.map.contains("REALPROP 1 CL"));
	mu_test(_is_original(light));
	mu_test(logs.warnings == 2);
	write("b.dat", name + weightless + "t\n"); // all of it, with units
	mu_test(datmap_get_str(aircraft_dat(plane, true), "WEIGHCLN") == "9t");
	write("c.dat", "IDENTIFY \"TEST_HELICOPTER\"\nWEIGHCLN 3t\n"); // its wings are nothing
	mu_test(datmap_get_str(aircraft_dat(_template("modes/helicopter.dat"), true), "WEIGHCLN") == "3t");
}

TEST_SUITE(test_realism_files_of_the_repository) {
	LogCounter logs;
	aircraft_dat(_template("aircraft/plane.dat"), true);
	mu_test(logs.warnings == 0 && logs.errors == 0);
}
