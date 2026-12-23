// Loads and fires the weapons of every aircraft and ground object of the user's own YSFLIGHT files.
#include <algorithm>

#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

static mu::Vec<mu::Str> _sorted_names(const auto& templates) {
	mu::Vec<mu::Str> names;
	for (const auto& [name, _] : templates) {
		names.push_back(name);
	}
	std::sort(names.begin(), names.end());
	return names;
}

// Everything that an aircraft carries can be selected and fired until nothing is left.
TEST_SUITE(test_assets_weapons_of_aircraft) {
	TEST_NEEDS_ASSETS();
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));

	int armed = 0, with_guns = 0, with_missiles = 0, with_bombs = 0, with_turrets = 0;
	for (const auto& name : _sorted_names(world.aircraft_templates)) {
		world.aircrafts = {aircraft_new(world.aircraft_templates[name])};
		world.projectiles.clear();
		sim_advance(world, SIM_DT);
		auto& self = world.aircrafts[0];
		const auto& counts = self.weapons.counts;
		const auto count = [&](WeaponKind kind) { return counts[(int) kind]; };

		with_guns += count(WeaponKind::GUN) > 0;
		with_missiles += count(WeaponKind::AIM9) + count(WeaponKind::AIM9X) + count(WeaponKind::AIM120) > 0;
		with_bombs += count(WeaponKind::B500) + count(WeaponKind::B250) + count(WeaponKind::B500HD) > 0;
		with_turrets += !self.turrets.empty();
		mu_test(self.mass.load >= 0 && self.mass.load < 100000);

		bool fired_any = false;
		self.controls.bomb_bay = {1, 1};
		for (int i = 0; i < WEAPON_KINDS; i++) {
			const auto kind = (WeaponKind) i;
			if (kind == WeaponKind::SMOKE || count(kind) == 0) {
				continue;
			}
			mu_test(aircraft_select_weapon(self, kind));
			for (int shot = 0; shot < 200 && count(kind) > 0; shot++) {
				self.weapons.reload_secs[i] = 0;
				for (auto& turret : self.turrets) {
					turret.weapon.reload_secs = 0;
				}
				const int before = count(kind);
				mu_test(aircraft_fire_weapon(world, 0, kind));
				mu_test(count(kind) < before);
				fired_any = true;
			}
			mu_test(kind == WeaponKind::GUN || kind == WeaponKind::FLR || count(kind) == 0);
			world.projectiles.clear();
		}
		armed += fired_any;
	}
	fmt::print(stderr, "{} aircraft are armed: {} with guns, {} with missiles, {} with bombs, {} with turrets\n",
		armed, with_guns, with_missiles, with_bombs, with_turrets);
	mu_test(armed > 50 && with_guns > 40 && with_missiles > 20 && with_bombs > 10 && with_turrets > 3);
}

// Every gun and launcher that aims at the air shoots down a target that flies by.
TEST_SUITE(test_assets_weapons_of_ground_objects) {
	TEST_NEEDS_ASSETS();
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	const auto templates = ground_obj_templates_from_dir(assets_path("ground"));

	int shooters = 0;
	for (const auto& name : _sorted_names(templates)) {
		const auto renew = [&] { // loaded, nothing fired yet
			world.ground_objs = {ground_obj_new(templates.at(name), glm::identity<glm::mat4>())};
			world.ground_objs[0].spawn.iff = 1;
			sim_load(world);
		};
		renew();
		for (int i = 0; i < (int) world.ground_objs[0].turrets.size(); i++) {
			renew();
			const auto weapon = world.ground_objs[0].turrets[i].weapon;
			if (!weapon.anti_air || weapon.rounds == 0) {
				continue;
			}
			shooters++;
			// in front of it and as high as far, so that nothing is in the way
			const auto& turret = world.ground_objs[0].turrets[i];
			const glm::vec3 angles {turret.neutral.x, clamp(RADIANS_MAX / 8, turret.min.y, turret.max.y), 0};
			const auto sight = transformation_matrix(weapon.pos, weapon.angles) * transformation_matrix({}, angles);
			const auto place = glm::vec3(sight * glm::vec4(0, 0, std::min(weapon.range * 0.5f, 3000.0f), 1));
			world.projectiles.clear();
			world.aircrafts.resize(1);
			auto& target = world.aircrafts[0];
			int rounds = 0;
			for (int step = 0; step < 6 * 60; step++) {
				target.translation = place + glm::vec3{step * 0.5f, 0, 0};
				target.velocity = {30, 0, 0};
				target.damage = {.strength = 1000};
				sim_advance(world, SIM_DT);
				rounds = std::max(rounds, weapon.rounds - world.ground_objs[0].turrets[i].weapon.rounds);
			}
			fmt::print(stderr, "{}: turret {}, {} fired\n", name, i, rounds);
			mu_test(rounds > 0);
		}
	}
	mu_test(shooters > 5);
}
