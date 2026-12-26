#include "src/hud.h"
#include "tests/fixtures.h"
#include "tests/test.h"

// What code adds to cockpits. No window needed: rays from the eye say what it hides.

// all that a cockpit had before: its model, and the board of the panel
static CollisionModel _cockpit_of_file(const Aircraft& self) {
	auto vertices = collision_model_from_model(self.cockpit_model).vertices;
	if (self.panel.in_aircraft) {
		for (const auto& vertex : self.panel.board.vertices) {
			vertices.push_back(self.panel.transformation * glm::vec4{vertex.x, -vertex.y, vertex.z, 1});
		}
	}
	return collision_model_new(std::move(vertices));
}

static bool _hits(const CollisionModel& self, const glm::vec3& from, const glm::vec3& to) {
	float t;
	glm::vec3 normal;
	return collision_model_segment_hit(self, from, to, t, normal);
}

// the parts that the controls move, or the others
static CollisionModel _parts(const Cockpit& self, bool that_move, const AircraftControls& controls) {
	mu::Vec<glm::vec3> vertices;
	for (const auto& part : self.parts) {
		if ((part.control != CockpitControl::NONE) == that_move) {
			const auto place = cockpit_part_place(part, controls);
			for (const auto& vertex : part.mesh.vertices) { // three for each triangle
				vertices.push_back(place * glm::vec4{vertex, 1});
			}
		}
	}
	return collision_model_new(std::move(vertices));
}

static bool _has(const Cockpit& self, std::initializer_list<CockpitControl> any) {
	return std::any_of(self.parts.begin(), self.parts.end(), [&](const auto& part) { return std::find(any.begin(), any.end(), part.control) != any.end(); });
}

TEST_SUITE(test_cockpit_controls_move) {
	const CockpitPart stick { .control = CockpitControl::STICK, .pivot = {0, 1, 2} };
	const auto top = [&](const AircraftControls& controls) { return glm::vec3(cockpit_part_place(stick, controls) * glm::vec4{0, -0.4f, 0, 1}); };
	const auto middle = top({});
	mu_test(almost_equal(middle, glm::vec3{0, 0.6f, 2}));
	mu_test(top({ .elevator = 1 }).z > middle.z + 0.05f && top({ .elevator = -1 }).z < middle.z - 0.05f); // to the front is nose down
	mu_test(top({ .trim = 1 }).z > middle.z + 0.05f && almost_equal(top({ .elevator = 1, .trim = 1 }), top({ .elevator = 1 })));
	mu_test(top({ .aileron = 1 }).x > middle.x + 0.05f && top({ .aileron = -1 }).x < middle.x - 0.05f);

	const auto moved = [](CockpitControl control, const glm::vec3& place, const AircraftControls& controls) {
		const CockpitPart part { .control = control, .hub = {0, -0.5f, 0} };
		return glm::vec3((cockpit_part_place(part, controls) - cockpit_part_place(part, {})) * glm::vec4{place, 1});
	};
	mu_test(moved(CockpitControl::NONE, {1, 1, 1}, { .throttle = 1, .elevator = 1, .aileron = 1, .rudder = 1 }) == glm::vec3(0));
	mu_test(moved(CockpitControl::THROTTLE, {0, -0.1f, 0}, { .throttle = 1 }).z > 0.05f);
	mu_test(moved(CockpitControl::COLLECTIVE, {0, 0, 0.4f}, { .throttle = 1 }).y < -0.05f); // up is up
	mu_test(moved(CockpitControl::RIGHT_PEDAL, {}, { .rudder = 1 }).z > 0.02f && moved(CockpitControl::LEFT_PEDAL, {}, { .rudder = 1 }).z < -0.02f);
	for (const auto control : {CockpitControl::YOKE, CockpitControl::WHEEL}) { // turns to the right, and goes ahead
		mu_test(moved(control, {-0.1f, 0, 0}, { .aileron = 1 }).y < -0.05f && moved(control, {0.1f, 0, 0}, { .aileron = 1 }).y > 0.05f);
		mu_test(moved(control, {}, { .elevator = 1 }).z > 0.04f);
	}
}

// Whoever looks from outside sees none of it, and nobody pays for cockpits that nobody looks at
TEST_SUITE(test_cockpit_only_from_inside) {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	World world {};
	fixture_world_init(world);
	world.headless = true;
	world.aircrafts[0].aircraft_template.dat = fixture_path("instruments/plane.dat"); // with a panel in it
	world.aircrafts[0].aircraft_template.cockpit = ""; // so all of it has to be made
	sim_load(world);
	auto& plane = world.aircrafts[0];
	const auto count = [&](CameraMode mode) {
		world.canvas.meshes.list_cockpit.clear();
		world.camera.mode = mode;
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);
		sys::aircrafts_prepare_render(world);
		return world.canvas.meshes.list_cockpit.size();
	};
	mu_test(count(CameraMode::Orbit) == 0 && !plane.cockpit.is_made);
	const auto parts = count(CameraMode::Cockpit);
	mu_test(parts > 3 && parts == plane.cockpit.parts.size() && plane.cockpit.is_made);
	mu_test(count(CameraMode::Chase) == 0);

	// what the controls do shows in the next picture, and another aircraft gets another cockpit
	const auto stick = [&] { return world.canvas.meshes.list_cockpit[0].model; };
	count(CameraMode::Cockpit);
	const auto before = stick();
	plane.controls.elevator = plane.controls.aileron = plane.controls.rudder = plane.controls.throttle = 1;
	count(CameraMode::Cockpit);
	mu_test(stick() != before);

	// the board hides the sun from the rest of the cockpit, but not when it's only on the picture
	for (const bool in_aircraft : {true, false}) {
		auto& list = world.canvas.meshes.list_cockpit;
		list.clear();
		plane.panel.in_aircraft = in_aircraft;
		instrument_panel_board_prepare_render(world);
		mu_test(list.size() == 1 && list[0].is_on_picture == !in_aircraft);
	}

	plane.should_be_loaded = true;
	sim_load(world);
	mu_test(!world.aircrafts[0].cockpit.is_made && world.aircrafts[0].cockpit.parts.empty());
	world.text_overlay_list.clear();
}

// None of the original cockpits shows less than before: not of the picture ahead, not of a gauge
TEST_SUITE(test_cockpit_original_views) {
	TEST_NEEDS_ASSETS();

	World world {};
	fixture_world_init(world);
	world.headless = true;
	sim_load(world);
	auto& plane = world.aircrafts[0];

	mu::Vec<AircraftControls> controls; // in the middle, and pushed to all corners
	controls.push_back({});
	for (const float elevator : {-1, 1}) {
		for (const float aileron : {-1, 1}) {
			controls.push_back({ .throttle = (elevator + 1) / 2, .elevator = elevator, .aileron = aileron, .rudder = aileron });
		}
	}

	int cockpits = 0, sticks = 0, throttles = 0, pedals = 0;
	for (const auto& [name, tmpl] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		plane.aircraft_template = tmpl;
		plane.should_be_loaded = true;
		sim_load(world);
		cockpit_make(plane);
		cockpits++;
		sticks += _has(plane.cockpit, {CockpitControl::STICK, CockpitControl::YOKE, CockpitControl::WHEEL});
		throttles += _has(plane.cockpit, {CockpitControl::THROTTLE, CockpitControl::COLLECTIVE});
		pedals += _has(plane.cockpit, {CockpitControl::LEFT_PEDAL});

		const auto before = _cockpit_of_file(plane);
		const bool had_none = collision_model_from_model(plane.cockpit_model).vertices.empty(); // one saw through its walls
		mu::Vec<CollisionModel> parts;
		parts.push_back(_parts(plane.cockpit, false, {}));
		for (const auto& control : controls) {
			parts.push_back(_parts(plane.cockpit, true, control));
		}
		int hidden = 0, hidden_gauges = 0;
		for (const auto& part : parts) {
			world.camera.mode = CameraMode::Cockpit;
			for (const float aspect : {4 / 3.0f, 21 / 9.0f}) {
				world.projection.aspect = aspect;
				sys::camera_update(world);
				sys::cached_matrices_recalc(world);
				const auto to_aircraft = glm::transpose(glm::mat3_cast(plane.orientation)) * glm::mat3(world.mats.view_inverse);
				for (float x = -0.99f; x < 1; x += 0.045f) {
					for (float y = -0.99f; y < 1; y += 0.045f) {
						const auto place = world.mats.projection_inverse * glm::vec4{x, y, 0.5f, 1};
						const auto way = to_aircraft * glm::normalize(glm::vec3(place) / place.w);
						if (had_none && way.y > 0.35f) { // farther down than any runway
							continue;
						}
						const auto to = plane.cockpit_pos + 10.0f * way;
						hidden += _hits(part, plane.cockpit_pos, to) && !_hits(before, plane.cockpit_pos, to);
					}
				}
			}
			for (int view = -1; view < (int) plane.excameras.size() && plane.panel.in_aircraft; view++) { // all eyes in it
				if (view >= 0 && !plane.excameras[view].inside) {
					continue;
				}
				const auto eye = view < 0 ? plane.cockpit_pos : plane.excameras[view].pos;
				for (const auto& gauge : plane.panel.gauges) {
					for (int i = 0; i < 25; i++) {
						const glm::vec3 place = plane.panel.transformation * glm::vec4{glm::mix(gauge.min, gauge.max, glm::vec2{i % 5, i / 5} / 4.0f), -0.01f, 1};
						hidden_gauges += _hits(part, eye, place);
					}
				}
			}
		}
		if (hidden || hidden_gauges) {
			mu::log_error("the cockpit of {} hides {} places ahead and {} of gauges", name, hidden, hidden_gauges);
		}
		mu_test(hidden == 0 && hidden_gauges == 0);
	}
	// some are too narrow for all, or have a sloped wall where the legs would be
	mu::log_info("{} cockpits: {} sticks, {} throttles, {} pedals", cockpits, sticks, throttles, pedals);
	mu_test(sticks > 0.85f * cockpits && throttles > 0.8f * cockpits && pedals > 0.65f * cockpits);
}
