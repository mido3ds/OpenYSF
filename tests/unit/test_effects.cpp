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
		return std::pair{mesh.brightness, glm::determinant(mesh.model_normal)};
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
		world.canvas.shadows.list.clear();
		sys::ground_objs_prepare_render(world);
		return world.canvas.shadows.list.size();
	};
	mu_test(count_shadows() > 0);
	world.environment.night = true;
	mu_test(count_shadows() == 0);
	world.environment.night = false;
	world.settings.rendering.shadows = false;
	mu_test(count_shadows() == 0);
	world.settings.rendering.shadows = true;

	world.ground_objs[0].ground_obj_template.dat = fixture_path("effects/bunker.dat");
	world.ground_objs[0].should_be_loaded = true;
	_step(world, 1);
	mu_test(world.ground_objs[0].damage.strength == 5);
	mu_test(count_shadows() == 0);
}

// on the side of a hill
TEST_SUITE(test_effects_shadow_on_slope) {
	World world {};
	airfield_world_init(world);
	world.headless = true; // draws things where they are, not on the way from the last step
	const auto surface = scenery_surface_at(world.scenery, 14000, 0);
	mu_assert(surface.normal.y > -0.995f);
	const glm::vec3 place {14000, surface.y, 0};
	world.ground_objs.push_back(ground_obj_new(world.ground_obj_templates["TEST_TRUCK"], transformation_matrix(place, {})));
	sim_load(world);
	world.ground_objs.erase(world.ground_objs.begin(), world.ground_objs.end() - 1);
	const auto shadow_height = [&](glm::vec3 normal) { // of its highest point above that plane
		world.camera.aircraft = nullptr;
		world.camera.position = world.ground_objs[0].translation + glm::vec3{0, -1, -10};
		world.camera.front = {0, 0, 1};
		world.camera.target_pos = world.camera.position + world.camera.front;
		sys::cached_matrices_recalc(world);
		world.canvas.atmosphere = canvas_atmosphere(world);
		world.canvas.shadows.list.clear();
		sys::ground_objs_prepare_render(world);
		mu_assert(world.canvas.shadows.list.size() == 1);
		const auto to_eye = glm::inverse(world.mats.projection_rotation) * world.canvas.shadows.list[0].projection_view_model;
		float highest = 0;
		for (const auto& vertex : world.ground_objs[0].model.meshes[0].vertices) {
			const auto p = glm::vec3(to_eye * glm::vec4{vertex, 1}) + world.camera.position;
			highest = std::max(highest, std::abs(glm::dot(p - world.ground_objs[0].translation, normal)));
		}
		return highest;
	};
	mu_test(shadow_height(surface.normal) < 0.05f);
	world.ground_objs[0].translation.y -= 20; // on a roof
	mu_test(shadow_height({0, -1, 0}) < 0.05f);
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
