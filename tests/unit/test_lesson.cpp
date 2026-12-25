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
static void _obey(World& world, const Hands& hands) {
	constexpr int FRAMES = 10;
	static thread_local mu::Vec<mu::Str> read;
	if (world.mode.lesson.step == LessonStep::POWER) {
		read.clear();
	}
	const auto& messages = world.instruments.messages;
	read.push_back(messages.empty() ? "" : messages.back().text);
	const auto& text = read[std::max((int) read.size() - 1 - hands.reaction, 0)];
	if (const auto& self = *world.camera.aircraft; read.size() < 2 || read[read.size()-2] != read.back()) { // to see where it goes wrong
		mu::log_info("{:.0f}s step {} at {:.0f} {:.0f} {:.0f}, {:.0f} m/s: {}", world.sim.time, (int) world.mode.lesson.step + 1,
			self.translation.x, self.translation.z, -self.translation.y, aircraft_airspeed(self), read.back());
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
	const bool taps_nose = since % 6 == 0 || says("TOO SLOW"); // once, and again after a second if it still says so
	for (int i = 0; i < FRAMES; i++) {
		events.stick_back = lifts && i < press && (taps_nose || aircraft_on_ground(*world.camera.aircraft));
		events.stick_front = lowers && i < press && taps_nose;
		events.stick_left = says("ROLL LEFT") && i < press;
		events.stick_right = says("ROLL RIGHT") && i < press;
		events.throttle_increase = says("FULL POWER") || (says("MORE POWER") && controls.throttle < throttle);
		events.throttle_decrease = says("POWER OFF") || (says("LESS POWER") && controls.throttle > throttle);
		sim_advance(world, SIM_DT);
	}
}

// Is it down again without a crash?
static bool _lands(World& world, const Hands& hands) {
	constexpr int SECONDS = 900;
	const auto& self = world.mode.lesson;
	float lowest = INFINITY; // on the way through the rings
	for (int i = 0; i < 6 * SECONDS && world.mode.is_running; i++) {
		_obey(world, hands);
		if (self.step >= LessonStep::BESIDE && self.step <= LessonStep::FINAL) {
			lowest = std::min(lowest, self.runway.touchdown.y - world.camera.aircraft->translation.y);
		}
	}
	const bool lands = world.flight_result.outcome == FlightOutcome::SUCCESS && world.flight_result.reason == "LANDED SAFELY";
	mu::log_info("taps of {} steps, {}/6 s to react: {} after {:.0f} s, never lower than {:.0f} m", hands.taps, hands.reaction,
		lands ? "lands" : "doesn't land", world.sim.time, lowest);
	mu_test(!lands || lowest > self.altitude / 2);
	return lands;
}

// The last bit of a number decides how a flight goes on, so on the compiler too: one may fail. Of 48 with the Cessna, by hands that tap for 3 to 10
// steps and need 1 to 4 sixths of a second, 48 landed. A jet needs quick ones.
static void _fly_by(std::initializer_list<Hands> all_hands, void (*begin)(World&)) {
	int landed = 0;
	for (const auto& hands : all_hands) {
		World world {};
		begin(world);
		mu_test(world.mode.is_running);
		landed += _lands(world, hands);
	}
	mu_test(landed >= (int) all_hands.size() - 1);
}

static void _begin(World& world, const char* aircraft, const char* start = "") {
	fixture_world_init(world);
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	_scenery_templates_from_lst_file(fixture_path("modes/scenery_modes.lst"), world.scenery_templates);
	_ground_obj_templates_from_lst_file(fixture_path("modes/ground_modes.lst"), world.ground_obj_templates);
	_aircraft_templates_from_lst_file(fixture_path("modes/air_modes.lst"), world.aircraft_templates);
	mu_test(mode_start(world, {.kind = ModeKind::LESSON, .scenery = "TEST_BASE", .aircraft = aircraft, .start = start}).empty());
	sim_advance(world, SIM_DT);
}

TEST_SUITE_TWICE(test_lesson_is_enough_to_land) {
	_fly_by({{5, 1}, {7, 1}, {10, 1}}, [](World& world) { _begin(world, "TEST_PLANE"); });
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

// On HAWAII with the Cessna, as from the menu
TEST_SUITE_TWICE(test_assets_lesson) {
	TEST_NEEDS_ASSETS()

	_fly_by({{5, 2}, {10, 4}}, [](World& world) {
		fixture_world_init(world);
		world.scenery_templates = scenery_templates_from_dir(assets_path("scenery"));
		world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));
		world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
		const auto setup = flight_setup_lesson(world);
		mu_test(setup.scenery == "HAWAII" && setup.player.aircraft == "CESSNA_172R");
		mu_test(hook_mode_begin(world, setup).empty());
		sim_advance(world, SIM_DT);
	});
}
