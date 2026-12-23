#include "src/vehicle.h"
#include "tests/airfield.h"
#include "tests/test.h"

// a truck of an airfield, on the runway and with its front to the north
static int _drive(World& world, glm::vec3 pos = {0, 0, 0}) {
	airfield_world_init(world);
	auto& ground_obj_template = world.ground_obj_templates["TEST_FUEL_TRUCK"];
	ground_obj_template.short_name = "TEST_FUEL_TRUCK";
	ground_obj_template.dat = fixture_path("modes/fuel_truck.dat");
	ground_obj_template.main = ground_obj_template.coll_srf = fixture_path("aircraft/tetra.srf");
	world.aircrafts[0].translation = {2000, -2, 0};
	world.ground_objs.push_back(ground_obj_new(ground_obj_template, transformation_matrix(pos, {})));
	sim_load(world);
	const int index = world.ground_objs.size() - 1;
	mu_test(vehicle_enter(world, index) && vehicle_index(world) == index && world.camera.aircraft == nullptr);
	return index;
}

TEST_SUITE(test_vehicle_drive) {
	World world {};
	const int index = _drive(world);
	const auto truck = [&]() -> const GroundObj& { return world.ground_objs[index]; };

	world.events.throttle_to_max = true;
	sim_advance(world, 2);
	mu_test(world.vehicle.throttle == 1 && truck().speed == 0); // it begins with the brake
	world.events.brake = true; // the key B
	sim_advance(world, 2);
	mu_test(std::abs(truck().speed - 8) < 0.2f); // MAXACCEL 4m/s
	sim_advance(world, 8);
	mu_test(std::abs(truck().speed - 20) < 0.01f); // MAXSPEED 72km/h
	mu_test(truck().translation.z > 100 && std::abs(truck().translation.x) < 0.1f);

	world.events.stick_right = true;
	sim_advance(world, 1);
	mu_test(truck().angles.front.x > 0.2f && truck().translation.x > 1);
	world.events.stick_right = false;

	world.events.brake = true;
	sim_advance(world, 4); // MAXBRAKE 8m/s
	mu_test(truck().speed == 0);

	world.events.reverser_toggle = true;
	world.events.brake = true;
	const auto from = truck().translation;
	sim_advance(world, 4);
	mu_test(std::abs(truck().speed + 5) < 0.01f); // MAXSPDRV 18km/h
	mu_test(glm::dot(truck().translation - from, truck().angles.front) < -10);

	vehicle_leave(world);
	sim_advance(world, 1);
	mu_test(vehicle_index(world) == -1 && truck().speed == 0);
}

TEST_SUITE(test_vehicle_blocked) {
	World world {};
	const int index = _drive(world);
	auto& house_template = world.ground_obj_templates["TEST_TRUCK"];
	world.ground_objs.push_back(ground_obj_new(house_template, transformation_matrix({0, 0, 60}, {})));
	sim_load(world);
	world.vehicle.throttle = 1;
	world.vehicle.brake = false;
	sim_advance(world, 15);
	mu_test(world.ground_objs[index].speed == 0);
	mu_test(world.ground_objs[index].translation.z > 40 && world.ground_objs[index].translation.z < 60);
	mu_test(!world.ground_objs[index].damage.destroyed);
}

// Turrets come from the .dat with the weapons, this one is made up
TEST_SUITE(test_vehicle_weapon) {
	World world {};
	const int index = _drive(world);
	world.ground_objs[index].dat.map["USERCTRL"] = "DRIVE GUN SAM";
	Turret gun {};
	gun.min = {-3, 0};
	gun.max = {3, 1.5f};
	gun.speed = {2, 2};
	gun.weapon.rounds = 100;
	gun.weapon.interval = 0.1f;
	gun.weapon.power = 1;
	gun.weapon.speed = 800;
	gun.weapon.range = 3000;
	gun.weapon.anti_air = true;
	world.ground_objs[index].turrets = {gun};
	mu_test(vehicle_enter(world, index) && world.vehicle.weapons.size() == 1); // no SAM without a launcher

	world.aircrafts[0].iff = 1;
	airfield_put_in_air(world.aircrafts[0], {0, -400, 400}, 0, 0);
	world.aircrafts[0].should_be_loaded = false;
	world.events.select_weapon = true;
	sim_advance(world, SIM_DT);
	mu_test(world.vehicle.selected == WeaponKind::GUN);

	world.events.stick_back = true; // the cross goes up, 45 degrees
	for (int i = 0; i < 60 && world.vehicle.aim.y < 0.78f; i++) {
		airfield_put_in_air(world.aircrafts[0], {0, -400, 400}, 0, 0);
		sim_advance(world, SIM_DT);
	}
	world.events.stick_back = false;
	const auto aim = vehicle_aim(world);
	mu_test(aim.y < -0.6f && aim.z > 0.6f);
	sim_advance(world, SIM_DT);
	mu_test(world.ground_objs[index].turrets[0].weapon.target == world.aircrafts[0].id);

	mu_test(world.projectiles.empty()); // not by itself
	world.events.fire_weapon = true;
	for (int i = 0; i < 180 && world.aircrafts[0].damage.taken == 0; i++) {
		airfield_put_in_air(world.aircrafts[0], {0, -400, 400}, 0, 0);
		sim_advance(world, SIM_DT);
	}
	world.events.fire_weapon = false;
	mu_test(world.aircrafts[0].damage.taken > 0);
	mu_test(!world.damage_events.empty() && world.damage_events.back().attacker == world.vehicle.id);

	world.aircrafts[0].iff = 0; // not at friends
	sys::vehicle_update(world);
	mu_test(world.ground_objs[index].turrets[0].weapon.target == 0);

	world.events.select_weapon = true;
	sim_advance(world, SIM_DT);
	mu_test(world.vehicle.selected == WeaponKind::NONE); // the wheel again
}

// The trigger takes the weapon in hand, and a player doesn't wait for his launcher as long as others may have to
TEST_SUITE(test_vehicle_trigger) {
	World world {};
	const int index = _drive(world);
	world.ground_objs[index].dat.map["USERCTRL"] = "DRIVE SAM";
	Turret launcher {};
	launcher.min = {-3, 0};
	launcher.max = {3, 1.5f};
	launcher.speed = {2, 2};
	launcher.weapon.kind = WeaponKind::AIM9;
	launcher.weapon.rounds = 10;
	launcher.weapon.interval = 2; // SAMRLOAD 2 90
	launcher.weapon.interval_max = 90;
	launcher.weapon.speed = 1;    // so slow that none arrives
	launcher.weapon.range = 8000;
	launcher.weapon.anti_air = true;
	world.ground_objs[index].turrets = {launcher};
	mu_test(vehicle_enter(world, index) && world.vehicle.selected == WeaponKind::NONE);

	world.aircrafts[0].iff = 1;
	world.aircrafts[0].should_be_loaded = false;
	world.events.fire_weapon = true;
	for (int i = 0; i < 60 * 11; i++) {
		airfield_put_in_air(world.aircrafts[0], {0, -100, 2000}, 0, 0);
		sim_advance(world, SIM_DT);
	}
	mu_test(world.vehicle.selected == WeaponKind::AIM9);
	fmt::print(stderr, "{} left\n", world.ground_objs[index].turrets[0].weapon.rounds);
	mu_test(world.ground_objs[index].turrets[0].weapon.rounds <= 5);
}

TEST_SUITE(test_vehicle_view) {
	World world {};
	const int index = _drive(world);
	world.camera.mode = CameraMode::Cockpit;
	sys::camera_update(world);
	mu_test(std::abs(world.camera.position.y + 2) < 0.1f && world.camera.front.z > 0.99f); // COCKPITP 0m 2m 1m
	world.events.outside_cycle = true;
	sys::camera_update(world);
	mu_test(world.camera.position.z < world.ground_objs[index].translation.z - 10);
	sys::hud_prepare_render(world);
	const auto shows = [&world](mu::StrView word) {
		const auto& texts = world.canvas.hud_geoms.list_texts;
		return std::any_of(texts.begin(), texts.end(), [&word](const auto& text) { return text.text == word; });
	};
	mu_test(shows("HEADING 360") && !shows("0.0 KM"));

	// an enemy to the east, the arrow points to the right
	auto& enemy = world.aircrafts[0];
	enemy.iff = world.ground_objs[index].spawn.iff + 1;
	enemy.translation = world.ground_objs[index].translation + glm::vec3{3000, 0, 0};
	auto& lines = world.canvas.hud_geoms.list_lines;
	lines.clear();
	sys::hud_prepare_render(world);
	mu_test(shows("3.0 KM") && lines.size() == 3);
	mu_test(lines[0].p1.x > lines[0].p0.x && std::abs(lines[0].p1.y - lines[0].p0.y) < 0.001f);
}

TEST_SUITE(test_vehicle_refused) {
	World world {};
	airfield_world_init(world);
	world.ground_objs.push_back(ground_obj_new(world.ground_obj_templates["TEST_TRUCK"], transformation_matrix({}, {})));
	sim_load(world);
	mu_test(!vehicle_enter(world, world.ground_objs.size() - 1)); // no USERCTRL
	mu_test(world.vehicle.id == 0);
}

TEST_SUITE(test_assets_vehicle) {
	TEST_NEEDS_ASSETS();

	World world {};
	world.headless = true;
	fixture_world_init(world);
	sim_load(world);
	world.aircrafts[0].translation = {2000, -2, 0}; // not in the way
	int drivable = 0;
	for (const auto& [name, ground_obj_template] : ground_obj_templates_from_dir(assets_path("ground"))) {
		auto ground_obj = ground_obj_new(ground_obj_template, transformation_matrix({0, 0, 0}, {}));
		ground_obj.dat = datmap_from_dat_file(ground_obj_template.dat);
		if (!vehicle_is_controllable(ground_obj)) {
			continue;
		}
		world.ground_objs = {ground_obj};
		sim_load(world);
		mu_test(vehicle_enter(world, 0));
		if (!world.vehicle.drives) {
			continue;
		}
		drivable++;
		world.vehicle.throttle = 1;
		world.vehicle.brake = false;
		sim_advance(world, 10);
		mu_test(world.ground_objs[0].speed > 5 && world.ground_objs[0].translation.z > 30);
	}
	mu_test(drivable >= 3);
}
