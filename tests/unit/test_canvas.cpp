#include "tests/fixtures.h"
#include "tests/test.h"

// what is on the canvas, no picture of it, so these need no window

static bool _is_near(float a, float b, float tolerance) {
	return std::abs(a - b) <= tolerance;
}

static bool _is_near(glm::vec3 a, glm::vec3 b, float tolerance) {
	return glm::distance(a, b) <= tolerance;
}

static Mesh _mesh(const char* srf) {
	auto parser = parser_from_str(srf);
	return _mesh_from_srf_str(parser, "test");
}

static Model _model(const char* dnm) {
	auto parser = parser_from_str(dnm);
	return _model_from_dnm_str(parser);
}

// a camera in the origin that looks to the north
static void _world_init(World& world) {
	world.headless = true;
	world.headless_size = {640, 480};
	world.projection.aspect = 640 / 480.0f;
	world.camera.aircraft = nullptr;
	world.camera.position = {0, 0, 0};
	world.camera.front = {0, 0, 1};
	world.camera.target_pos = world.camera.position + world.camera.front;
	sys::cached_matrices_recalc(world);
	world.canvas.atmosphere = canvas_atmosphere(world);
}

static glm::vec3 _winding_normal(const mu::Vec<MeshVertex>& vertices, size_t triangle) {
	const auto* v = &vertices[triangle * 3];
	return glm::normalize(glm::cross(v[1].position - v[0].position, v[2].position - v[0].position));
}

// files have y up, meshes have y down

TEST_SUITE(test_canvas_mesh_flat_and_bright) {
	// the same triangle in both directions, and N always up
	auto mesh = _mesh(
		"SURF\nV 0 0 0\nV 1 0 0\nV 0 0 1\nV 5 0 0\nV 6 0 0\nV 5 0 1\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2\nE\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 3 5 4\nE\n"
		"F\nC 0 255 0\nB\nN 0 0 0 0 1 0\nV 0 1 5\nE\n"
		"F\nC 0 0 255\nN 0 0 0 0 0 0\nV 0 2 5\nE\nE\n");
	mu_test(!mesh.is_light_source); // not all of it

	const auto vertices = mesh_vertices(mesh);
	mu_test(vertices.size() == 4 * 3);
	mu_test(mesh.num_opaque_vertices == vertices.size());
	const glm::vec3 up {0, -1, 0};
	for (size_t triangle : {0, 1}) {
		mu_test(almost_equal(_winding_normal(vertices, triangle), up));
		for (int i = 0; i < 3; i++) {
			mu_test(almost_equal(vertices[triangle*3 + i].normal, up));
			mu_test(vertices[triangle*3 + i].one_sided == 0);
		}
	}
	mu_test(vertices[2*3].normal == glm::vec3(0, 0, 0)); // bright
	mu_test(vertices[2*3].color == glm::vec4(0, 1, 0, 1));
	mu_test(almost_equal(vertices[3*3].normal, _winding_normal(vertices, 3))); // N says nothing
}

TEST_SUITE(test_canvas_mesh_smooth) {
	// a roof with its ridge along z. The vertices of the ridge are smooth, the others not. The left side is twice as big.
	const char* roof =
		"SURF\nV 0 1 0 R\nV 0 1 1 R\nV 1 0 0\nV 1 0 1\nV -1 0 0\nV -1 0 2\nV -1 0 -2\n"
		"F\nC 9 9 9\nN 0 0 0 1 1 0\nV 0 1 2\nE\n"
		"F\nC 9 9 9\nN 0 0 0 -1 1 0\nV 0 1 4\nE\n%s"
		"E\n";
	auto mesh = _mesh(mu::Str(roof).replace(mu::Str(roof).find("%s"), 2, "").c_str());
	auto vertices = mesh_vertices(mesh);
	mu_test(vertices.size() == 6);
	for (const auto& vertex : vertices) {
		if (vertex.position.x == 0) {
			mu_test(almost_equal(vertex.normal, glm::vec3(0, -1, 0)));
		} else {
			mu_test(almost_equal(std::abs(vertex.normal.x), sqrtf(0.5f)));
		}
	}

	// a face from below has the same vertices but its normal can't be the one of the roof
	mesh = _mesh(mu::Str(roof).replace(mu::Str(roof).find("%s"), 2, "F\nC 9 9 9\nN 0 0 0 0 -1 0\nV 0 1 3\nE\n").c_str());
	vertices = mesh_vertices(mesh);
	for (size_t i = 6; i < 9; i++) {
		mu_test(almost_equal(vertices[i].normal, glm::vec3(0, 1, 0)));
	}
}

TEST_SUITE(test_canvas_mesh_transparent_faces) {
	auto mesh = _mesh(
		"SURF\nV 0 0 0\nV 3 0 0\nV 0 0 3\nV 0 9 0\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2\nE\n"
		"F\nC 0 255 0\nN 0 0 0 0 0 1\nV 0 1 3\nE\n"
		"F\nC 0 0 255\nN 0 0 0 1 0 0\nV 0 2 3\nE\nZA 0 100 2 50\n");
	const auto vertices = mesh_vertices(mesh);
	mu_test(vertices.size() == 9);
	mu_test(mesh.num_opaque_vertices == 3);
	mu_test(vertices[0].color == glm::vec4(0, 1, 0, 1));

	mu_test(mesh.transparent_faces.size() == 2);
	const auto& face = mesh.transparent_faces[0];
	mu_test(face.first == 3 && face.len == 3);
	mu_test(almost_equal(face.center, glm::vec3(1, 0, 1)));
	mu_test(vertices[face.first].color.r == 1 && vertices[face.first].color.a < 1);
	mu_test(mesh.transparent_faces[1].first == 6);

	mu_test(mesh_vertices(mesh).size() == 9); // again, as the debug window does
	mu_test(mesh.transparent_faces.size() == 2);
}

TEST_SUITE(test_canvas_mesh_twins) {
	mu::Vec<Mesh> meshes;
	meshes.push_back(_mesh(
		"SURF\nV 0 0 0\nV 1 0 0\nV 0 0 1\nV 0 5 0\nV 0 0 1\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2\nE\n"
		"F\nC 0 255 0\nN 0 0 0 0 1 0\nV 1 4 0\nE\n" // the same one, vertex 4 is at the place of 2
		"F\nC 0 0 255\nN 0 0 0 1 0 0\nV 0 2 3\nE\n"
		"F\nC 9 9 9\nN 0 0 0 -1 0 0\nV 3 2 0\nE\n" // seen from the other side
		"F\nC 9 9 9\nN 0 0 0 0 0 1\nV 0 1 3\nE\nE\n"));
	meshes_find_twins(meshes);
	const auto& faces = meshes[0].faces;
	mu_test(faces[0].twin == FaceTwin::NONE);
	mu_test(faces[1].twin == FaceTwin::COPY);
	mu_test(faces[2].twin == FaceTwin::BACK);
	mu_test(faces[3].twin == FaceTwin::BACK);
	mu_test(faces[4].twin == FaceTwin::NONE);

	const auto vertices = mesh_vertices(meshes[0]);
	mu_test(vertices.size() == 4 * 3);
	mu_test(vertices[0].color.r == 1); // the first one stays
	mu_test(vertices[0].one_sided == 0);
	mu_test(vertices[3].one_sided == 1);
	mu_test(vertices[6].one_sided == 1);
}

// a marking on a wing, a dot on the marking, and a face near them. Which one is first in the file doesn't matter.
TEST_SUITE(test_canvas_mesh_layers) {
	auto mesh = _mesh(
		"SURF\nV 0 0 0\nV 9 0 0\nV 9 0 9\nV 0 0 9\nV 1 0 1\nV 4 0 1\nV 1 0 4\nV 1.5 0 1.5\nV 2 0 1.5\nV 1.5 0 2\n"
		"V 1 0.01 1\nV 4 0.01 1\nV 1 0.01 4\n"
		"F\nC 1 1 1\nN 0 0 0 0 1 0\nV 7 8 9\nE\n"
		"F\nC 255 0 0\nN 0 0 0 0 1 0\nV 0 1 2 3\nE\n"
		"F\nC 0 255 0\nN 0 0 0 0 1 0\nV 4 5 6\nE\n"
		"F\nC 0 0 255\nN 0 0 0 0 1 0\nV 10 11 12\nE\nE\n");
	const auto vertices = mesh_vertices(mesh);
	mu_assert(vertices.size() == 3 + 6 + 3 + 3);
	mu_test(vertices[0].layer == 2);
	mu_test(vertices[3].layer == 0 && vertices[8].layer == 0);
	mu_test(vertices[9].layer == 1);
	mu_test(vertices[12].layer == 0);
}

// a cone with a lining of another color, the lining is a child with another pivot
TEST_SUITE(test_canvas_twins_in_other_meshes) {
	const auto model = _model(
		"DYNAMODEL\nDNMVER 1\n"
		"PCK out 9\nSURF\nV 0 0.1 5\nV 1 0.1 5\nV 0 0.1 7\nF\nC 255 255 255\nN 0 0 0 0 1 0\nV 0 1 2\nE\n\n"
		"PCK in 9\nSURF\nV 0 0.1 5\nV 1 0.1 5\nV 0 0.1 7\nF\nC 80 80 80\nN 0 0 0 0 -1 0\nV 0 1 2\nE\n\n"
		"PCK copy 9\nSURF\nV 0 0.1 5\nV 1 0.1 5\nV 0 0.1 7\nF\nC 80 80 80\nN 0 0 0 0 1 0\nV 0 1 2\nE\n\n"
		"SRF \"cone\"\nFIL out\nCLA 0\nNST 0\nPOS 0 0.3 4 0 0 0 1\nCNT 0 0.3 4\nREL DEP\nNCH 1\nCLD \"lining\"\nEND\n"
		"SRF \"lining\"\nFIL in\nCLA 0\nNST 0\nPOS 0 -3.7 0.6 0 0 0 1\nCNT 0 -3.7 0.6\nREL DEP\nNCH 0\nEND\n"
		"SRF \"other\"\nFIL copy\nCLA 0\nNST 0\nPOS 0 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\n"
		"SRF \"far\"\nFIL in\nCLA 0\nNST 0\nPOS 9 0 0 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\n"
		"END\n");

	int seen = 0;
	meshes_foreach(model.meshes, [&](const Mesh& mesh) {
		seen++;
		const auto twin = mesh.faces.at(0).twin;
		if (mesh.name == "far") {
			mu_test(twin == FaceTwin::NONE);
		} else {
			mu_test(twin == FaceTwin::BACK); // `other` isn't a copy, it could be hidden or move away
		}
		return true;
	});
	mu_test(seen >= 3);
}

TEST_SUITE(test_canvas_size_on_screen) {
	World world {};
	_world_init(world);
	const AABB box {{-1, -1, -1}, {1, 1, 1}};
	const auto size_at = [&](glm::vec3 position) {
		return canvas_size_on_screen(world, canvas_projection_view_model(world, glm::translate(position)), box);
	};

	const float at_50 = size_at({0, 0, 50}), at_500 = size_at({0, 0, 500});
	mu_test(at_50 > 0 && at_50 < 0.2f);
	mu_test(_is_near(at_50 / at_500, 10, 0.5f));

	mu_test(size_at({0, 0, 0}) > 1); // around the camera
	mu_test(size_at({0, 0, -50}) == 0); // behind it
	mu_test(size_at({-100, 0, 50}) == 0);
	mu_test(size_at({+100, 0, 50}) == 0);
	mu_test(size_at({0, -100, 50}) == 0);
	mu_test(size_at({0, +100, 50}) == 0);
	mu_test(size_at({-20, 0, 50}) > 0);

	mu_test(canvas_size_on_screen(world, world.mats.projection_rotation, AABB { glm::vec3{+FLT_MAX}, glm::vec3{-FLT_MAX} }) == 0); // no vertices

	// in the fog
	world.environment.visibility = 1000;
	world.canvas.atmosphere = canvas_atmosphere(world);
	mu_test(size_at({0, 0, 900}) > 0);
	mu_test(size_at({0, 0, 1600}) == 0);
	world.settings.rendering.fog_enabled = false;
	world.canvas.atmosphere = canvas_atmosphere(world);
	mu_test(size_at({0, 0, 1600}) > 0);
}

TEST_SUITE(test_canvas_atmosphere) {
	World world {};
	world.scenery.root_fld.sky_color = {0, 0, 1};
	world.camera.position = {0, -100, 0};

	// level ground has the colors of the files, and things can be seen as far as `visibility`
	const auto day = canvas_atmosphere(world);
	const auto level_light = day.ambient + day.sunlight * -day.sun_dir.y;
	mu_test(almost_equal(level_light, glm::vec3(1, 1, 1)));
	mu_test(day.sun_dir.y < 0); // it shines from above
	mu_test(day.shadow_strength > 0);
	const float d = day.fog_density * world.environment.visibility;
	mu_test(almost_equal(std::exp(-d*d), 0.05f));

	world.environment.night = true;
	const auto night = canvas_atmosphere(world);
	mu_test(night.sky_color.b < day.sky_color.b / 5);
	mu_test(night.haze_color.r < day.haze_color.r / 5);
	mu_test(night.haze_color.b > 0.1f && night.sky_color.b > 0.05f); // black mountains are visible in front of it
	mu_test(night.ambient.r < day.ambient.r && night.sunlight.r < day.sunlight.r);
	mu_test(night.shadow_strength == 0);
	world.environment.night = false;

	world.environment.clouds.push_back(CloudLayer { .coverage = 1, .bottom = 500, .top = 900 });
	const auto below = canvas_atmosphere(world);
	mu_test(below.sunlight.r < day.sunlight.r);
	mu_test(below.shadow_strength == 0);
	mu_test(below.fog_density == day.fog_density);
	world.camera.position.y = -700;
	mu_test(canvas_atmosphere(world).fog_density > 50 * day.fog_density);
	world.camera.position.y = -1000;
	const auto above = canvas_atmosphere(world);
	mu_test(above.sunlight == day.sunlight && above.fog_density == day.fog_density);

	// the ground is visible from above the haze, and fades evenly on the way into a cloud up there
	world.environment.clouds[0] = CloudLayer { .coverage = 1, .bottom = 11000, .top = 12000 };
	world.camera.position.y = -10000;
	const float high = canvas_atmosphere(world).fog_density;
	mu_test(high * 10000 < 0.5f && high > 0);
	world.camera.position.y = -10999;
	mu_test(canvas_atmosphere(world).fog_density < 1.1f * high);
	world.camera.position.y = -11500;
	mu_test(canvas_atmosphere(world).fog_density > 50 * day.fog_density);
	world.camera.position.y = -1000;

	// what the debug window can set
	world.settings.rendering.light_dir = {0, 0, 0};
	world.settings.rendering.fog_enabled = false;
	world.environment.visibility = 0;
	const auto odd = canvas_atmosphere(world);
	mu_test(odd.fog_density == 0);
	mu_test(std::isfinite(odd.haze_density) && almost_equal(glm::length(odd.sun_dir), 1));
}

TEST_SUITE(test_canvas_coarse_models) {
	World world {};
	fixture_world_init(world);
	auto& tmpl = world.aircraft_templates["TEST_PLANE"];
	tmpl.coarse = fixture_path("aircraft/tetra.srf");
	world.ground_obj_templates["TEST_TANK"].coarse_srf = fixture_path("aircraft/plane.dnm"); // two meshes, main has one
	aircraft_add(world, tmpl);
	sim_load(world);
	world.aircrafts[0].visible = false;
	mu_test(world.aircrafts[1].coarse_model.meshes.size() == 1);
	_world_init(world);

	auto& list = world.canvas.meshes.list_regular;
	const auto count = [&](float distance) {
		world.aircrafts[1].translation = world.ground_objs[0].translation = {0, 0, distance};
		list.clear();
		sys::aircrafts_prepare_render(world);
		const size_t aircraft = list.size();
		sys::ground_objs_prepare_render(world);
		return std::pair { aircraft, list.size() - aircraft };
	};
	mu_test(count(20) == (std::pair<size_t, size_t> { 2, 1 }));
	mu_test(count(1000) == (std::pair<size_t, size_t> { 1, 2 }));
	mu_test(count(-20) == (std::pair<size_t, size_t> { 0, 0 })); // behind the camera
	mu_test(count(15000) == (std::pair<size_t, size_t> { 0, 0 })); // smaller than a pixel

	// the debug window makes other ones of them, which have no coarse model
	world.aircrafts[1].aircraft_template.coarse = {};
	world.ground_objs[0].ground_obj_template.coarse_srf = {};
	world.aircrafts[1].should_be_loaded = world.ground_objs[0].should_be_loaded = true;
	sim_load(world);
	mu_test(world.aircrafts[1].coarse_model.meshes.empty());
	mu_test(world.ground_objs[0].coarse_model.meshes.empty());
	mu_test(count(1000) == (std::pair<size_t, size_t> { 2, 1 }));
	world.text_overlay_list.clear();
}

TEST_SUITE(test_canvas_shadows) {
	World world {};
	fixture_world_init(world);
	sim_load(world);
	_world_init(world);
	world.camera.position = {0, -1000, -500};
	world.camera.front = glm::normalize(glm::vec3{0, 1000, 500});
	world.camera.target_pos = {0, 0, 0};
	sys::cached_matrices_recalc(world);
	world.canvas.atmosphere = canvas_atmosphere(world);

	auto& plane = world.aircrafts[0];
	const auto shadow = [&](float altitude) {
		plane.translation = {0, -altitude, 0};
		meshes_transform(plane.model.meshes, transformation_matrix(plane.translation, {}));
		world.canvas.shadows.list.clear();
		world.canvas.meshes.list_regular.clear();
		sys::aircrafts_prepare_render(world);
		return world.canvas.shadows.list;
	};

	const auto high = shadow(300);
	mu_test(high.size() == 2);

	// The light goes to the north and down. Vertex 0 of the plane falls on the ground, in front of the plane.
	const auto& to_sun = world.canvas.atmosphere.sun_dir;
	const auto vertex = glm::vec3(plane.model.meshes[0].transformation * glm::vec4(plane.model.meshes[0].vertices[0], 1));
	const auto on_ground = vertex - to_sun * (vertex.y / to_sun.y);
	mu_test(on_ground.z > 100);
	const auto expected = canvas_projection_view_model(world, glm::translate(on_ground))[3];
	const auto drawn = high[0].projection_view_model * glm::vec4(plane.model.meshes[0].vertices[0], 1);
	mu_test(_is_near(glm::vec3(drawn) / drawn.w, glm::vec3(expected) / expected.w, 0.001f));

	mu_test(shadow(10)[0].strength > high[0].strength);
	mu_test(shadow(SHADOW_ALTITUDE_MAX + 1).empty());

	world.settings.rendering.shadows = false;
	mu_test(shadow(10).empty());
	world.settings.rendering.shadows = true;
	world.environment.night = true;
	world.canvas.atmosphere = canvas_atmosphere(world);
	mu_test(shadow(10).empty());
	world.text_overlay_list.clear();
}

TEST_SUITE(test_canvas_draws_between_steps) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& plane = world.aircrafts[0];
	plane.translation = {0, -1000, 0};
	plane.velocity = {0, 0, 60};
	plane.orientation = glm::quat{1, 0, 0, 0};
	sim_advance(world, SIM_DT * 1.25);

	const auto translation = plane.translation;
	const auto transformation = plane.model.meshes[0].transformation;
	mu_test(_is_near(sim_step_shown(world), 0.25f, 0.001f));
	mu_test(almost_equal(plane.step_start.translation, glm::vec3(0, -1000, 0)));
	mu_test(_is_near(aircraft_pose_shown(world, plane).translation.z, 0.25f * translation.z, 0.001f));
	mu_test(translation.z > 0.9f);

	// the camera and the meshes follow the shown pose
	world.camera.mode = CameraMode::Tower;
	world.camera.tower_viewpoints = {glm::vec3{0, -1000, -50}};
	world.camera.camera_index = 0;
	const auto render = [&] {
		world.canvas.meshes.list_regular.clear();
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);
		sys::aircrafts_prepare_render(world);
		return glm::inverse(world.mats.projection_rotation) * world.canvas.meshes.list_regular.at(0).projection_view_model;
	};
	const float between = render()[3].z;
	mu_test(_is_near(world.camera.target_pos.z, 0.25f * translation.z, 0.001f));

	// pictures of scripts have what `state` says, and in a pause somebody may move it
	for (bool* exact : {&world.headless, &world.controlled, &world.sim.paused}) {
		*exact = true;
		mu_test(sim_step_shown(world) == 1);
		const float at_step = render()[3].z;
		mu_test(_is_near(at_step - between, 0.75f * translation.z, 0.01f));
		*exact = false;
	}

	// and drawing changed nothing
	mu_test(plane.translation == translation && plane.model.meshes[0].transformation == transformation);
	world.text_overlay_list.clear();
}

// a red square and two yellow lights at (0, 500), the same square on a hill, and one that is only drawn from near
TEST_SUITE(test_canvas_pictures) {
	auto parser = parser_from_str(
		"FIELD\nGND 0 128 0\nSKY 0 0 255\n"
		"PCK \"a.pc2\" 14\nPict2\n"
		"PLG\nCOL 255 0 0\nVER -10 -10\nVER 10 -10\nVER 10 10\nVER -10 10\nENDO\n"
		"PST\nCOL 255 255 0\nVER 0 0\nVER 30 40\nENDO\n"
		"ENDPICT\n\n\n"
		"PCK \"b.pc2\" 9\nPict2\nPLG\nDST 100\nCOL 0 0 255\nVER -10 -10\nVER 10 -10\nVER 10 10\nENDO\nENDPICT\n\n\n"
		"PC2\nFIL \"a.pc2\"\nPOS 0 0 500 0 0 0\nID 0\nEND\n"
		"PC2\nFIL \"b.pc2\"\nPOS 0 60 500 0 0 0\nID 0\nEND\n");
	World world {};
	world.scenery.root_fld = _field_from_fld_str(parser);
	auto& fld = world.scenery.root_fld;
	fld.transformation = glm::mat4{1};
	mu_test(fld.pictures.size() == 2);
	mu_test(fld.pictures[0].primitives[0].max_distance == 0);
	mu_test(fld.pictures[1].primitives[0].max_distance == 100);
	field_load_to_gpu(fld);
	mu_test(fld.pictures[0].bounds.min == glm::vec3(-10, 0, -10));
	mu_test(fld.pictures[0].bounds.max == glm::vec3(30, 0, 40));

	const auto prepare_at = [&](glm::vec3 position) -> const mu::Vec<canvas::GndPic>& {
		_world_init(world);
		world.camera.position = position;
		world.camera.target_pos = {0, 0, 500};
		world.camera.front = glm::normalize(world.camera.target_pos - position);
		sys::cached_matrices_recalc(world);
		world.canvas.gnd_pics.list.clear();
		world.canvas.zlpoints.list_lights.clear();
		sys::scenery_prepare_render(world);
		return world.canvas.gnd_pics.list;
	};

	const auto& pictures = prepare_at({0, -100, 0});
	mu_test(world.canvas.ground.last_gnd.color == fld.ground_color);
	mu_test(pictures.size() == 2);
	mu_test(pictures[0].list_primitives.size() == 1); // points aren't in it
	mu_test(!pictures[0].on_terrain && pictures[1].on_terrain);
	mu_test(pictures[1].list_primitives.empty()); // too far
	mu_test(world.canvas.zlpoints.list_lights.size() == 1);

	prepare_at({0, -100, 420});
	mu_test(pictures.at(1).list_primitives.size() == 1);

	prepare_at({0, -100, 1000});
	mu_test(pictures.size() == 2); // from the other side
	world.camera.target_pos = {0, 0, 2000};
	sys::cached_matrices_recalc(world);
	world.canvas.gnd_pics.list.clear();
	world.canvas.zlpoints.list_lights.clear();
	sys::scenery_prepare_render(world);
	mu_test(pictures.empty() && world.canvas.zlpoints.list_lights.empty()); // behind the camera
}
