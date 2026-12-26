#include "tests/airfield.h"
#include "tests/test.h"

// a plane high in the air with two smoke generators and tips of wings that leave vapor
static Aircraft& _smoker(World& world) {
	fixture_world_init(world);
	world.aircrafts[0].aircraft_template.dat = fixture_path("effects/smoker.dat");
	sim_advance(world, SIM_DT);
	auto& self = world.aircrafts[0];
	self.translation = {0, -2000, 0};
	self.velocity = {0, 0, 200};
	return self;
}

static void _step(World& world, int count) {
	for (int i = 0; i < count; i++) {
		sim_advance(world, SIM_DT);
	}
}

static int _count_glowing(const World& world) {
	int count = 0;
	for (const auto& particle : world.effects.particles) {
		count += particle.glow > 0 && world.sim.time < particle.born + particle.life;
	}
	return count;
}

TEST_SUITE(test_effects_particle_position) {
	Particle stone { .position = {1, 2, 3}, .velocity = {10, -20, 0}, .air = {5, 0, 0}, .fall = GRAVITY };
	mu_test(particle_position(stone, 0) == glm::vec3(1, 2, 3));
	mu_test(almost_equal(particle_position(stone, 2), glm::vec3(21, 2 - 40 + 2 * GRAVITY, 3)));

	// smoke stops in the air, which moves
	Particle smoke { .velocity = {100, 0, 0}, .air = {0, -1, 5}, .drag = 2 };
	mu_test(glm::distance(particle_position(smoke, 20), glm::vec3(50, -20 + 0.5f, 100 - 2.5f)) < 0.01f);
}

TEST_SUITE(test_effects_trail_is_a_chain) {
	World world {};
	uint32_t end = 0;
	const TrailStyle style { .life = 2, .radius = 1, .growth = 0.5f, .steps = 4 };
	for (int i = 0; i <= 40; i++) {
		effects_trail(world, end, style, {0, 0, 2.0f * i}, {0, 0, 120}, {1, 1, 1, 1});
		world.sim.time += SIM_DT;
	}

	const auto& points = world.effects.trail_points;
	int length = 0;
	uint32_t serial = end, next = 0;
	while (serial != 0) {
		const auto& point = points[serial % MAX_TRAIL_POINTS];
		mu_test(point.serial == serial && point.next == next);
		next = serial;
		serial = point.previous;
		length++;
	}
	mu_test(length == 40 / style.steps + 2);
	mu_test(points[end % MAX_TRAIL_POINTS].position == glm::vec3(0, 0, 80)); // it reaches to the source
	mu_test(almost_equal(points[end % MAX_TRAIL_POINTS].distance, 80.0f));

	const uint32_t first_trail = end;
	end = 0;
	effects_trail(world, end, style, {50, 0, 0}, {}, {1, 1, 1, 1});
	mu_test(points[first_trail % MAX_TRAIL_POINTS].next == 0); // no line from one to the other

	mu_test(effects_count_trail_points(world) > 0);
	world.sim.time += 3;
	mu_test(effects_count_trail_points(world) == 0);
}

// what a trail looks like: the alpha at both ends and the highest one
struct TrailLook {
	float first, last, highest;
};

static TrailLook _trail_look(World& world) {
	world.canvas.sprites.list.clear();
	sys::effects_prepare_render(world);
	TrailLook out {-1, -1, 0};
	float nearest = INFINITY, farthest = -INFINITY;
	for (const auto& sprite : world.canvas.sprites.list) {
		for (const auto& vertex : sprite.vertices) {
			if (vertex.position.z < nearest) {
				nearest = vertex.position.z;
				out.first = vertex.color.a;
			}
			if (vertex.position.z > farthest) {
				farthest = vertex.position.z;
				out.last = vertex.color.a;
			}
			out.highest = std::max(out.highest, vertex.color.a);
		}
	}
	return out;
}

TEST_SUITE(test_effects_trail_ends_fade) {
	World world {};
	world.headless = true;
	world.projection.aspect = 1;
	world.camera.aircraft = nullptr;
	world.camera.position = {20, 0, -50};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = world.camera.position + world.camera.front;
	sys::cached_matrices_recalc(world);
	uint32_t end = 0;
	for (int i = 0; i <= 60; i++) {
		world.sim.time += SIM_DT;
		effects_trail(world, end, { .life = 5, .radius = 1, .growth = 0.5f, .steps = 4 }, {0, 0, 2.0f * i}, {0, 0, 120}, {1, 1, 1, 1});
	}
	auto look = _trail_look(world);
	mu_test(look.first == 0 && look.last > 0.9f && look.highest > 0.9f); // the source is at the last one
	world.sim.time += 0.1;
	look = _trail_look(world);
	mu_test(look.first == 0 && look.last == 0 && look.highest > 0.8f);

	// the smoke of a wreck begins behind its flames, and the camera flies through it like through particles
	effects_clear(world);
	end = 0;
	for (int i = 0; i <= 60; i++) {
		world.sim.time += SIM_DT;
		effects_trail(world, end, { .life = 5, .radius = 1, .steps = 4, .fade_in = 0.5f }, {0, 0, 2.0f * i}, {0, 0, 120}, {1, 1, 1, 1});
	}
	look = _trail_look(world);
	mu_test(look.last == 0 && look.highest > 0.8f);
	world.camera.position = {0, 0, 40};
	sys::cached_matrices_recalc(world);
	_trail_look(world);
	int near = 0;
	for (const auto& sprite : world.canvas.sprites.list) {
		for (int i = 0; i < 4; i += 2) {
			if (glm::length(sprite.vertices[i].position + sprite.vertices[i+1].position) / 2 < 0.5f) {
				mu_test(sprite.vertices[i].color.a < 0.5f);
				near++;
			}
		}
	}
	mu_test(near > 0);
}

TEST_SUITE(test_effects_budget) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	uint32_t ends[3] {};
	const TrailStyle style { .life = 1000, .radius = 1, .steps = 1 };
	for (int i = 0; i < MAX_TRAIL_POINTS; i++) {
		for (auto& end : ends) {
			effects_trail(world, end, style, {i, 0, 0}, {}, {1, 1, 1, 1});
		}
	}
	mu_test(world.effects.trail_points.size() == MAX_TRAIL_POINTS);
	mu_test(effects_count_trail_points(world) == MAX_TRAIL_POINTS);

	for (int i = 0; i < 2 * MAX_PARTICLES; i++) {
		world.damage_events.push_back(DamageEvent { .kind = DamageEventKind::HIT, .time = world.sim.time, .index = 99, .position = {0, -500, 0} });
	}
	_step(world, 1);
	mu_test(world.effects.particles.size() == MAX_PARTICLES);
	mu_test(effects_count_particles(world) == MAX_PARTICLES);

	// all of them can be drawn, though most of the trails are gone
	sys::cached_matrices_recalc(world);
	sys::effects_prepare_render(world);
	mu_test(world.canvas.sprites.list.size() <= MAX_PARTICLES + MAX_TRAIL_POINTS);

	effects_clear(world);
	mu_test(effects_count_particles(world) == 0 && effects_count_trail_points(world) == 0);
	for (auto& end : ends) {
		effects_trail(world, end, style, {}, {}, {1, 1, 1, 1}); // its end was in what is gone
	}
	mu_test(effects_count_trail_points(world) == 6);
}

TEST_SUITE(test_effects_events) {
	World world {};
	fixture_world_init(world);
	_step(world, 2);
	mu_test(effects_count_particles(world) == 0);

	// each event is seen by one step
	aircraft_damage(world, 0, 1, DamageCause::WEAPON, {0, -100, 0});
	_step(world, 1);
	const int hit = effects_count_particles(world);
	mu_test(hit > 0);
	_step(world, 1);
	mu_test(effects_count_particles(world) == hit);

	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, world.aircrafts[0].translation);
	_step(world, 1);
	mu_test(effects_count_particles(world) > hit + 20);
	mu_test(_count_glowing(world) > 10);

	// the wreck burns for a while, then it is only a wreck
	_step(world, 20 * 60);
	mu_test(world.aircrafts[0].crash.was_on_ground);
	mu_test(_count_glowing(world) > 0);
	_step(world, 60 * 60);
	mu_test(_count_glowing(world) == 0);
	_step(world, 15 * 60);
	mu_test(effects_count_particles(world) == 0);
}

// no explosion, no flames, and what burns already goes out
TEST_SUITE(test_effects_no_fire_in_water) {
	for (const bool was_shot : {false, true}) {
		World world {};
		fixture_world_init(world);
		_step(world, 1);
		world.scenery.root_fld.default_area = AreaKind::WATER;
		auto& plane = world.aircrafts[0];
		plane.controls.gear = {0, 0};
		plane.translation = {0, -200, 0};
		plane.velocity = {0, 60, 60};
		if (was_shot) {
			_step(world, 1); // it stood on the ground before
			aircraft_damage(world, 0, 1000, DamageCause::WEAPON, plane.translation);
			_step(world, 60);
			mu_test(_count_glowing(world) > 0);
		}
		int glowing = 0;
		for (int i = 0; i < 20 * 60 && !aircraft_has_crashed(plane); i++) {
			glowing = was_shot ? 0 : std::max(glowing, _count_glowing(world));
			_step(world, 1);
		}
		mu_test(plane.crash.wreck == Wreck::IN_WATER && glowing == 0);
		mu_test(effects_count_particles(world) > 10); // the splash
		mu_test(was_shot || _count_glowing(world) == 0);
		for (int i = 0; i < 60 * 60; i++) {
			_step(world, 1);
			mu_test((was_shot && i < 2 * 60) || _count_glowing(world) == 0); // the last flames live for a moment
		}
		mu_test(effects_count_particles(world) == 0);
	}
}

TEST_SUITE(test_effects_sparks_end_at_the_ground) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, world.aircrafts[0].translation);
	_step(world, 1);
	int sparks = 0;
	for (const auto& particle : world.effects.particles) {
		if (particle.fall > 0 && particle.life > 0) {
			sparks++;
			mu_test(particle_position(particle, particle.life).y < 0.1f);
		}
	}
	mu_test(sparks > 0);
}

TEST_SUITE(test_effects_damaged_smokes) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	auto& plane = world.aircrafts[0];
	aircraft_damage(world, 0, 0.1f * plane.damage.strength, DamageCause::WEAPON, {});
	_step(world, 10);
	mu_test(effects_count_trail_points(world) == 0);
	aircraft_damage(world, 0, 0.5f * plane.damage.strength, DamageCause::WEAPON, {});
	_step(world, 10);
	mu_test(effects_count_trail_points(world) > 0);
	aircraft_respawn(world, 0);
	mu_test(world.aircrafts[0].effects.fire_trail == 0);
	_step(world, 10 * 60);
	mu_test(effects_count_trail_points(world) == 0);
}

TEST_SUITE(test_effects_ground_object) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	auto& tank = world.ground_objs[0];
	ground_obj_damage(world, 0, 1000, DamageCause::WEAPON, tank.translation);
	_step(world, 30 * 60);
	mu_test(_count_glowing(world) > 0);
	_step(world, 45 * 60);
	mu_test(effects_count_particles(world) == 0);

	// burnt and lower than it was
	sys::cached_matrices_recalc(world);
	const auto top = [&] {
		sys::ground_objs_prepare_render(world);
		mu_test(!world.canvas.meshes.list_regular.empty());
		const auto mesh = world.canvas.meshes.list_regular.back();
		world.canvas.meshes.list_regular.clear();
		return std::pair{mesh.brightness, glm::determinant(mesh.model)};
	};
	world.camera.position = tank.translation + glm::vec3{0, -1, -10};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = world.camera.position + world.camera.front;
	sys::cached_matrices_recalc(world);
	const auto burnt = top();
	tank.damage = {};
	const auto whole = top();
	mu_test(whole.first == 1 && burnt.first < 0.5f);
	mu_test(almost_equal(whole.second, 1.0f) && burnt.second < 0.5f);
}

TEST_SUITE(test_effects_ground_object_shadow) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	const auto count_shadows = [&] {
		auto& tank = world.ground_objs[0];
		world.camera.position = tank.translation + glm::vec3{0, -1, -10};
		world.camera.front = {0, 0, 1};
		world.camera.target_pos = world.camera.position + world.camera.front;
		sys::cached_matrices_recalc(world);
		world.canvas.atmosphere = canvas_atmosphere(world);
		canvas_shadows_place(world);
		world.canvas.shadows.list.clear();
		sys::ground_objs_prepare_render(world);
		return world.canvas.shadows.list.size();
	};
	mu_test(count_shadows() > 0);
	world.environment.hour = 18.2f; // the sun is gone and the moon isn't there yet
	mu_test(count_shadows() == 0);
	world.environment.hour = 12;
	world.settings.rendering.shadows = false;
	mu_test(count_shadows() == 0);
	world.settings.rendering.shadows = true;

	world.ground_objs[0].ground_obj_template.dat = fixture_path("effects/bunker.dat");
	world.ground_objs[0].should_be_loaded = true;
	_step(world, 1);
	mu_test(world.ground_objs[0].damage.strength == 5);
	mu_test(count_shadows() == 0);
}

TEST_SUITE(test_effects_smoke) {
	World world {};
	auto& plane = _smoker(world);
	mu_test(plane.effects.smoke_generators.size() == 2);
	mu_test(plane.effects.smoke_generators[0].position == glm::vec3(-3, -1, -4));
	mu_test(plane.effects.smoke_generators[0].color == glm::vec3(1, 1, 1));
	mu_test(almost_equal(plane.effects.smoke_generators[1].color, glm::vec3(1, 0, 0.2f)));

	_step(world, 10);
	mu_test(effects_count_trail_points(world) == 0);

	plane.weapons.smoke_oil = 100;
	world.events.smoke = true;
	_step(world, 1);
	mu_test(plane.effects.smoke_trails[0] != 0 && plane.effects.smoke_trails[1] != 0);

	// all, the first, the second, all
	for (int expected : {0, 1, SMOKE_ALL}) {
		world.events.smoke_selector_cycle = true;
		_step(world, 1);
		mu_test(plane.controls.smoke_selector == expected);
		mu_test((plane.effects.smoke_trails[0] != 0) == (expected != 1));
		mu_test((plane.effects.smoke_trails[1] != 0) == (expected != 0));
	}

	world.events.smoke = false;
	_step(world, 1);
	mu_test(plane.effects.smoke_trails[0] == 0);
	mu_test(effects_count_trail_points(world) > 0); // stays in the air
}

TEST_SUITE(test_effects_weapons) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	const auto shoot = [&](WeaponEventKind kind, WeaponKind weapon, WeaponHit hit = WeaponHit::NOTHING) {
		effects_clear(world);
		world.weapon_events.push_back(WeaponEvent { .kind = kind, .weapon = weapon, .hit = hit, .time = world.sim.time, .position = {0, -1, 300} });
		_step(world, 1);
		const int count = effects_count_particles(world);
		_step(world, 1);
		mu_test(effects_count_particles(world) <= count); // only once
		return count;
	};
	mu_test(shoot(WeaponEventKind::FIRED, WeaponKind::GUN) == 1);
	mu_test(shoot(WeaponEventKind::FIRED, WeaponKind::AIM9) == 1);
	mu_test(shoot(WeaponEventKind::FIRED, WeaponKind::B500) == 0);
	const int dust = shoot(WeaponEventKind::EXPLODED, WeaponKind::GUN, WeaponHit::GROUND);
	mu_test(dust > 0 && shoot(WeaponEventKind::EXPLODED, WeaponKind::GUN, WeaponHit::AIRCRAFT) > 0);
	const int in_air = shoot(WeaponEventKind::EXPLODED, WeaponKind::AIM9);
	mu_test(in_air > dust && shoot(WeaponEventKind::EXPLODED, WeaponKind::B500, WeaponHit::GROUND) > in_air);

	// trails follow what flies, and end with it
	effects_clear(world);
	for (const auto kind : {WeaponKind::GUN, WeaponKind::AIM9, WeaponKind::B500, WeaponKind::FLR}) {
		world.projectiles.push_back(Projectile { .id = object_id_next(), .kind = kind, .position = {0, -500, 0}, .velocity = {0, 0, 300}, .speed_max = 300, .range_left = 1e4 });
	}
	_step(world, 30);
	const auto& projectiles = world.projectiles;
	mu_test(projectiles[0].trail == 0 && projectiles[2].trail == 0 && projectiles[1].trail != 0 && projectiles[3].trail != 0);
	mu_test(world.effects.trail_points[projectiles[1].trail % MAX_TRAIL_POINTS].position == projectiles[1].position);
	mu_test(effects_count_trail_points(world) == 2 * (2 + 30 / 4));
	world.projectiles.clear();
	_step(world, 8 * 60);
	mu_test(effects_count_trail_points(world) == 0);
}

TEST_SUITE(test_effects_guns_leave_smoke_alone) {
	World world {};
	fixture_world_init(world);
	_step(world, 1);
	aircraft_damage(world, 0, 1000, DamageCause::WEAPON, {0, -100, 0});
	_step(world, 1);
	const auto count_smoke = [&] {
		return std::count_if(world.effects.particles.begin(), world.effects.particles.end(), [&](const Particle& particle) {
			return particle.life > 3.9f && world.sim.time < particle.born + particle.life;
		});
	};
	const auto before = count_smoke();
	mu_test(before >= 12);
	for (int i = 0; i < 2 * 60; i++) { // 2 seconds, 6000 rounds
		for (int gun = 0; gun < 50; gun++) {
			world.weapon_events.push_back(WeaponEvent { .kind = WeaponEventKind::FIRED, .weapon = WeaponKind::GUN, .time = world.sim.time });
		}
		_step(world, 1);
	}
	mu_test(count_smoke() >= before);
}

TEST_SUITE(test_effects_vapor_and_contrails) {
	World world {};
	auto& plane = _smoker(world);
	mu_test(plane.effects.vapor[0] == glm::vec3(2, -0.5f, -3));
	mu_test(plane.effects.vapor[1] == glm::vec3(6, -0.5f, -1));
	_step(world, 1);
	mu_test(plane.effects.vapor_trails[0] == 0 && plane.effects.vapor_trails[1] == 0);

	plane.controls.variable_wing = {1, 1}; // spread
	for (int i = 0; i < 180 && plane.effects.vapor_trails[0] == 0; i++) {
		world.events.stick_back = true;
		_step(world, 1);
	}
	mu_test(aircraft_load_factor(plane) > 3);
	const auto& points = world.effects.trail_points;
	const auto right = points[plane.effects.vapor_trails[0] % MAX_TRAIL_POINTS].position;
	const auto left = points[plane.effects.vapor_trails[1] % MAX_TRAIL_POINTS].position;
	mu_test(std::abs(glm::distance(left, right) - 12) < 0.01f);

	world.events.stick_back = false;
	mu_test(plane.effects.contrails[0] == 0);
	plane.translation.y = -10000;
	plane.engine.speed_percent = plane.controls.throttle = 1;
	_step(world, 1);
	mu_test(plane.effects.contrails[0] != 0);
	plane.translation.y = -3000;
	_step(world, 1);
	mu_test(plane.effects.contrails[0] == 0);
}

TEST_SUITE(test_effects_draws_what_is_in_front) {
	World world {};
	world.headless = true;
	world.projection.aspect = 1;
	world.camera.aircraft = nullptr;
	world.camera.position = {0, 0, 0};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = {0, 0, 1};
	sys::cached_matrices_recalc(world);

	uint32_t end = 0;
	const TrailStyle style { .life = 10, .radius = 1, .growth = 1, .steps = 1 };
	for (int i = 0; i < 4; i++) {
		effects_trail(world, end, style, {-15 + 10 * i, 0, 50}, {}, {1, 1, 1, 0.5f});
	}
	world.sim.time = 1;
	sys::effects_prepare_render(world);
	auto& sprites = world.canvas.sprites.list;
	mu_test(sprites.size() >= 3);
	int joints = 0;
	for (const auto& a : sprites) {
		mu_test(a.distance > 40);
		for (const auto& b : sprites) { // one ends where the next begins, so there is no gap
			joints += &a != &b && a.vertices[2].position == b.vertices[0].position && a.vertices[3].position == b.vertices[1].position;
		}
	}
	mu_test(joints >= 2);

	sprites.clear();
	world.camera.front = {0, 0, -1};
	world.camera.target_pos = {0, 0, -1};
	sys::cached_matrices_recalc(world);
	sys::effects_prepare_render(world);
	mu_test(sprites.empty());
}

TEST_SUITE(test_effects_of_original_aircraft) {
	TEST_NEEDS_ASSETS();
	for (const auto& [_, aircraft_template] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		Aircraft self {};
		self.dat = datmap_from_dat_file(aircraft_template.dat);
		aircraft_load_effects(self);
		mu_test(!self.effects.smoke_generators.empty());
		mu_test(self.effects.vapor[0].x != 0 && self.effects.vapor[1].x != 0);
	}
}

// the color that the flat ground of a fixture has where no picture is, as from a file
static void _ground_set(World& world, const glm::vec3& color) {
	world.scenery.land_map.around.color = glm::vec4(color, 1);
}
constexpr glm::vec3 ASPHALT {0.3f, 0.3f, 0.3f}, GRASS {0, 0.5f, 0}, SAND {0.8f, 0.7f, 0.5f};

// how many are there that began in the last step, and how thick they are together
struct Puffs {
	int count;
	float alpha;
};
static Puffs _new_puffs(const World& world) {
	Puffs out {};
	for (const auto& particle : world.effects.particles) {
		if (particle.life > 0 && std::abs(particle.born - world.sim.time) < SIM_DT / 2) {
			out.count++;
			out.alpha += particle.color.a;
		}
	}
	return out;
}

static Puffs _puffs_in(World& world, int steps) {
	Puffs out {};
	for (int i = 0; i < steps; i++) {
		_step(world, 1);
		const auto now = _new_puffs(world);
		out.count += now.count;
		out.alpha += now.alpha;
	}
	return out;
}

// just above the runway of the airfield with its wheels down, in the direction of it. beside: metres to the right
static Aircraft& _touch_down(World& world, float speed, float sink, float beside = 0) {
	auto& self = world.aircrafts[0];
	const float height = self.landing_gear.rest_height + 0.3f;
	airfield_put_in_air(self, {beside, -height, -1000}, 0, speed);
	self.velocity.y = sink;
	self.controls.gear = {1, 1};
	self.controls.throttle = self.engine.speed_percent = 0;
	return self;
}

TEST_SUITE_TWICE(test_effects_tyre_smoke) {
	const auto smoke_of = [](float speed, float sink) {
		World world {};
		airfield_world_init(world);
		_ground_set(world, ASPHALT);
		mu_test(_puffs_in(world, 60).count == 0); // it stands
		auto& plane = _touch_down(world, speed, sink);
		const auto smoke = _puffs_in(world, 60);
		mu_test(aircraft_on_ground(plane) && !plane.damage.destroyed);
		_step(world, 120);
		mu_test(plane.velocity.z > 0.5f * speed && _puffs_in(world, 60).count == 0); // it only rolls
		mu_test(effects_count_particles(world) < 10); // the runway is free again after 4 seconds
		return smoke;
	};
	const auto usual = smoke_of(70, 0.7f);
	mu_test(usual.count > 5 && usual.count < 100);
	mu_test(smoke_of(40, 0.7f).alpha < 0.7f * usual.alpha);
	mu_test(smoke_of(70, 2.5f).alpha > 1.1f * usual.alpha);

	// neither does a take-off, whose wheels have always been on the ground
	World world {};
	airfield_world_init(world);
	_ground_set(world, ASPHALT);
	auto& plane = world.aircrafts[0];
	plane.controls.throttle = plane.engine.speed_percent = 1;
	plane.controls.wheel_brake = false;
	mu_test(_puffs_in(world, 10 * 60).count == 0 && plane.velocity.z > 30);

	// what costs time is off on slow computers
	world.settings.rendering.detail = 0;
	_touch_down(world, 70, 1);
	mu_test(_puffs_in(world, 60).count == 0);
}

// wheels of others say only that they are on the ground, and nothing of how hard
TEST_SUITE(test_effects_tyre_smoke_of_others) {
	World world {};
	airfield_world_init(world);
	_ground_set(world, ASPHALT);
	auto& plane = _touch_down(world, 70, 0);
	plane.is_remote = true;
	world.camera.aircraft = nullptr;
	mu_test(_puffs_in(world, 10).count == 0);
	plane.translation.y += 0.25f;
	plane.forces.ground = aircraft_mass_total(plane) * GRAVITY;
	mu_test(_puffs_in(world, 30).count > 5);
	mu_test(_puffs_in(world, 30).count == 0);
}

TEST_SUITE(test_effects_tyre_smoke_in_replay) {
	World world {};
	airfield_world_init(world);
	_ground_set(world, ASPHALT);
	_touch_down(world, 70, 1);
	replay_clear(world);
	const int smoke = _puffs_in(world, 60).count;
	_step(world, 4 * 60);
	mu_test(smoke > 5 && replay_start(world));
	int again = 0;
	for (int i = 0; i < 60; i++) {
		replay_advance(world);
		again += _new_puffs(world).count;
	}
	mu_test(std::abs(again - smoke) <= 6); // only each third step is recorded

	// it goes back to a moment when it rolled already, that isn't a landing
	replay_command(world, ReplayCommand::REWIND);
	for (int i = 0; i < 20; i++) {
		replay_advance(world);
	}
	replay_command(world, ReplayCommand::PLAY);
	for (int i = 0; i < 20; i++) {
		replay_advance(world);
		mu_test(_new_puffs(world).count == 0);
	}
	replay_stop(world);
}

TEST_SUITE(test_effects_dust_of_wheels) {
	const auto dust_on = [](const glm::vec3& color, float speed) {
		World world {};
		airfield_world_init(world);
		_ground_set(world, color);
		auto& plane = _touch_down(world, speed, 0, 300);
		_step(world, 60);
		mu_test(aircraft_on_ground(plane));
		return _puffs_in(world, 60).alpha;
	};
	const float on_sand = dust_on(SAND, 50);
	mu_test(on_sand > 5);
	mu_test(dust_on(SAND, 15) < 0.5f * on_sand);
	mu_test(dust_on(SAND, 3) == 0);
	const float on_grass = dust_on(GRASS, 50);
	mu_test(on_grass > 0 && on_grass < 0.7f * on_sand);
}

TEST_SUITE_TWICE(test_effects_hover) {
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	world.aircrafts[0].aircraft_template.dat = fixture_path("modes/helicopter.dat");
	_step(world, 1);
	world.ground_objs.clear();
	auto& self = world.aircrafts[0];
	const auto puffs_at = [&](float height, float speed) {
		effects_clear(world);
		Puffs out {};
		for (int i = 0; i < 60; i++) {
			self.translation = {0, -height, 0};
			self.velocity = {0, 0, speed};
			self.controls.throttle = self.engine.speed_percent = self.rotor.hover_throttle;
			_step(world, 1);
			const auto now = _new_puffs(world);
			out.count += now.count;
			out.alpha += now.alpha;
		}
		return out;
	};
	const auto is_white = [&] {
		return std::all_of(world.effects.particles.begin(), world.effects.particles.end(), [](const Particle& particle) {
			return particle.life == 0 || glm::vec3(particle.color) == glm::vec3(1);
		});
	};

	self.engine.cutoff = true; // the engine is off, and it stands there
	mu_test(_puffs_in(world, 60).count == 0);
	self.engine.cutoff = false;
	for (const auto& color : {SAND, GRASS}) {
		_ground_set(world, color);
		const auto low = puffs_at(4, 0);
		mu_test(low.count > 50 && !is_white());
		mu_test(puffs_at(15, 0).alpha < 0.8f * low.alpha);
		mu_test(puffs_at(60, 0).count == 0 && puffs_at(4, 40).count == 0);
	}
	_ground_set(world, SAND);
	const float sand = puffs_at(4, 0).alpha;
	_ground_set(world, GRASS);
	mu_test(puffs_at(4, 0).alpha < 0.7f * sand);

	// the ring flows out, along the ground
	int outwards = 0, all = 0;
	for (const auto& particle : world.effects.particles) {
		if (particle.life > 0) {
			const auto later = particle_position(particle, 1);
			outwards += glm::length(glm::vec2(later.x, later.z)) > glm::length(glm::vec2(particle.position.x, particle.position.z)) + 2 && later.y > -5;
			all++;
		}
	}
	mu_test(outwards == all);

	_ground_set(world, ASPHALT);
	world.scenery.ground.regions.push_back({.id = FieldID::RUNWAY, .min = {-50, -50}, .max = {50, 50}, .inverse = glm::mat4(1), .bounds = {{-50, -50}, {50, 50}}});
	mu_test(puffs_at(4, 0).count == 0);
	world.scenery.ground.regions.clear();

	world.scenery.root_fld.default_area = AreaKind::WATER;
	mu_test(puffs_at(4, 0).count > 50 && is_white());
	mu_test(puffs_at(60, 0).count == 0);
}

TEST_SUITE(test_effects_spray_of_low_flight) {
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	_step(world, 1);
	const auto spray_of = [&](float height, float speed) {
		effects_clear(world);
		float out = 0;
		for (int i = 0; i < 60; i++) {
			airfield_put_in_air(world.aircrafts[0], {500, -height, 100}, 0, speed);
			_step(world, 1);
			out += _new_puffs(world).alpha;
		}
		return out;
	};
	mu_test(spray_of(5, 200) == 0); // land
	world.scenery.root_fld.default_area = AreaKind::WATER;
	const float low = spray_of(5, 200);
	mu_test(low > 10);
	const float higher = spray_of(9, 200), slower = spray_of(5, 90);
	mu_test(higher > 0 && higher < 0.8f * low && slower > 0 && slower < 0.8f * low);
	mu_test(spray_of(50, 200) == 0 && spray_of(5, 40) == 0);
}

// more than there is place for, and all of it can be drawn
TEST_SUITE(test_effects_budget_near_the_sea) {
	World world {};
	fixture_world_init(world);
	world.camera.aircraft = nullptr;
	_step(world, 1);
	world.scenery.root_fld.default_area = AreaKind::WATER;
	for (int i = 0; i < 19; i++) {
		aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	}
	for (int step = 0; step < 3 * 60; step++) {
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			airfield_put_in_air(world.aircrafts[i], {100 * i, -5, 0}, 0, 200);
		}
		_step(world, 1);
	}
	mu_test(world.effects.particles.size() == MAX_PARTICLES && effects_count_particles(world) > MAX_PARTICLES / 2);
	sys::cached_matrices_recalc(world);
	sys::effects_prepare_render(world);
	mu_test(world.canvas.sprites.list.size() <= MAX_PARTICLES + MAX_TRAIL_POINTS);
}

// what tyre smoke and dust ask of the ground
TEST_SUITE(test_assets_effects_runways_are_paved) {
	TEST_NEEDS_ASSETS();
	int count = 0;
	for (const auto& [name, scenery_template] : scenery_templates_from_dir(assets_path("scenery"))) {
		World world {};
		fixture_world_init(world);
		world.settings.traffic = false;
		world.scenery = scenery_new(scenery_template);
		_step(world, 1);
		for (const auto& runway : world.airports.runways) {
			if (world_surface_at(world, runway.touchdown).deck == -1) {
				mu_test(scenery_look_at(world.scenery, runway.touchdown.x, runway.touchdown.z).is_built);
				count++;
			}
		}
		memory_reset_tmp();
	}
	mu_test(count > 40);
}
