#include "tests/weapons.h"

// What the hands of the user are asked to feel. No device is needed, but for the last suite.

// the user is the first of two fighters, both in the air
static Aircraft& _fighters(World& world) {
	weapons_world_init(world);
	weapons_add(world, "fighter.dat", {0, -3000, 0});
	weapons_add(world, "fighter.dat", {200, -3000, 0}, 1);
	world.camera.aircraft = &world.aircrafts[0];
	world.loop_timer.delta_time = SIM_DT;
	world.damage_events.clear();
	world.weapon_events.clear();
	return world.aircrafts[0];
}

// after one frame
static float _felt(World& world) {
	sys::vibration_update(world);
	world.damage_events.clear();
	world.weapon_events.clear();
	return world.vibration.strength;
}

static float _felt_after(World& world, float seconds) {
	for (int i = 0; i < seconds / SIM_DT; i++) {
		_felt(world);
	}
	return world.vibration.strength;
}

TEST_SUITE(test_vibration_gun_and_hits) {
	World world {};
	auto& plane = _fighters(world);
	const auto other = world.aircrafts[1].id;
	mu_test(_felt(world) == 0);

	mu_test(aircraft_fire_weapon(world, 0, WeaponKind::GUN));
	const float gun = _felt(world);
	mu_test(gun > 0 && gun < 1);
	mu_test(_felt_after(world, 1) == 0);
	mu_test(aircraft_fire_weapon(world, 1, WeaponKind::GUN));
	mu_test(_felt(world) == 0); // that is the gun of somebody else
	world.weapon_events.push_back({ .kind = WeaponEventKind::FIRED, .weapon = WeaponKind::AIM9, .shooter = plane.id });
	mu_test(_felt(world) == 0);

	aircraft_damage(world, 0, 1, DamageCause::WEAPON, plane.translation, other);
	const float hit = _felt(world);
	mu_test(hit > gun);
	world.weapon_events.push_back({ .kind = WeaponEventKind::FIRED, .weapon = WeaponKind::GUN, .shooter = plane.id });
	mu_test(_felt(world) == hit); // the gun doesn't hide it
	mu_test(_felt_after(world, 1) == 0);
	aircraft_damage(world, 1, 1, DamageCause::WEAPON, {}, plane.id);
	mu_test(_felt(world) == 0);

	aircraft_damage(world, 0, 100, DamageCause::WEAPON, plane.translation, other);
	mu_test(_felt(world) > hit);
	mu_test(_felt_after(world, 2) == 0);
}

TEST_SUITE(test_vibration_vehicle) {
	World world {};
	_fighters(world);
	const auto id = weapons_add_ground(world, "aaa.dat", {0, 0, 0}).id;
	world.camera.aircraft = nullptr;
	// what nobody has fired isn't the user's, who has nothing at all now
	world.weapon_events.push_back({ .kind = WeaponEventKind::FIRED, .weapon = WeaponKind::GUN, .shooter = 0 });
	mu_test(_felt(world) == 0);
	world.vehicle.id = id;
	world.weapon_events.push_back({ .kind = WeaponEventKind::FIRED, .weapon = WeaponKind::GUN, .shooter = id });
	const float gun = _felt(world);
	mu_test(gun > 0);
	ground_obj_damage(world, 0, 0.1f, DamageCause::WEAPON, {}, world.aircrafts[1].id);
	mu_test(_felt(world) > gun);
}

TEST_SUITE(test_vibration_touchdown) {
	World world {};
	auto& plane = _fighters(world);
	const auto touch = [&](float sink) {
		plane.forces.ground = 0;
		plane.velocity.y = sink;
		mu_test(_felt_after(world, 1) == 0);
		plane.forces.ground = 1; // the wheels have stopped it already
		plane.velocity.y = 0;
		const float strength = _felt(world);
		mu_test(_felt_after(world, 1) == 0); // it rolls
		return strength;
	};
	const float soft = touch(0.8f), hard = touch(4);
	mu_test(soft > 0 && hard > 2 * soft && touch(50) == 1);
	mu_test(touch(0.05f) == 0); // the runway isn't smooth

	// another one that stands there already
	plane.forces.ground = 0;
	plane.velocity.y = 4;
	_felt(world);
	world.aircrafts[1].forces.ground = 1;
	world.camera.aircraft = &world.aircrafts[1];
	mu_test(_felt(world) == 0);
}

TEST_SUITE(test_vibration_stall) {
	World world {};
	auto& plane = _fighters(world);
	plane.forces.buffet = 0.5f;
	const float half = _felt(world);
	plane.forces.buffet = 1;
	mu_test(half > 0 && almost_equal(_felt_after(world, 3), 2 * half)); // as long as it lasts
	aircraft_damage(world, 0, 1, DamageCause::WEAPON, {}, world.aircrafts[1].id);
	mu_test(_felt(world) > 2 * half);
	plane.forces.buffet = 0;
	mu_test(_felt_after(world, 1) == 0);
	world.aircrafts[1].forces.buffet = 1;
	mu_test(_felt(world) == 0);
}

TEST_SUITE(test_vibration_stops) {
	World world {};
	auto& plane = _fighters(world);
	const auto shakes = [&] {
		plane.forces.buffet = 1;
		aircraft_damage(world, 0, 0.1f, DamageCause::WEAPON, {}, world.aircrafts[1].id);
		return _felt(world) > 0;
	};
	mu_test(shakes());
	world.sim.paused = true;
	mu_test(!shakes());
	world.sim.paused = false;
	plane.forces.buffet = 0;
	mu_test(_felt(world) == 0); // nor what was before the pause
	mu_test(shakes());
	world.replay.is_on = true;
	mu_test(!shakes());
	world.replay.is_on = false;
	mu_test(shakes());
	world.settings.vibration = false;
	mu_test(!shakes());
	world.settings.vibration = true;
	mu_test(shakes());
	world.shell.screen = ShellScreen::MAIN; // something else flies behind it
	mu_test(!shakes());
	world.shell.screen = ShellScreen::NONE;
	mu_test(shakes());
	world.camera.aircraft = nullptr;
	mu_test(!shakes());
	world.camera.aircraft = &world.aircrafts[0];
	mu_test(shakes());
	vibration_stop(world);
	mu_test(world.vibration.strength == 0);
}

#ifndef __EMSCRIPTEN__ // it only has the joysticks of the browser
struct Motor {
	Uint16 low, high;
	SDL_JoystickID id;
	SDL_Joystick* handle;
};

static Motor _motor_connect(Motor& self) {
	SDL_VirtualJoystickDesc desc;
	SDL_INIT_INTERFACE(&desc);
	desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
	desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
	desc.userdata = &self;
	desc.Rumble = [](void* self, Uint16 low, Uint16 high) {
		((Motor*) self)->low = low;
		((Motor*) self)->high = high;
		return true;
	};
	self.id = SDL_AttachVirtualJoystick(&desc);
	self.handle = SDL_OpenJoystick(self.id);
	mu_test(self.handle != nullptr);
	return self;
}

// the one that flies, and no other
TEST_SUITE(test_vibration_joystick) {
	mu_test(SDL_InitSubSystem(SDL_INIT_JOYSTICK));
	World world {};
	auto& plane = _fighters(world);
	Motor motors[2] {};
	for (int i = 0; i < 2; i++) {
		_motor_connect(motors[i]);
		world.input.joysticks[i] = {.handle = motors[i].handle, .id = motors[i].id};
	}
	world.input.assignment = control_assignment_default(1);

	plane.forces.buffet = 1;
	_felt(world);
	const auto half = motors[1].low;
	mu_test(half > 0 && half < 0xFFFF && motors[1].high > 0 && motors[0].low == 0 && motors[0].high == 0);
	aircraft_damage(world, 0, 100, DamageCause::WEAPON, {}, world.aircrafts[1].id);
	_felt(world);
	mu_test(motors[1].low == 0xFFFF);
	world.sim.paused = true;
	_felt(world);
	mu_test(motors[1].low == 0 && motors[1].high == 0);

	for (auto& motor : motors) {
		SDL_CloseJoystick(motor.handle);
		SDL_DetachVirtualJoystick(motor.id);
	}
	SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
}
#endif
