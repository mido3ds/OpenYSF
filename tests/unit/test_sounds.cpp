#include "tests/fixtures.h"
#include "tests/test.h"

// a player that flies to the north at 100 m/s and 1 km high, and a sound for each file that there can be
static Aircraft& _sounds_world(World& world, int others = 0) {
	fixture_world_init(world);
	for (int i = 0; i < others; i++) {
		aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	}
	world.headless = true; // cameras see the last step, and not something before it
	sim_load(world);
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		auto& aircraft = world.aircrafts[i];
		aircraft.translation = {i * 200, -1000, 0};
		aircraft.orientation = {1, 0, 0, 0};
		aircraft.velocity = {0, 0, 100};
		aircraft.forces.ground = 0;
		aircraft.has_propellers = false;
		aircraft.has.retractable_gear = true;
		aircraft.engine.speed_percent = 0.5f;
	}
	for (const char* name : {
		"burner", "touchdwn", "extendldg", "retractldg", "stallhorn", "gearhorn", "hit", "damage", "blast", "blast2", "wind", "rumble", "motor",
		"gun", "missile", "rocket", "bombsaway", "bang", "warning", "notice",
	}) {
		world.audio_buffers[name] = AudioBuffer { .samples = mu::Vec<float>(1000, 0.1f) };
	}
	for (int i = 0; i < 10; i++) {
		for (const char* kind : {"engine", "prop"}) {
			world.audio_buffers[mu::str_format("{}{}", kind, i)] = AudioBuffer { .samples = mu::Vec<float>(1000, 0.1f) };
		}
	}
	world.loop_timer.delta_time = SIM_DT;
	return world.aircrafts[0];
}

// one frame, what was played once before is over
static void _frame(World& world) {
	auto& voices = world.audio_device.mixer.voices;
	for (int i = (int) voices.size() - 1; i >= 0; i--) {
		if (!voices[i].is_loop) {
			mu::vec_remove_unordered(voices, i);
		}
	}
	sys::camera_update(world);
	sys::sounds_update(world);
	world.damage_events.clear();
	world.weapon_events.clear();
	world.sim.time += SIM_DT;
}

static int _count(const World& world, const char* name) {
	const auto* audio = &world.audio_buffers.at(name);
	const auto& voices = world.audio_device.mixer.voices;
	return std::count_if(voices.begin(), voices.end(), [&](const auto& voice) { return voice.audio == audio && !voice.is_ending; });
}

static int _count_after_frame(World& world, const char* name) {
	_frame(world);
	return _count(world, name);
}

// of all aircraft, and only one for each
TEST_SUITE(test_sounds_engines) {
	World world {};
	auto& plane = _sounds_world(world, 2);
	auto& mixer = world.audio_device.mixer;
	mu_test(_count_after_frame(world, "engine4") == 3);
	mu_test(_count_after_frame(world, "engine4") == 3 && _count(world, "burner") == 0);

	plane.engine.speed_percent = 1;
	plane.controls.afterburner = plane.has_afterburner = true;
	world.aircrafts[1].has_propellers = true;
	_frame(world);
	mu_test(_count(world, "engine9") == 1 && _count(world, "burner") == 1);
	plane.is_realistic = true; // then a slow engine can't light it yet
	plane.engine.speed_percent = 0.5f;
	mu_test(_count_after_frame(world, "burner") == 0);
	plane.engine.speed_percent = 1;
	mu_test(_count_after_frame(world, "burner") == 1);
	plane.is_realistic = false;
	_frame(world);
	mu_test(_count(world, "prop4") == 1 && _count(world, "engine4") == 1);
	plane.engine.speed_percent = NAN;
	_frame(world); // not out of bounds
	plane.engine.speed_percent = 0;
	mu_test(_count_after_frame(world, "engine0") == 1);

	// they stay where they are in the world
	int behind = 0;
	for (const auto& voice : mixer.voices) {
		behind += voice.key != 0 && !voice.source.is_everywhere && voice.source.position == world.aircrafts[2].translation;
	}
	mu_test(behind == 1);

	// an engine that doesn't run
	plane.engine.cutoff = true;
	mu_test(_count_after_frame(world, "engine0") == 0 && _count(world, "burner") == 0);
	plane.engine.cutoff = false;
	plane.mass.fuel = 0;
	mu_test(_count_after_frame(world, "engine0") == 0);
	plane.mass.fuel = 100;
	mu_test(_count_after_frame(world, "engine0") == 1);

	// a wreck, and one that is gone
	world.aircrafts[1].damage.destroyed = true;
	mu_test(_count_after_frame(world, "prop4") == 0);
	world.aircrafts[1].should_be_removed = world.aircrafts[2].should_be_removed = true;
	sim_load(world);
	mu_test(_count_after_frame(world, "engine4") == 0 && _count(world, "engine0") == 1);

	// silent in a pause
	world.sim.paused = true;
	_frame(world);
	mu::Vec<float> out(2 * AUDIO_STREAM_SIZE);
	audio_mix(mixer, out.data(), AUDIO_STREAM_SIZE);
	mu_test(std::all_of(out.begin(), out.end(), [](float s) { return s == 0; }));
	world.sim.paused = false;
	_frame(world);
	audio_mix(mixer, out.data(), AUDIO_STREAM_SIZE);
	mu_test(std::any_of(out.begin(), out.end(), [](float s) { return s != 0; }));

	// a new one has only one engine too
	aircraft_respawn(world, 0);
	world.aircrafts[0].has_propellers = false;
	world.aircrafts[0].engine.speed_percent = 0;
	mu_test(_count_after_frame(world, "engine0") == 1);
}

TEST_SUITE(test_sounds_horns) {
	World world {};
	auto& plane = _sounds_world(world);
	mu_test(plane.horns.stall && plane.horns.gear && plane.horns.landing_speed == 60);

	// near to the critical angle, 20 deg
	const auto climb_at = [&](float degrees) {
		const float a = glm::radians(degrees);
		plane.velocity = glm::vec3{0, std::sin(a), std::cos(a)} * 70.0f;
		return _count_after_frame(world, "stallhorn");
	};
	mu_test(climb_at(10) == 0 && climb_at(19) == 1 && climb_at(40) == 1 && climb_at(-19) == 0);
	plane.forces.ground = 1;
	mu_test(climb_at(19) == 0);
	plane.forces.ground = 0;
	plane.horns.stall = false;
	mu_test(climb_at(19) == 0);

	// low, slow and sinking without wheels
	const auto approach = [&](float altitude, float speed, float sink) {
		plane.translation.y = -altitude;
		plane.velocity = {0, sink, speed};
		return _count_after_frame(world, "gearhorn");
	};
	plane.controls.gear.command = 0;
	mu_test(approach(100, 70, 3) == 1);
	mu_test(approach(1000, 70, 3) == 0 && approach(100, 200, 3) == 0 && approach(100, 70, -3) == 0);
	plane.controls.gear.command = 1;
	mu_test(approach(100, 70, 3) == 0);
	plane.controls.gear.command = 0;
	plane.horns.gear = false;
	mu_test(approach(100, 70, 3) == 0);

	// nobody hears the horn of another one
	plane.horns.gear = true;
	aircraft_add(world, world.aircraft_templates["TEST_PLANE"]);
	sim_load(world);
	auto& other = world.aircrafts[1];
	other = world.aircrafts[0];
	world.aircrafts[0].controls.gear.command = 1;
	mu_test(_count_after_frame(world, "gearhorn") == 0);
}

TEST_SUITE(test_sounds_of_the_dat_file) {
	World world {};
	auto& plane = _sounds_world(world);
	plane.aircraft_template.dat = fixture_path("aircraft/no_horns.dat");
	plane.should_be_loaded = true;
	sim_load(world);
	mu_test(!plane.horns.stall && !plane.horns.gear);
}

TEST_SUITE(test_sounds_gear_and_flaps) {
	World world {};
	auto& plane = _sounds_world(world);
	const auto nothing_new = [&] {
		_frame(world);
		return _count(world, "extendldg") + _count(world, "retractldg") + _count(world, "touchdwn") == 0;
	};
	plane.controls.gear.command = 0;
	mu_test(nothing_new()); // it was so in the beginning
	plane.controls.gear.command = 1;
	mu_test(_count_after_frame(world, "extendldg") == 1);
	mu_test(nothing_new());
	plane.controls.gear.command = 0;
	mu_test(_count_after_frame(world, "retractldg") == 1);
	plane.has.retractable_gear = false;
	plane.controls.gear.command = 1;
	mu_test(nothing_new());

	mu_test(_count(world, "motor") == 0);
	plane.controls.flap.command = 1;
	plane.controls.flap.actual = 0.5f;
	mu_test(_count_after_frame(world, "motor") == 1);
	plane.controls.flap.actual = 1;
	mu_test(_count_after_frame(world, "motor") == 0);

	// lands
	world.sim.time = 100;
	plane.controls.gear.actual = 1;
	plane.forces.ground = 1000;
	mu_test(_count_after_frame(world, "touchdwn") == 1);
	mu_test(nothing_new());
	plane.forces.ground = 0; // a small bounce
	mu_test(nothing_new());
	plane.forces.ground = 1000;
	mu_test(nothing_new());
	plane.forces.ground = 0;
	for (int i = 0; i < 100; i++) {
		_frame(world);
	}
	plane.forces.ground = 1000;
	mu_test(_count_after_frame(world, "touchdwn") == 1);

	// a new start isn't a landing
	world.sim.time = 200;
	plane.forces.ground = 0;
	_frame(world);
	world.sim.time = 300;
	aircraft_set_start(plane, StartInfo { .landing_gear_is_out = true });
	plane.forces.ground = 1000;
	mu_test(nothing_new());
}

TEST_SUITE(test_sounds_damage) {
	World world {};
	auto& plane = _sounds_world(world, 1);
	const auto event = [&](DamageEventKind kind, int index, glm::vec3 position) {
		world.damage_events.push_back(DamageEvent { .kind = kind, .is_aircraft = true, .index = index, .position = position });
	};
	event(DamageEventKind::HIT, 0, plane.translation);
	event(DamageEventKind::HIT, 1, plane.translation);
	event(DamageEventKind::DESTROYED, 1, plane.translation + glm::vec3{0, 0, 2000});
	event(DamageEventKind::WRECK_LANDED, 1, plane.translation + glm::vec3{0, 0, 2000});
	_frame(world);
	for (const char* name : {"damage", "hit", "blast", "blast2"}) {
		mu_test(_count(world, name) == 1);
	}

	// too far away to be heard, and too many at once
	event(DamageEventKind::DESTROYED, 1, plane.translation + glm::vec3{0, 0, 20000});
	mu_test(_count_after_frame(world, "blast") == 0);
	for (int i = 0; i < 100; i++) {
		event(DamageEventKind::DESTROYED, 1, plane.translation + glm::vec3{0, 0, 100});
	}
	mu_test(_count_after_frame(world, "blast") == AUDIO_SAME_MAX);
}

TEST_SUITE(test_sounds_weapons) {
	World world {};
	auto& plane = _sounds_world(world);
	const auto heard = [&](WeaponEventKind kind, WeaponKind weapon) {
		world.weapon_events.push_back(WeaponEvent { .kind = kind, .weapon = weapon, .shooter = plane.id, .position = plane.translation });
		_frame(world);
		mu::Str names;
		for (const char* name : {"gun", "missile", "rocket", "bombsaway", "bang", "blast", "blast2", "hit"}) {
			if (_count(world, name) > 0) {
				names += name;
			}
		}
		return names;
	};
	const auto fired = WeaponEventKind::FIRED, exploded = WeaponEventKind::EXPLODED;
	mu_test(heard(fired, WeaponKind::GUN) == "gun" && heard(exploded, WeaponKind::GUN) == "");
	mu_test(heard(fired, WeaponKind::AIM9) == "missile" && heard(exploded, WeaponKind::AIM120) == "bang");
	mu_test(heard(fired, WeaponKind::AGM65) == "missile" && heard(exploded, WeaponKind::AGM65) == "bang");
	mu_test(heard(fired, WeaponKind::RKT) == "rocket" && heard(exploded, WeaponKind::RKT) == "bang");
	mu_test(heard(fired, WeaponKind::B500) == "bombsaway" && heard(exploded, WeaponKind::B500HD) == "blast2");
	mu_test(heard(fired, WeaponKind::FLR) == "" && heard(fired, WeaponKind::FUEL) == "" && heard(exploded, WeaponKind::FUEL) == "");
	mu_test(heard(fired, WeaponKind::SMOKE) == "");

	// a missile that follows the player, until it's fooled by a flare
	world.projectiles.push_back(Projectile { .id = object_id_next(), .kind = WeaponKind::AIM9, .target = object_id_next() });
	mu_test(_count_after_frame(world, "warning") == 0);
	world.projectiles.back().target = plane.id;
	mu_test(_count_after_frame(world, "warning") == 1);
	world.projectiles.back().target = 0;
	mu_test(_count_after_frame(world, "warning") == 0);
}

// nothing at all is heard behind the main menu, and everything in a flight
TEST_SUITE(test_sounds_silent_behind_the_main_menu) {
	World world {};
	auto& plane = _sounds_world(world, 1);
	plane.engine.speed_percent = 1;
	plane.controls.afterburner = plane.has_afterburner = true;
	plane.controls.flap.command = 1;
	const auto count = [&] {
		plane.controls.gear.command = 1 - plane.controls.gear.command;
		message_show(world, "hello");
		world.damage_events.push_back(DamageEvent { .kind = DamageEventKind::DESTROYED, .cause = DamageCause::WEAPON, .is_aircraft = true, .index = 1 });
		_frame(world);
		return _count(world, "engine9") + _count(world, "burner") + _count(world, "motor") + _count(world, "wind")
			+ _count(world, "extendldg") + _count(world, "retractldg") + _count(world, "notice") + _count(world, "blast");
	};
	world.shell.screen = ShellScreen::MAIN;
	mu_test(shell_shows_demo(world));
	mu_test(count() == 0 && count() == 0);
	mu_test(world.audio_device.mixer.voices.empty() && world.audio_device.mixer.volume == 0);

	world.shell.screen = ShellScreen::NONE;
	world.shell.in_flight = true;
	mu_test(count() == 6); // the gear was never seen before
	mu_test(count() == 7);
	mu_test(world.audio_device.mixer.volume == world.settings.volume && world.settings.volume > 0);
	world.shell.screen = ShellScreen::PAUSE;
	_frame(world);
	mu_test(world.audio_device.mixer.volume > 0);

	// back to the menu
	world.shell.screen = ShellScreen::MAIN;
	world.shell.in_flight = false;
	count();
	mu_test(std::all_of(world.audio_device.mixer.voices.begin(), world.audio_device.mixer.voices.end(),
		[](const auto& voice) { return voice.is_ending; }));
	mu_test(world.audio_device.mixer.volume == 0);
}

// there is no fire that could explode
TEST_SUITE(test_sounds_crash_in_water) {
	World world {};
	auto& plane = _sounds_world(world);
	world.scenery.root_fld.default_area = AreaKind::WATER;
	for (const auto cause : {DamageCause::GROUND, DamageCause::WEAPON}) {
		world.damage_events.push_back(DamageEvent { .kind = DamageEventKind::DESTROYED, .cause = cause, .is_aircraft = true, .position = plane.translation });
		_frame(world);
		mu_test(_count(world, "blast") == (cause == DamageCause::WEAPON) && _count(world, "hit") == (cause == DamageCause::GROUND));
	}
}

TEST_SUITE(test_sounds_wind) {
	World world {};
	auto& plane = _sounds_world(world);
	const auto wind = [&] {
		_frame(world);
		for (const auto& voice : world.audio_device.mixer.voices) {
			if (voice.audio == &world.audio_buffers["wind"] && !voice.is_ending) {
				return voice.source.gain;
			}
		}
		return 0.0f;
	};
	world.camera.mode = CameraMode::Cockpit;
	const float slow = wind();
	plane.velocity = {0, 0, 200};
	mu_test(slow > 0 && wind() > 2 * slow);
	plane.velocity = {0, 0, 2000};
	mu_test(wind() <= 1);
	plane.velocity = {};
	mu_test(wind() == 0);
	plane.velocity = {0, 0, 200};
	world.camera.mode = CameraMode::FixedPoint; // stands on the ground
	mu_test(wind() == 0);
}

TEST_SUITE(test_sounds_of_messages) {
	World world {};
	_sounds_world(world);
	mu_test(_count_after_frame(world, "notice") == 0);
	message_show(world, "one");
	message_show(world, "two");
	mu_test(_count_after_frame(world, "notice") == 1);
	mu_test(_count_after_frame(world, "notice") == 0);
	message_show(world, "three");
	mu_test(_count_after_frame(world, "notice") == 1);
}

// an installation without sounds is silent, that is all
TEST_SUITE(test_sounds_missing) {
	World world {};
	auto& plane = _sounds_world(world);
	world.audio_buffers.clear();
	plane.has_afterburner = plane.controls.afterburner = true;
	plane.controls.flap.command = 1;
	for (const auto kind : {DamageEventKind::HIT, DamageEventKind::DESTROYED, DamageEventKind::WRECK_LANDED}) {
		world.damage_events.push_back(DamageEvent { .kind = kind });
	}
	world.weapon_events.push_back(WeaponEvent { .weapon = WeaponKind::GUN });
	_frame(world);
	plane.controls.gear.command = 1 - plane.controls.gear.command;
	plane.forces.ground = 1000;
	_frame(world);
	mu_test(world.audio_device.mixer.voices.empty());
}

TEST_SUITE(test_sounds_buffet) {
	World world {};
	auto& plane = _sounds_world(world, 1);
	const auto rumble = [&] {
		_frame(world);
		for (const auto& voice : world.audio_device.mixer.voices) {
			if (voice.audio == &world.audio_buffers["rumble"] && !voice.is_ending) {
				return voice.source.gain;
			}
		}
		return 0.0f;
	};
	mu_test(rumble() == 0);
	world.settings.buffet_shake = false; // that is only for the eyes
	plane.forces.buffet = 0.5f;
	const float half = rumble();
	plane.forces.buffet = 1;
	mu_test(half > 0 && almost_equal(rumble(), 2 * half));
	plane.forces.buffet = 0;
	world.aircrafts[1].forces.buffet = 1; // nobody hears that of others
	mu_test(rumble() == 0);
}
