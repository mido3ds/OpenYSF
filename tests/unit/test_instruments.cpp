#include "src/hud.h"
#include "src/radar.h"
#include "tests/fixtures.h"
#include "tests/test.h"

// What the instruments show, the pilot feels and the radar sees.

static bool _near(float a, float b, float tolerance) {
	return std::abs(a - b) <= tolerance;
}

// a plane that flies, nobody holds the stick
static Aircraft& _plane(World& world, glm::vec3 position, glm::vec3 velocity) {
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& self = world.aircrafts[0];
	self.translation = position;
	self.velocity = velocity;
	self.acceleration = {};
	self.forces.ground = 0;
	return self;
}

TEST_SUITE(test_instruments_attitude) {
	for (const Attitude& a : {Attitude{0, 0, 0}, {90, 10, 0}, {200, -30, 45}, {359, 60, -100}, {45, 0, 170}}) {
		const auto b = attitude_from_orientation(orientation_from_attitude(a));
		mu_test(_near(a.heading, b.heading, 0.01f) && _near(a.pitch, b.pitch, 0.01f) && _near(a.bank, b.bank, 0.01f));
	}
	const auto nose = orientation_from_attitude({90, 30, 0}) * glm::vec3{0, 0, 1};
	mu_test(glm::distance(nose, glm::vec3(std::cos(glm::radians(30.0f)), -0.5f, 0)) < 0.001f); // to the east and up
	const auto wing = orientation_from_attitude({0, 0, 90}) * glm::vec3{1, 0, 0};
	mu_test(glm::distance(wing, glm::vec3(0, 1, 0)) < 0.001f); // the right one is down
}

// tables of the standard atmosphere
TEST_SUITE(test_instruments_airspeed) {
	constexpr float KNOT = 1852 / 3600.0f;
	mu_test(_near(speed_of_sound(0), 340.3f, 0.2f) && _near(speed_of_sound(11000), 295.1f, 0.2f) && _near(speed_of_sound(15000), 295.1f, 0.2f));

	mu_test(_near(indicated_airspeed(100, 0), 100, 0.1f)); // at the sea it's the same
	mu_test(indicated_airspeed(0, 5000) == 0);
	// Mach 0.8 at 35000 ft is 461 kt through the air and 272 kt calibrated
	const float speed = 0.8f * speed_of_sound(35000 * 0.3048f);
	mu_test(_near(speed / KNOT, 461, 1.5f));
	mu_test(_near(indicated_airspeed(speed, 35000 * 0.3048f) / KNOT, 272, 2));
	// 250 kt calibrated at 10000 ft are Mach 0.452
	mu_test(_near(indicated_airspeed(0.452f * speed_of_sound(3048), 3048) / KNOT, 250, 1.5f));
}

TEST_SUITE(test_instruments_flight_data) {
	World world {};
	auto& plane = _plane(world, {0, -1000, 0}, {0, -10, 100});
	auto& field = world.scenery.root_fld;

	auto data = flight_data(world, plane);
	mu_test(_near(data.altitude, 3280.8f, 0.5f));
	mu_test(_near(data.radio_altitude, 3280.8f, 10) && data.radio_altitude < data.altitude); // from the wheels
	mu_test(_near(data.vertical_speed, 1968.5f, 0.5f));
	const float airspeed = std::sqrt(100 * 100 + 10 * 10.0f);
	mu_test(_near(data.mach, airspeed / speed_of_sound(1000), 0.001f));
	mu_test(_near(data.airspeed, indicated_airspeed(airspeed, 1000) * 3600 / 1852, 0.1f));
	world.settings.hud.indicated_airspeed = false;
	mu_test(_near(flight_data(world, plane).airspeed, airspeed * 3600 / 1852, 0.1f));

	// the ground of a high field is above the sea
	field.base_elevation = 500;
	data = flight_data(world, plane);
	mu_test(_near(data.altitude, 1500 / 0.3048f, 0.5f) && _near(data.radio_altitude, 3280.8f, 10));

	// 350 from true north, magnetic north is 15 degrees east of it
	field.magnetic_variation = glm::radians(15.0f);
	plane.orientation = orientation_from_attitude({350, 5, -20});
	data = flight_data(world, plane);
	mu_test(_near(data.heading, 335, 0.01f) && _near(data.pitch, 5, 0.01f) && _near(data.bank, -20, 0.01f));
	field.magnetic_variation = glm::radians(-15.0f);
	mu_test(_near(flight_data(world, plane).heading, 5, 0.01f));

	// 3 degrees/s to the right, around the vertical axis
	plane.orientation = orientation_from_attitude({0, 0, 30});
	plane.angular_velocity = glm::inverse(plane.orientation) * glm::vec3{0, glm::radians(3.0f), 0};
	mu_test(_near(flight_data(world, plane).turn_rate, 3, 0.01f));

	// in a turn with the right bank the ball stays in the middle, without it it falls to the outside
	const float turn = GRAVITY * std::tan(glm::radians(30.0f));
	plane.acceleration = {turn, 0, 0};
	mu_test(_near(flight_data(world, plane).slip, 0, 0.01f));
	plane.acceleration = {};
	mu_test(flight_data(world, plane).slip == 1); // the right wing is low
	plane.orientation = orientation_from_attitude({0, 0, 0});
	plane.acceleration = {turn / 6, 0, 0};
	mu_test(flight_data(world, plane).slip < -0.2f);

	// WEIGFUEL 2t
	plane.mass.fuel = 500;
	mu_test(_near(flight_data(world, plane).fuel, 0.25f, 0.001f));

	// down and to the right of the nose
	plane.orientation = orientation_from_attitude({350, 5, 0});
	plane.velocity = {0, 0, 50};
	const auto direction = flight_data(world, plane).direction;
	mu_test(direction.x > 0.1f && direction.y > 0.05f && _near(glm::length(direction), 1, 0.001f));
	plane.velocity = {};
	mu_test(flight_data(world, plane).direction == glm::vec3(0, 0, 1));
}

TEST_SUITE(test_instruments_on_the_ground) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, 1);
	const auto data = flight_data(world, world.aircrafts[0]);
	mu_test(_near(data.radio_altitude, 0, 0.5f) && data.airspeed < 1 && _near(data.load, 1, 0.05f));
	mu_test(!world.instruments.stall && !world.instruments.pull_up);
}

TEST_SUITE(test_instruments_strain) {
	const auto after = [](float load, float seconds, float strain = 0) {
		for (float t = 0; t < seconds; t += SIM_DT) {
			strain = strain_advance(strain, load, SIM_DT);
		}
		return strain;
	};
	mu_test(after(1, 60) == 0 && after(5, 60) == 0 && after(-1, 60) == 0);
	mu_test(after(7, 5) > 0.3f && after(7, 5) < 1 && after(7, 13) == 1);
	mu_test(after(9, 7) == 1 && after(9, 2) < 0.5f);
	mu_test(after(-3, 5) == -1 && after(-2, 2) < 0);
	mu_test(after(1, 2, 1) < 0.6f && after(1, 5, 1) == 0 && after(1, 5, -1) == 0);

	// by the player, and only if it's wanted
	World world {};
	auto& plane = _plane(world, {0, -3000, 0}, {0, 0, 100});
	world.instruments.strain = 0.5f;
	sim_advance(world, SIM_DT);
	mu_test(world.instruments.strain > 0.4f && world.instruments.strain < 0.5f);
	world.settings.hud.blackout = false;
	sim_advance(world, SIM_DT);
	mu_test(world.instruments.strain == 0);
	world.settings.hud.blackout = true;
	world.instruments.strain = 0.5f;
	plane.damage.destroyed = true;
	sim_advance(world, SIM_DT);
	mu_test(world.instruments.strain == 0);
}

TEST_SUITE(test_instruments_stall_warning) {
	World world {};
	auto& plane = _plane(world, {0, -3000, 0}, {0, 0, 80});
	sim_advance(world, SIM_DT);
	mu_test(!world.instruments.stall);
	plane.orientation = orientation_from_attitude({0, 25, 0}); // CRITAOAP is 20
	plane.velocity = {0, 0, 80};
	sim_advance(world, SIM_DT);
	mu_test(world.instruments.stall);
	plane.orientation = orientation_from_attitude({0, -25, 0}); // CRITAOAM is -15
	plane.velocity = {0, 0, 80};
	sim_advance(world, SIM_DT);
	mu_test(world.instruments.stall);
}

TEST_SUITE(test_instruments_pull_up) {
	World world {};
	auto& plane = _plane(world, {0, -300, 0}, {0, 100, 100});
	plane.controls.gear.actual = 0;
	mu_test(ground_is_close_ahead(world, plane)); // in 3 seconds
	plane.translation.y = -700;
	mu_test(!ground_is_close_ahead(world, plane)); // in 7
	plane.translation.y = -20;
	plane.velocity = {0, 5, 80}; // 1000 ft/min
	mu_test(ground_is_close_ahead(world, plane));
	plane.controls.gear.actual = 1;
	mu_test(!ground_is_close_ahead(world, plane)); // it lands
	plane.velocity = {0, 15, 80};
	mu_test(ground_is_close_ahead(world, plane)); // but not like that
	plane.velocity = {0, -5, 80};
	mu_test(!ground_is_close_ahead(world, plane));
}

TEST_SUITE(test_instruments_messages) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& messages = world.instruments.messages;
	message_show(world, "short", 0.5);
	message_show(world, "long");
	mu_test(messages.size() == 2 && messages[0].text == "short");
	sim_advance(world, 1);
	mu_test(messages.size() == 1 && messages[0].text == "long");
	for (int i = 0; i < 20; i++) {
		message_show(world, mu::str_tmpf("{}", i));
	}
	mu_test(messages.size() == 6 && messages.back().text == "19" && messages[0].text == "14");
	for (int i = 0; i < 9; i++) {
		sim_advance(world, 1);
	}
	mu_test(messages.empty());
}

// What the player hits and destroys, once for each kill
TEST_SUITE(test_instruments_hits_and_kills) {
	World world {};
	fixture_world_init(world);
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_advance(world, SIM_DT);
	for (int i = 0; i < 3; i++) {
		world.aircrafts[i].translation = {i * 500, -3000, 0};
	}
	const auto& self = world.instruments;
	const auto id = [&](int index) { return world.aircrafts[index].id; };
	const auto damage = [&](int index, float points, ObjectId attacker) {
		aircraft_damage(world, index, points, DamageCause::WEAPON, world.aircrafts[index].translation, attacker);
		sim_advance(world, SIM_DT);
	};

	damage(1, 1, id(2));
	damage(1, 1, 0);
	damage(0, 1, id(1));
	damage(0, 1, id(0)); // in the blast of his own bomb
	mu_test(self.hit_steps == 0 && self.kill_steps == 0);

	damage(1, 1, id(0));
	const int steps = self.hit_steps;
	mu_test(steps > 0.2 / SIM_DT && steps < 0.5 / SIM_DT && self.kill_steps == 0);
	sim_advance(world, 5 * SIM_DT);
	mu_test(self.hit_steps == steps - 5);
	damage(1, 1, id(0));
	mu_test(self.hit_steps == steps); // that long after the last one
	sim_advance(world, 1);
	mu_test(self.hit_steps == 0 && self.messages.empty());

	damage(1, 1000, id(0));
	mu_test(self.kill_steps == steps && self.messages.size() == 1 && self.messages[0].text == "TEST_PLANE DESTROYED");
	damage(2, 1000, id(1)); // not by him
	mu_test(self.messages.size() == 1);
	ground_obj_damage(world, 0, 1000, DamageCause::WEAPON, {}, id(0));
	sim_advance(world, 1);
	mu_test(self.kill_steps == 0 && self.messages.size() == 2 && self.messages[1].text == "TEST_TANK DESTROYED");
}

TEST_SUITE(test_instruments_keys) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	const auto press = [&](bool Events::*key) {
		world.events.*key = true;
		sim_advance(world, SIM_DT);
	};
	const auto miles = [&] { return (int) std::lround(world.aircrafts[0].weapons.radar_range / NAUTICAL_MILE); };

	// "OFF -> 5 miles -> 10 miles -> 50 miles -> (repeat)"
	mu_test(miles() == 0);
	for (const int expected : {5, 10, 50, 0}) {
		press(&Events::radar_range_cycle);
		mu_test(miles() == expected);
	}
	press(&Events::radar_range_down);
	mu_test(miles() == 0);
	for (const int expected : {5, 10, 50, 50}) {
		press(&Events::radar_range_up);
		mu_test(miles() == expected);
	}

	mu_test(world.instruments.velocity_vector);
	press(&Events::velocity_vector_toggle);
	mu_test(!world.instruments.velocity_vector);
	for (size_t i = 0; i < std::size(HUD_COLORS); i++) {
		mu_test(world.instruments.hud_color == (int) i);
		press(&Events::hud_color_cycle);
	}
	mu_test(world.instruments.hud_color == 0);

	world.camera.aircraft = nullptr; // nothing to press for
	press(&Events::radar_range_cycle);
}

TEST_SUITE(test_instruments_radar) {
	World world {};
	auto& self = _plane(world, {0, -1000, 0}, {});
	world.ground_objs.clear();
	self.orientation = orientation_from_attitude({90, 0, 0}); // to the east
	const auto add = [&](glm::vec3 position, glm::vec3 velocity, int iff) -> Aircraft& {
		auto& other = aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
		sim_load(world);
		other.translation = position;
		other.velocity = velocity;
		other.iff = iff;
		return other;
	};
	const auto contacts = [&](float range) { return radar_contacts(world, world.aircrafts[0], range); };
	constexpr float MILE = NAUTICAL_MILE;
	mu_test(contacts(50).empty()); // not itself

	add({4 * MILE, -1000, -3 * MILE}, {0, 0, 100}, 1); // 4 ahead, 3 to the right (south), flies to the north
	auto seen = contacts(5.1f);
	mu_test(seen.size() == 1 && _near(seen[0].pos.x, 3, 0.01f) && _near(seen[0].pos.y, 4, 0.01f));
	mu_test(seen[0].is_aircraft && !seen[0].is_friend);
	mu_test(_near(angle_between(seen[0].heading, -RADIANS_MAX / 4), 0, 0.001f)); // to the left
	mu_test(contacts(4).empty());

	// a start for one team makes it a member as long as it has that start
	const auto pos = world.aircrafts[1].translation;
	for (const int iff : {0, -1}) {
		aircraft_set_start(world.aircrafts[1], StartInfo { .iff = iff });
		world.aircrafts[1].translation = pos;
		mu_test(contacts(6)[0].is_friend == (iff == 0));
	}

	// "airplane flying below that and far from the player will not be shown"
	world.aircrafts[1].translation = {20 * MILE, -200, 0};
	mu_test(contacts(50).empty());
	world.aircrafts[1].translation = {20 * MILE, -500, 0};
	mu_test(contacts(50).size() == 1);
	world.settings.hud.radar_altitude_min = 1000;
	mu_test(contacts(50).empty());
	world.aircrafts[1].translation = {2 * MILE, -500, 0};
	mu_test(contacts(50).size() == 1);

	// a hundredth of what comes back from others is seen at a third of the distance
	world.aircrafts[1].weapons.radar_cross_section = 0.01f;
	world.aircrafts[1].translation = {15 * MILE, -5000, 0};
	mu_test(contacts(50).size() == 1);
	world.aircrafts[1].translation = {17 * MILE, -5000, 0};
	mu_test(contacts(50).empty());

	world.aircrafts[1].translation = {5 * MILE, -5000, 0};
	mu_test(contacts(50).size() == 1);
	world.aircrafts[1].damage.destroyed = true;
	mu_test(contacts(50).empty());

	world.ground_objs.push_back(ground_obj_new(world.ground_obj_templates.at("TEST_TANK"), transformation_matrix({MILE, 0, 0}, {})));
	sim_load(world);
	seen = contacts(50);
	mu_test(seen.size() == 1 && !seen[0].is_aircraft && seen[0].is_friend);
	world.ground_objs[0].spawn.iff = 2;
	mu_test(!contacts(50)[0].is_friend);
}

TEST_SUITE(test_instruments_weapons) {
	World world {};
	auto& plane = _plane(world, {0, -1000, 0}, {0, 0, 200});
	plane.weapons = {};
	mu_test(weapons_shown(world, plane).items.empty() && weapons_shown(world, plane).radar_mode == RadarMode::AIR);

	const auto count = [&](WeaponKind kind) -> int& { return plane.weapons.counts[(int) kind]; };
	count(WeaponKind::GUN) = 500;
	count(WeaponKind::AIM9) = 4;
	count(WeaponKind::AGM65) = 2;
	count(WeaponKind::B500) = 6;
	count(WeaponKind::FUEL) = 900;
	plane.weapons.selected = WeaponKind::GUN;
	auto shown = weapons_shown(world, plane);
	mu_test(shown.items.size() == 5);
	mu_test(shown.items[4].name == mu::StrView("FUEL") && shown.items[4].count == 900); // tanks are dropped like bombs
	mu_test(shown.items[0].name == mu::StrView("GUN") && shown.items[0].count == 500 && shown.items[0].selected);
	mu_test(shown.items[1].name == mu::StrView("AAM") && !shown.items[1].selected);
	mu_test(shown.bullet_speed > 500 && !shown.target);

	const auto mode = [&](WeaponKind kind) {
		plane.weapons.selected = kind;
		return weapons_shown(world, plane).radar_mode;
	};
	mu_test(mode(WeaponKind::AIM9) == RadarMode::AIR && mode(WeaponKind::AGM65) == RadarMode::GROUND);
	mu_test(mode(WeaponKind::RKT) == RadarMode::GROUND && mode(WeaponKind::B500) == RadarMode::BOMBING);
	mu_test(weapons_shown(world, plane).bullet_speed == 0);

	// the last one is gone but still selected
	count(WeaponKind::AIM9) = 0;
	mu_test(weapons_shown(world, plane).items.size() == 4);
	plane.weapons.selected = WeaponKind::AIM9;
	mu_test(weapons_shown(world, plane).items.size() == 5);

	plane.weapons.locked_target = world.ground_objs[0].id;
	shown = weapons_shown(world, plane);
	mu_test(shown.target && shown.target->name == "TEST_TANK" && glm::distance(shown.target->pos, world.ground_objs[0].translation) < 2);
	auto& other = aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);
	other.velocity = {1, 2, 3};
	world.aircrafts[0].weapons.locked_target = other.id;
	shown = weapons_shown(world, world.aircrafts[0]);
	mu_test(shown.target && shown.target->name == "TEST_PLANE" && shown.target->velocity == glm::vec3(1, 2, 3));
	world.aircrafts[0].weapons.locked_target = 123456;
	mu_test(!weapons_shown(world, world.aircrafts[0]).target);
}

TEST_SUITE(test_instruments_gun_lead) {
	// fly what it says: the bullet and the target meet
	const glm::vec3 gun {10, -500, 0}, own {0, 0, 200};
	for (const glm::vec3& target_velocity : {glm::vec3{0, 0, 200}, {150, 0, 0}, {-100, 50, 250}, {0, 0, -300}}) {
		const glm::vec3 target {300, -700, 800};
		constexpr float SPEED = 1000;
		glm::vec3 aim;
		mu_test(intercept_point(gun, SPEED, target, target_velocity - own, aim));
		const auto bullet = own + SPEED * glm::normalize(aim - gun);
		float nearest = 1e9;
		for (float t = 0; t < 5; t += 0.001f) {
			nearest = std::min(nearest, glm::distance(gun + bullet * t, target + target_velocity * t));
		}
		mu_test(nearest < 2);
	}
	glm::vec3 aim;
	mu_test(intercept_point({}, 1000, {0, 0, 500}, {}, aim) && glm::distance(aim, glm::vec3(0, 0, 500)) < 0.01f); // nothing moves
	mu_test(!intercept_point({}, 100, {0, 0, 500}, {0, 0, 200}, aim)); // flies away from the bullets
}
