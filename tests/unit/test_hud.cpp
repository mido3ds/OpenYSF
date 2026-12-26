#include "src/hud.h"
#include "src/hud_pen.h"
#include "src/radar.h"
#include "src/stroke_font.h"
#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

// What is on the HUD and the instrument panel. These only fill the lists of the canvas, so need no window.

static bool _near(float a, float b, float tolerance = 0.001f) {
	return std::abs(a - b) <= tolerance;
}

static void _draw(World& world) {
	auto& geoms = world.canvas.hud_geoms;
	geoms.list_texts.clear();
	geoms.list_lines.clear();
	geoms.list_filled_arcs.clear();
	geoms.list_filled_triangles.clear();
	geoms.list_layers.clear();
	sys::camera_update(world);
	sys::cached_matrices_recalc(world);
	sys::hud_prepare_render(world);
}

static const canvas::hud::StrokeText* _find(const World& world, mu::StrView word) {
	for (const auto& text : world.canvas.hud_geoms.list_texts) {
		if (text.text == word) {
			return &text;
		}
	}
	return nullptr;
}

static bool _shows(const World& world, mu::StrView word) {
	return _find(world, word) != nullptr;
}

// a plane that flies with the pilot in it
static Aircraft& _plane(World& world, const char* dat = "aircraft/plane.dat") {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	fixture_world_init(world);
	world.headless = true;
	world.camera.mode = CameraMode::Cockpit;
	world.projection.aspect = 4 / 3.0f;
	world.aircrafts[0].aircraft_template.dat = fixture_path(dat);
	sim_advance(world, SIM_DT);
	auto& self = world.aircrafts[0];
	self.translation = {0, -1000, 0};
	self.velocity = {0, 0, 200};
	self.acceleration = {};
	self.forces.ground = 0;
	return self;
}

TEST_SUITE(test_hud_font) {
	for (int c = 32; c < 127; c++) {
		int x = -1;
		for (const char p : stroke_font_letter(c)) {
			if (p == ' ') {
				mu_test(x == -1);
			} else if (x == -1) {
				x = p - '0';
				mu_test(x >= 0 && x <= 4);
			} else {
				mu_test(p >= '0' && p <= '6');
				x = -1;
			}
		}
		mu_test(x == -1);
		mu_test(c == ' ' || !stroke_font_letter(c).empty());
	}
	mu_test(stroke_font_letter('a') == stroke_font_letter('A'));
	mu_test(stroke_font_letter('\xff') == stroke_font_letter('?'));
}

TEST_SUITE(test_hud_pen) {
	World world {};
	world.projection.aspect = 2;
	auto& geoms = world.canvas.hud_geoms;

	// 1 is the upper edge, and as far to the right is the same number of pixels. The canvas counts from 0 to 1
	pen_line(hud_pen_on_picture(world, {1, 1, 1, 1}, 0.5f), {0, 0}, {1, 1});
	mu_test(glm::distance(geoms.list_lines[0].p1, glm::vec2(0.625f, 0.75f)) < 0.001f);

	mu_test(pen_text_width("", 1) == 0 && pen_text_width("AB", 1) > pen_text_width("A", 1));
	const auto pen = hud_pen_on_picture(world, {1, 1, 1, 1});
	pen_text(pen, "123", {0.2f, 0}, 0.1f);
	pen_text(pen, "123", {0.2f, 0}, 0.1f, PenAlign::CENTER);
	pen_text(pen, "123", {0.2f, 0}, 0.1f, PenAlign::RIGHT);
	const auto& texts = geoms.list_texts;
	mu_test(texts.size() == 3 && _near(texts[0].p.x, 0.55f));
	mu_test(_near(texts[0].p.x - texts[2].p.x, pen_text_width("123", 0.1f) / 4));
	mu_test(_near(texts[0].p.x - texts[1].p.x, pen_text_width("123", 0.1f) / 8));
}

TEST_SUITE(test_hud_values) {
	World world {};
	auto& plane = _plane(world);
	plane.controls.throttle = 0.42f;
	plane.mass.fuel = 500; // of 2 t
	plane.controls.gear.actual = 0;
	plane.controls.wheel_brake = false;
	world.settings.hud.indicated_airspeed = false;
	plane.weapons.counts[(int) WeaponKind::GUN] = 300;
	plane.weapons.counts[(int) WeaponKind::AIM9] = 2;
	plane.weapons.selected = WeaponKind::AIM9;

	_draw(world);
	mu_test(_shows(world, "389") && _shows(world, "3281")); // 200 m/s, 1000 m
	mu_test(_shows(world, "0.59M") && _shows(world, "360"));
	mu_test(_shows(world, "42%") && _shows(world, "25%"));
	mu_test(_shows(world, "GEAR UP") && _shows(world, "BRK OFF"));
	mu_test(_shows(world, "  GUN:300") && _shows(world, ">>AAM:2<<"));
	mu_test(!_shows(world, "STALL") && !_shows(world, "PULL UP"));
	mu_test(!_shows(world, "RA 3278") && !_shows(world, "5 MILES")); // too high, and the radar is off

	world.settings.hud.simple = true;
	_draw(world);
	mu_test(_shows(world, "389") && _shows(world, "3281") && _shows(world, "CLIMB") && _shows(world, "0.6M"));
	mu_test(_shows(world, "FUEL:25.00%") && _shows(world, "LDG:UP") && _shows(world, "BRK:OFF") && _shows(world, "FLP:0") && _shows(world, "SPL:0"));
	mu_test(_shows(world, "36") && _shows(world, "01") && _shows(world, ">>AAM:2<<"));
	world.settings.hud.simple = false;

	plane.controls.gear.actual = 0.5f;
	plane.controls.wheel_brake = true;
	plane.controls.afterburner = true;
	plane.translation.y = -101;
	plane.weapons.radar_range = 5 * NAUTICAL_MILE;
	world.instruments.stall = world.instruments.pull_up = true;
	_draw(world);
	mu_test(_shows(world, "GEAR MOVE") && _shows(world, "BRK ON") && _shows(world, "AB"));
	plane.is_realistic = true; // then a slow engine can't light it yet
	plane.engine.speed_percent = 0.5f;
	_draw(world);
	mu_test(!_shows(world, "AB") && _shows(world, "42%"));
	plane.engine.speed_percent = AFTERBURNER_THROTTLE_THRESHOLD;
	_draw(world);
	mu_test(_shows(world, "AB"));
	plane.is_realistic = false;
	mu_test(_shows(world, "STALL") && _shows(world, "PULL UP"));
	mu_test(_shows(world, "5 MILES") && _shows(world, "AIR"));
	plane.weapons.selected = WeaponKind::B500;
	_draw(world);
	mu_test(_shows(world, "BOM"));

	// nothing in the numbers breaks it
	plane.velocity = glm::vec3{NAN};
	_draw(world);
	plane.velocity = {0, 0, 1e30f};
	_draw(world);
}

TEST_SUITE(test_hud_color_and_strain) {
	World world {};
	_plane(world);
	const auto alpha = [&] { return _find(world, "360")->color.a; };
	_draw(world);
	mu_test(glm::vec3(_find(world, "360")->color) == HUD_COLORS[0]);
	const float full = alpha();

	world.instruments.hud_color = 1;
	world.instruments.strain = 0.6f;
	_draw(world);
	mu_test(glm::vec3(_find(world, "360")->color) == HUD_COLORS[1]);
	mu_test(alpha() < full && alpha() > 0);

	// all black, or red
	const auto cover = [&] {
		const auto& triangles = world.canvas.hud_geoms.list_filled_triangles;
		return triangles.back().color;
	};
	world.instruments.strain = 1;
	_draw(world);
	mu_test(alpha() == 0 && cover() == glm::vec4(0, 0, 0, 1));
	world.instruments.strain = -1;
	_draw(world);
	mu_test(cover().r > 0.3f && cover().g == 0 && cover().a == 1);

	// who looks from the outside sees everything
	world.settings.hud.always = true;
	world.camera.mode = CameraMode::Orbit;
	_draw(world);
	mu_test(alpha() == full);
}

TEST_SUITE(test_hud_messages_and_menu) {
	World world {};
	_plane(world);
	message_show(world, "Cleared to land");
	world.instruments.menu_is_open = true;
	for (const auto mode : {CameraMode::Cockpit, CameraMode::Orbit, CameraMode::Tower}) {
		world.camera.mode = mode;
		_draw(world);
		mu_test(_shows(world, "Cleared to land") && _shows(world, "NAV1") && _shows(world, "0 NO STATIONS HERE"));

		// lines and letters of the HUD aren't above the menu
		const auto& geoms = world.canvas.hud_geoms;
		mu_assert(!geoms.list_layers.empty());
		const auto& last = geoms.list_layers.back();
		mu_test(last.lines == geoms.list_lines.size() && last.line_strips == geoms.list_line_strips.size());
		mu_test(last.texts < geoms.list_texts.size() && geoms.list_texts[last.texts].text == "NAV1");
	}
}

// they are in lines that leave the weapons on the left and the radar on the right alone
TEST_SUITE(test_hud_long_messages) {
	World world {};
	auto& plane = _plane(world);
	plane.weapons.hardpoints.resize(1);
	aircraft_load_weapon(plane, "B500HD", 1);
	const mu::Str text = "INTERCEPT THE BOMBERS THAT COME FROM THE NORTH BEFORE THEY REACH THE CITY, THEN LAND AT THE BASE IN THE SOUTH OF IT";
	message_show(world, text);
	message_show(world, "next");
	const auto width = [](const auto& part) { return part.text.size() * STROKE_FONT_ADVANCE * part.right.x; }; // of the picture
	for (const bool simple : {false, true}) {
		for (const float aspect : {4 / 3.0f, 1.0f, 16 / 9.0f}) {
			world.settings.hud.simple = simple;
			world.projection.aspect = aspect;
			_draw(world);
			float weapons_right = 0;
			for (const auto& part : world.canvas.hud_geoms.list_texts) {
				if (part.text.find("BOM(500lb-HD)") != mu::Str::npos) {
					weapons_right = part.p.x + width(part);
				}
			}
			mu_test(weapons_right > 0.1f);
			mu::Str shown;
			float lowest = 1;
			mu_assert(_shows(world, "next"));
			const auto& next = *_find(world, "next");
			for (const auto& part : world.canvas.hud_geoms.list_texts) {
				if (part.color == next.color && part.text != "next") {
					shown += (shown.empty() ? "" : " ") + part.text;
					lowest = std::min(lowest, part.p.y);
					mu_test(part.p.x > weapons_right && part.p.x + width(part) < 0.5f + 0.4f / 1.27f);
				}
			}
			mu_test(shown == text && next.p.y < lowest);
		}
	}
	message_show(world, mu::Str(300, 'X')); // one word is as long as it is
	_draw(world);
	mu_test(_shows(world, mu::Str(300, 'X')));
}

// Nothing that has to be read covers something else at the sizes of usual screens. Messages may cover the heading of the simple HUD,
// it's behind their dark background.
TEST_SUITE(test_hud_nothing_overlaps) {
	World world {};
	auto& plane = _plane(world);
	plane.weapons.hardpoints.resize(6);
	for (const char* weapon : {"AIM9", "AIM120", "AGM65", "B500HD", "RKT", "FLR"}) {
		aircraft_load_weapon(plane, weapon, 2);
	}
	const auto is_number = [](const mu::Str& text) { return text.find_first_not_of("0123456789-+.%MG") == mu::Str::npos; };
	const auto overlap = [](const auto& a, const auto& b) {
		const auto a_max = a.p + a.right * (a.text.size() * STROKE_FONT_ADVANCE - 0.3f) + a.up, b_max = b.p + b.right * (b.text.size() * STROKE_FONT_ADVANCE - 0.3f) + b.up;
		const float gap = 0.2f * std::min(a.up.y, b.up.y); // or they look like one
		return a.p.x < b_max.x && b.p.x < a_max.x && a.p.y < b_max.y + gap && b.p.y < a_max.y + gap;
	};
	plane.translation.y = -200; // low enough for the radio altitude
	// 0: nothing goes on, 1: a race and all the warnings, 2: the same in a fight
	for (const int trouble : {0, 1, 2}) {
		const bool busy = trouble > 0;
		if (trouble == 2) {
			world.mode = {};
			world.projectiles.clear();
			aircraft_add(world, world.aircraft_templates["TEST_PLANE"]); // `plane` is gone from here on
			sim_load(world);
			world.aircrafts.back().iff = 1;
			world.aircrafts.back().translation = {0, -1500, -40 * NAUTICAL_MILE};
		}
		if (trouble == 1) {
			plane.damage.taken = plane.damage.strength / 2;
			world.instruments.stall = world.instruments.pull_up = true;
			world.projectiles.push_back(Projectile { .kind = WeaponKind::AIM9, .position = {0, -1000, -2000}, .target = plane.id });
			for (int i = 0; i < 6; i++) {
				message_show(world, mu::str_tmpf("{}: INTERCEPT THE BOMBERS THAT COME FROM THE NORTH BEFORE THEY REACH THE CITY, THEN LAND", i));
			}
			world.sim.paused = world.input.quit_armed = true;
			world.mode.is_running = true;
			world.mode.settings.kind = ModeKind::RACE;
			world.mode.race = { .gates {{{0, 0, 5000}, 50}, {{5000, 0, 0}, 50}}, .laps = 2, .racers {{ .id = plane.id }} };
		}
		for (const bool simple : {false, true}) {
			for (const glm::vec2 size : {glm::vec2{1080, 720}, {1280, 800}, {1920, 1080}, {2560, 1440}, {800, 800}}) {
				world.settings.hud.simple = simple;
				world.projection.aspect = size.x / size.y;
				_draw(world);
				sys::input_prepare_render(world);
				const auto& texts = world.canvas.hud_geoms.list_texts;
				for (size_t i = 0; i < texts.size(); i++) {
					for (size_t k = i + 1; k < texts.size(); k++) {
						const bool is_behind = busy && is_number(texts[i].text) && !is_number(texts[k].text);
						if (!is_behind && overlap(texts[i], texts[k])) {
							mu::log_error("{}x{} simple={}: '{}' covers '{}'", size.x, size.y, simple, texts[k].text, texts[i].text);
							mu_test(false);
						}
					}
				}
				if (busy) {
					mu_test(_shows(world, "STALL") && _shows(world, "PAUSED") && _shows(world, "Press Escape again to quit"));
					mu_test(_shows(world, trouble == 1 ? "5.0 KM" : "ENEMY 40NM"));
					mu_test(simple || _shows(world, "RA 653"));
					mu_test(texts.end() != std::find_if(texts.begin(), texts.end(), [](const auto& text) { return text.text.starts_with("5: INTERCEPT"); })); // the last
					mu_test(_find(world, "PAUSED")->p.y < _find(world, "STALL")->p.y);
				}
			}
		}
	}

	// also with a menu
	world.instruments.menu_is_open = true;
	_draw(world);
	sys::input_prepare_render(world);
	mu_assert(_shows(world, "0 NO STATIONS HERE") && _shows(world, "PAUSED"));
	mu_test(_find(world, "PAUSED")->p.y + _find(world, "PAUSED")->up.y < _find(world, "0 NO STATIONS HERE")->p.y);
}

// the letters are ASCII, others lose their accents and are never more than one question mark
TEST_SUITE(test_hud_messages_are_ascii) {
	World world {};
	const auto shown = [&](mu::StrView text) {
		message_show(world, text);
		return world.instruments.messages.back().text;
	};
	mu_test(shown("Plain text, 100%") == "Plain text, 100%");
	mu_test(shown("Flieg nach K\u00f6ln, \u00dcbung f\u00fcr \u0141\u00f3d\u017a") == "Flieg nach Koln, Ubung fur Lodz");
	mu_test(shown("\u201cDon\u2019t\u201d \u2013 na\u00efve") == "\"Don't\" - naive");
	mu_test(shown("\u6226\u95d8\u6a5f") == "???");
	mu_test(shown("\U0001F6E9") == "?");
	mu_test(shown("end \xc3") == "end ?"); // cut in the middle of a letter
	mu_test(shown("\xbf\xbf\xe3") == "?");
}

TEST_SUITE(test_hud_warnings) {
	World world {};
	auto& plane = _plane(world);
	_draw(world);
	mu_test(!_shows(world, "MISSILE"));
	world.projectiles.push_back(Projectile { .kind = WeaponKind::AIM9, .position = {0, -1000, -2000}, .target = plane.id });
	_draw(world);
	mu_test(_shows(world, "MISSILE") && !_shows(world, "STALL"));
	mu_test(glm::vec3(_find(world, "MISSILE")->color) == glm::vec3(1, 0.2f, 0.2f));

	// all together, and nothing of them where he aims at
	world.instruments.stall = world.instruments.pull_up = true;
	_draw(world);
	const auto *stall = _find(world, "STALL"), *pull_up = _find(world, "PULL UP"), *missile = _find(world, "MISSILE");
	mu_assert(stall && pull_up && missile);
	mu_test(stall->p.x + 5 * stall->right.x * STROKE_FONT_ADVANCE < pull_up->p.x);
	mu_test(pull_up->p.x + 7 * pull_up->right.x * STROKE_FONT_ADVANCE < missile->p.x);
	mu_test(stall->p.x > 0 && missile->p.x + 7 * missile->right.x * STROKE_FONT_ADVANCE < 1);
	mu_test(stall->p.y > 0.7f && stall->p.y == missile->p.y);
}

// more throttle doesn't help there, so the pilot has to know
TEST_SUITE(test_hud_vortex_ring) {
	for (const char* dat : {"modes/helicopter.dat", "aircraft/plane.dat"}) {
		World world {};
		auto& self = _plane(world, dat);
		_draw(world);
		mu_test(!_shows(world, "VORTEX RING"));
		self.forces.buffet = 0.5f;
		_draw(world);
		mu_test(_shows(world, "VORTEX RING") == self.rotor.exists); // others shake near a stall
	}
}

// the horizon and marks are where they are in the world
TEST_SUITE(test_hud_is_conformal) {
	World world {};
	auto& plane = _plane(world);
	const auto vector = [&](float wing = 0.044f) { // the middle between its two wings
		glm::vec2 sum {};
		int wings = 0;
		for (const auto& line : world.canvas.hud_geoms.list_lines) {
			const auto along = (line.p1 - line.p0) * 2.0f * glm::vec2{world.projection.aspect, 1};
			if (_near(std::abs(along.x), wing, 0.0005f) && _near(along.y, 0)) {
				sum += line.p1 * 2.0f - 1.0f;
				wings++;
			}
		}
		return wings == 2 ? sum / 2.0f * glm::vec2{world.projection.aspect, 1} : glm::vec2{NAN};
	};
	_draw(world);
	mu_test(glm::length(vector()) < 0.002f);

	// it flies 10 degrees lower than the nose and 5 to the right
	const float down = glm::radians(10.0f), right = glm::radians(5.0f);
	plane.velocity = 200.0f * glm::vec3{std::tan(right), std::tan(down), 1};
	_draw(world);
	mu_test(glm::distance(vector(), glm::vec2(std::tan(right), -std::tan(down)) * world.mats.projection[1][1]) < 0.003f);

	world.instruments.velocity_vector = false;
	_draw(world);
	mu_test(std::isnan(vector().x));

	// a zoom keeps it in place
	world.instruments.velocity_vector = true;
	world.camera.zoom_steps[(int) CameraMode::Cockpit] = 7;
	_draw(world);
	mu_test(glm::distance(vector(camera_magnification(world.camera) * 0.044f), glm::vec2(std::tan(right), -std::tan(down)) * world.mats.projection[1][1]) < 0.003f);
}

TEST_SUITE(test_hud_target) {
	World world {};
	_plane(world);
	auto& other = aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);
	auto& plane = world.aircrafts[0];
	const auto id = other.id;
	other.translation = plane.translation + plane.cockpit_pos + glm::vec3{0, 0, 1000};
	other.velocity = plane.velocity;
	plane.weapons.counts[(int) WeaponKind::GUN] = 100;
	plane.weapons.selected = WeaponKind::GUN;

	const auto lines = [&] { // the circle of the gunsight has many
		_draw(world);
		return world.canvas.hud_geoms.list_lines.size();
	};
	_draw(world);
	mu_test(!_shows(world, "TEST_PLANE"));
	plane.weapons.locked_target = id;
	_draw(world);
	mu_test(_shows(world, "TEST_PLANE") && _shows(world, "0.5NM"));
	const auto with_gunsight = lines();

	world.settings.hud.gunsight = false; // "Disable Radar Gun Sight"
	mu_test(lines() + 30 < with_gunsight && _shows(world, "TEST_PLANE"));
	world.settings.hud.gunsight = true;
	plane.weapons.selected = WeaponKind::AIM9;
	mu_test(lines() + 30 < with_gunsight);

	// behind the pilot there is only a line that shows where to turn
	world.aircrafts[1].translation = plane.translation - glm::vec3{0, 0, 1000};
	_draw(world);
	mu_test(!_shows(world, "TEST_PLANE"));
}

// What the weapons of the player have hit, around where the nose points to, or in the middle where nobody aims.
TEST_SUITE(test_hud_hit_marker) {
	World world {};
	_plane(world);
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);
	auto& plane = world.aircrafts[0];
	auto& self = world.instruments;
	const auto& lines = world.canvas.hud_geoms.list_lines;

	const auto marker = [&](int hit_steps, int kill_steps) {
		self.hit_steps = self.kill_steps = 0;
		_draw(world);
		const auto before = lines;
		self.hit_steps = hit_steps;
		self.kill_steps = kill_steps;
		_draw(world);
		mu::Vec<canvas::hud::Line> out;
		for (const auto& line : lines) {
			if (std::none_of(before.begin(), before.end(), [&](const auto& other) { return other.p0 == line.p0 && other.p1 == line.p1; })) {
				out.push_back(line);
			}
		}
		return out;
	};
	const auto middle_of = [](const mu::Vec<canvas::hud::Line>& lines) {
		glm::vec2 sum {};
		for (const auto& line : lines) {
			sum += line.p0 + line.p1;
		}
		return sum / (2.0f * lines.size()); // NaN if there is none
	};
	const auto is_in_the_middle = [&](const mu::Vec<canvas::hud::Line>& lines) { return glm::distance(middle_of(lines), {0.5f, 0.5f}) < 0.001f; };
	const auto length = [](const canvas::hud::Line& line) { return glm::distance(line.p0, line.p1); };

	const auto hit = marker(5, 0), kill = marker(5, 5);
	mu_test(is_in_the_middle(hit) && is_in_the_middle(kill));
	mu_test(hit[0].color != kill[0].color && length(kill[0]) > 1.5f * length(hit[0]));
	mu_test(is_in_the_middle(marker(0, 5))); // the last round has killed it

	plane.cockpit_angles.y = 0.1f; // he looks a bit above the nose, and the cross is lower
	const auto low = middle_of(marker(5, 0));
	mu_test(_near(low.x, 0.5f) && low.y > 0 && low.y < 0.45f);
	plane.cockpit_angles.x = RADIANS_MAX / 4; // to the side, where no gunsight is
	mu_test(is_in_the_middle(marker(5, 0)));
	plane.cockpit_angles = {};
	world.camera.mode = CameraMode::Orbit;
	mu_test(is_in_the_middle(marker(5, 0)));
	world.replay.is_on = true; // it's about the end of the flight
	mu_test(marker(5, 5).empty());
	world.replay.is_on = false;
	world.settings.hud.enabled = false;
	mu_test(marker(5, 5).empty());
	world.settings.hud.enabled = true;

	// who drives has a cross in the middle
	world.camera.aircraft = nullptr;
	world.vehicle.id = world.ground_objs[0].id;
	mu_test(is_in_the_middle(marker(5, 0)));
}

// The way to the nearest enemy, and to a missile before that, whatever the player looks at. No lock and no radar picture needed.
TEST_SUITE(test_hud_enemy_arrow) {
	World world {};
	_plane(world);
	for (int i = 0; i < 2; i++) {
		aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	}
	sim_load(world);
	auto &plane = world.aircrafts[0], &enemy = world.aircrafts[1], &other = world.aircrafts[2];
	const auto place = [&](Aircraft& self, const glm::vec3& way) { self.translation = plane.translation + way * NAUTICAL_MILE; };
	const auto points_to = [&](glm::vec2 dir) { // x to the right, y ahead
		const float aspect = world.projection.aspect;
		for (const auto& line : world.canvas.hud_geoms.list_lines) {
			if (glm::distance((line.p0 + line.p1) / 2.0f, 0.5f + glm::vec2{0.6f / aspect, 0.7f} / 2.0f) < 0.001f) {
				return glm::distance(glm::normalize((line.p1 - line.p0) * glm::vec2{aspect, 1}), dir) < 0.02f;
			}
		}
		return false;
	};
	const auto lines = [&] { return world.canvas.hud_geoms.list_lines.size(); };
	place(enemy, {0, 0, 4});
	place(other, {0, 0, -3});

	_draw(world);
	mu_test(!_shows(world, "ENEMY 4.0NM") && !_shows(world, "ENEMY 3.0NM")); // both are friends
	const auto without = lines();
	enemy.iff = 1;
	_draw(world);
	mu_test(_shows(world, "ENEMY 4.0NM") && points_to({0, 1}));
	const auto with_mark = lines();
	mu_test(with_mark > without);
	place(enemy, {0, 0, -4}); // behind him there is nothing to mark
	_draw(world);
	mu_test(_shows(world, "ENEMY 4.0NM") && points_to({0, -1}) && lines() + 4 == with_mark);

	for (const auto mode : {CameraMode::Chase, CameraMode::Orbit, CameraMode::Tower}) {
		world.camera.mode = mode;
		_draw(world);
		mu_test(_shows(world, "ENEMY 4.0NM"));
	}
	world.camera.mode = CameraMode::Cockpit;

	other.iff = 2; // nearer
	_draw(world);
	mu_test(_shows(world, "ENEMY 3.0NM"));
	other.is_traffic = true;
	_draw(world);
	mu_test(_shows(world, "ENEMY 4.0NM"));
	other.is_traffic = false;
	other.damage.destroyed = true;
	_draw(world);
	mu_test(_shows(world, "ENEMY 4.0NM"));

	// a missile comes first, in the color of warnings
	world.projectiles.push_back(Projectile { .kind = WeaponKind::AIM9, .position = plane.translation - glm::vec3{2 * NAUTICAL_MILE, 0, 0}, .target = plane.id });
	_draw(world);
	mu_test(!_shows(world, "ENEMY 4.0NM"));
	mu_assert(_shows(world, "2.0NM"));
	mu_test(points_to({-1, 0}) && glm::vec3(_find(world, "2.0NM")->color) == glm::vec3(1, 0.2f, 0.2f));
	world.projectiles.clear();

	// nobody knows of one that the radar doesn't see
	place(enemy, {0, 0, 60});
	_draw(world);
	mu_test(!_shows(world, "ENEMY 60NM"));

	place(enemy, {0, 0, 4});
	world.settings.hud.enabled = false;
	_draw(world);
	mu_test(!_shows(world, "ENEMY 4.0NM"));
}

TEST_SUITE(test_hud_ils) {
	World world {};
	_plane(world);
	world.ground_objs.push_back(ground_obj_new(GroundObjTemplate {
		.short_name = "ILS", .dat = fixture_path("instruments/ils.dat"), .main = fixture_path("aircraft/tetra.srf"),
	}, transformation_matrix({0, 0, 12000}, {RADIANS_MAX / 2, 0, 0})));
	sim_load(world);
	mu_test(!_shows(world, "GS"));
	world.instruments.stations[0] = world.ground_objs.size() - 1;
	_draw(world);
	mu_test(_shows(world, "GS") && _shows(world, "LOC[360DEG]") && _shows(world, "DME 6.4"));
	world.instruments.stations[1] = world.instruments.stations[0];
	world.instruments.stations[0] = -1;
	_draw(world);
	mu_test(!_shows(world, "GS") && _shows(world, "LOC[360DEG]")); // NAV2 has no glide slope
}

TEST_SUITE(test_hud_where_it_is_shown) {
	const auto shown = [](World& world, CameraMode mode, int index = 0) {
		world.camera.mode = mode;
		world.camera.camera_index = index;
		return hud_shown(world);
	};
	{ // without a panel
		World world {};
		_plane(world);
		mu_test(shown(world, CameraMode::Cockpit).hud && !shown(world, CameraMode::Cockpit).panel);
		mu_test(!shown(world, CameraMode::Orbit).hud && !shown(world, CameraMode::Chase).hud && !shown(world, CameraMode::EXCAMERA).hud);
		world.settings.hud.always = true;
		mu_test(shown(world, CameraMode::Orbit).hud && shown(world, CameraMode::Chase).hud && shown(world, CameraMode::EXCAMERA).hud);
		mu_test(!shown(world, CameraMode::Orbit).panel && !shown(world, CameraMode::Orbit).on_glass);
		world.settings.hud.enabled = false;
		mu_test(!shown(world, CameraMode::Cockpit).hud && !shown(world, CameraMode::Orbit).hud);
		world.settings.hud.enabled = true;
		world.camera.aircraft = nullptr;
		mu_test(!shown(world, CameraMode::Cockpit).hud);
	}
	{ // with one
		World world {};
		auto& plane = _plane(world, "instruments/plane.dat");
		mu_test(plane.panel.exists && plane.panel.in_cockpit && plane.excameras.size() == 3);
		mu_test(shown(world, CameraMode::Cockpit).panel && !shown(world, CameraMode::Cockpit).hud);
		mu_test(!shown(world, CameraMode::Orbit).panel);
		int inside = 0, outside = 0;
		for (int i = 0; i < 3; i++) {
			const auto s = shown(world, CameraMode::EXCAMERA, i);
			mu_test(s.panel == plane.excameras[i].inside && !s.hud);
			(plane.excameras[i].inside ? inside : outside)++;
		}
		mu_test(inside == 2 && outside == 1);

		// ISPNLHUD, and "Do not use instrument panel"
		plane.panel.with_hud = true;
		mu_test(shown(world, CameraMode::Cockpit).hud && shown(world, CameraMode::Cockpit).panel);
		// the compass of the HUD would be on the panel, which has its own
		_draw(world);
		const auto& texts = world.canvas.hud_geoms.list_texts;
		mu_test(_shows(world, "BRK OFF") || _shows(world, "BRK ON"));
		mu_test(std::count_if(texts.begin(), texts.end(), [](const auto& text) { return text.text == "33"; }) == 1);
		for (int i = 0; i < 3; i++) {
			mu_test(shown(world, CameraMode::EXCAMERA, i).hud == (plane.excameras[i].inside && plane.excameras[i].has_hud));
		}
		plane.panel.with_hud = false;
		world.settings.hud.panel = false;
		mu_test(shown(world, CameraMode::Cockpit).hud && !shown(world, CameraMode::Cockpit).panel);
		world.settings.hud.panel = true;
		plane.panel.in_cockpit = false; // CKPITIST FALSE
		mu_test(shown(world, CameraMode::Cockpit).hud && !shown(world, CameraMode::Cockpit).panel);
	}
}

///////////////////////////// panel /////////////////////////////

TEST_SUITE(test_hud_panel_file) {
	const auto self = instrument_panel_from_str(mu::file_content_str(fixture_path("instruments/panel.ist").c_str()), "panel.ist");
	mu_test(self.gauges.size() == 8 && self.tachometers.size() == 1);
	mu_test(self.min == glm::vec2(-1, -1) && self.max == glm::vec2(1, 0));
	mu_test(instrument_panel_has(self, GaugeKind::HSI) && instrument_panel_has(self, GaugeKind::TACHOMETER) && !instrument_panel_has(self, GaugeKind::ADF));
	mu_test(_near(self.speed_flaps, 80) && _near(self.speed_normal, 120) && _near(self.speed_never, 160) && _near(self.speed_range, 200));
	mu_test(self.gauges[0].kind == GaugeKind::AIRSPEED && glm::distance(self.gauges[0].min, glm::vec2(-0.95f, -0.45f)) < 0.001f);
	const auto& tacho = self.tachometers[0];
	mu_test(tacho.rpm_max == 3000 && tacho.green == glm::vec2(2000, 2500) && tacho.red == 2700 && tacho.ticks.size() == 4);
	mu_test(_near(tacho.angle_min, glm::radians(-120.0f)));
}

// each line for itself, nothing else gets lost
TEST_SUITE(test_hud_panel_malformed_file) {
	LogCounter log;
	const auto self = instrument_panel_from_str(
		"AIRSPEED 0 0 0.1\r\n"
		"NOSUCHGAUGE 1 2 3\n"
		"ALTITUDE 0 0\n"
		"ALTITUDE 0 0 -1\n"
		"ALTITUDE x y z\n"
		"VERTICAL 0 0 nan\n"
		"FUEL____ 0 0 1\n"
		"FUEL____ 1 1 0 0\n" // upside down is fine
		"TACHOPOS 99999999 0 0 1\n"
		"TACHOPOS -1 0 0 1\n"
		"TACHORPM 0 100 100\n"
		"TACHOPOS\n"
		"SPEEDARC 0\n"
		"SPEEDMCH MAYBE\n"
		"\n  \t\r\n"
		"SPEEDMCH TRUE", "test");
	mu_test(self.gauges.size() == 2 && self.shows_mach);
	mu_test(self.gauges[1].kind == GaugeKind::FUEL && self.gauges[1].min == glm::vec2(0, 0) && self.gauges[1].max == glm::vec2(1, 1));
	mu_test(log.warnings == 12 && log.errors == 0);
	mu_test(instrument_panel_from_str("", "test").gauges.empty());
}

TEST_SUITE(test_hud_panel_keys) {
	assets_dir_set(OPENYSF_FIXTURES_DIR);
	const auto self = instrument_panel_from_dat(datmap_from_dat_file(fixture_path("instruments/plane.dat")));
	mu_test(self.exists && self.in_cockpit && !self.with_hud && self.in_aircraft && self.gauges.size() == 8);
	// the middle of the panel is 0.8 m high, and its right side is on the right
	const glm::vec3 middle = self.transformation * glm::vec4{0, 0, 0, 1};
	mu_test(glm::distance(middle, glm::vec3(0, -0.8f, 3)) < 0.001f);
	const glm::vec3 corner = self.transformation * glm::vec4{1, 1, 0, 1};
	mu_test(_near(corner.x, 0.5f) && corner.y < middle.y - 0.4f);

	mu_test(!instrument_panel_from_dat(datmap_from_dat_file(fixture_path("aircraft/plane.dat"))).exists);

	// a file that isn't there, and none at all, have the default
	DATMap dat;
	dat.map["INSTPANL"] = "no/such.ist";
	mu_test(instrument_panel_from_dat(dat).exists && instrument_panel_has(instrument_panel_from_dat(dat), GaugeKind::ATTITUDE));
	dat.map["INSTPANL"] = "";
	dat.map["CKPITIST"] = "FALSE";
	dat.map["ISPNLHUD"] = "TRUE";
	const auto fallback = instrument_panel_from_dat(dat);
	mu_test(fallback.exists && !fallback.in_cockpit && fallback.with_hud && !fallback.in_aircraft);
	for (const auto kind : {GaugeKind::AIRSPEED, GaugeKind::ALTITUDE, GaugeKind::ATTITUDE, GaugeKind::VERTICAL_SPEED, GaugeKind::FUEL}) {
		mu_test(instrument_panel_has(fallback, kind));
	}
}

// all of it is in the picture, whatever shape that has
static void _test_panel_in_picture(World& world) {
	for (const float aspect : {4 / 3.0f, 16 / 9.0f, 1.0f}) {
		world.projection.aspect = aspect;
		sys::camera_update(world);
		sys::cached_matrices_recalc(world);
		const float fovy = hud_panel_fovy(world);
		mu_test(fovy >= world.projection.fovy && fovy <= RADIANS_MAX / 4 + 0.001f);
	}
}

TEST_SUITE(test_hud_panel_draws) {
	World world {};
	auto& plane = _plane(world, "instruments/plane.dat");
	plane.translation = {0, -300, 0};
	_test_panel_in_picture(world);
	world.projection.aspect = 4 / 3.0f;
	_draw(world);

	const auto& geoms = world.canvas.hud_geoms;
	mu_test(geoms.list_filled_arcs.size() + geoms.list_filled_triangles.size() > 20 && geoms.list_texts.size() > 20);
	for (const auto& text : geoms.list_texts) {
		mu_test(std::abs(text.p.x) < 1 && std::abs(text.p.y) < 1);
	}
	mu_test(!_shows(world, "GEAR DOWN")); // no HUD

	// INITZOOM doesn't cut gauges off, the wheel of the mouse does
	const auto scale = [&] {
		sys::cached_matrices_recalc(world);
		return world.mats.projection[1][1];
	};
	const float fits = scale();
	plane.initial_zoom = 2;
	mu_test(almost_equal(scale(), fits));
	world.camera.zoom_steps[(int) CameraMode::Cockpit] = 7;
	mu_test(scale() > 1.9f * fits);
	world.camera.zoom_steps[(int) CameraMode::Cockpit] = 0;

	// what the panel doesn't have is next to it
	world.ground_objs.push_back(ground_obj_new(GroundObjTemplate {
		.short_name = "VD", .dat = fixture_path("instruments/vordme.dat"), .main = fixture_path("aircraft/tetra.srf"),
	}, transformation_matrix({0, 0, 1000}, {})));
	sim_load(world);
	const auto count = [&](mu::StrView word) {
		const auto& texts = world.canvas.hud_geoms.list_texts;
		return std::count_if(texts.begin(), texts.end(), [&](const auto& text) { return text.text == word; });
	};
	world.instruments.stations[2] = world.ground_objs.size() - 1;
	_draw(world);
	mu_test(count("ADF") == 1);
	world.settings.hud.panel = false;
	world.instruments.stations[0] = world.instruments.stations[1] = world.instruments.stations[2];
	_draw(world);
	mu_test(count("NAV1") == 1 && count("NAV2") == 1 && count("ADF") == 1);
}

// A panel that no cockpit has a board for gets one, behind all of its gauges and with room at the edge
TEST_SUITE(test_hud_panel_board) {
	Model cockpit {}, empty {};
	cockpit.meshes.push_back(Mesh { .vertices = mu::Vec<glm::vec3>(3) });
	auto panel = instrument_panel_from_dat(datmap_from_dat_file(fixture_path("instruments/plane.dat")));
	mu_test(panel.exists && panel.in_aircraft && !panel.gauges.empty());

	instrument_panel_board_load(panel, cockpit);
	mu_test(panel.board.vertices.empty());

	const auto is_behind_gauges = [&panel] {
		// inside of a triangle that lies in the plane of the gauges
		const auto is_covered = [&panel](glm::vec2 p) {
			const auto& v = panel.board.vertices;
			for (size_t i = 0; i + 2 < v.size(); i += 3) {
				const auto side = [&](const glm::vec3& a, const glm::vec3& b) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
				const float s[] {side(v[i], v[i+1]), side(v[i+1], v[i+2]), side(v[i+2], v[i])};
				if (v[i].z == 0 && v[i+1].z == 0 && v[i+2].z == 0
					&& (std::min({s[0], s[1], s[2]}) >= -1e-5f || std::max({s[0], s[1], s[2]}) <= 1e-5f)) {
					return true;
				}
			}
			return false;
		};
		return std::all_of(panel.gauges.begin(), panel.gauges.end(), [&](const Gauge& gauge) {
			return gauge.kind == GaugeKind::CROSSHAIR
				|| (is_covered({gauge.min.x, -gauge.max.y}) && is_covered({gauge.max.x, -gauge.max.y})
					&& is_covered({gauge.min.x, -gauge.min.y}) && is_covered({gauge.max.x, -gauge.min.y}));
		});
	};
	instrument_panel_board_load(panel, empty);
	mu_test(!panel.board.vertices.empty() && is_behind_gauges());
	mesh_unload_from_gpu(panel.board);

	panel.board = {};
	panel.in_aircraft = false; // on the picture
	instrument_panel_board_load(panel, cockpit);
	mu_test(!panel.board.vertices.empty() && is_behind_gauges());
	mesh_unload_from_gpu(panel.board);

	panel.board = {};
	panel.gauges.clear();
	instrument_panel_board_load(panel, cockpit);
	mu_test(panel.board.vertices.empty());
}

TEST_SUITE(test_hud_original_panels) {
	TEST_NEEDS_ASSETS();

	World world {};
	fixture_world_init(world);
	world.headless = true;
	world.camera.mode = CameraMode::Cockpit;
	sim_advance(world, SIM_DT);
	int panels = 0;
	LogCounter log;
	for (const auto& [name, tmpl] : aircraft_templates_from_dir(assets_path("aircraft"))) {
		const auto dat = datmap_from_dat_file(tmpl.dat);
		if (!dat.map.contains("INSTPANL")) {
			continue;
		}
		panels++;
		auto& plane = world.aircrafts[0];
		plane.panel = instrument_panel_from_dat(dat);
		mu_test(plane.panel.exists && plane.panel.gauges.size() >= 5);
		glm::vec3 eye {};
		datmap_get_floats(dat, "COCKPITP", {&eye.x, &eye.y, &eye.z});
		plane.cockpit_pos = {eye.x, -eye.y, eye.z};
		plane.panel.in_cockpit = true;
		_test_panel_in_picture(world);
		_draw(world);
		mu_test(!world.canvas.hud_geoms.list_texts.empty());
	}
	mu_test(panels > 0 && log.warnings == 0 && log.errors == 0);
}
