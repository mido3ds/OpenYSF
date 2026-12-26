#include <filesystem>

#include "src/config.h"
#include "tests/airfield.h"
#include "tests/test.h"

// a game of the user, and another one that uses the same files
struct RecordsTest {
	std::filesystem::path dir = std::filesystem::temp_directory_path() / mu::str_tmpf("openysf-test-records-{}", test_unique_number()).c_str();
	RecordsTest() { SDL_setenv_unsafe("OPENYSF_CONFIG_DIR", dir.string().c_str(), 1); }
	~RecordsTest() { std::filesystem::remove_all(dir); }
};

TEST_SUITE(test_records) {
	RecordsTest test;
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	World world {}, other {};
	mu_test(!record_offer(world, "lap NOWHERE", 1) && !std::filesystem::exists(test.dir)); // nobody has loaded the files of the user
	world.records = {};
	config_load(world);
	config_load(other);

	const auto lap = record_of_mode(ModeKind::RACE, "TEST_BASE"), score = record_of_mode(ModeKind::INTERCEPT, "TEST_BASE");
	mu_test(record_of_mode(ModeKind::FREE_FLIGHT, "TEST_BASE").empty());
	mu_test(record_text(world, lap).empty());
	mu_test(!record_offer(world, lap, 83.4f)); // there was nothing to beat
	mu_test(!record_offer(world, lap, 90) && record_text(world, lap) == "1:23.4");
	mu_test(record_offer(world, lap, 80) && record_text(world, lap) == "1:20.0");
	mu_test(!record_offer(world, score, 200) && !record_offer(world, score, 100) && record_offer(world, score, 700));
	mu_test(record_text(world, score) == "700");
	mu_test(!record_offer(world, "", 1) && !record_offer(world, lap, NAN) && world.records.best.size() == 2);
	mu_test(record_of_medal(score) == "medal intercept TEST_BASE" && record_of_medal(lap) == "medal race TEST_BASE" && record_of_medal("").empty());

	// neither game forgets what the other one has written since
	mu_test(!record_offer(other, "landing A PLANE", 0.508f) && record_text(other, "landing A PLANE") == "100 ft/min");
	mu_test(!record_offer(other, score, 600) && record_text(other, score) == "700");
	World later {};
	config_load(later);
	mu_test(later.records.best.size() == 3 && record_text(later, lap) == "1:20.0" && record_text(later, score) == "700");

	// what isn't understood is left out
	const auto path = (test.dir / "records.cfg").string();
	mu_test(config_write_file(path, "x\n5\n-1 lap A\nnan lap B\n1e999 lap C\nlap D 5\n\n7 lap E\n7").empty());
	World broken {};
	config_load(broken);
	mu_test(broken.records.best.size() == 1 && record_text(broken, "lap E") == "0:07.0");

	// A file from before there were medals. Its scores stay, and since then the same flight has only got more points.
	mu_test(config_write_file(path, "83.4 lap A\n0.5 landing A PLANE\n1500 score intercept A\n550 score mission b/c d.yfs\n").empty());
	World old {};
	config_load(old);
	const auto medal = record_of_medal("score intercept A");
	mu_test(record_text(old, "score intercept A") == "1500" && record_text(old, medal).empty());
	mu_test(!record_offer(old, medal, 2) && !record_offer(old, medal, 1) && record_text(old, medal) == "silver medal" && record_offer(old, medal, 3));
	config_load(later);
	mu_test(later.records.best.size() == 7 && record_text(later, medal) == "gold medal" && record_text(later, "score mission b/c d.yfs") == "550");
	mu_test(config_write_file(path, "900 medal race A\n0 medal race B\n").empty()); // nobody else writes that
	World wrong {};
	config_load(wrong);
	mu_test(record_text(wrong, "medal race A") == "gold medal" && record_text(wrong, "medal race B") == "bronze medal");
}

// 12 m above the runway of the airfield it sinks that fast until it's down, returns what the player is told
static mu::Str _land(World& world, float sink, float x = 0) {
	auto& self = *world.camera.aircraft;
	airfield_put_in_air(self, {x, -12 - self.landing_gear.rest_height, -1000}, 0, 60);
	self.controls.gear = {1, 1};
	self.controls.throttle = self.engine.speed_percent = 0;
	world.instruments.messages.clear();
	for (int i = 0; i < 60 * 30 && !aircraft_on_ground(self); i++) {
		self.orientation = {1, 0, 0, 0};
		self.angular_velocity = {};
		self.velocity = {0, sink, 60};
		sim_advance(world, SIM_DT);
	}
	mu_test(aircraft_on_ground(self));
	for (int i = 0; i < 180; i++) { // held down, a plane without a pilot bounces as it likes
		self.velocity.y = std::max(self.velocity.y, 0.0f);
		sim_advance(world, SIM_DT);
	}
	for (const auto& message : world.instruments.messages) {
		if (message.text.starts_with("LANDING: ")) {
			return message.text;
		}
	}
	return {};
}

TEST_SUITE_TWICE(test_landing) {
	World world {};
	airfield_world_init(world);
	mu_test(world.camera.aircraft && world.camera.aircraft->pilot.order.task == PilotTask::NONE);
	sim_advance(world, 3);
	mu_test(world.landing.text.empty()); // it has only stood there

	mu_test(_land(world, 2).starts_with("LANDING: FIRM, 39"));
	const auto soft = _land(world, 1);
	mu_test(soft.starts_with("LANDING: SMOOTH, 1") && soft.ends_with(", YOUR BEST"));
	mu_test(!_land(world, 1.4f).ends_with("BEST"));
	mu_test(_land(world, 4).starts_with("LANDING: HARD, "));
	const auto beside = _land(world, 0.8f, 300);
	mu_test(beside.find("NOT ON A RUNWAY") != mu::Str::npos && !beside.ends_with("BEST"));
	mu_test(world.landing.text.ends_with("not on a runway"));

	// a computer lands for him
	pilot_command(*world.camera.aircraft, {.task = PilotTask::CIRCLE, .altitude = 500, .speed = 60});
	mu_test(_land(world, 1).empty());
	pilot_disengage(*world.camera.aircraft);

	// and nobody praises a wreck
	mu_test(_land(world, 12).empty());
	mu_test(world.camera.aircraft->damage.destroyed && world.landing.text.empty());
}
