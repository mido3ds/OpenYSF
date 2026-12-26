#include "tests/airfield.h"
#include "tests/test.h"
#include "src/flight_setup.h"
#include "src/hud.h"
#include "src/shell_hooks.h"

static bool _says(const World& world, mu::StrView words) {
	const auto& messages = world.instruments.messages;
	return !messages.empty() && messages.back().text.find(words) != mu::Str::npos;
}

struct Hands {
	int taps = 5;     // steps that a tap lasts
	int reaction = 2; // sixths of a second until one does what he reads
};

// Somebody who only does what he reads: he needs a moment to let go of a key, and taps where he is told to
static void _obey(World& world, const Hands& hands, mu::Vec<mu::Str>& read) {
	constexpr int FRAMES = 10;
	if (world.mode.lesson.step == LessonStep::POWER) {
		read.clear();
	}
	const auto& messages = world.instruments.messages;
	read.push_back(messages.empty() ? "" : messages.back().text);
	const auto& text = read[std::max((int) read.size() - 1 - hands.reaction, 0)];
	if (const auto& self = *world.camera.aircraft; read.size() < 2 || read[read.size()-2] != read.back()) { // to see where it goes wrong
		mu::log_info("{:.0f}s step {} at {:.0f} {:.0f} {:.0f}, {:.0f} m/s: {}", world.sim.time, lesson_step_number(world.mode.lesson),
			self.translation.x, self.translation.z, -self.translation.y, aircraft_airspeed(self), read.back());
	}
	if (const int enemy = world_find_aircraft(world, world.mode.lesson.enemy); enemy != -1 && read.size() % 6 == 0) {
		const auto& self = *world.camera.aircraft;
		const auto to = glm::inverse(self.orientation) * (world.aircrafts[enemy].translation - self.translation);
		mu::log_info("enemy {:.0f} m ahead, {:.0f} right, {:.0f} up, damage {:.0f}, {} rounds, {:.0f} m/s, bank {:.0f}", to.z, to.x, -to.y, world.aircrafts[enemy].damage.taken,
			self.weapons.gun_rounds, glm::length(world.aircrafts[enemy].velocity), attitude_from_orientation(self.orientation).bank);
	}
	const auto says = [&text](mu::StrView words) { return text.find(words) != mu::Str::npos; };

	int since = 0; // it's the same text
	while (since + hands.reaction + 1 < (int) read.size() && read[read.size() - 2 - hands.reaction - since] == text) {
		since++;
	}
	const int press = says("TOO STEEP") ? FRAMES : std::min(FRAMES, hands.taps + since / 3); // longer if a short one doesn't help
	const auto& controls = world.camera.aircraft->controls;
	const float throttle = world.mode.lesson.throttle;
	auto& events = world.events;
	const bool lifts = says("LIFT THE NOSE A LITTLE"), lowers = says("LOWER THE NOSE");
	if (says("GEAR ") && _says(world, "GEAR "))   { events.landing_gear_toggle = true; }
	if (says("FLAPS DOWN") && _says(world, "FLAPS DOWN")) { events.flap_step_down = true; }
	if (says("BRAKE") && _says(world, "BRAKE"))   { events.brake = true; }
	if (says("CHOOSE THE") && _says(world, "CHOOSE THE")) { events.select_weapon = true; }
	const bool taps_nose = since % 6 == 0 || says("TOO SLOW"); // once, and again after a second if it still says so
	const bool taps_roll = since % 6 == 0 || !says("A LITTLE");
	const bool holds_all = says("HOLD IT FOR A MOMENT"); // what he has pressed before
	const bool pulls = says("LIFT THE NOSE (HOLD") || says("KEEP THE NOSE UP") || (holds_all && events.stick_back);
	const bool pushes = says("LOWER THE NOSE (HOLD");
	events.rudder_left = says("RUDDER LEFT") || (holds_all && events.rudder_left);
	events.rudder_right = says("RUDDER RIGHT") || (holds_all && events.rudder_right);
	for (int i = 0; i < FRAMES; i++) {
		events.stick_back = pulls || (lifts && i < press && (taps_nose || aircraft_on_ground(*world.camera.aircraft)));
		events.stick_front = pushes || (lowers && i < press && taps_nose);
		events.stick_left = says("ROLL LEFT") && i < press && taps_roll;
		events.stick_right = says("ROLL RIGHT") && i < press && taps_roll;
		events.throttle_increase = says("FULL POWER") || (says("MORE POWER") && controls.throttle < throttle);
		events.throttle_decrease = says("POWER OFF") || (says("LESS POWER") && controls.throttle > throttle);
		events.fire_weapon = says("FIRE (");
		sim_advance(world, SIM_DT);
	}
}

// Does he get to the end of the lesson?
static bool _ends_well(World& world, const Hands& hands) {
	constexpr int SECONDS = 900;
	const auto& self = world.mode.lesson;
	mu::Vec<mu::Str> read(hands.reaction); // nothing yet
	float lowest = INFINITY; // on the way through the rings
	for (int i = 0; i < 6 * SECONDS && world.mode.is_running; i++) {
		_obey(world, hands, read);
		if (self.step >= LessonStep::BESIDE && self.step <= LessonStep::FINAL) {
			lowest = std::min(lowest, self.runway.touchdown.y - world.camera.aircraft->translation.y);
		}
	}
	const auto& result = world.flight_result;
	const bool lands = self.kind <= LessonKind::LANDING;
	const bool ends_well = result.outcome == FlightOutcome::SUCCESS && (result.reason == "LANDED SAFELY") == lands;
	fmt::print(stderr, "{}: taps of {} steps, {}/6 s to react: {} after {:.0f} s, {}{}\n", lesson_name(self.kind), hands.taps, hands.reaction,
		ends_well ? "good" : "BAD", world.sim.time, result.reason, std::isfinite(lowest) ? mu::str_format(", never lower than {:.0f} m", lowest) : mu::Str());
	mu_test(!lands || !ends_well || lowest > self.altitude / 2);
	return ends_well;
}

// The last bit of a number decides how a flight goes on, so on the compiler too: one may fail. OPENYSF_HANDS=0 tries all hands that tap for 3 to
// 10 steps and need 1 to 4 sixths of a second, and 7 only those that tap for 7. Do that after a change of a text or of the flight model.
static void _fly_by(std::initializer_list<Hands> some_hands, void (*begin)(World&)) {
	mu::Vec<Hands> all_hands(some_hands);
	const char* tried = std::getenv("OPENYSF_HANDS");
	if (tried) {
		all_hands.clear();
		for (int taps = 3; taps <= 10; taps++) {
			for (int reaction = 1; reaction <= 4 && (atoi(tried) == 0 || atoi(tried) == taps); reaction++) {
				all_hands.push_back({taps, reaction});
			}
		}
	}
	int good = 0;
	for (const auto& hands : all_hands) {
		World world {};
		begin(world);
		mu_test(world.mode.is_running);
		good += _ends_well(world, hands);
		memory_reset_tmp();
	}
	fmt::print(stderr, "{} of {} got to the end\n", good, all_hands.size());
	mu_test(tried || good >= (int) all_hands.size() - 1);
}

static void _begin(World& world, const char* aircraft, const char* start = "", LessonKind lesson = LessonKind::FIRST_FLIGHT) {
	fixture_world_init(world);
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	_scenery_templates_from_lst_file(fixture_path("modes/scenery_modes.lst"), world.scenery_templates);
	_ground_obj_templates_from_lst_file(fixture_path("modes/ground_modes.lst"), world.ground_obj_templates);
	_aircraft_templates_from_lst_file(fixture_path("modes/air_modes.lst"), world.aircraft_templates);
	world.aircraft_templates["TEST_FIGHTER"] = {.short_name = "TEST_FIGHTER", .dat = fixture_path("weapons/fighter.dat"),
		.dnm = fixture_path("aircraft/plane.dnm"), .collision = fixture_path("crash/body.srf")};
	world.input.assignment = control_assignment_default();
	mu_test(mode_start(world, {.kind = ModeKind::LESSON, .lesson = lesson, .scenery = "TEST_BASE", .aircraft = aircraft, .start = start}).empty());
	sim_advance(world, SIM_DT);
}

TEST_SUITE_TWICE(test_lesson_is_enough_to_land) {
	_fly_by({{6, 1}, {8, 1}, {10, 1}}, [](World& world) { _begin(world, "TEST_PLANE"); }); // as fast as a jet, it needs quick hands
}

TEST_SUITE_TWICE(test_lesson_landing) {
	_fly_by({{5, 1}, {7, 1}, {10, 1}}, [](World& world) { _begin(world, "TEST_PLANE", "", LessonKind::LANDING); });

	World world {};
	_begin(world, "TEST_PLANE", "", LessonKind::LANDING);
	const auto& self = world.mode.lesson;
	const auto& runway = self.runway;
	auto& player = *world.camera.aircraft;
	mu_test(mode_status_text(world) == "LANDING  STEP 1/2");
	mu_test(std::abs(player.velocity.x) < 1 && runway.touchdown.z - player.translation.z > 4900);

	// beside the runway, and too far: once more, before it touches
	const auto fly_at = [&](const glm::vec3& way) {
		world.mode.lesson.step = LessonStep::LAND;
		airfield_put_in_air(player, runway.touchdown + way, 0, 60);
		player.controls.throttle = 0;
		sim_advance(world, SIM_DT);
		return self.step;
	};
	mu_test(fly_at({0, -15, 100}) == LessonStep::LAND);
	mu_test(fly_at({runway.width, -15, 100}) == LessonStep::CLIMB);
	mu_test(_says(world, "ONCE MORE AROUND THE RUNWAY, FULL POWER (HOLD Q)") && mode_status_text(world) == "LANDING  ONCE MORE");
	mu_test(fly_at({0, -30, 300}) == LessonStep::CLIMB);

	// who touches the grass has missed it
	fly_at({200, -2 - player.landing_gear.rest_height, 100});
	player.controls.gear = {1, 1};
	for (int i = 0; i < 60 * 60 && world.mode.is_running; i++) {
		player.orientation = {1, 0, 0, 0};
		player.angular_velocity = {};
		player.velocity = {0, aircraft_on_ground(player) ? player.velocity.y : 1, aircraft_on_ground(player) ? std::max(player.velocity.z - 0.1f, 0.0f) : 60};
		sim_advance(world, SIM_DT);
	}
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason == "YOU MISSED THE RUNWAY");
}

TEST_SUITE_TWICE(test_lesson_stall) {
	World world {};
	_begin(world, "TEST_PLANE", "", LessonKind::STALL);
	const auto& self = world.mode.lesson;
	const auto& result = world.flight_result;
	auto& player = *world.camera.aircraft;
	const float stall = aircraft_stall_speed(player, air_density_at(2500));
	const auto fly = [&](float height, float speed, float aoa, float spin = 0) { // aoa in degrees, spin in radians/s to the right
		const float throttle = player.controls.throttle;
		airfield_put_in_air(player, {0, -height, 0}, 0, speed);
		player.orientation = glm::angleAxis(glm::radians(-aoa), glm::vec3{1, 0, 0}) * player.orientation;
		if (aircraft_angles(player).front.y > 0) {
			player.orientation = glm::inverse(player.orientation);
		}
		player.angular_velocity = glm::inverse(player.orientation) * glm::vec3{0, 0, spin};
		player.controls.throttle = throttle;
		sim_advance(world, SIM_DT);
	};
	mu_test(-player.translation.y > 2000 && !aircraft_on_ground(player));
	mu_test(mode_status_text(world) == (test_is_realistic ? "STALL AND SPIN  STEP 1/7" : "STALL AND SPIN  STEP 1/3"));
	mu_test(self.step == LessonStep::SLOW_DOWN && _says(world, "POWER OFF (HOLD A)"));
	player.controls.throttle = 0;
	fly(2500, 2 * stall, 2);
	mu_test(self.step == LessonStep::SLOW_DOWN);
	fly(2500, 1.25f * stall, 5);
	mu_test(self.step == LessonStep::STALL && _says(world, "LIFT THE NOSE (HOLD DOWN ARROW) UNTIL IT STALLS"));
	fly(2500, 0.9f * stall, 30);
	mu_test(self.step == LessonStep::RECOVER && _says(world, "STALLED, THE WINGS DON'T CARRY IT. LOWER THE NOSE (HOLD UP ARROW)"));
	fly(2500, 1.5f * stall, 3);
	mu_test(_says(world, "IT FLIES AGAIN. FULL POWER (HOLD Q)"));
	player.controls.throttle = 1;
	fly(2500, 1.5f * stall, 3);
	if (!test_is_realistic) {
		mu_test(result.outcome == FlightOutcome::SUCCESS && result.reason.find("ONLY A REALISTIC FLIGHT HAS SPINS") != mu::Str::npos);
		mu_test(!world.mode.is_running);
		return;
	}

	mu_test(self.step == LessonStep::SPIN_BEGIN && _says(world, "NOW A SPIN. POWER OFF (HOLD A)"));
	player.controls.throttle = 0;
	fly(2500, 1.5f * stall, 3);
	mu_test(self.step == LessonStep::SPIN_BEGIN && !_says(world, "HOLD DOWN ARROW")); // first slower, or it goes up like a rocket
	fly(2500, 0.9f * stall, 30);
	mu_test(self.step == LessonStep::SPIN_BEGIN && _says(world, "KEEP THE NOSE UP (HOLD DOWN ARROW), FULL RUDDER LEFT (HOLD Z)"));
	fly(2500, 0.9f * stall, 30, -2);
	mu_test(self.step == LessonStep::SPIN && _says(world, "IT SPINS"));
	fly(900, 0.9f * stall, 30, -2); // or after some seconds
	mu_test(self.step == LessonStep::SPIN_END);
	mu_test(_says(world, "TOO LOW, STICK TO THE MIDDLE, RUDDER RIGHT (HOLD C) UNTIL IT STOPS TURNING"));
	world.input.uses_touch = true;
	fly(1500, 0.9f * stall, 30, 2);
	mu_test(_says(world, "STICK TO THE MIDDLE, RUDDER LEFT (RUDDER) UNTIL IT STOPS TURNING"));
	player.controls.rudder = 1;
	fly(1500, 1.5f * stall, 3);
	mu_test(self.step == LessonStep::PULL_OUT || result.outcome == FlightOutcome::SUCCESS);
	fly(1500, 1.5f * stall, 3);
	mu_test(result.outcome == FlightOutcome::SUCCESS && result.reason == "YOU GOT OUT OF A STALL AND A SPIN");
}

TEST_SUITE_TWICE(test_lesson_stall_ends_before_the_ground) {
	World world {};
	_begin(world, "TEST_PLANE", "", LessonKind::STALL);
	auto& player = *world.camera.aircraft;
	airfield_put_in_air(player, {0, -900, 0}, 0, 90);
	sim_advance(world, SIM_DT);
	mu_test(world.mode.is_running && _says(world, "TOO LOW, FULL POWER (HOLD Q)"));
	airfield_put_in_air(player, {0, -380, 0}, 0, 90);
	sim_advance(world, SIM_DT);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && !player.damage.destroyed);
	mu_test(world.flight_result.reason == "TOO LOW. AS SOON AS IT STALLS: NOSE DOWN, FULL POWER, THEN LEVEL");
}

TEST_SUITE_TWICE(test_lesson_dogfight) {
	World world {};
	_begin(world, "TEST_FIGHTER", "", LessonKind::DOGFIGHT);
	const auto& self = world.mode.lesson;
	const auto enemy = [&]() -> Aircraft& { return world.aircrafts[world_find_aircraft(world, self.enemy)]; };
	const auto player = [&]() -> Aircraft& { return *world.camera.aircraft; };
	mu_test(world.aircrafts.size() == 2 && enemy().iff != player().iff && enemy().weapons.gun_rounds == 0);
	mu_test(player().weapons.counts[(int) WeaponKind::AIM9] == 2 && player().weapons.gun_rounds > 0);
	mu_test(self.step == LessonStep::FIND && _says(world, "TO THE ENEMY, WHERE THE ARROW POINTS"));

	// until the words are there, straight behind him
	const auto follow = [&](float distance, mu::StrView words) {
		for (int i = 0; i < 10 * 60 && world.mode.is_running && !_says(world, words); i++) {
			const auto& he = enemy();
			const float heading = heading_of(he.velocity);
			airfield_put_in_air(player(), he.translation - distance * heading_dir(heading), glm::degrees(heading), glm::length(he.velocity));
			sim_advance(world, SIM_DT);
		}
		return _says(world, words);
	};
	const auto press = [&](bool Events::* event) {
		world.events.*event = true;
		sim_advance(world, SIM_DT);
		world.events = {};
	};
	aircraft_unload_weapons(player());
	aircraft_load_weapon(player(), "AIM9", 1);
	player().weapons.selected = WeaponKind::GUN;
	mu_test(follow(2000, "CHOOSE THE MISSILE, AAM ("));
	press(&Events::select_weapon);
	mu_test(player().weapons.selected == WeaponKind::AIM9);
	mu_test(follow(2000, "LOCKED, HE HAS A BOX AROUND HIM. FIRE ("));
	press(&Events::fire_weapon);
	mu_test(world.projectiles.size() == 1);
	mu_test(follow(2000, "CHOOSE THE GUN (")); // it has hit him, and he flies on
	mu_test(self.step == LessonStep::GUN && enemy().damage.taken > 0 && !enemy().damage.destroyed);
	press(&Events::select_weapon);
	mu_test(player().weapons.selected == WeaponKind::GUN);
	mu_test(follow(500, "THE CROSS IS IN THE CIRCLE, FIRE ("));
	aircraft_damage(world, world_find_aircraft(world, self.enemy), 1000, DamageCause::WEAPON, {}, player().id);
	sim_advance(world, SIM_DT);
	mu_test(world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.reason == "YOU SHOT HIM DOWN");
	mu_test(world.flight_result.score == 0 && world.flight_result.medal == Medal::NONE && flight_points_text(world.flight_result).empty());

	mu_test(mode_start(world, ModeSettings(world.mode.settings)).empty()); // "Fly again"
	sim_advance(world, SIM_DT);
	mu_test(world.mode.is_running && self.kind == LessonKind::DOGFIGHT && self.step == LessonStep::FIND);
	aircraft_unload_weapons(player());
	player().weapons.gun_rounds = 0;
	sim_advance(world, SIM_DT);
	mu_test(world.flight_result.outcome == FlightOutcome::FAILURE && world.flight_result.reason.starts_with("NOTHING LEFT TO SHOOT WITH"));
}

TEST_SUITE_TWICE(test_lesson_goes_around) {
	World world {};
	_begin(world, "TEST_PLANE");
	auto& self = world.mode.lesson;
	auto& player = *world.camera.aircraft;
	const auto fly_at = [&](LessonStep step, const glm::vec3& position, float heading) {
		self.step = step;
		airfield_put_in_air(player, position, heading, 80);
		sim_advance(world, SIM_DT);
		return self.step;
	};
	mu_test(fly_at(LessonStep::BESIDE, self.rings[0], 180) == LessonStep::BEFORE);
	mu_test(fly_at(LessonStep::BEFORE, self.rings[1] + glm::vec3{2000, 0, 5000}, 180) == LessonStep::BEFORE);
	mu_test(fly_at(LessonStep::BEFORE, self.rings[1] + glm::vec3{2 * self.pass_radius, 0, 0}, 180) == LessonStep::FINAL); // beside is enough
	mu_test(fly_at(LessonStep::FINAL, self.rings[2], 180) == LessonStep::FINAL); // the wrong way
	mu_test(fly_at(LessonStep::FINAL, self.rings[2], 0) == LessonStep::LAND);

	// too near to come down, or beyond the runway without a touch: once more
	mu_test(fly_at(LessonStep::FINAL, self.runway.touchdown + glm::vec3{0, -150, -100}, 0) == LessonStep::BESIDE);
	mu_test(fly_at(LessonStep::LAND, self.runway.touchdown + glm::vec3{0, -50, self.runway.after + 100}, 0) == LessonStep::CLIMB);
	mu_test(world.mode.is_running);
}

TEST_SUITE(test_lesson_words) {
	World world {};
	_begin(world, "TEST_PLANE");
	auto& player = *world.camera.aircraft;
	const auto& messages = world.instruments.messages;
	const auto step = [&world] {
		sim_advance(world, SIM_DT);
	};
	mu_test(mode_status_text(world) == "FIRST FLIGHT  STEP 1/8");
	world.input.assignment = control_assignment_default();
	player.controls.wheel_brake = false;
	step();
	mu_test(_says(world, "FULL POWER (HOLD Q)") && messages.size() == 1);
	player.controls.wheel_brake = true;
	step();
	mu_test(_says(world, "BRAKE OFF (B)") && messages.size() == 1); // in place of the other

	world.input.assignment = control_assignment_from_str("KEY P THROTTLEUP", "");
	player.controls.wheel_brake = false;
	step();
	mu_test(_says(world, "FULL POWER (HOLD P)"));
	world.input.uses_touch = true;
	step();
	mu_test(_says(world, "FULL POWER (RIGHT SLIDER)"));
	player.controls.throttle = 1;
	step();
	mu_test(_says(world, "KEEP STRAIGHT. AT ")); // no pedals there

	// who is slow in the air has to hear only that, whatever else is wrong
	airfield_put_in_air(player, {3000, -300, 0}, 90, 20);
	world.mode.lesson.step = LessonStep::BESIDE;
	step();
	mu_test(_says(world, "TOO SLOW, FULL POWER"));

	// one tap at a time, or it goes up and down in waves. Who leans too much has to hold the key
	world.input = {};
	world.input.assignment = control_assignment_default();
	airfield_put_in_air(player, world.mode.lesson.rings[0] + glm::vec3{0, 100, 5000}, 180, 90);
	player.velocity.y = 15;
	world.mode.lesson.nose_time = -10; // it has waited for the last tap
	step();
	mu_test(_says(world, "TOO LOW, LIFT THE NOSE A LITTLE (TAP DOWN ARROW ONCE)"));
	player.orientation = glm::angleAxis(glm::radians(60.0f), player.orientation * glm::vec3{0, 0, 1}) * player.orientation;
	step();
	mu_test(_says(world, "TOO STEEP, ROLL ") && _says(world, "(HOLD "));

	mu_test(hud_shown(world).hud); // it speaks of numbers, so they are there from outside too
	message_show(world, "ANOTHER");
	mode_end(world);
	mu_test(messages.size() == 1 && messages[0].text == "ANOTHER");
	mu_test(!hud_shown(world).hud);
}

TEST_SUITE(test_lesson_needs_a_runway) {
	World world {};
	_begin(world, "TEST_PLANE", "AIR");
	mu_test(!world.mode.is_running && !world.mode.error.empty());
	mu_test(world.instruments.messages.size() == 1 && _says(world, "long runway"));
}

// as from the menu, on HAWAII
template<LessonKind KIND>
static void _begin_original(World& world) {
	fixture_world_init(world);
	world.scenery_templates = scenery_templates_from_dir(assets_path("scenery"));
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
	world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
	world.input.assignment = control_assignment_default();
	const auto setup = flight_setup_lesson(world, KIND);
	mu_test(setup.scenery == "HAWAII" && setup.player.aircraft == (KIND == LessonKind::DOGFIGHT ? "HAWK" : "CESSNA_172R"));
	mu_test(hook_mode_begin(world, setup).empty());
	sim_advance(world, SIM_DT);
}

TEST_SUITE_TWICE(test_assets_lesson) {
	TEST_NEEDS_ASSETS()
	_fly_by({{5, 2}, {10, 4}}, _begin_original<LessonKind::FIRST_FLIGHT>);
}

TEST_SUITE_TWICE(test_assets_lesson_landing) {
	TEST_NEEDS_ASSETS()
	_fly_by({{3, 1}, {5, 2}, {7, 3}, {10, 4}}, _begin_original<LessonKind::LANDING>);
}

TEST_SUITE_TWICE(test_assets_lesson_stall) {
	TEST_NEEDS_ASSETS()
	_fly_by({{3, 1}, {5, 2}, {7, 3}, {10, 4}}, _begin_original<LessonKind::STALL>);
}

TEST_SUITE_TWICE(test_assets_lesson_dogfight) {
	TEST_NEEDS_ASSETS()
	_fly_by({{3, 1}, {5, 2}, {7, 3}, {10, 4}}, _begin_original<LessonKind::DOGFIGHT>);
}
