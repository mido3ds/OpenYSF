// Where the flight model, the ground of a scenery and crashes meet.
#include "tests/fixtures.h"
#include "tests/test.h"

// The plane of tests/fixtures/crash in scenery/hills.fld, with its nose to the east.
// There is a slope from x=-1000, 10 m up in 100 m to the east, and a plateau of 80 m at (1000..2000, 0..1000).
static Aircraft& _in_hills(World& world, glm::vec3 position, glm::vec3 velocity = {}) {
	fixture_world_init(world);
	world.camera.aircraft = nullptr; // nobody holds the stick
	world.scenery.scenery_template.fld = fixture_path("scenery/hills.fld");
	world.scenery.scenery_template.stp = fixture_path("scenery/hills.stp");
	auto& aircraft_template = world.aircrafts[0].aircraft_template;
	aircraft_template.dat = fixture_path("crash/plane.dat");
	aircraft_template.collision = fixture_path("crash/body.srf");
	sim_load(world);

	auto& self = world.aircrafts[0];
	self.translation = position;
	self.velocity = velocity;
	self.orientation = glm::quat_cast(transformation_matrix({}, {-RADIANS_MAX / 4, 0, 0}));
	self.should_be_parked = velocity == glm::vec3{};
	self.controls.gear = {1, 1};
	self.controls.throttle = self.engine.speed_percent = 0;
	self.controls.wheel_brake = true;
	return self;
}

static float _above_ground(const World& world, const Aircraft& self) {
	return aircraft_altitude(self, scenery_surface_at(world.scenery, self.translation.x, self.translation.z).y);
}

TEST_SUITE_TWICE(test_terrain_parked_on_slope) {
	World world {};
	auto& self = _in_hills(world, {-950, -5.5f, 100});
	sim_advance(world, SIM_DT);
	const glm::vec3 up_the_slope = glm::normalize(glm::vec3{100, -10, 0});
	mu_test(glm::distance(aircraft_angles(self).front, up_the_slope) < 0.01f);

	const auto start = self.translation;
	sim_advance(world, 10);
	mu_test(aircraft_on_ground(self));
	mu_test(self.velocity == glm::vec3{});
	mu_test(glm::distance(self.translation, start) < 0.05f);
	for (int i = 0; i < 3; i++) {
		const auto wheel = self.translation + self.orientation * self.landing_gear.wheels[i];
		mu_test(std::abs(wheel.y - scenery_surface_at(world.scenery, wheel.x, wheel.z).y) < 0.05f);
	}
	mu_test(self.damage.taken == 0);

	// without brakes it rolls back to the plain
	self.controls.wheel_brake = false;
	sim_advance(world, 20);
	mu_test(self.translation.x < -1000);
	mu_test(std::abs(_above_ground(world, self) - 1) < 0.1f);
	mu_test(self.damage.taken == 0);
}

TEST_SUITE_TWICE(test_terrain_rolls_up_the_slope) {
	World world {};
	auto& self = _in_hills(world, {-1040, -1, 100}, {25, 0, 0});
	self.controls.wheel_brake = false;
	for (int i = 0; i < 180; i++) {
		sim_advance(world, SIM_DT);
		mu_test(_above_ground(world, self) > 0.5f);
	}
	mu_test(self.translation.x > -990);
	mu_test(self.translation.y < -2);
	mu_test(self.damage.taken == 0);
}

TEST_SUITE_TWICE(test_terrain_landing_on_plateau) {
	World good {}, hill {};
	auto& self = _in_hills(good, {1100, -82, 500}, {60, 2, 0});
	sim_advance(good, 15);
	mu_test(self.damage.taken == 0);
	mu_test(self.velocity == glm::vec3{});
	mu_test(almost_equal(self.translation.y, -81));
	mu_test(self.translation.x > 1200 && self.translation.x < 1900);

	// into its side
	auto& low = _in_hills(hill, {900, -40, 500}, {100, 0, 0});
	low.controls.gear = {0, 0};
	sim_advance(hill, 3);
	mu_test(low.damage.destroyed);
	mu_test(low.damage.cause == DamageCause::GROUND);
	// and falls down there, it doesn't get to the top
	mu_test(low.translation.x < 1000);
	for (int i = 0; i < 20; i++) {
		sim_advance(hill, 1);
		mu_test(low.translation.y > -41 && low.translation.y < 5);
	}
	mu_test(low.translation.x > 950 && low.translation.x < 1000);
	mu_test(low.velocity == glm::vec3{});
	mu_test(low.translation.y > -10);
}

// 60 degrees up to the east from x=0, as mountains are
static void _slides_down(int seconds) {
	World world {};
	auto& self = _in_hills(world, {-100, -300, 3000}, {200, 0, 0});
	auto mountain = std::move(world.scenery.root_fld.terr_meshes[0]); // the slope of the file, 100 x 200 m
	mountain.nodes_height = {{0, 1700}, {0, 1700}};
	mountain.scale = {1000, 2000};
	mountain.translation = {0, 0, 2000};
	world.scenery.root_fld.terr_meshes = {std::move(mountain)};
	world.scenery.root_fld.should_be_transformed = true;
	self.controls.gear = {0, 0};
	sim_advance(world, SIM_DT);
	const auto slope = scenery_surface_at(world.scenery, 200, 3000);
	mu_test(std::abs(slope.y + 340) < 20 && slope.normal.y > -0.6f);

	float highest = 0;
	for (int i = 0; i < seconds * 60; i++) {
		sim_advance(world, SIM_DT);
		highest = std::min(highest, self.translation.y);
		mu_test(_above_ground(world, self) > -3);
	}
	mu_test(self.damage.destroyed && self.damage.cause == DamageCause::GROUND);
	mu_test(highest > -330);
	mu_test(self.translation.y > -20 && self.velocity == glm::vec3{}); // slid down to the plain
}

TEST_SUITE(test_terrain_wreck_stays_below_the_summit) {
	_slides_down(60);
}

// it hits the slope with another speed, so it takes a bit longer until it doesn't tremble anymore between the slope and the plain
TEST_SUITE_REALISTIC(test_terrain_wreck_stays_below_the_summit_realistic) {
	_slides_down(90);
}

// BASEELV: y=0 is that high above the sea
TEST_SUITE_TWICE(test_terrain_base_elevation) {
	const auto drag = [](float altitude, float base_elevation) {
		World world {};
		auto& self = _in_hills(world, {0, -altitude, 0}, {150, 0, 0});
		world.scenery.root_fld.base_elevation = base_elevation;
		sim_advance(world, SIM_DT);
		return self.forces.drag;
	};
	mu_test(std::abs(drag(1000, 2000) / drag(3000, 0) - 1) < 0.001f);
	mu_test(drag(1000, 2000) < 0.9f * drag(1000, 0));
}
