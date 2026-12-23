// Devices and moving parts of the user's own aircraft files.
#include "tests/test.h"
#include "tests/fixtures.h"

// mu_test() that says which one is wrong
static void _expect(bool ok, mu::StrView otherwise) {
	if (!ok) {
		mu::log_error("{}", otherwise);
		mu_test(ok);
	}
}

// all aircraft of the user, one after the other
static void _foreach_aircraft(std::function<void(Aircraft&)> f) {
	for (const auto& [_, aircraft_template] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		auto aircraft = aircraft_new(aircraft_template);
		aircraft_load(aircraft, false);
		f(aircraft);
		memory_reset_tmp();
	}
}

// what the parts of the aircraft look like at the origin
static World& _animate(World& world, const Aircraft& aircraft) {
	world.aircrafts.clear();
	world.aircrafts.push_back(aircraft);
	sys::_aircrafts_animate(world);
	return world;
}

static Aircraft _load(mu::StrView dat, mu::StrView dnm) {
	auto self = aircraft_new({.dat = assets_path(dat), .dnm = assets_path(dnm)});
	aircraft_load(self, false);
	return self;
}

// vertices of the parts that can be seen and match
static mu::Vec<glm::vec3> _vertices(const Aircraft& self, std::function<bool(const Mesh&)> matches) {
	mu::Vec<glm::vec3> out;
	meshes_foreach(self.model.meshes, [&](const Mesh& mesh) {
		if (!mesh.visible) {
			return false;
		}
		if (matches(mesh)) {
			for (const auto& v : mesh.vertices) {
				out.push_back(glm::vec3(mesh.transformation * glm::vec4(v, 1)));
			}
		}
		return true;
	});
	return out;
}

// what is on one side is on the other one too
static void _expect_symmetric(const mu::Vec<glm::vec3>& vertices) {
	mu_test(vertices.size() >= 6);
	glm::vec3 min(1e9f), max(-1e9f);
	for (const auto& v : vertices) {
		min = glm::min(min, v);
		max = glm::max(max, v);
	}
	mu_test(std::abs(max.x + min.x) < 0.1f);
	if (max.x < 0.3f) {
		return; // it's in the middle
	}

	// the outermost points of both sides are at the same height and length
	for (int axis = 1; axis < 3; axis++) {
		glm::vec2 sides[2] = {{1e9f, -1e9f}, {1e9f, -1e9f}};
		for (const auto& v : vertices) {
			if (std::abs(v.x) > 0.3f) {
				auto& side = sides[v.x > 0];
				side = {std::min(side[0], v[axis]), std::max(side[1], v[axis])};
			}
		}
		mu_test(glm::length(sides[0] - sides[1]) < 0.15f);
	}
}

// TODO had: "tornado.dnm/f1.dnm: strobe lights and landing-gears not in their expected positions" and "viggen.dnm: right
// wheel doesn't rotate right"
TEST_SUITE(test_systems_original_gears_and_lights_are_symmetric) {
	TEST_NEEDS_ASSETS();
	for (const mu::StrView name : {"tornado", "f1", "viggen"}) {
		World world {};
		_animate(world, _load(mu::str_format("aircraft/{}.dat", name), mu::str_format("aircraft/{}.dnm", name)));
		auto& self = world.aircrafts[0];

		// legs hide when they are up, the fuselage has the same class but never hides
		const auto is_leg = [](const Mesh& mesh) {
			return mesh.animation_type == AnimationClass::AIRCRAFT_LANDING_GEAR && !mesh.animation_states.empty() && !mesh.animation_states[0].visible;
		};
		for (const float gear : {0.01f, 0.3f, 0.5f, 0.7f, 1.0f}) {
			self.controls.gear.actual = gear;
			sys::_aircrafts_animate(world);
			const auto legs = _vertices(self, is_leg);
			_expect_symmetric(legs);
			mu_test(std::any_of(legs.begin(), legs.end(), [](const auto& v) { return v.x > 0.4f; }));
		}
		for (const float wing : {0.0f, 0.5f, 1.0f}) {
			self.controls.variable_wing.actual = wing;
			sys::_aircrafts_animate(world);
			for (const auto light : {AnimationClass::AIRCRAFT_NAV_LIGHTS, AnimationClass::AIRCRAFT_STROBE_LIGHTS}) {
				const auto lights = _vertices(self, [&](const Mesh& mesh) { return mesh.animation_type == light; });
				if (name == "viggen" && light == AnimationClass::AIRCRAFT_STROBE_LIGHTS) {
					mu_test(lights.empty()); // it has none
				} else {
					_expect_symmetric(lights);
				}
			}
		}
	}
}

// TODO had: "cessna172r has a hidden beacon" and "f1(?) has one beacon on right but not on left"
TEST_SUITE(test_systems_original_beacons) {
	TEST_NEEDS_ASSETS();
	int lights = 0;
	_foreach_aircraft([&](Aircraft& aircraft) {
		meshes_foreach(aircraft.model.meshes, [&](const Mesh& mesh) {
			for (const auto id : mesh.zls) {
				// a light is where its face is, not in the middle of the aircraft
				const auto& face = mesh.faces[id];
				if (face.vertices_ids.empty()) {
					continue;
				}
				AABB box { .min = glm::vec3(1e9f), .max = glm::vec3(-1e9f) };
				for (const auto v : face.vertices_ids) {
					box.min = glm::min(box.min, mesh.vertices[v]);
					box.max = glm::max(box.max, mesh.vertices[v]);
				}
				_expect(glm::all(glm::greaterThan(face.center, box.min - 0.1f)) && glm::all(glm::lessThan(face.center, box.max + 0.1f)),
					mu::str_format("{} {}: {} isn't in {} {}", aircraft.aircraft_template.short_name, mesh.name, face.center, box.min, box.max));
				lights++;
			}
			return true;
		});
	});
	mu_test(lights > 200);
}

// every part of every aircraft goes all the way and back, smoothly, and is where numbers can say
TEST_SUITE(test_systems_original_parts_move_smoothly) {
	TEST_NEEDS_ASSETS();
	int moving = 0;
	_foreach_aircraft([&](Aircraft& aircraft) {
		World world {};
		_animate(world, aircraft);
		auto& self = world.aircrafts[0];
		auto& controls = self.controls;

		mu::Map<mu::Str, glm::mat4> before;
		constexpr int STEPS = 100;
		for (int i = 0; i <= STEPS; i++) {
			const float x = (float) i / STEPS;
			for (auto* device : {&controls.gear, &controls.flap, &controls.spoiler, &controls.variable_wing, &controls.nozzle,
				&controls.reverser, &controls.bomb_bay, &controls.arrester}) {
				device->actual = x;
			}
			controls.elevator = controls.aileron = controls.rudder = 2 * x - 1;
			self.engine.speed_percent = 0;
			sys::_aircrafts_animate(world);
			meshes_foreach(self.model.meshes, [&](const Mesh& mesh) {
				for (int column = 0; column < 4; column++) {
					for (int row = 0; row < 4; row++) {
						mu_assert(std::isfinite(mesh.transformation[column][row]));
					}
				}
				if (const auto it = before.find(mesh.name); it != before.end()) {
					// 15 degrees for a hundredth of the travel, doors and visors are faster than the others
					const float angle = glm::angle(glm::normalize(glm::quat_cast(mesh.animation) * glm::inverse(glm::quat_cast(it->second))));
					_expect(std::min(angle, RADIANS_MAX - angle) < glm::radians(15.0f),
						mu::str_format("{} {} jumps at {}", self.aircraft_template.short_name, mesh.name, x));
					moving += mesh.animation != it->second;
				}
				before[mesh.name] = mesh.animation;
				return true;
			});
		}
	});
	mu_test(moving > 10000);
}

// only what the .dat file has, moves: what the flags say and what the models have fit together
TEST_SUITE(test_systems_original_capabilities) {
	TEST_NEEDS_ASSETS();
	int count = 0, turrets = 0, pilot_turrets = 0;
	_foreach_aircraft([&](Aircraft& aircraft) {
		count++;
		mu_test(aircraft.controls.wheel_brake == false);
		mu_test(aircraft.controls.gear.actual == 1);
		mu_test(aircraft.flap_positions.size() >= 3);
		for (const auto& turret : aircraft.turrets) {
			turrets++;
			pilot_turrets += turret.by_pilot;
			mu_test(turret.min.x < turret.max.x && turret.min.y < turret.max.y);
			for (const auto& name : {turret.heading_mesh, turret.pitch_mesh}) {
				bool found = false;
				meshes_foreach(aircraft.model.meshes, [&](const Mesh& mesh) {
					found = found || mesh.name == name;
					return true;
				});
				mu_test(found);
			}
		}
		meshes_foreach(aircraft.model.meshes, [&](const Mesh& mesh) {
			if (mesh.animation_type == AnimationClass::AIRCRAFT_BOMB_BAY_DOORS)  { mu_test(aircraft.has.bomb_bay); }
			if (mesh.animation_type == AnimationClass::AIRCRAFT_THRUST_REVERSE)  { mu_test(aircraft.has.reverser); }
			if (mesh.animation_type == AnimationClass::AIRCRAFT_ROTATING_WHEELS) { mu_test(mesh.wheel_radius > 0.05f && mesh.wheel_radius < 1); }
			return true;
		});
	});
	mu_test(count > 80);
	mu_test(turrets > 10);
	mu_test(pilot_turrets == 1); // ah64.dat
}
