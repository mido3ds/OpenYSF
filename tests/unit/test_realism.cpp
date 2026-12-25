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
	mu_test(world.aircrafts[2].crash.wreck == Wreck::FALLS);
	const glm::vec3 fell_from = world.aircrafts[2].translation;

	world.settings.realistic_flight = true;
	world.scenery.should_be_loaded = true;
	sim_advance(world, 1);
	mu_test(_all_are(world, true) && world.aircrafts[1].mass.clean == 12000 && world.aircrafts[2].mass.clean == 12000);
	const auto& hit = world.aircrafts[1].damage;
	mu_test(hit.taken == 3 && !hit.destroyed && hit.cause == DamageCause::WEAPON);
	const auto& wreck = world.aircrafts[2].damage;
	mu_test(wreck.taken == 1000 && wreck.destroyed && wreck.cause == DamageCause::TREE);
	mu_test(world.aircrafts[2].crash.wreck == Wreck::FALLS); // it doesn't fly on
	mu_test(world.aircrafts[2].translation.x == fell_from.x && world.aircrafts[2].translation.z == fell_from.z);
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
	const auto dir = fs::temp_directory_path() / mu::str_tmpf("openysf-test-realism-{}", test_unique_number()).c_str();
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

	// nobody burns what the original file says, which is far from real
	int wrong = 0;
	for (const auto& path : dir_files(realism_dir() + "/aircraft", "", ".dat")) {
		const auto dat = datmap_from_dat_file(path);
		if (!dat.map.contains("FUELMILI") || dat.map.contains("THRAFTBN") != dat.map.contains("FUELABRN")) {
			fmt::print(stderr, "{} doesn't say how much fuel it burns\n", path);
			wrong++;
		}
	}
	mu_test(wrong == 0);
}

///////////////////////////// energy and engines /////////////////////////////

// one of the fixtures with other lines at the end of its .dat file, which count more. It's in the air, clean and with full tanks
static Aircraft& _flying_with(World& world, mu::StrView dat, mu::StrView lines) {
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	const auto path = std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-realism-{}.dat", test_unique_number()).c_str();
	mu_defer(std::filesystem::remove(path));
	const auto content = mu::file_content_str(fixture_path(dat).c_str(), mu::memory::tmp()) + "\n" + mu::Str(lines) + "\n";
	FILE* file = fopen(path.string().c_str(), "wb");
	mu_test(file && fwrite(content.data(), 1, content.size(), file) == content.size());
	fclose(file);

	auto& self = world.aircrafts[0];
	self.aircraft_template.dat = path.string().c_str();
	sim_load(world);
	aircraft_unload_weapons(self);
	mu_test(self.is_realistic == test_is_realistic && datmap_get_floats(self.dat, "WEIGFUEL", {&self.mass.fuel}));
	self.translation = {0, -3000, 0};
	self.velocity = {0, 0, 150};
	self.controls.gear = {0, 0};
	self.controls.wheel_brake = false;
	return self;
}

static bool _near(float value, float expected, float part) {
	return std::abs(value / expected - 1) <= part;
}

// Newtons that are missing for level flight at full power or at a part of it, and the lift is the weight
static float _drag_less_thrust(const Aircraft& self, float altitude, float speed, float throttle, bool afterburner) {
	const float density = air_density_at(altitude);
	const float force = 0.5f * density * speed * speed * self.wing_area;
	const float at_0 = aircraft_calc_lift_coeff(self, 0);
	const float aoa = (aircraft_mass_total(self) * GRAVITY / force - at_0) / (aircraft_calc_lift_coeff(self, 1) - at_0);
	return force * aircraft_calc_drag_coeff(self, aoa, speed, density, 1e6f) - aircraft_calc_thrust(self, throttle, afterburner, speed, density);
}

// m/s, the highest one at which it doesn't get slower
static float _top_speed(const Aircraft& self, float altitude, float throttle, bool afterburner) {
	float top = 0;
	for (float speed = 100; speed < 900; speed += 0.5f) {
		top = _drag_less_thrust(self, altitude, speed, throttle, afterburner) <= 0 ? speed : top;
	}
	return top;
}

TEST_SUITE_REALISTIC(test_realism_air) {
	// U.S. Standard Atmosphere, 1976: at 30,000 and 40,000 ft
	mu_test(_near(speed_of_sound_in(air_density_at(0)), 340.29f, 0.001f));
	mu_test(_near(speed_of_sound_in(air_density_at(9144)), 303.1f, 0.001f));
	mu_test(_near(speed_of_sound_in(air_density_at(12192)), 295.07f, 0.001f));
	mu_test(_near(air_temperature_ratio(air_density_at(30'000)), 216.65f / 288.15f, 0.001f));
}

TEST_SUITE_REALISTIC(test_realism_thrust) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "");
	self.engine.thrust_mili = self.engine.thrust_abrn = 1;
	self.engine.throttle_ratio = 0;
	const auto share = [&](EngineKind kind, bool afterburner, float altitude, float mach) {
		self.engine.kind = kind;
		const float density = air_density_at(altitude);
		return aircraft_calc_thrust(self, 1, afterburner, mach * speed_of_sound_in(density), density);
	};

	// calculated by hand from the equations 2.53 to 2.55b
	constexpr struct { EngineKind kind; bool afterburner; float at_sea, high, fast; } ROWS[] {
		{EngineKind::LOW_BYPASS,  false, 0.867f, 0.453f, 0.011f},
		{EngineKind::LOW_BYPASS,  true,  1.297f, 0.453f, 0.651f},
		{EngineKind::TURBOJET,    false, 0.883f, 0.388f, 0.296f},
		{EngineKind::TURBOJET,    true,  1.232f, 0.426f, 0.651f},
		{EngineKind::HIGH_BYPASS, false, 0.602f, 0.254f, 0.006f},
	};
	for (const auto& row : ROWS) {
		mu_test(std::abs(share(row.kind, row.afterburner, 0, 0) - 1) < 1e-4f); // THRMILIT and THRAFTBN
		mu_test(std::abs(share(row.kind, row.afterburner, 0, 0.8f) - row.at_sea) < 0.002f);
		mu_test(std::abs(share(row.kind, row.afterburner, 9144, 0.8f) - row.high) < 0.002f);
		mu_test(std::abs(share(row.kind, row.afterburner, 12192, 2) - row.fast) < 0.002f);
		for (float altitude = 0; altitude <= 25'000; altitude += 1000) {
			for (float mach = 0; mach <= 4; mach += 0.1f) {
				const float thrust = share(row.kind, row.afterburner, altitude, mach);
				mu_test(thrust >= 0 && thrust < 3);
			}
		}
	}

	// F100, lbf at 0, 10,000, 20,000, 30,000 and 40,000 ft and Mach 0.2 to 1.0. NASA TP-1538, table VI, page 99 of the PDF,
	// https://ntrs.nasa.gov/citations/19800005879
	constexpr float MILITARY[5][5] {
		{12680, 9150, 6313, 4040, 2470}, {12610, 9312, 6610, 4290, 2600}, {12640, 9839, 7090, 4660, 2840},
		{12390, 10176, 7750, 5320, 3250}, {11680, 9848, 8050, 6100, 3800},
	};
	constexpr float MAXIMUM[5][5] {
		{21420, 15700, 11225, 7323, 4435}, {22700, 16860, 12250, 8154, 5000}, {24240, 18910, 13760, 9285, 5700},
		{26070, 21075, 15975, 11115, 6860}, {28886, 23319, 18300, 13484, 8642},
	};
	const auto errors = [&](const float (&table)[5][5], bool afterburner) { // {mean, worst}
		const float standing = table[0][0] / share(EngineKind::LOW_BYPASS, afterburner, 0, 0.2f);
		glm::vec2 out {};
		for (int i = 0; i < 25; i++) {
			const float thrust = standing * share(EngineKind::LOW_BYPASS, afterburner, (i % 5) * 3048, 0.2f * (i / 5 + 1));
			const float error = std::abs(thrust / table[i / 5][i % 5] - 1);
			out = {out.x + error / 25, std::max(out.y, error)};
		}
		return out;
	};
	const auto dry = errors(MILITARY, false), wet = errors(MAXIMUM, true);
	fmt::print(stderr, "F100: dry {:.3f}, at most {:.3f}, with afterburner {:.3f}, at most {:.3f}\n", dry.x, dry.y, wet.x, wet.y);
	mu_test(dry.x < 0.09f && dry.y < 0.26f && wet.x < 0.11f && wet.y < 0.18f);
}

TEST_SUITE_REALISTIC(test_realism_engine_kinds) {
	const auto kind = [](mu::StrView dat, mu::StrView lines) {
		World world {};
		return _flying_with(world, dat, lines).engine.kind;
	};
	const char* const JET = "aircraft/jet.dat";
	const char* const SLOW = "AFTBURNR FALSE\nMAXSPEED 900km/h\n";
	const auto slow = [&](const char* line) { return kind(JET, mu::Str(SLOW) + line); };
	mu_test(kind(JET, "") == EngineKind::LOW_BYPASS); // has an afterburner
	mu_test(kind(JET, "AFTBURNR FALSE\nMAXSPEED 1.2MACH") == EngineKind::LOW_BYPASS);
	mu_test(slow("CATEGORY ATTACKER") == EngineKind::TURBOJET);
	for (const char* category : {"CATEGORY NORMAL", "CATEGORY UTILITY", "CATEGORY HEAVYBOMBER"}) {
		mu_test(slow(category) == EngineKind::HIGH_BYPASS);
	}
	// the real engine of these is of another class than their keys say
	mu_test(slow("CATEGORY ATTACKER\nIDENTIFY \"A-10A_THUNDERBOLT2\"") == EngineKind::HIGH_BYPASS);
	mu_test(slow("CATEGORY TRAINER\nIDENTIFY \"T-400\"") == EngineKind::HIGH_BYPASS);
	mu_test(slow("CATEGORY ATTACKER\nIDENTIFY \"F-117A_NIGHTHAWK\"") == EngineKind::LOW_BYPASS);
	mu_test(slow("CATEGORY HEAVYBOMBER\nIDENTIFY \"B-2_SPIRIT\"") == EngineKind::LOW_BYPASS);
	mu_test(kind(JET, "IDENTIFY \"F-100D_SUPERSABRE\"") == EngineKind::TURBOJET); // with its afterburner

	mu_test(kind("aircraft/light.dat", "") == EngineKind::PISTON);
	mu_test(kind("aircraft/light.dat", "PROPELLR 2000HP") == EngineKind::TURBOPROP);
	mu_test(kind("aircraft/light.dat", "PROPELLR 2000HP\nCATEGORY WW2FIGHTER") == EngineKind::PISTON);
	mu_test(kind("aircraft/tail_wheel.dat", "CATEGORY NORMAL\nREALPROP 0 MAXPOWER 1000HP") == EngineKind::TURBOPROP);
}

TEST_SUITE_REALISTIC(test_realism_drag) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "THRAFTBN 12t"); // MAXSPEED is Mach 1.13 at 11 km
	const float cruise_speed = 700 / 3.6f, weight = aircraft_mass_total(self) * GRAVITY;

	// the reference values are true
	mu_test(std::abs(_drag_less_thrust(self, 5000, cruise_speed, 0.8f, false)) < 0.005f * aircraft_calc_thrust(self, 0.8f, false, cruise_speed, air_density_at(5000)));
	self.controls.flap = self.controls.gear = {1, 1};
	mu_test(_near(aircraft_calc_lift_coeff(self, 10) * 0.5f * air_density_at(0) * 60 * 60 * self.wing_area, weight, 0.005f));
	mu_test(std::abs(_drag_less_thrust(self, 0, 60, 0.4f, false)) < 0.005f * aircraft_calc_thrust(self, 0.4f, false, 60, air_density_at(0)));
	self.controls.flap = self.controls.gear = {0, 0};

	// a parabola around the angle without lift
	const auto drag = [&](float aoa) { return aircraft_calc_drag_coeff(self, aoa, 100, air_density_at(0), 1e6f); };
	const float no_lift = aircraft_no_lift_aoa(self);
	mu_test(no_lift < 0 && std::abs(aircraft_calc_lift_coeff(self, no_lift)) < 1e-5f);
	for (const float away : {1.0f, 5.0f, 10.0f}) {
		mu_test(_near(drag(no_lift + away), drag(no_lift - away), 1e-3f));
		mu_test(_near(drag(no_lift + 2 * away) - drag(no_lift), 4 * (drag(no_lift + away) - drag(no_lift)), 1e-2f));
	}
	mu_test(drag(0) > drag(no_lift));

	// The stick decides by the angle, so the one of the cruise has to be right too: as much less than REFAOALD as a wing with that span needs.
	const float force = 0.5f * air_density_at(5000) * cruise_speed * cruise_speed * self.wing_area;
	const auto level_aoa = [&](const Aircraft& other, float force, float engine_carries = 0) {
		const float at_0 = aircraft_calc_lift_coeff(other, 0);
		return ((weight - engine_carries) / force - at_0) / (aircraft_calc_lift_coeff(other, 1) - at_0);
	};
	World spread_world {}; // 5 m from the middle to the tip above, CLBYFLAP 0.5
	const auto& spread = _flying_with(spread_world, "aircraft/jet.dat", "VAPORPO1 8m 0m -1m\nCLBYFLAP 0\nREFAOALD 14deg");
	mu_test(_near(spread.cl_consts.slope, glm::radians(6.2832f * 5.12f / (2 + std::sqrt(5.12f * 5.12f + 4))), 0.01f)); // the engine carries a bit too
	const float cruise_aoa = level_aoa(spread, force);
	mu_test(cruise_aoa > 0.5f && cruise_aoa < 5 && level_aoa(spread, 4 * force) > -3); // twice as fast, and the nose isn't far below its way

	// nobody lifts so much with so few degrees, or needs so many
	for (const auto& [line, aoa] : {std::pair{"REFAOALD 4deg", 0.0f}, {"REFAOALD 40deg", 5.0f}, {"REFAOALD 1e20deg", 5.0f}}) {
		World other_world {};
		auto& other = _flying_with(other_world, "aircraft/jet.dat", line);
		const float thrust = aircraft_calc_thrust(other, 0.8f, false, cruise_speed, air_density_at(5000));
		mu_test(std::abs(level_aoa(other, force, thrust * std::sin(glm::radians(aoa))) - aoa) < 0.01f);
		other.controls.throttle = 1;
		for (int i = 0; i < 300; i++) {
			sys::_aircrafts_apply_physics(other_world);
		}
		mu_test(!other.is_lost && aircraft_airspeed(other) > 100);
	}

	// nobody cruises slower than at his best glide, where half of the drag is by lift. More than that doesn't fit, whatever the landing needs
	World draggy_world {};
	const auto& draggy = _flying_with(draggy_world, "aircraft/jet.dat", "REFTCRUS 0.3\nREFTHRLD 1");
	const float at_no_lift = aircraft_calc_drag_coeff(draggy, aircraft_no_lift_aoa(draggy), 100, air_density_at(0), 1e6f);
	mu_test(_near(at_no_lift / aircraft_calc_drag_coeff(draggy, level_aoa(draggy, force), 100, air_density_at(0), 1e6f), 0.5f, 1e-3f));

	// waves come by Mach number and not by speed
	const auto at_mach = [&](float mach, float altitude) {
		const float density = air_density_at(altitude);
		return aircraft_calc_drag_coeff(self, 0, mach * speed_of_sound_in(density), density, 1e6f);
	};
	for (const float mach : {0.5f, 0.9f, 1.0f, 1.1f, 1.3f}) {
		mu_test(_near(at_mach(mach, 0), at_mach(mach, 9000), 1e-3f));
	}
	mu_test(at_mach(1.05f, 0) > 1.3f * at_mach(0.7f, 0));

	mu_test(_near(_top_speed(self, 11'000, 1, true), 1200 / 3.6f, 0.01f));
}

// who is subsonic everywhere has his MAXSPEED at the altitude of his cruise
TEST_SUITE_REALISTIC(test_realism_subsonic_top_speed) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "MAXSPEED 1000km/h");
	mu_test(_near(_top_speed(self, 5000, 1, true), 1000 / 3.6f, 0.01f));
	// Lower down the air is warm and the engine strong, so it's faster by the same Mach number, and that doesn't break it.
	const auto breaking = [&](float altitude) { return aircraft_breaking_speed(self, air_density_at(altitude)); };
	mu_test(_near(breaking(5000), self.crash.speed_max, 1e-3f) && breaking(9000) == self.crash.speed_max);
	mu_test(_near(breaking(0) / breaking(5000), 340.29f / 320.5f, 1e-3f));
	for (const float altitude : {0, 1500, 3000}) {
		mu_test(_top_speed(self, altitude, 1, true) < 0.98f * breaking(altitude));
	}
	const auto breaks_at_the_sea = [&](float speed) {
		self.damage = {};
		self.translation = {0, -100, 0};
		self.velocity = {0, 0, speed};
		sys::aircrafts_handle_crashes(world);
		return self.damage.destroyed;
	};
	world.settings.overstress = world.settings.handle_collision = true;
	mu_test(!breaks_at_the_sea(1.02f * self.crash.speed_max) && breaks_at_the_sea(1.01f * breaking(0)));
	self.is_realistic = false;
	mu_test(breaking(0) == self.crash.speed_max && breaks_at_the_sea(1.02f * self.crash.speed_max));
}

TEST_SUITE_REALISTIC(test_realism_supersonic) {
	const float density = air_density_at(11'000), sound = speed_of_sound_in(density);
	for (const float max_mach : {1.13f, 1.3f, 1.45f, 1.6f, 1.8f, 2.0f, 2.3f}) {
		World world {};
		auto& self = _flying_with(world, "aircraft/jet.dat",
			mu::str_tmpf("CRITSPED 270m/s\nMAXSPEED {}m/s\nTHRAFTBN 14t\nREFTCRUS 0.4\nREFTHRLD 0.3", max_mach * sound));
		float most = 0, most_mach = 0;
		for (float mach = 0.3f; mach < max_mach; mach += 0.01f) {
			const float cd = aircraft_calc_drag_coeff(self, 0, mach * sound, density, 1e6f);
			if (cd > most) {
				most = cd;
				most_mach = mach;
			}
		}
		const float top = _top_speed(self, 11'000, 1, true) / sound, dry = _top_speed(self, 11'000, 1, false) / sound;
		fmt::print(stderr, "Mach {}: {} with afterburner, {} without, most drag at {}\n", max_mach, top, dry, most_mach);
		mu_test(max_mach < 1.5f || std::abs(most_mach - 1.1f) < 0.011f);
		mu_test(_near(top, max_mach, 0.035f));
		mu_test(dry > 0.8f && dry < 1.1f);
	}

	// drag by lift takes a part of the thrust at the peak too, and who has much of it still gets past
	for (const float max_mach : {1.2f, 1.3f, 1.4f}) {
		World world {};
		auto& heavy = _flying_with(world, "aircraft/jet.dat", mu::str_tmpf("WEIGHCLN 21133lb\nWEIGFUEL 8000lb\nWINGAREA 37.18m^2\nTHRMILIT 10200lb\nTHRAFTBN 16000lb\n"
			"REFVCRUS 510kt\nREFACRUS 35000ft\nREFTCRUS 0.95\nREFVLAND 164kt\nREFAOALD 14deg\nREFTHRLD 0.6\nCRITSPED 256m/s\nMAXSPEED {}m/s", max_mach * sound));
		mu_test(_near(_top_speed(heavy, 11'000, 1, true) / sound, max_mach, 0.035f));
		mu_test(_drag_less_thrust(heavy, 11'000, 1.1f * sound, 1, true) < 0);
	}

	// who can't reach it at all has waves too, else he would be faster than sound without his afterburner
	World world {};
	auto& weak = _flying_with(world, "aircraft/jet.dat", "CRITSPED 270m/s\nMAXSPEED 700m/s\nREFTCRUS 0.4\nREFTHRLD 0.3");
	mu_test(_top_speed(weak, 11'000, 1, true) < 650 && _top_speed(weak, 11'000, 1, false) / sound < 1.1f);
}

// Who cruises faster than sound has the most drag at Mach 1.1 too, and all that his file says stays true.
TEST_SUITE_REALISTIC(test_realism_supersonic_cruise) {
	const float density = air_density_at(11'000), sound = speed_of_sound_in(density);
	for (const float cruise : {1.5f, 1.7f, 2.0f}) {
		World world {};
		const auto& self = _flying_with(world, "aircraft/jet.dat", mu::str_tmpf("REFVCRUS {}m/s\nREFACRUS 11000m\nREFTCRUS 0.8\nCRITSPED {}m/s\nMAXSPEED {}m/s\n"
			"THRMILIT 14t\nTHRAFTBN 20t\nREFTHRLD 0.2", cruise * sound, 0.93f * sound, 1.2f * cruise * sound));
		const auto drag = [&](float mach) { return aircraft_calc_drag_coeff(self, 0, mach * sound, density, 1e6f); };
		mu_test(_near(drag(0.92f), drag(cruise), 1e-3f) && _near(drag(0.92f), drag(0.9f * cruise), 1e-3f));
		mu_test(drag(1.0f) > 1.1f * drag(0.92f));
		for (float mach = 0.3f; mach < cruise; mach += 0.01f) {
			mu_test(drag(mach) <= drag(1.1f));
		}
		mu_test(std::abs(_drag_less_thrust(self, 11'000, cruise * sound, 0.8f, false)) < 0.01f * aircraft_calc_thrust(self, 0.8f, false, cruise * sound, density));
		mu_test(_near(_top_speed(self, 11'000, 1, true) / sound, 1.2f * cruise, 0.035f));

		// with afterburner nothing stops it on the way there, and without it the thrust of the thick air near the sea isn't enough to get far past it
		for (float mach = 0.8f; mach < cruise; mach += 0.01f) {
			mu_test(_drag_less_thrust(self, 11'000, mach * sound, 1, true) < 0);
		}
		const float dry = _top_speed(self, 0, 1, false) / speed_of_sound_in(air_density_at(0));
		auto smooth = self;
		smooth.cd_consts.barrier_speed_end = 0;
		const float dry_smooth = _top_speed(smooth, 0, 1, false) / speed_of_sound_in(air_density_at(0));
		fmt::print(stderr, "cruise at Mach {}: {} near the sea without afterburner, {} without the peak, where drag is {} times as much\n", cruise, dry, dry_smooth,
			drag(1.1f) / drag(0.9f));
		mu_test(dry > 0.9f && dry < 1.15f && dry < (cruise > 1.6f ? 0.95f : 1.0f) * dry_smooth);
	}

	// a CRITSPED that is missing or can't be right isn't believed
	for (const auto line : {"CRITSPED 0m/s", "CRITSPED 5m/s", "CRITSPED 2000m/s"}) {
		World world {};
		const auto& self = _flying_with(world, "aircraft/jet.dat",
			mu::str_tmpf("REFVCRUS 500m/s\nREFACRUS 11000m\nREFTCRUS 0.8\nMAXSPEED 600m/s\nTHRMILIT 14t\nTHRAFTBN 20t\nREFTHRLD 0.2\n{}", line));
		const auto drag = [&](float mach) { return aircraft_calc_drag_coeff(self, 0, mach * sound, density, 1e6f); };
		mu_test(drag(0.5f) == drag(0.79f) && drag(1.1f) > 1.3f * drag(0.79f) && drag(1.1f) >= drag(1.0f));
	}
}

// WW2FIGHTER and its kind don't lose power until they are high
TEST_SUITE_REALISTIC(test_realism_supercharger) {
	World worlds[2] {};
	const auto& fighter = _flying_with(worlds[0], "aircraft/light.dat", "CATEGORY WW2FIGHTER");
	const auto& light = _flying_with(worlds[1], "aircraft/light.dat", "CATEGORY NORMAL");
	const auto thrust = [](const Aircraft& self, float altitude) { return aircraft_calc_thrust(self, 1, false, 60, air_density_at(altitude)); };
	mu_test(_near(thrust(fighter, 5000), thrust(fighter, 0), 1e-3f) && _near(thrust(fighter, 0), thrust(light, 0), 1e-3f));
	mu_test(_near(thrust(fighter, 9000) / thrust(fighter, 5000), air_density_at(9000) / air_density_at(5000), 1e-3f));
	mu_test(_near(thrust(light, 5000) / thrust(light, 0), air_density_at(5000) / air_density_at(0), 1e-3f));

	// turbochargers
	World bomber_world {};
	const auto& bomber = _flying_with(bomber_world, "aircraft/light.dat", "CATEGORY WW2BOMBER\nIDENTIFY \"B-29_SUPERFORTRESS\"");
	mu_test(_near(thrust(bomber, 9500), thrust(bomber, 0), 1e-3f) && thrust(bomber, 10'500) < 0.95f * thrust(bomber, 0));

	// a turbine can do more near the ground than its gearbox may take
	World turboprop_world {};
	const auto& turboprop = _flying_with(turboprop_world, "aircraft/light.dat", "PROPELLR 2000HP");
	mu_test(_near(thrust(turboprop, 3000), thrust(turboprop, 0), 1e-3f));
	mu_test(_near(thrust(turboprop, 6000) / thrust(turboprop, 3000), air_density_at(6000) / air_density_at(3000), 1e-3f));

	// blades too
	World world {};
	auto& propeller = _flying_with(world, "aircraft/tail_wheel.dat", "CATEGORY WW2FIGHTER");
	const float high = thrust(propeller, 5000);
	propeller.engine.full_power_altitude = 0;
	mu_test(high > 1.2f * thrust(propeller, 5000));
}

// it stays where it is with the speed that it has, and nothing burns
static void _advance_in_place(World& world, Aircraft& self, float seconds) {
	const auto position = self.translation, velocity = self.velocity;
	const auto orientation = self.orientation;
	const float fuel = self.mass.fuel;
	for (int i = 0; i < std::round(seconds / SIM_DT); i++) {
		sys::_aircrafts_apply_physics(world);
		self.translation = position;
		self.velocity = velocity;
		self.orientation = orientation;
		self.angular_velocity = {};
		self.mass.fuel = fuel;
	}
}

TEST_SUITE_REALISTIC(test_realism_fuel) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "");
	const auto rate = [&](float throttle, float burner, float altitude, float mach) {
		self.engine.speed_percent = throttle;
		self.engine.burner = burner;
		const float density = air_density_at(altitude);
		return aircraft_fuel_rate(self, mach * speed_of_sound_in(density), density);
	};
	mu_test(_near(rate(1, 0, 0, 0), 1, 1e-3f) && _near(rate(1, 1, 0, 0), 3, 1e-3f)); // FUELMILI and FUELABRN
	mu_test(_near(rate(0, 0, 0, 0), 0.1f, 1e-3f) && _near(rate(0, 0, 9144, 0.8f), 0.1f, 1e-3f));
	mu_test(_near(rate(0.5f, 0, 0, 0), 0.5f, 1e-3f));
	mu_test(rate(1, 0, 9144, 0.8f) < 0.65f * rate(1, 0, 0, 0)); // who flies high flies far
	mu_test(rate(1, 0, 0, 0.8f) > 1.1f * rate(1, 0, 0, 0)); // and each newton costs more when it's fast
	mu_test(rate(1, 1, 9144, 0.8f) < 0.65f * rate(1, 1, 0, 0));

	// it burns what that says, a tank under the wing first
	self.controls.throttle = self.engine.speed_percent = 1;
	self.engine.burner = 0;
	const float fuel = self.mass.fuel, before = rate(1, 0, 3000, 150 / speed_of_sound_in(air_density_at(3000)));
	self.weapons.hardpoints = {{.pos = {2, 0, 0}, .kind = WeaponKind::FUEL, .count = 1, .fuel = 100}};
	aircraft_count_weapons(self);
	for (int i = 0; i < 600; i++) {
		sys::_aircrafts_apply_physics(world);
	}
	mu_test(self.mass.fuel == fuel && _near(100 - self.weapons.hardpoints[0].fuel, 10 * before, 0.05f));
	self.mass.fuel = 0;
	mu_test(rate(1, 0, 0, 0) == 0);

	// a propeller burns by the power that it gets
	World others[2] {};
	const auto& light = _flying_with(others[0], "aircraft/light.dat", "CATEGORY NORMAL");
	auto& fighter = _flying_with(others[1], "aircraft/light.dat", "CATEGORY WW2FIGHTER");
	others[0].aircrafts[0].engine.speed_percent = fighter.engine.speed_percent = 0.8f;
	const float thin = air_density_at(4000) / air_density_at(0);
	mu_test(_near(aircraft_fuel_rate(light, 50, air_density_at(0)), 0.08f, 1e-3f));
	mu_test(_near(aircraft_fuel_rate(light, 50, air_density_at(4000)), 0.08f * thin, 1e-3f));
	mu_test(_near(aircraft_fuel_rate(fighter, 50, air_density_at(4000)), 0.08f, 1e-3f));

	// as before in a flight of before, wherever it is
	self.is_realistic = false;
	self.mass.fuel = 1;
	self.controls.afterburner = true;
	mu_test(rate(0.7f, 0, 9144, 0.8f) == (1.0f + 2.0f) * 0.7f);
}

TEST_SUITE_REALISTIC(test_realism_spool_up) {
	const auto seconds_to = [](World& world, Aircraft& self, float throttle, float until) {
		self.controls.throttle = throttle;
		const bool up = until > self.engine.speed_percent;
		float seconds = 0;
		while (up ? self.engine.speed_percent < until : self.engine.speed_percent > until) {
			_advance_in_place(world, self, SIM_DT);
			seconds += SIM_DT;
			mu_test(seconds < 10);
		}
		return seconds;
	};
	World world {};
	auto& jet = _flying_with(world, "aircraft/jet.dat", "");
	jet.engine.speed_percent = 0;
	const float slow = seconds_to(world, jet, 1, 0.25f), rest = seconds_to(world, jet, 1, 0.95f);
	mu_test(slow > 2 && slow + rest > 4.4f && slow + rest < 5);
	mu_test(slow + rest + seconds_to(world, jet, 1, 1) < 5.1f && jet.engine.speed_percent == 1);
	const float down = seconds_to(world, jet, 0, 0);
	mu_test(down > 4 && down < 5.1f && jet.engine.speed_percent == 0);

	// the afterburner lights when the engine is fast enough, and needs a moment
	const auto thrust_at = [&](float burner) {
		const float density = air_density_at(3000);
		return glm::mix(aircraft_calc_thrust(jet, 1, false, 150, density), aircraft_calc_thrust(jet, 1, true, 150, density), burner);
	};
	jet.controls.throttle = 1;
	jet.controls.afterburner = true;
	_advance_in_place(world, jet, 3);
	mu_test(jet.engine.speed_percent < AFTERBURNER_THROTTLE_THRESHOLD && jet.engine.burner == 0);
	mu_test(jet.controls.afterburner && !aircraft_burner_is_lit(jet)); // no flame yet
	jet.is_realistic = false;
	mu_test(aircraft_burner_is_lit(jet));
	jet.is_realistic = true;
	jet.engine.speed_percent = 1;
	_advance_in_place(world, jet, SIM_DT);
	mu_test(aircraft_burner_is_lit(jet));
	mu_test(_near(jet.forces.thrust, thrust_at(0), 0.01f));
	_advance_in_place(world, jet, 2);
	mu_test(_near(jet.forces.thrust, thrust_at(0.5f), 0.01f));
	_advance_in_place(world, jet, 2);
	mu_test(_near(jet.forces.thrust, thrust_at(1), 0.001f));
	jet.controls.afterburner = false;
	_advance_in_place(world, jet, 0.6f);
	mu_test(_near(jet.forces.thrust, thrust_at(0), 0.001f));

	World others[2] {};
	auto& piston = _flying_with(others[0], "aircraft/light.dat", "");
	auto& turboprop = _flying_with(others[1], "aircraft/light.dat", "PROPELLR 2000HP");
	piston.engine.speed_percent = turboprop.engine.speed_percent = 0;
	mu_test(seconds_to(others[0], piston, 1, 1) < 1.5f * SIM_DT);
	mu_test(std::abs(seconds_to(others[1], turboprop, 1, 1) - 2) < 0.1f);
}

// four bombs of 500 lb, two at each side
static void _load_bombs(Aircraft& self, float x, float z) {
	self.weapons.hardpoints.clear();
	for (const float side : {-1, 1}) {
		self.weapons.hardpoints.push_back({.pos = {side * x, 0.5f, z}, .kind = WeaponKind::B500, .count = 2});
	}
	aircraft_count_weapons(self);
}

struct Rolled {
	float seconds; // until it has turned by 60 degrees
	float rate;    // radians/s in the end
};

static Rolled _roll(World& world, Aircraft& self) {
	self.velocity = {0, 0, 200};
	self.orientation = {1, 0, 0, 0};
	self.angular_velocity = {};
	self.controls.aileron = 1;
	Rolled out {};
	float turned = 0;
	for (int i = 0; i < 300; i++) {
		sys::_aircrafts_apply_physics(world);
		turned += self.angular_velocity.z * SIM_DT;
		out.seconds += turned < RADIANS_MAX / 6 ? (float) SIM_DT : 0;
		out.rate = self.angular_velocity.z;
		self.velocity = {0, 0, 200};
		self.translation = {0, -3000, 0};
	}
	self.controls.aileron = 0;
	return out;
}

TEST_SUITE_REALISTIC(test_realism_loads) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "CROLLMAN 1");
	const auto full = aircraft_turning(self);
	self.mass.fuel = 1;
	const auto clean = _roll(world, self);
	const auto empty = aircraft_turning(self);
	_load_bombs(self, 0.5f, 0);
	mu_test(self.mass.load == 4 * weapon_spec(WeaponKind::B500).mass);
	const auto near = _roll(world, self);
	_load_bombs(self, 4.5f, 0);
	const auto far = _roll(world, self);
	fmt::print(stderr, "60 degrees after {:.2f} s, {:.2f} s with bombs in the middle, {:.2f} s with bombs far out\n", clean.seconds, near.seconds, far.seconds);
	mu_test(far.seconds > 1.1f * near.seconds && near.seconds > clean.seconds);
	mu_test(_near(far.rate, near.rate, 0.03f)); // it only takes longer

	// a full tank turns the nose slower
	mu_test(full.pitch_spring < 0.9f * empty.pitch_spring && full.yaw_spring < 0.9f * empty.yaw_spring);
	mu_test(empty.pitch_spring <= self.maneuver.pitch_spring && full.pitch_damper >= 2 * std::sqrt(full.pitch_spring) - 1e-4f);
	// bombs in the front do that too, and those far out only for the yaw
	const auto far_out = aircraft_turning(self);
	_load_bombs(self, 0, 4.5f);
	const auto in_front = aircraft_turning(self);
	mu_test(in_front.pitch_spring < 0.9f * far_out.pitch_spring && in_front.roll_damper > far_out.roll_damper);
	mu_test(_near(far_out.pitch_spring, empty.pitch_spring, 1e-3f) && far_out.yaw_spring < 0.95f * empty.yaw_spring);

	// HTRADIUS 1e20m of an add-on
	self.landing_gear.roll_inertia = INFINITY;
	const auto endless = aircraft_turning(self);
	mu_test(endless.yaw_spring == self.maneuver.yaw_spring && std::isfinite(endless.roll_damper) && endless.pitch_spring == in_front.pitch_spring);

	self.is_realistic = false;
	mu_test(aircraft_turning(self).pitch_spring == self.maneuver.pitch_spring);
}

// a full aileron makes the same spiral through the air at any speed
TEST_SUITE_REALISTIC(test_realism_roll) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "CATEGORY FIGHTER");
	const float corner = aircraft_stall_speed(self, air_density_at(3000)) * std::sqrt(self.crash.load_max / LOAD_BREAKS);
	const auto rate_at = [&](float speed) {
		self.velocity = {0, 0, speed};
		_advance_in_place(world, self, SIM_DT);
		return glm::degrees(aircraft_turning(self).roll_rate);
	};
	mu_test(_near(rate_at(corner / 3), 90 / 3.0f, 0.02f)); // MXIPTROL
	mu_test(_near(rate_at(corner), 90, 0.02f) && _near(rate_at(2 * corner), 90, 1e-3f));
}

// computers know all that, so they don't swing
TEST_SUITE_REALISTIC(test_realism_pilot_rolls) {
	World world {};
	auto& self = _flying_with(world, "aircraft/jet.dat", "");
	_load_bombs(self, 4.5f, 2);
	self.velocity = {0, 0, 180};
	self.controls.throttle = self.engine.speed_percent = 0.8f;
	const float bank = glm::radians(60.0f);
	float highest = 0, seconds = 0;
	for (int i = 0; i < 600; i++) {
		// a level turn
		const auto state = pilot_flight_state(world, self);
		const auto front = heading_dir(heading_of(self.velocity));
		pilot_steer(self, state, GRAVITY * std::tan(bank) * glm::vec3{front.z, 0, -front.x} + glm::vec3{0, 0.5f * self.velocity.y * -1, 0});
		sys::_aircrafts_apply_physics(world);
		const float now = std::acos(clamp(glm::dot(state.up, {0, -1, 0}), -1.0f, 1.0f));
		highest = std::max(highest, now);
		seconds += now < 0.9f * bank && highest < 0.9f * bank ? (float) SIM_DT : 0;
	}
	fmt::print(stderr, "a pilot with bombs banks 54 degrees after {:.1f} s, and {:.1f} at most\n", seconds, glm::degrees(highest));
	mu_test(seconds < 5 && highest < bank + glm::radians(5.0f));
}

///////////////////////////// wind /////////////////////////////

TEST_SUITE_REALISTIC(test_realism_wind_by_height) {
	World world {};
	airfield_world_init(world);
	sim_advance(world, SIM_DT);
	mu_test(wind_at(world, {0, -5, 0}) == glm::vec3{}); // still air

	world.wind = {10, 0, 0};
	mu_test(wind_at_height(world, 600) == world.wind && wind_at(world, {0, -2000, 0}) == world.wind);
	mu_test(_near(glm::length(wind_at_height(world, 10)), 5.57f, 0.01f)); // (10/600)^(1/7)
	mu_test(_near(glm::length(wind_at_height(world, 100)), 7.74f, 0.01f));
	const auto low = wind_at_height(world, 10); // it goes to the east, and more to the north near the ground
	mu_test(low.y == 0 && _near(glm::degrees(std::atan2(low.z, low.x)), 10.1f, 0.02f));

	// above the ground and not above the sea, the ridge is 600 m high
	const float ridge = scenery_surface_at(world.scenery, 16000, 0).y;
	mu_test(ridge < -500 && glm::distance(wind_steady_at(world, {16000, ridge - 10, 0}), low) < 1e-3f);
	mu_test(glm::distance(wind_steady_at(world, {0, -10, 0}), low) < 1e-3f);

	world.is_realistic = false;
	mu_test(wind_at(world, {0, -5, 0}) == world.wind && wind_steady_at(world, {0, -5, 0}) == world.wind);
}

// a start in the air, smoke and trails go with the wind of their height
TEST_SUITE_REALISTIC(test_realism_wind_of_others) {
	World world {};
	fixture_world_init(world);
	sim_load(world);
	world.wind = {0, 0, -10};
	auto& self = world.aircrafts[0];
	aircraft_set_start(self, StartInfo { .position = {0, -60, 0}, .speed = 120, .throttle = 0.6f, .landing_gear_is_out = false });
	sim_load(world);
	const auto wind = wind_steady_at(world, self.translation);
	mu_test(glm::length(wind) < 8 && glm::distance(self.wind, wind) < 1e-3f);
	mu_test(_near(aircraft_airspeed(self), 120, 0.01f));

	uint32_t end = 0;
	effects_trail(world, end, {.life = 5, .radius = 1, .steps = 1}, {0, -5, 0}, {}, glm::vec4{1});
	const auto air = world.effects.trail_points[end % world.effects.trail_points.size()].air;
	mu_test(end > 0 && glm::distance(air, wind_steady_at(world, {0, -5, 0})) < 0.5f && glm::length(air) < 6);

	// a fire on the ground
	aircraft_damage(world, 0, 1e6, DamageCause::GROUND, {});
	self.translation.y = -5;
	sys::effects_update(world);
	int count = 0;
	for (const auto& particle : world.effects.particles) {
		if (particle.life > 0) {
			count++;
			mu_test(std::hypot(particle.air.x, particle.air.z) < 6);
		}
	}
	mu_test(count > 0);
}

// Mean and standard deviation of the wind along 10 km from south to north, at places and times that know nothing of each other
struct WindSeen {
	glm::vec3 mean, deviation;
};

static WindSeen _wind_seen(World& world, float x, float above) {
	constexpr int COUNT = 5000;
	glm::dvec3 sum {}, squares {};
	for (int i = 0; i < COUNT; i++) {
		const float z = -5000 + 2.0f * i;
		world.sim.time = 100.7 * i; // the wind has brought other air, and not only from corners of the grid of the noise
		const glm::dvec3 wind {wind_around(world, {x, scenery_surface_at(world.scenery, x, z).y - above, z}, {}).middle};
		sum += wind;
		squares += wind * wind;
	}
	const auto mean = sum / (double) COUNT;
	return {mean, glm::sqrt(glm::max(squares / (double) COUNT - mean * mean, glm::dvec3{}))};
}

// MIL-F-8785C 3.7.3.4
TEST_SUITE_REALISTIC(test_realism_gusts) {
	World world {};
	airfield_world_init(world);
	const auto still = wind_around(world, {0, -5, 0}, {5, 0, 0});
	mu_test(still.middle == glm::vec3{} && still.left == glm::vec3{} && still.right == glm::vec3{});

	world.wind = {10, 0, 0};
	for (const float height : {10.0f, 30.0f, 100.0f, 300.0f}) {
		const auto seen = _wind_seen(world, 3000, height);
		const float up = 0.1f * glm::length(wind_at_height(world, 20 * 0.3048f)), level = up / std::pow(0.177f + 0.000823f * height / 0.3048f, 0.4f);
		fmt::print(stderr, "{} m: gusts {:.2f} {:.2f} {:.2f}, should be {:.2f} and {:.2f}\n", height, seen.deviation.x, seen.deviation.y, seen.deviation.z, level, up);
		mu_test(_near(seen.deviation.x, level, 0.1f) && _near(seen.deviation.z, level, 0.1f) && _near(seen.deviation.y, up, 0.1f));
		mu_test(glm::distance(seen.mean, wind_at_height(world, height)) < 0.3f);
	}
	mu_test(_wind_seen(world, 3000, 700).deviation == glm::vec3{});

	// They are as large as in the model: its correlation is 0.37 at the scale length along the way, and 0.46 at half of the one across it
	for (const float height : {30.0f, 100.0f}) {
		const float h = height / 0.3048f, level = height / std::pow(0.177f + 0.000823f * h, 1.2f), up = height / 2;
		const auto steady = wind_at_height(world, height);
		double along_sum = 0, along_squares = 0, up_sum = 0, up_squares = 0;
		for (int i = 0; i < 20'000; i++) {
			world.sim.time = 77.7 * i;
			const glm::vec3 pos {3000 + 3.3f * (i % 100), -height, 1.7f * i};
			const auto here = wind_at(world, pos) - steady;
			along_sum += here.x * (wind_at(world, pos + glm::vec3{level, 0, 0}) - steady).x;
			along_squares += here.x * here.x;
			up_sum += here.y * (wind_at(world, pos + glm::vec3{up, 0, 0}) - steady).y;
			up_squares += here.y * here.y;
		}
		fmt::print(stderr, "{} m: correlation {:.2f} after {:.0f} m, up and down {:.2f} after {:.0f} m\n", height, along_sum / along_squares, level, up_sum / up_squares, up);
		mu_test(_near(along_sum / along_squares, 0.45f, 0.25f) && _near(up_sum / up_squares, 0.46f, 0.25f));
	}

	// their size grows with the height, but they don't race past who climbs, also after an hour and far from the origin
	world.sim.time = 3600;
	float most = 0;
	for (float height = 20; height < 500; height++) {
		most = std::max(most, glm::distance(wind_at(world, {90000, -height, 90000}), wind_at(world, {90000, -height - 1, 90000})));
	}
	fmt::print(stderr, "the wind changes by {:.2f} m/s in a metre of height\n", most);
	mu_test(most < 0.5f);
}

// the ridge of the airfield is 600 m high at x=16000, and rises 15 m in 100
TEST_SUITE_REALISTIC(test_realism_hill) {
	World world {};
	airfield_world_init(world);
	mu_test(_wind_seen(world, 14000, 50).mean == glm::vec3{});

	world.wind = {10, 0, 0};
	const auto before = _wind_seen(world, 14000, 50), behind = _wind_seen(world, 18000, 50), high = _wind_seen(world, 14000, 300), flat = _wind_seen(world, 3000, 50);
	fmt::print(stderr, "air rises {:.2f} m/s, {:.2f} m/s at 300 m, sinks {:.2f} m/s behind, gusts {:.2f}, {:.2f} behind, {:.2f} over flat land\n", -before.mean.y, -high.mean.y, behind.mean.y,
		before.deviation.x, behind.deviation.x, flat.deviation.x);
	mu_test(before.mean.y < -0.6f && before.mean.y > -1.2f);
	mu_test(behind.mean.y > 0.6f && behind.mean.y < 1.2f);
	mu_test(high.mean.y < -0.2f && high.mean.y > before.mean.y);
	mu_test(behind.deviation.x > 1.3f * before.deviation.x && _near(before.deviation.x, flat.deviation.x, 0.2f));
	// and nobody feels a step where the free air begins
	world.wind = {20, 0, 0};
	const float ridge = scenery_surface_at(world.scenery, 14000, 0).y;
	const auto below = wind_around(world, {14000, ridge - 599.5f, 0}, {}).middle, above = wind_around(world, {14000, ridge - 600.5f, 0}, {}).middle;
	mu_test(above == world.wind && glm::distance(below, above) < 0.05f);
	world.wind = {10, 0, 0};
	// what falls doesn't know of it
	glm::vec3 sum {};
	for (int i = 0; i < 1000; i++) {
		const glm::vec3 pos {14000, 0, -5000 + 10 * i};
		sum += wind_at(world, {pos.x, scenery_surface_at(world.scenery, pos.x, pos.z).y - 50, pos.z}) / 1000.0f;
	}
	mu_test(std::abs(sum.y) < 0.2f);
}

TEST_SUITE_TWICE(test_realism_gusts_roll) {
	struct Rolled {
		float fastest, bank; // degrees/s and degrees, the most of it
	};
	const auto fly = [](float wind, float turbulence, float x = 3000, float aileron = 0) {
		World world {};
		airfield_world_init(world);
		auto& self = world.aircrafts[0];
		world.camera.aircraft = nullptr;
		airfield_put_in_air(self, {x, -200, -5000}, 0, 100);
		self.controls.aileron = aileron;
		world.wind = {0, 0, wind};
		world.environment.turbulence = turbulence;
		Rolled most {};
		for (int i = 0; i < 20 * 60; i++) {
			sys::_aircrafts_apply_physics(world);
			world.sim.time += SIM_DT;
			most.fastest = std::max(most.fastest, std::abs(glm::degrees(self.angular_velocity.z)));
			most.bank = std::max(most.bank, std::abs(glm::degrees(std::asin((self.orientation * glm::vec3{1, 0, 0}).y))));
		}
		return most;
	};
	const float calm = fly(0, 0).fastest, wind = fly(-10, 0).fastest, rough = fly(0, 3).fastest;
	fmt::print(stderr, "rolls at most {:.3f} degrees/s in calm air, {:.2f} in wind, {:.2f} in gusts\n", calm, wind, rough);
	mu_test(calm < 0.01f);
	if (test_is_realistic) {
		mu_test(wind > 1 && rough > 8);
		// also right above x=0, where runways lie and all noise has its grid
		const float wind_at_0 = fly(-10, 0, 0).fastest, rough_at_0 = fly(0, 3, 0).fastest;
		// and as far with the stick in the middle as with one that a mouse has left beside it
		const auto keys = fly(-10, 0, 3000, 0), mouse = fly(-10, 0, 3000, 1e-4f);
		fmt::print(stderr, "above x=0 {:.2f} in wind, {:.2f} in gusts. Banks {:.2f} degrees with keys, {:.2f} with a mouse\n", wind_at_0, rough_at_0, keys.bank, mouse.bank);
		mu_test(wind_at_0 > 1 && rough_at_0 > 8);
		mu_test(keys.bank > 1 && _near(keys.bank, mouse.bank, 0.2f));
	} else {
		mu_test(wind < 0.01f); // turbulence rolls it a bit, because it slips
	}
}

// brakes hold who is parked, also in gusts from the side, and his nose stays on the ground
TEST_SUITE_REALISTIC(test_realism_parked_in_wind) {
	for (const auto* dat : {"jet.dat", "tail_wheel.dat"}) {
		for (const glm::vec3 wind : {glm::vec3{0, 0, -12}, {12, 0, 0}, {-12, 0, 0}, {0, 0, 12}, {30, 0, 0}, {-30, 0, 0}}) {
			World world {};
			fixture_world_init(world);
			world.camera.aircraft = nullptr;
			world.aircrafts[0].aircraft_template.dat = fixture_path(mu::str_format("aircraft/{}", dat));
			sim_advance(world, 1);
			world.wind = wind;
			const auto& self = world.aircrafts[0];
			const auto place = self.translation, front = aircraft_angles(self).front;
			sim_advance(world, 30);
			const float turned = glm::degrees(std::acos(clamp(glm::dot(front, aircraft_angles(self).front), -1.0f, 1.0f)));
			fmt::print(stderr, "{} in wind {} {}: moved {:.4f} m, turned {:.3f} degrees\n", dat, wind.x, wind.z, glm::distance(place, self.translation), turned);
			mu_test(glm::distance(place, self.translation) < 0.05f && turned < 0.5f);
		}
	}
}

///////////////////////////// propellers /////////////////////////////

struct Swing {
	float aside, turned; // where it is when it flies, m to the right and degrees
	float pull;          // the most of it on the way
};

static Swing _take_off_with(bool pedals, const char* dat) {
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircrafts[0].aircraft_template.dat = fixture_path(mu::str_format("aircraft/{}", dat));
	sim_advance(world, SIM_DT);
	auto& self = world.aircrafts[0];
	const float x = self.translation.x;
	self.controls.wheel_brake = false;
	self.controls.throttle = 1;
	self.controls.trim = -0.5f;
	float pull = 0;
	for (int i = 0; i < 60 * 60 && (aircraft_on_ground(self) || self.wheel_distance < 10); i++) {
		if (pedals) {
			fixture_hold_pedals(self);
		}
		sim_advance(world, SIM_DT);
		pull = std::min(pull, self.forces.propeller_pull);
	}
	mu_test(!aircraft_on_ground(self));
	const auto front = aircraft_angles(self).front;
	return {self.translation.x - x, glm::degrees(std::atan2(front.x, front.z)), pull};
}

TEST_SUITE_TWICE(test_realism_swing) {
	const auto none = _take_off_with(false, "tail_wheel.dat"), held = _take_off_with(true, "tail_wheel.dat"), jet = _take_off_with(false, "jet.dat");
	fmt::print(stderr, "without pedals {:.1f} m aside, turned {:.1f} degrees, pull {:.2f}. With pedals {:.1f} m, {:.1f} degrees. A jet {:.4f} m\n", none.aside, none.turned, none.pull, held.aside, held.turned, jet.aside);
	mu_test(jet.pull == 0 && std::abs(jet.aside) < 0.1f);
	if (test_is_realistic) {
		mu_test(none.turned < -5 && none.aside < -5); // to the left
		mu_test(none.pull < -0.05f && none.pull >= -0.7f);
		mu_test(std::abs(held.aside) < 0.5f * std::abs(none.aside) && std::abs(held.turned) < 5);
	} else {
		mu_test(none.pull == 0 && std::abs(none.aside) < 0.1f && std::abs(none.turned) < 0.1f);
	}
}

// it fades with the square of the speed, and from 1.2 to 1.5 times the stall speed the trim takes it over
TEST_SUITE_REALISTIC(test_realism_propeller_pull) {
	World world {};
	auto& self = _flying_with(world, "aircraft/tail_wheel.dat", "");
	const float stall = aircraft_stall_speed(self, air_density_at(1000));
	const auto at = [&](float stall_speeds, float throttle) {
		self.translation = {0, -1000, 0};
		self.orientation = {1, 0, 0, 0};
		self.velocity = {0, 0, stall_speeds * stall};
		self.angular_velocity = {};
		self.controls.throttle = self.engine.speed_percent = throttle;
		sys::_aircrafts_apply_physics(world);
		return glm::vec2{self.forces.propeller_pull, self.forces.propeller_roll};
	};
	const auto slow = at(0.8f, 1), normal = at(1, 1), faster = at(1.15f, 1), half = at(1, 0.5f), nearly_trimmed = at(1.35f, 1);
	fmt::print(stderr, "pull {:.3f} at 0.8 stall speeds, {:.3f} at 1, {:.3f} at 1.15, {:.3f} at 1.35. With half of the throttle {:.3f}. Rolls {:.3f} radians/s^2\n", slow.x, normal.x, faster.x, nearly_trimmed.x, half.x, normal.y);
	mu_test(normal.x < 0 && normal.y > 0 && _near(slow.x, normal.x, 0.02f));
	mu_test(_near(faster.x, normal.x / (1.15f * 1.15f), 0.02f));
	mu_test(_near(nearly_trimmed.x, normal.x / (1.35f * 1.35f) / 2, 0.02f) && _near(nearly_trimmed.y, normal.y / 2, 0.02f)); // half of the way to 1.5
	mu_test(at(1.55f, 1) == glm::vec2{});
	mu_test(_near(half.x, normal.x / 2, 0.05f) && _near(half.y, normal.y / 2, 0.05f));

	// the wing on the left goes down, and the nose to the left
	at(1, 1);
	mu_test(self.angular_velocity.z < 0 && self.angular_velocity.y < 0);

	// as far with the stick in the middle as with one that a mouse has left beside it
	const auto bank_with = [&](float aileron) {
		self.controls.aileron = aileron;
		at(1, 1);
		for (int i = 0; i < 3 * 60; i++) {
			sys::_aircrafts_apply_physics(world);
		}
		self.controls.aileron = 0;
		return glm::degrees(std::asin((self.orientation * glm::vec3{1, 0, 0}).y));
	};
	const float keys = bank_with(0), left = bank_with(-1e-4f), right = bank_with(1e-4f);
	fmt::print(stderr, "banks {:.2f} degrees with keys, {:.2f} and {:.2f} with a mouse\n", keys, left, right);
	mu_test(keys < -0.3f && _near(left, keys, 0.2f) && _near(right, keys, 0.2f));

	// however strong the engine is, somebody has to hold it
	self.engine.propellers[0].power_max *= 10;
	mu_test(at(0.8f, 1).x == -0.7f && at(1, 1).x == -0.7f);
	self.mass.fuel = 0;
	mu_test(at(1, 1) == glm::vec2{});
}

// A real Harrier hovers only when it's light. One that begins in a hover has burnt so much fuel that it can, and with too many weapons it flies.
TEST_SUITE_REALISTIC(test_realism_begins_in_a_hover) {
	for (const float load : {0, 3000}) {
		World world {};
		auto& self = _flying_with(world, "aircraft/jet.dat", "TRSTVCTR TRUE\nTRSTDIR0 0m 0m 1m\nTRSTDIR1 0m 1m 0m\nTHRMILIT 11.5t\nAFTBURNR FALSE");
		self.mass.fuel = 2000;
		self.mass.load = load;
		aircraft_set_start(self, {.position = {0, -300, 0}, .speed = 0, .landing_gear_is_out = false});
		sim_load(world);
		const bool hovers = load == 0;
		fmt::print(stderr, "{:4} kg of weapons: {:.0f} kg of fuel, {:.0f} m/s\n", load, self.mass.fuel, glm::length(self.velocity));
		mu_test(self.controls.nozzle.actual == (hovers ? 1 : 0));
		mu_test(hovers ? self.mass.fuel > 500 && self.mass.fuel < 1500 : self.mass.fuel == 2000);
		mu_test(hovers ? self.velocity == glm::vec3{} : aircraft_airspeed(self) > 1.2f * aircraft_stall_speed(self, air_density_at(300)));
		sim_advance(world, 15);
		fmt::print(stderr, "after 15 s {:.0f} m high, {:.1f} m/s\n", -self.translation.y, glm::length(self.velocity));
		mu_test(!self.damage.destroyed && self.translation.y < -280);
	}
}
