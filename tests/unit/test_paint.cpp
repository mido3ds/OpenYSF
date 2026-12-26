#include "tests/fixtures.h"
#include "tests/test.h"

#include <bit>

// what the surface of an aircraft shows beside its colors, the picture of it is in tests/e2e/test_rendering.py

// meshes: animation class, POS and the faces: a square of that half size around x, y, z that looks back, y up as in files
struct Square { glm::vec3 center; float half; int color; };
struct Part { int animation; glm::vec3 pos; mu::Vec<Square> squares; };

static Model _model(const mu::Vec<Part>& parts) {
	mu::Str out = "DYNAMODEL\nDNMVER 1\n";
	for (size_t i = 0; i < parts.size(); i++) {
		mu::Str vertices, faces;
		int first = 0;
		for (const auto& [c, half, color] : parts[i].squares) {
			vertices += mu::str_format("V {} {} {}\nV {} {} {}\nV {} {} {}\nV {} {} {}\n", c.x - half, c.y - half, c.z, c.x - half, c.y + half, c.z,
				c.x + half, c.y + half, c.z, c.x + half, c.y - half, c.z);
			faces += mu::str_format("F\nC {} {} {}\nN {} {} {} 0 0 -1\nV {} {} {} {}\nE\n", color, color, color, c.x, c.y, c.z, first, first + 1, first + 2, first + 3);
			first += 4;
		}
		const auto body = mu::str_format("SURF\n{}{}E\n", vertices, faces);
		out += mu::str_format("PCK {}.srf {}\n{}\n", i, std::count(body.begin(), body.end(), '\n'), body);
	}
	for (size_t i = 0; i < parts.size(); i++) {
		const auto& p = parts[i].pos;
		out += mu::str_format("SRF \"{}\"\nFIL {}.srf\nCLA {}\nNST 2\nSTA 0 0 0 0 0 0 1\nSTA 0 0 9 0 0 0 1\nPOS {} {} {} 0 0 0 1\nCNT 0 0 0\nREL DEP\nNCH 0\nEND\n",
			i, i, parts[i].animation, p.x, p.y, p.z);
	}
	out += "END\n";
	auto parser = parser_from_str(out);
	return _model_from_dnm_str(parser);
}

static Aircraft _aircraft(const mu::Vec<Part>& parts) {
	Aircraft self {};
	self.model = _model(parts);
	self.initial_aabb = aabb_from_meshes(self.model.meshes);
	return self;
}

static bool _has_soot(const Aircraft& self, const glm::vec3& place) {
	return std::any_of(self.paint.soot.begin(), self.paint.soot.end(), [&place](const glm::vec4& soot) { return glm::distance(glm::vec3(soot), place) < 0.01f; });
}

TEST_SUITE(test_paint_follows_the_model) {
	auto model = _model({{7, {1, 2, 3}, {{{4, 0, 0}, 1, 200}}}});
	auto& mesh = model.meshes[0];
	const auto place = [&mesh] { return mesh_vertices(mesh)[0].at_rest; };
	const auto before = place();
	mu_test(almost_equal(glm::abs(before - glm::vec3(5, -2, 3)), glm::vec3(1, 1, 0))); // a corner of the square, y down
	mesh_animate(mesh, 0, 1, 1);
	meshes_transform(model.meshes, glm::translate(glm::vec3{100, 0, 0}));
	mu_test(place() == before); // it moves with the mesh, wherever that is
}

TEST_SUITE(test_paint_soot) {
	const mu::Vec<Square> body {{{0, 0, 5}, 1, 200}, {{0, 0, -5}, 1, 200}};

	// two black engines, and a tire that is as black
	auto jet = _aircraft({{255, {}, body}, {255, {}, {{{-2, 1, -4}, 0.5f, 0}, {{2, 1, -4}, 0.5f, 0}}}, {0, {}, {{{0, -1, 0}, 0.3f, 0}}}});
	aircraft_load_paint(jet);
	mu_test(jet.paint.soot.size() == 2);
	mu_test(_has_soot(jet, {-2, -1, -4}) && _has_soot(jet, {2, -1, -4}));
	mu_test(almost_equal(jet.paint.soot[0].w, 0.5f));

	// flames say it better, also when the core of one is a mesh of its own
	auto fighter = _aircraft({{255, {}, body}, {255, {}, {{{0, 0, -4}, 0.5f, 0}}}, {2, {0, 0, -5}, {{{-1, 0, 0}, 0.4f, 255}, {{1, 0, 0}, 0.4f, 255}}},
		{2, {0, 0, -5}, {{{1, 0, 0}, 0.2f, 255}}}});
	aircraft_load_paint(fighter);
	mu_test(fighter.paint.soot.size() == 2);
	mu_test(_has_soot(fighter, {-1, 0, -5}) && _has_soot(fighter, {1, 0, -5}));

	// on both sides of the nose, and at the guns, but only if there is something to fire
	auto propeller = _aircraft({{255, {}, body}, {3, {0, 0, 4}, {{{0, 0, 0}, 1, 200}}}});
	propeller.has_propellers = true;
	propeller.weapons.guns = {{3, 0, 1}};
	aircraft_load_paint(propeller);
	mu_test(propeller.paint.soot.size() == 2 && propeller.paint.soot[0].x == -propeller.paint.soot[1].x && propeller.paint.soot[0].z < 4);
	propeller.weapons.gun_rounds = 100;
	aircraft_load_paint(propeller);
	mu_test(propeller.paint.soot.size() == 3 && _has_soot(propeller, {3, 0, 1}));
	propeller.rotor.exists = true;
	aircraft_load_paint(propeller);
	mu_test(propeller.paint.soot.size() == 1); // a rotor is no engine

	// nothing of all that, and no numbers of files that nobody can draw
	auto nothing = _aircraft({});
	aircraft_load_paint(nothing);
	mu_test(nothing.paint.soot.empty() && nothing.paint.panel > 0);
}

TEST_SUITE(test_paint_by_detail) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& plane = world.aircrafts[0];
	for (int i = 0; i < 20; i++) {
		plane.paint.soot.push_back({0, 0, 0, 1}); // more than a shader takes
	}
	world.settings.rendering.detail = 1;
	auto paint = aircraft_paint(world, plane);
	mu_test(paint.panel > 0 && paint.dirt == 1 && paint.soot_count == paint.soot.size());
	world.settings.rendering.detail = 0;
	paint = aircraft_paint(world, plane);
	mu_test(paint.panel == 0 && paint.dirt == 0 && paint.soot_count == 0);
}

// where it was hit, and all numbers of the flight stay as they are
TEST_SUITE_TWICE(test_paint_damage) {
	World world {};
	fixture_world_init(world);
	sim_advance(world, SIM_DT);
	auto& plane = world.aircrafts[0];
	plane.damage.strength = 20;
	world.settings.rendering.detail = 0; // everybody has to see it
	const auto holes = [&] { return aircraft_paint(world, plane).holes_count; };
	mu_test(holes() == 0);

	const auto box = plane.initial_aabb;
	for (const auto& hole : plane.paint.holes) {
		const auto place = glm::vec3(hole);
		mu_test(hole.w > 0 && glm::all(glm::greaterThanEqual(place, box.min - 0.01f)) && glm::all(glm::lessThanEqual(place, box.max + 0.01f)));
	}
	aircraft_damage(world, 0, 1, DamageCause::WEAPON, plane.translation);
	mu_test(holes() == 1); // a scar, nothing is broken
	const float scar = aircraft_paint(world, plane).holes[0].w;
	for (size_t quarter = 1; quarter < 4; quarter++) {
		aircraft_damage(world, 0, 5, DamageCause::WEAPON, plane.translation);
		mu_test(holes() == 1 + quarter);
	}
	mu_test(aircraft_paint(world, plane).holes[0].w > scar);
	mu_test(plane.is_realistic == (plane.damage.broken != 0));
	aircraft_damage(world, 0, 5, DamageCause::WEAPON, plane.translation);
	mu_test(plane.damage.destroyed && holes() == 7); // all of them, so none has moved

	aircraft_respawn(world, 0);
	mu_test(holes() == 0);

	// at once, so nothing broke before
	aircraft_damage(world, 0, 100, DamageCause::WEAPON, world.aircrafts[0].translation);
	mu_test(world.aircrafts[0].damage.broken == 0 && holes() == 7);
}

TEST_SUITE(test_paint_holes_are_at_the_parts) {
	const mu::Vec<Square> body {{{0, 0, 5}, 1, 200}, {{0, 0, -5}, 1, 200}, {{8, 0, 0}, 1, 200}, {{-8, 0, 0}, 1, 200}};
	const auto at = [](const Aircraft& self, AircraftPart part) { return glm::vec3(self.paint.holes[std::countr_zero((uint8_t) part)]); };

	// class 0 is the gear, but the body has it too in most files and never moves
	auto plane = _aircraft({{255, {}, body}, {7, {}, {{{-6, 0, -1}, 0.5f, 200}, {{6, 0, -1}, 0.5f, 200}}}, {0, {}, {{{0, -9, 1}, 1, 200}}}});
	aircraft_load_paint(plane);
	mu_test(almost_equal(at(plane, AircraftPart::AILERONS).z, -1.0f) && at(plane, AircraftPart::AILERONS).x > 6);
	mu_test(almost_equal(at(plane, AircraftPart::ELEVATOR).z, -5.0f)); // no part of its own
	for (const auto& hole : plane.paint.holes) {
		mu_test(hole.y < 5); // not at the wheel, y is down
	}
}
