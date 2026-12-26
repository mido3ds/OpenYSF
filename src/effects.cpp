#include "world.h"

// shortcut: all the numbers of this file are guessed to look right, change them when compared to YSFLIGHT. The files only
// say how long smoke stays (SMOKETIME, SMOKESTEP) and where it comes from.

constexpr glm::vec3 WHITE {1, 1, 1}, BLACK {0.05f, 0.05f, 0.05f}, GRAY {0.45f, 0.45f, 0.45f};
constexpr glm::vec3 FLAME {1, 0.55f, 0.15f}, FLASH {1, 0.9f, 0.6f};
constexpr glm::vec3 TRACER {1, 0.8f, 0.25f};
constexpr glm::vec3 DUST {0.55f, 0.48f, 0.38f};
constexpr glm::vec3 TYRE_SMOKE {0.8f, 0.82f, 0.86f};

constexpr TrailStyle VAPOR_TRAIL  { .life = 1.5f, .radius = 0.08f, .growth = 0.25f, .steps = 2 };
constexpr TrailStyle CONTRAIL     { .life = 40,   .radius = 0.6f,  .growth = 0.15f, .steps = 8 };
constexpr TrailStyle DAMAGE_TRAIL { .life = 8,    .radius = 0.5f,  .growth = 0.8f,  .steps = 4 };
constexpr TrailStyle WRECK_TRAIL  { .life = 12,   .radius = 1.2f,  .growth = 1.2f,  .steps = 4, .fade_in = 1 };
constexpr TrailStyle MISSILE_TRAIL { .life = 7,   .radius = 0.25f, .growth = 0.5f,  .steps = 4 };
constexpr TrailStyle FLARE_TRAIL  { .life = 3,    .radius = 0.2f,  .growth = 0.6f,  .steps = 4 };

constexpr float TRACER_SECS = 0.02f; // that long is the way of a round that shines behind it

// g, tips of wings leave no vapor below the first, and as much as they can from the second on
constexpr float VAPOR_G_FROM = 3.5f, VAPOR_G_FULL = 7;
constexpr float VAPOR_SPEED_MIN = 60; // m/s

// exhaust freezes below about -40 C, which the standard atmosphere has from 8.5 km on
constexpr float CONTRAIL_ALTITUDE = 8500;

constexpr float DAMAGE_THAT_SMOKES = 0.3f; // of the strength
constexpr float BURNING_SECS = 60;         // that wrecks burn on the ground

///////////////////////////// particles and trails /////////////////////////////

// 0..1
static float _random(World& world) {
	auto& state = world.effects.random_state; // xorshift
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return (state >> 8) / (float) (1 << 24);
}

static float _random(World& world, float from, float to) {
	return glm::mix(from, to, _random(world));
}

// a point in the sphere of radius 1
static glm::vec3 _random_in_sphere(World& world) {
	while (true) {
		const glm::vec3 v {_random(world, -1, 1), _random(world, -1, 1), _random(world, -1, 1)};
		if (glm::length2(v) <= 1) {
			return v;
		}
	}
}

// the time when the current step is over, which is what the pictures after it show
static double _now(const World& world) {
	return world.sim.time + SIM_DT;
}

static bool _is_alive(const Particle& self, double now) {
	return now < self.born + self.life;
}

// born, air, angle and picture are filled here. picture: SPRITE_SMOKE, SPRITE_FIRE or SPRITE_GLOW. rise: m/s
static void _add(World& world, Particle particle, float rise = 0) {
	auto& self = world.effects;
	if (self.particles.empty()) {
		self.particles.resize(MAX_PARTICLES);
	}
	particle.born = _now(world);
	particle.air = wind_steady_at(world, particle.position) - glm::vec3{0, rise, 0};
	particle.angle = _random(world, 0, RADIANS_MAX);
	if (particle.picture != SPRITE_GLOW) {
		const int count = particle.picture == SPRITE_SMOKE ? SPRITE_SMOKE_COUNT : SPRITE_FIRE_COUNT;
		particle.picture += std::min((int) (_random(world) * count), count - 1);
		particle.spin = _random(world, -0.3f, 0.3f);
	}
	// so that a gun that flashes all the time doesn't remove the smoke of a wreck
	for (int i = 0; i < 16 && _is_alive(self.particles[self.next_particle], world.sim.time); i++) {
		self.next_particle = (self.next_particle + 1) % MAX_PARTICLES;
	}
	self.particles[self.next_particle] = particle;
	self.next_particle = (self.next_particle + 1) % MAX_PARTICLES;
}

glm::vec3 particle_position(const Particle& self, float age) {
	const float reached = self.drag > 0 ? (1 - std::exp(-self.drag * age)) / self.drag : age;
	return self.position + self.air * age + (self.velocity - self.air) * reached
		+ glm::vec3{0, 0.5f * self.fall * age * age, 0};
}

// null if it's gone
static const TrailPoint* _trail_point(const Effects& self, uint32_t serial) {
	if (serial == 0 || self.trail_points.empty()) {
		return nullptr;
	}
	const auto& point = self.trail_points[serial % MAX_TRAIL_POINTS];
	return point.serial == serial ? &point : nullptr;
}

static uint32_t _trail_point_add(World& world, uint32_t previous, TrailPoint point) {
	auto& self = world.effects;
	if (self.trail_points.empty()) {
		self.trail_points.resize(MAX_TRAIL_POINTS);
	}
	point.serial = ++self.last_trail_point;
	point.previous = previous;
	if (auto* before = const_cast<TrailPoint*>(_trail_point(self, previous))) {
		before->next = point.serial;
		point.distance = before->distance;
	}
	self.trail_points[point.serial % MAX_TRAIL_POINTS] = point;
	return point.serial;
}

void effects_trail(World& world, uint32_t& end, const TrailStyle& style, const glm::vec3& position,
	const glm::vec3& velocity, const glm::vec4& color) {
	constexpr float SPREAD = 0.4f; // m/s, so that it doesn't stay a straight line
	const TrailPoint here {
		.born = _now(world), .life = style.life, .position = position, .source_velocity = velocity,
		.air = wind_steady_at(world, position) + _random_in_sphere(world) * SPREAD,
		.radius = style.radius, .growth = style.growth, .fade_in = style.fade_in, .color = color,
	};

	auto* last = const_cast<TrailPoint*>(_trail_point(world.effects, end));
	if (last == nullptr) { // the first one, or the budget is so small that the rest is gone
		end = _trail_point_add(world, _trail_point_add(world, 0, here), here);
		return;
	}

	// the last point moves with the source, until it's far enough from the one before it
	last->position = position;
	last->source_velocity = velocity;
	last->born = here.born;
	last->color = color;
	if (const auto* before = _trail_point(world.effects, last->previous)) {
		last->distance = before->distance + glm::distance(before->position, position);
	}
	if (++last->steps >= style.steps) {
		end = _trail_point_add(world, end, here);
	}
}

///////////////////////////// what they are for /////////////////////////////

// what would fall through the ground is gone before
static float _life_until_ground(const glm::vec3& position, const glm::vec3& velocity, float fall, float ground_y, float life) {
	const float height = std::max(ground_y - position.y, 0.0f);
	const float hit = (-velocity.y + std::sqrt(velocity.y * velocity.y + 2 * fall * height)) / fall;
	return std::min(life, hit);
}

static void _add_sparks(World& world, const glm::vec3& position, const glm::vec3& velocity, float speed, float radius, int count, float ground_y) {
	for (int i = 0; i < count; i++) {
		const auto v = velocity + _random_in_sphere(world) * speed;
		_add(world, Particle {
			.life = _life_until_ground(position, v, GRAVITY, ground_y, _random(world, 0.5f, 2.5f)),
			.position = position, .velocity = v, .fall = GRAVITY,
			.radius = radius, .color = glm::vec4{FLASH, 1}, .glow = 0.8f, .picture = SPRITE_GLOW,
		});
	}
}

// radius: m, of what explodes
static void _add_explosion(World& world, const glm::vec3& position, const glm::vec3& velocity, float radius, float ground_y) {
	_add(world, Particle {
		.life = 0.3f, .position = position, .velocity = velocity, .radius = 3 * radius, .growth = radius,
		.color = glm::vec4{FLASH, 1}, .glow = 1, .picture = SPRITE_GLOW,
	});
	for (int i = 0; i < 14; i++) {
		const auto offset = _random_in_sphere(world);
		_add(world, Particle {
			.life = _random(world, 0.6f, 1.6f), .position = position + offset * radius * 0.4f,
			.velocity = velocity + offset * radius * 2.5f, .drag = 2,
			.radius = _random(world, 0.4f, 0.7f) * radius, .growth = 0.6f * radius,
			.color = glm::vec4{FLAME * _random(world, 0.8f, 1.2f), 1}, .glow = 0.6f, .picture = SPRITE_FIRE,
		}, 3);
	}
	for (int i = 0; i < 12; i++) {
		const auto offset = _random_in_sphere(world);
		_add(world, Particle {
			.life = _random(world, 4, 8), .position = position + offset * radius * 0.5f,
			.velocity = velocity + offset * radius * 1.5f, .drag = 1.5f,
			.radius = 0.5f * radius, .growth = 0.25f * radius,
			.color = glm::vec4{glm::mix(BLACK, GRAY, 0.5f * _random(world)), 0.8f}, .picture = SPRITE_SMOKE,
		}, 3);
	}
	_add_sparks(world, position, velocity, 8 * std::sqrt(radius), 0.03f * radius + 0.1f, 16, ground_y);
}

// what flies up from the ground: water, or dust. size: m, how high about
static void _add_splash(World& world, const glm::vec3& position, float size, bool is_water) {
	const float up = std::sqrt(2 * GRAVITY * size);
	const int count = size < 5 ? 5 : 16;
	for (int i = 0; i < count; i++) {
		const auto v = glm::vec3{_random(world, -0.25f, 0.25f), -_random(world, 0.5f, 1), _random(world, -0.25f, 0.25f)} * up;
		_add(world, Particle {
			.life = is_water ? 2 * std::abs(v.y) / GRAVITY : _random(world, 1, 2) * std::sqrt(size),
			.position = position, .velocity = v, .drag = is_water ? 0 : 2.0f, .fall = is_water ? GRAVITY : 0,
			.radius = 0.12f * size, .growth = 0.15f * size,
			.color = is_water ? glm::vec4{WHITE, 0.8f} : glm::vec4{DUST, 0.6f}, .picture = SPRITE_SMOKE,
		});
	}
}

// flames and smoke of something that stays where it is, for a few steps. radius: m, of what burns
static void _add_fire(World& world, const glm::vec3& position, float radius, uint32_t phase) {
	const auto step = world.effects.steps + phase;
	if (step % 5 == 0) {
		_add(world, Particle {
			.life = _random(world, 0.5f, 1), .position = position + _random_in_sphere(world) * radius * 0.4f, .drag = 2,
			.radius = _random(world, 0.15f, 0.3f) * radius, .growth = 0.1f * radius,
			.color = glm::vec4{FLAME, 1}, .glow = 0.6f, .picture = SPRITE_FIRE,
		}, 0.5f * radius);
	}
	if (step % 12 == 0) {
		_add(world, Particle {
			.life = _random(world, 8, 12), .position = position + _random_in_sphere(world) * radius * 0.3f, .drag = 1,
			.radius = 0.25f * radius, .growth = 0.12f * radius,
			.color = glm::vec4{BLACK, 0.7f}, .picture = SPRITE_SMOKE,
		}, 5);
	}
}

static bool _is_water(const GroundSurface& ground) {
	return ground.area == AreaKind::WATER;
}

static void _show_damage(World& world, const DamageEvent& event) {
	const auto ground = world_surface_at(world, event.position);
	const float altitude = ground.y - event.position.y;

	if (event.kind == DamageEventKind::HIT) {
		_add_sparks(world, event.position, event.velocity, 12, 0.15f, 6, ground.y);
		_add(world, Particle {
			.life = 1.5f, .position = event.position, .velocity = event.velocity, .drag = 3, .radius = 0.4f, .growth = 1,
			.color = glm::vec4{GRAY, 0.6f}, .picture = SPRITE_SMOKE,
		});
		return;
	}

	float radius = 5;
	if (event.is_aircraft && event.index < (int) world.aircrafts.size()) {
		radius = clamp(world.aircrafts[event.index].collision_model.radius * 0.6f, 4.0f, 20.0f);
	} else if (!event.is_aircraft && event.index < (int) world.ground_objs.size()) {
		radius = clamp(world.ground_objs[event.index].collision_model.radius * 0.6f, 4.0f, 40.0f);
	}

	if (altitude < radius) {
		_add_splash(world, {event.position.x, ground.y, event.position.z}, 1.5f * radius, _is_water(ground));
	}
	if (damage_is_in_water(world, event)) {
		return;
	}
	if (event.kind == DamageEventKind::DESTROYED) {
		_add_explosion(world, event.position, event.velocity * 0.6f, radius, ground.y);
	} else {
		_add_explosion(world, event.position, {}, 0.7f * radius, ground.y);
	}
}

static bool _has_motor(WeaponKind kind) {
	return weapon_is_aam(kind) || kind == WeaponKind::AGM65 || kind == WeaponKind::RKT;
}

static void _show_weapon(World& world, const WeaponEvent& event) {
	const bool is_missile = _has_motor(event.weapon);

	if (event.kind == WeaponEventKind::FIRED) {
		if (event.weapon == WeaponKind::GUN || is_missile) {
			const int shooter = world_find_aircraft(world, event.shooter);
			_add(world, Particle { // the flash at the muzzle
				.life = is_missile ? 0.15f : 0.05f, .position = event.position,
				.velocity = shooter == -1 ? glm::vec3{} : world.aircrafts[shooter].velocity,
				.radius = is_missile ? 1.5f : 0.6f, .color = glm::vec4{FLASH, 1}, .glow = 1, .picture = SPRITE_GLOW,
			});
		}
		return;
	}

	const auto ground = world_surface_at(world, event.position);
	const bool on_ground = event.hit == WeaponHit::GROUND || event.hit == WeaponHit::WATER;
	const glm::vec3 below {event.position.x, ground.y, event.position.z};
	if (event.weapon == WeaponKind::GUN) {
		if (on_ground) {
			_add_splash(world, below, event.hit == WeaponHit::WATER ? 3 : 1.5f, event.hit == WeaponHit::WATER);
		} else {
			_add_sparks(world, event.position, {}, 10, 0.12f, 3, ground.y);
		}
		return;
	}

	const float radius = weapon_is_bomb(event.weapon) ? 0.13f * weapon_spec(event.weapon).blast_radius : 4;
	_add_explosion(world, event.position, {}, radius, ground.y);
	if (on_ground) {
		_add_splash(world, below, 2 * radius, event.hit == WeaponHit::WATER);
	}
}

static glm::vec3 _in_world(const Aircraft& self, const glm::vec3& local) {
	return self.translation + self.orientation * local;
}

// what the pilot draws in the sky
static void _aircraft_smoke(World& world, Aircraft& self) {
	auto& effects = self.effects;
	const TrailStyle style {
		.life = world.settings.rendering.smoke_secs, .radius = 0.8f, .growth = 0.4f, .steps = std::max(world.settings.rendering.smoke_steps, 1),
	};
	for (size_t i = 0; i < effects.smoke_generators.size(); i++) {
		const auto& generator = effects.smoke_generators[i];
		const int selected = self.controls.smoke_selector;
		if (!self.weapons.smoke_on || (selected != SMOKE_ALL && selected != (int) i)) {
			effects.smoke_trails[i] = 0;
			continue;
		}
		effects_trail(world, effects.smoke_trails[i], style, _in_world(self, generator.position), self.velocity, glm::vec4{generator.color, 0.9f});
	}
}

static void _aircraft_contrails(World& world, Aircraft& self) {
	const float altitude = world.scenery.root_fld.base_elevation - self.translation.y;
	const bool is_cold = altitude > CONTRAIL_ALTITUDE && !self.engine.cutoff && self.engine.speed_percent > 0.2f;
	for (size_t i = 0; i < self.effects.contrails.size(); i++) {
		if (is_cold) {
			// it takes some metres to freeze
			const auto position = _in_world(self, self.effects.smoke_generators[i].position) - aircraft_angles(self).front * 10.0f;
			effects_trail(world, self.effects.contrails[i], CONTRAIL, position, self.velocity, glm::vec4{WHITE, 0.6f});
		} else {
			self.effects.contrails[i] = 0;
		}
	}
}

static void _aircraft_vapor(World& world, Aircraft& self) {
	auto& effects = self.effects;
	const float g = self.forces.airlift / (aircraft_mass_total(self) * GRAVITY);
	const float strength = clamp((g - VAPOR_G_FROM) / (VAPOR_G_FULL - VAPOR_G_FROM), 0.0f, 1.0f);
	const auto tip = glm::mix(effects.vapor[0], effects.vapor[1], self.controls.variable_wing.actual);
	for (int side = 0; side < 2; side++) {
		if (strength > 0 && tip.x != 0 && aircraft_airspeed(self) > VAPOR_SPEED_MIN) {
			effects_trail(world, effects.vapor_trails[side], VAPOR_TRAIL,
				_in_world(self, {side == 0 ? tip.x : -tip.x, tip.y, tip.z}), self.velocity, glm::vec4{WHITE, 0.2f + 0.4f * strength});
		} else {
			effects.vapor_trails[side] = 0;
		}
	}
}

static void _aircraft_burn(World& world, Aircraft& self, uint32_t phase) {
	auto& effects = self.effects;
	const float radius = clamp(self.collision_model.radius * 0.4f, 2.0f, 12.0f);

	if (!self.damage.destroyed) {
		effects.burning = 0;
		const float part = self.damage.taken / self.damage.strength;
		if (part >= DAMAGE_THAT_SMOKES) {
			effects_trail(world, effects.fire_trail, DAMAGE_TRAIL, self.translation, self.velocity,
				glm::vec4{glm::mix(GRAY, BLACK, part), 0.3f + 0.5f * part});
		} else {
			effects.fire_trail = 0;
		}
		return;
	}

	effects.burning += SIM_DT;
	if (self.crash.wreck == Wreck::IN_WATER || effects.burning > BURNING_SECS) {
		effects.fire_trail = 0;
	} else if (self.crash.wreck == Wreck::LIES) {
		effects.fire_trail = 0;
		_add_fire(world, self.translation, radius, phase);
	} else {
		effects_trail(world, effects.fire_trail, WRECK_TRAIL, self.translation, self.velocity, glm::vec4{BLACK, 0.85f});
		if ((world.effects.steps + phase) % 2 == 0) {
			_add(world, Particle {
				.life = 0.5f, .position = self.translation + _random_in_sphere(world) * radius * 0.3f,
				.velocity = self.velocity * 0.8f, .drag = 2, .radius = 0.4f * radius, .growth = 0.3f * radius,
				.color = glm::vec4{FLAME, 0.9f}, .glow = 0.6f, .picture = SPRITE_FIRE,
			});
		}
	}
}

///////////////////////////// near the ground /////////////////////////////

// how big the puffs are: 1 for a fighter, 0.4 for a small plane, 2.5 for the biggest airliners
static float _size_of(const Aircraft& self) {
	return clamp(std::cbrt(aircraft_mass_total(self) / 15000), 0.4f, 2.5f);
}

// What lies on the ground there, as dust: its color, and as alpha how much of it flies up. Grass holds nearly all, asphalt has none.
static glm::vec4 _dust_at(const World& world, const glm::vec3& position, const GroundSurface& ground) {
	const auto look = scenery_look_at(world.scenery, position.x, position.z);
	const bool is_grass = look.is_known && terrain_is_fertile(look.color);
	const bool is_runway = ground.region == FieldID::RUNWAY || ground.region == FieldID::TAXIWAY; // some are brown, and some are of grass
	if (ground.deck != -1 || look.is_built || (is_runway && !is_grass) || _is_water(ground)) {
		return {};
	}
	if (!look.is_known) {
		return {DUST, 1};
	}
	// files paint deserts in a bright yellow, but land_at() of land.glsl takes only a little of the color of a file too
	const auto pale = glm::mix(glm::vec3(glm::dot(look.color, glm::vec3{0.3f, 0.6f, 0.1f})), look.color, 0.15f);
	return is_grass ? glm::vec4{glm::mix(DUST, pale, 0.2f), 0.5f}
		: glm::vec4{glm::min(1.25f * glm::mix(DUST, pale, 0.6f), 1.0f), 1};
}

// Tyres that touch the ground have to turn as fast as it goes by, and burn until they do. After that they only throw up what lies there.
static void _aircraft_wheels(World& world, Aircraft& self, uint32_t phase) {
	constexpr float NEAR = 0.3f;                   // m above the ground, wheels of others and those in replays are never exactly on it
	constexpr float SPIN_UP = 300, SPIN_DOWN = 10; // m/s^2, on the ground and in the air
	constexpr float SMOKES_FROM = 8;               // m/s slower than the ground, else each small bump would smoke
	constexpr float DUST_FROM = 8, DUST_FULL = 35; // m/s
	constexpr int DUST_STEPS = 2;

	auto& effects = self.effects;
	const bool knows_wheels = std::exchange(effects.knows_wheels, true);
	const bool is_down = aircraft_on_ground(self) && self.controls.gear.actual > GEAR_CARRIES;
	const float load = clamp(self.forces.ground / std::max(aircraft_mass_total(self) * GRAVITY, 1.0f), 0.0f, 4.0f); // how hard it came down
	const float size = _size_of(self);
	for (int i = 0; i < 3; i++) {
		float& turns = effects.wheel_speeds[i];
		const auto wheel = _in_world(self, self.landing_gear.wheels[i]);
		const auto ground = is_down ? world_surface_at(world, wheel) : GroundSurface { .y = INFINITY };
		if (ground.y - wheel.y > NEAR) {
			turns = knows_wheels ? std::max(turns - SPIN_DOWN * (float) SIM_DT, 0.0f) : 0;
			continue;
		}
		const auto velocity = self.velocity - (ground.deck == -1 ? glm::vec3{} : ground_obj_velocity_at(world.ground_objs[ground.deck], wheel));
		const float speed = glm::length(velocity);
		const float slip = knows_wheels ? speed - turns : 0;
		turns = slip > 0 ? std::min(turns + SPIN_UP * (float) SIM_DT, speed) : speed;
		if (speed < DUST_FROM) {
			continue;
		}

		const float share = std::min(0.4f + 1.5f * self.landing_gear.loads[i], 1.0f); // the nose wheel is small
		const auto place = glm::vec3{wheel.x, ground.y, wheel.z} - velocity * (float) SIM_DT * _random(world);
		const auto up = [&] { return glm::vec3{_random(world, -1, 1), -_random(world, 0.3f, 1.5f), _random(world, -1, 1)} * size; };
		const auto dust = _dust_at(world, wheel, ground);
		if (dust.a == 0) {
			if (slip > SMOKES_FROM) {
				const float strength = share * std::min(slip / 60, 1.0f) * std::min(0.2f + 0.2f * load, 1.0f);
				_add(world, Particle {
					.life = _random(world, 1, 2.5f), .position = place - glm::vec3{0, 0.3f * size, 0},
					.velocity = velocity * _random(world, 0.1f, 0.4f) + up(), .drag = 2.5f,
					.radius = 0.5f * size, .growth = 1.6f * size,
					.color = glm::vec4{TYRE_SMOKE, 0.9f * strength}, .picture = SPRITE_SMOKE,
				}, 0.3f);
			}
		} else if ((world.effects.steps + phase + i) % DUST_STEPS == 0) {
			const float strength = share * glm::smoothstep(DUST_FROM, DUST_FULL, speed) * std::min(0.6f + 0.4f * load, 1.5f);
			_add(world, Particle {
				.life = _random(world, 1.5f, 3.5f), .position = place - glm::vec3{0, 0.3f * size, 0},
				.velocity = velocity * _random(world, 0.1f, 0.3f) + up() * 3.0f, .drag = 2,
				.radius = 0.6f * size, .growth = 2 * size,
				.color = glm::vec4{glm::vec3(dust), 0.9f * dust.a * strength}, .picture = SPRITE_SMOKE,
			}, 0.3f);
		}
	}
}

// 0..1, how strong it blows down: a rotor that lifts, or nozzles that point there
static float _blows_down(const Aircraft& self) {
	if (self.rotor.exists) {
		return aircraft_propeller_speed(self) * clamp(self.engine.speed_percent / self.rotor.hover_throttle, 0.0f, 1.0f);
	}
	const auto& dirs = self.engine.nozzle_dirs;
	const auto dir = normalize_or_zero(glm::mix(dirs[0], dirs[1], self.controls.nozzle.actual));
	return self.has.nozzle && dir.y < -0.7f ? self.engine.speed_percent : 0;
}

// The air below somebody who hovers flows away over the ground in a ring, and takes dust or water with it. Who flies fast over the sea tears up a trail.
static void _aircraft_wash(World& world, Aircraft& self) {
	constexpr float HOVER_SPEED = 20;                  // m/s, then the ring stays behind
	constexpr float SPRAY_FROM = 50, SPRAY_FULL = 150; // m/s through the air
	const float blows = _blows_down(self), speed = aircraft_airspeed(self);
	if (self.translation.y < world.scenery.ground.top - 100 || (blows == 0 && speed < SPRAY_FROM)) {
		return;
	}
	const auto ground = world_surface_at(world, self.translation);
	const float height = ground.y - self.translation.y;
	const bool is_water = _is_water(ground);

	const float radius = clamp(self.collision_model.radius * 0.7f, 3.0f, 12.0f);
	const float ring = blows * blows * (1 - glm::smoothstep(radius, 3.5f * radius, height))
		* (1 - glm::smoothstep(0.5f * HOVER_SPEED, HOVER_SPEED, glm::length(glm::vec2(self.velocity.x, self.velocity.z))));
	if (ring > 0.05f) {
		const auto dust = is_water ? glm::vec4{WHITE, 0.6f} : _dust_at(world, self.translation, ground);
		for (int i = 0; dust.a > 0 && i < 2; i++) {
			const float angle = _random(world, 0, RADIANS_MAX);
			const glm::vec3 out {std::cos(angle), 0, std::sin(angle)};
			_add(world, Particle {
				.life = _random(world, 1, 2.2f), .position = glm::vec3{self.translation.x, ground.y - 0.3f, self.translation.z} + out * radius * _random(world, 0.6f, 1),
				.velocity = (out * _random(world, 8, 16) - glm::vec3{0, _random(world, 0.5f, 2), 0}) * std::sqrt(ring), .drag = 0.9f,
				.radius = 0.12f * radius, .growth = 0.2f * radius,
				.color = glm::vec4{glm::vec3(dust), 0.7f * dust.a * ring}, .picture = SPRITE_SMOKE,
			}, 0.2f);
		}
	}

	// A low curtain as wide as the wings, which rises behind them. shortcut: the same for a propeller and a jet
	const float reach = 10 + self.half_span;
	const float spray = is_water ? glm::smoothstep(SPRAY_FROM, SPRAY_FULL, speed) * (1 - glm::smoothstep(0.2f * reach, reach, height)) : 0;
	if (spray > 0.02f) {
		const float size = _size_of(self), span = std::max(self.half_span, 3.0f);
		for (int i = 0; i < 4; i++) {
			const auto across = self.orientation * glm::vec3{_random(world, -1, 1) * span, 0, 0};
			const float begin = _random(world, 0.2f, 1); // no sharp one: the nearer to the aircraft the thinner
			const auto place = self.translation + across - self.velocity * (3 * self.collision_model.radius * begin / speed + (float) SIM_DT * _random(world));
			_add(world, Particle {
				.life = _random(world, 1.2f, 3), .position = {place.x, ground.y, place.z},
				.velocity = glm::vec3{0, -_random(world, 1, 6) * std::sqrt(size * spray), 0} + across * 1.3f + self.velocity * _random(world, 0.03f, 0.12f),
				.drag = 1, .fall = 2.5f,
				.radius = (i == 0 ? 1.2f : _random(world, 2.5f, 4)) * size, .growth = 2 * size, // wide enough to have no gaps between them
				.color = glm::vec4{WHITE, (i == 0 ? 0.3f : _random(world, 0.1f, 0.2f)) * begin * spray}, .picture = SPRITE_SMOKE,
			});
		}
	}
}

void aircraft_load_effects(Aircraft& self) {
	self.effects = {};
	auto& effects = self.effects;

	// SMOKEGEN -7.92m -2.22m 6.60m  #SMOKE GENERATOR POSITION
	// SMOKECOL 0 128 32 32          #its number and its color, white without it. Only a300.dat has them
	for (const auto& line : self.dat.lines) {
		if (line.key == "SMOKEGEN") {
			glm::vec3 position;
			if (dat_parse_floats(line.value, line.key, {&position.x, &position.y, &position.z})) {
				position.y = -position.y; // files have +y up
				effects.smoke_generators.push_back({ .position = position, .color = WHITE });
			}
		}
	}
	for (const auto& line : self.dat.lines) {
		if (line.key == "SMOKECOL") {
			float index;
			glm::vec3 color;
			if (dat_parse_floats(line.value, line.key, {&index, &color.r, &color.g, &color.b})
				&& index >= 0 && index < effects.smoke_generators.size()) {
				effects.smoke_generators[(size_t) index].color = glm::clamp(color / 255.0f, 0.0f, 1.0f);
			} else {
				mu::log_warning("ignore '{} {}'", line.key, line.value);
			}
		}
	}
	effects.smoke_trails.resize(effects.smoke_generators.size());
	effects.contrails.resize(effects.smoke_generators.size());

	// VAPORPO0 15.9m  0.43m -1.72m  #VAPOR POSITION (Wings Swept Back or no-VGW)
	// VAPORPO1 15.9m  0.43m -1.72m  #VAPOR POSITION (Wings Spread)
	for (int i = 0; i < 2; i++) {
		auto& tip = effects.vapor[i];
		datmap_get_floats(self.dat, i == 0 ? "VAPORPO0" : "VAPORPO1", {&tip.x, &tip.y, &tip.z});
		tip.y = -tip.y;
	}
	for (int i = 0; i < 2; i++) {
		if (effects.vapor[i].x == 0) {
			effects.vapor[i] = effects.vapor[1 - i];
		}
	}
}

///////////////////////////// pictures /////////////////////////////

// up, right: from the center to the edges
static void _sprite_add(World& world, const glm::vec3& center, const glm::vec3& right, const glm::vec3& up,
	const glm::vec4& color, float glow, int picture, float distance) {
	const float layer = picture;
	// the sun is above, so what is below is darker
	const float shade = 0.25f * (1 - glow) / (glm::length(up) + 0.001f);
	const auto vertex = [&](float x, float y) {
		const auto offset = right * x + up * y;
		return canvas::Sprite::Vertex {
			.position = center + offset,
			.color = {glm::vec3(color) * (1 - shade * offset.y), color.a},
			.uv = {0.5f + 0.5f * x, 0.5f - 0.5f * y, layer},
			.glow = glow,
		};
	};
	canvas_add(world.canvas, canvas::Sprite {
		.vertices = {vertex(-1, -1), vertex(1, -1), vertex(-1, 1), vertex(1, 1)},
		.distance = distance,
	});
}

static void _particles_prepare_render(World& world, double now) {
	const glm::vec3 right = world.mats.view_inverse[0], up = world.mats.view_inverse[1], back = world.mats.view_inverse[2];
	for (const auto& particle : world.effects.particles) {
		const float age = now - particle.born;
		if (!(age >= 0 && age < particle.life)) {
			continue;
		}
		const auto center = particle_position(particle, age) - world.camera.position;
		const float radius = particle.radius + particle.growth * age;
		const float distance = -glm::dot(center, back);
		if (distance < 0) {
			continue;
		}

		const float left = 1 - age / particle.life;
		auto color = particle.color;
		color.a *= particle.glow > 0 ? std::min(2 * left, 1.0f) : left;
		color.a *= std::min(distance / radius, 1.0f); // the camera flies through it without a sudden change

		const float angle = particle.angle + particle.spin * age;
		const float c = radius * std::cos(angle), s = radius * std::sin(angle);
		_sprite_add(world, center, right * c + up * s, up * c - right * s, color, particle.glow, particle.picture, distance);
	}
}

struct TrailEnd {
	glm::vec3 position; // around the camera
	float radius, alpha;
};

static TrailEnd _trail_point_at(const World& world, const TrailPoint& point, double now) {
	const float age = now - point.born;
	const float radius = point.radius + point.growth * std::max(age, 0.0f);
	// both ends are thin, else they look cut off. The newer one is at its source, until that stops.
	const bool has_ended = point.next == 0 && age > 2 * SIM_DT;
	const float end = has_ended ? 0 : clamp(point.distance / (6 * radius), 0.0f, 1.0f);
	const float begin = point.fade_in > 0 ? glm::smoothstep(0.0f, point.fade_in, age) : 1;
	const auto position = point.position + (age < 0 ? point.source_velocity : point.air) * age - world.camera.position;
	const float near = std::min(glm::length(position) / radius, 1.0f); // the camera flies through it like through particles
	return TrailEnd {
		.position = position,
		.radius = radius,
		.alpha = point.color.a * clamp(1 - age / point.life, 0.0f, 1.0f) * end * begin * near,
	};
}

static void _trails_prepare_render(World& world, double now) {
	const auto& self = world.effects;
	const glm::vec3 back = world.mats.view_inverse[2];

	// To the edge of the trail, as the camera sees it. Both pieces that meet in a point have the same, so there is no gap.
	const auto side_of = [&](const TrailPoint& point, const TrailEnd& end) {
		const auto* before = _trail_point(self, point.previous);
		const auto* after = _trail_point(self, point.next);
		const auto along = _trail_point_at(world, after ? *after : point, now).position
			- _trail_point_at(world, before ? *before : point, now).position;
		return normalize_or_zero(glm::cross(along, end.position)) * end.radius;
	};

	for (const auto& to : self.trail_points) {
		const auto* from = to.serial == 0 ? nullptr : _trail_point(self, to.previous);
		if (from == nullptr || now - from->born >= from->life) {
			continue;
		}
		const TrailEnd ends[2] {_trail_point_at(world, *from, now), _trail_point_at(world, to, now)};
		const float distances[2] {-glm::dot(ends[0].position, back), -glm::dot(ends[1].position, back)};
		if (std::max(distances[0], distances[1]) < 0) {
			continue;
		}

		const TrailPoint* points[2] {from, &to};
		canvas::Sprite sprite { .distance = (distances[0] + distances[1]) / 2 };
		for (int i = 0; i < 2; i++) {
			const auto side = side_of(*points[i], ends[i]);
			const float along = points[i]->distance / 30; // the picture repeats after so many metres
			const glm::vec4 color {glm::vec3(points[i]->color), ends[i].alpha};
			for (int j = 0; j < 2; j++) {
				sprite.vertices[i*2 + j] = {
					.position = ends[i].position + (j == 0 ? -side : side),
					.color = color,
					.uv = {j, along, SPRITE_TRAIL},
				};
			}
		}
		canvas_add(world.canvas, std::move(sprite));
	}
}

void effects_clear(World& world) {
	// serials go on, because aircraft know the ones of the ends of their trails
	world.effects.particles.clear();
	world.effects.trail_points.clear();
	for (auto& aircraft : world.aircrafts) {
		aircraft.effects.knows_wheels = false; // it may be somewhere else now
	}
}

// rounds, flares and the fire of missiles, whoever has models of the others draws them
static void _projectiles_prepare_render(World& world) {
	const glm::vec3 right = world.mats.view_inverse[0], up = world.mats.view_inverse[1], back = world.mats.view_inverse[2];
	for (const auto& projectile : world.projectiles) {
		const auto center = glm::mix(projectile.step_start, projectile.position, sim_step_shown(world)) - world.camera.position;
		const float distance = -glm::dot(center, back);
		if (distance < 0) {
			continue;
		}
		if (projectile.kind == WeaponKind::GUN) {
			// not further back than the muzzle, and wide enough to see it from far away
			const auto tail = center - projectile.velocity * std::min(TRACER_SECS, projectile.secs);
			const float radius = std::max(0.06f, 0.0012f * distance);
			const auto side = normalize_or_zero(glm::cross(projectile.velocity, center)) * radius;
			canvas::Sprite sprite { .distance = distance };
			for (int i = 0; i < 4; i++) {
				sprite.vertices[i] = {
					.position = (i < 2 ? tail : center) + (i % 2 ? side : -side),
					.color = {TRACER, i < 2 ? 0.2f : 1},
					.uv = {i % 2, 0.5f, SPRITE_TRAIL}, .glow = 1,
				};
			}
			canvas_add(world.canvas, std::move(sprite));
		} else if (projectile.kind == WeaponKind::FLR) {
			const float radius = std::max(2.0f, 0.01f * distance);
			_sprite_add(world, center, right * radius, up * radius, {FLASH, 1}, 1, SPRITE_GLOW, distance);
		} else if (_has_motor(projectile.kind)) {
			const auto nozzle = center - projectile.orientation * glm::vec3{0, 0, 1.5f};
			_sprite_add(world, nozzle, right * 0.8f, up * 0.8f, {FLASH, 1}, 1, SPRITE_GLOW, distance);
		}
	}
}

int effects_count_particles(const World& world) {
	return std::count_if(world.effects.particles.begin(), world.effects.particles.end(), [&](const Particle& particle) {
		return _is_alive(particle, world.sim.time);
	});
}

int effects_count_trail_points(const World& world) {
	return std::count_if(world.effects.trail_points.begin(), world.effects.trail_points.end(), [&](const TrailPoint& point) {
		return point.serial != 0 && world.sim.time < point.born + point.life;
	});
}

// they only matter where the sun doesn't shine
static void _landing_lights_prepare_render(World& world) {
	if (!environment_is_night(world.environment)) {
		return;
	}
	const auto to_camera = [&](const canvas::Spot& spot) { return glm::length2(spot.position); };
	auto& spots = world.canvas.list_spots;
	for (const auto& aircraft : world.aircrafts) {
		if (!aircraft.visible || aircraft.damage.destroyed || !aircraft.controls.lights.landing) {
			continue;
		}
		const Mesh* lamp = nullptr;
		meshes_foreach(aircraft.model.meshes, [&](const Mesh& mesh) {
			const bool is_lamp = mesh.animation_type == AnimationClass::AIRCRAFT_LANDING_LIGHTS
				|| mesh.animation_type == AnimationClass::AIRCRAFT_LANDING_GEAR_LIGHTS;
			if (lamp == nullptr && mesh.visible && is_lamp && !mesh.faces.empty()) {
				lamp = &mesh;
			}
			return lamp == nullptr && mesh.visible;
		});
		if (lamp) {
			// shortcut: one light for each aircraft that shines 3 degrees down from its nose, no file says more
			const auto pose = aircraft_pose_shown(world, aircraft);
			const auto center = glm::vec3(lamp->transformation * glm::vec4(lamp->faces[0].center, 1));
			spots.push_back(canvas::Spot {
				.position = center + pose.translation - aircraft.translation - world.camera.position,
				.direction = pose.orientation * glm::vec3{0, 0.052f, 0.9986f},
			});
		}
	}
	std::sort(spots.begin(), spots.end(), [&](const auto& a, const auto& b) { return to_camera(a) < to_camera(b); });
}

namespace sys {

	// the last system of a simulation step, it sees all that happened
	void effects_update(World& world) {
		DEF_SYSTEM

		world.effects.steps++;

		for (size_t i = 0; i < world.damage_events.size(); i++) {
			// others are older. What somebody did between two steps has the time of the next one.
			if (world.damage_events[i].time == world.sim.time) {
				_show_damage(world, world.damage_events[i]);
			}
		}

		for (size_t i = 0; i < world.weapon_events.size(); i++) {
			if (world.weapon_events[i].time == world.sim.time) {
				_show_weapon(world, world.weapon_events[i]);
			}
		}

		// shortcut: motors burn until the missile is gone, stop the smoke when WeaponSpec says how long they do
		for (auto& projectile : world.projectiles) {
			if (projectile.kind == WeaponKind::FLR) {
				effects_trail(world, projectile.trail, FLARE_TRAIL, projectile.position, projectile.velocity, {WHITE, 0.5f});
			} else if (_has_motor(projectile.kind)) {
				effects_trail(world, projectile.trail, MISSILE_TRAIL, projectile.position, projectile.velocity, {WHITE, 0.7f});
			}
		}

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			auto& aircraft = world.aircrafts[i];
			if (!aircraft.visible) {
				continue;
			}
			if (!aircraft.damage.destroyed) {
				_aircraft_smoke(world, aircraft);
				_aircraft_contrails(world, aircraft);
				_aircraft_vapor(world, aircraft);
				if (world.settings.rendering.detail > 0) { // slow computers don't get more to draw than an original has
					_aircraft_wheels(world, aircraft, i);
					_aircraft_wash(world, aircraft);
				}
			}
			_aircraft_burn(world, aircraft, i * 7);
		}

		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			auto& ground_obj = world.ground_objs[i];
			if (ground_obj.visible && ground_obj.damage.destroyed && ground_obj.burning < BURNING_SECS) {
				ground_obj.burning += SIM_DT;
				_add_fire(world, ground_obj.translation, clamp(ground_obj.collision_model.radius * 0.5f, 2.0f, 25.0f), i * 7);
			}
		}
	}

	void effects_prepare_render(World& world) {
		DEF_SYSTEM

		_landing_lights_prepare_render(world);

		const double now = world.sim.time - (1 - sim_step_shown(world)) * SIM_DT;
		_particles_prepare_render(world, now);
		_projectiles_prepare_render(world);
		_trails_prepare_render(world, now);
	}

} // namespace sys
