// What the user feels of the flight. Like sounds it only reads the world: what an aircraft does now, and the lists of what has happened.

#include "world.h"
#ifdef __EMSCRIPTEN__
	#include "web.h"
#endif

// shortcut: all strengths (0..1) and times (s) here are guessed, nobody has held a device that does this. Change them when somebody has

// something sudden, unless a stronger one still goes on
static void _kick(Vibration& self, float strength, float seconds) {
	if (self.seconds <= 0 || strength >= self.kick) {
		self.kick = strength;
		self.seconds = seconds;
	}
}

static void _touchdown_feel(Vibration& self, const Aircraft& aircraft) {
	constexpr float SINK_MIN = 0.3f, SINK_MAX = 5; // m/s, less is only the runway, and more breaks the gear
	const bool on_ground = aircraft_on_ground(aircraft);
	if (aircraft.id == self.aircraft && on_ground && !self.on_ground && self.sink > SINK_MIN) {
		_kick(self, clamp(self.sink / SINK_MAX, 0.15f, 1.0f), 0.2f);
	}
	self.aircraft = aircraft.id;
	self.on_ground = on_ground;
	self.sink = aircraft.velocity.y;
}

static void _devices_tell(const World& world) {
	constexpr Uint32 MILLIS = 300; // longer than a slow picture takes, then it ends by itself
	const auto& input = world.input;
	const float strength = world.vibration.strength;
	const Uint16 motor = strength * 0xFFFF;
	for (const auto& axis : input.assignment.axes) { // the one that flies, others may lie on the table
		if (axis.function->event == &Events::aileron_axis && axis.device < INPUT_JOYSTICKS && input.joysticks[axis.device].handle) {
			SDL_RumbleJoystick(input.joysticks[axis.device].handle, motor, motor, MILLIS); // game controllers too. False if it has no motor
		}
	}
#ifdef __EMSCRIPTEN__
	if (strength > 0 && input.uses_touch) {
		web_vibrate(strength);
	}
#endif
}

void vibration_stop(World& world) {
	world.vibration = {};
	_devices_tell(world);
}

namespace sys {

	void vibration_update(World& world) {
		DEF_SYSTEM

		const auto user = user_id(world);
		if (user == 0 || !world.settings.vibration || world.sim.paused || world.replay.is_on || shell_shows_demo(world)) {
			vibration_stop(world);
			return;
		}

		auto& self = world.vibration;
		for (const auto& event : world.weapon_events) {
			if (event.kind == WeaponEventKind::FIRED && event.weapon == WeaponKind::GUN && event.shooter == user) {
				_kick(self, 0.3f, 0.1f);
			}
		}
		for (const auto& event : world.damage_events) {
			if (event.target == user) {
				const bool is_hit = event.kind == DamageEventKind::HIT;
				_kick(self, is_hit ? 0.7f : 1, is_hit ? 0.2f : 0.5f);
			}
		}
		float buffet = 0;
		if (const auto* aircraft = world.camera.aircraft) {
			_touchdown_feel(self, *aircraft);
			buffet = 0.5f * aircraft->forces.buffet;
		}
		self.strength = std::max(self.seconds > 0 ? self.kick : 0, buffet);
		self.seconds -= world.loop_timer.delta_time;
		_devices_tell(world);
	}

} // namespace sys
