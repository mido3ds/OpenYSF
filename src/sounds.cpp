// All sounds of the world. What aircraft do now, and the lists of what has happened.

#include "world.h"

// All files of sound/ that are played, those with 10 steps from idle to full power have a number at the end.
constexpr const char* SOUNDS_BY_POWER[] = {"engine", "prop"};
constexpr const char* SOUNDS[] = {
	"burner", "touchdwn", "extendldg", "retractldg", "stallhorn", "gearhorn", "hit", "damage", "blast", "blast2",
	"gun", "missile", "rocket", "bombsaway", "bang", "warning", "notice",
};

// loops of an aircraft, AudioLoop::key is made of one of them and the index of the aircraft
enum class LoopKind { ENGINE, BURNER, MOTOR, STALL_HORN, GEAR_HORN, MISSILE_WARNING, WIND, BUFFET, COUNT };

static uint64_t _loop_key(LoopKind kind, int index) {
	return 1 + (uint64_t) index * (uint64_t) LoopKind::COUNT + (uint64_t) kind;
}

// null if there is no such file, audio_init() has told the user
static const AudioBuffer* _sound(const World& world, mu::StrView name) {
	const auto it = world.audio_buffers.find(mu::Str(name, mu::memory::tmp()));
	return it == world.audio_buffers.end() ? nullptr : &it->second;
}

static void _play(World& world, mu::StrView name, const AudioSource& source) {
	if (const auto* sound = _sound(world, name); sound && !shell_shows_demo(world)) {
		audio_device_play(world.audio_device, *sound, source);
	}
}

static AudioSource _source_at(const glm::vec3& position, const glm::vec3& velocity, float gain, float near) {
	return AudioSource { .gain = gain, .is_everywhere = false, .position = position, .velocity = velocity, .near = near };
}

///////////////////////////// loops /////////////////////////////

// the sensor is only on the lower side of the wing
static bool _stall_horn_is_on(const Aircraft& self) {
	return self.horns.stall && aircraft_is_near_stall(self) && aircraft_angle_of_attack(self) > 0;
}

// it's about to land without wheels
// shortcut: guessed, all that the files tell is that aircraft for low-altitude aerobatics don't want the horn. Compare to
// YSFLIGHT when it bothers somebody
static bool _gear_horn_is_on(const World& world, const Aircraft& self) {
	constexpr float ALTITUDE = 150, SINK = 0.5f; // m, m/s
	constexpr float SPEED = 1.5f; // of the landing speed
	return self.horns.gear && self.has.retractable_gear && self.controls.gear.command < 0.5f && !aircraft_on_ground(self)
		&& self.velocity.y > SINK && aircraft_airspeed(self) < SPEED * self.horns.landing_speed
		&& aircraft_altitude(self, world_surface_at(world, self.translation).y) < ALTITUDE;
}

// a missile follows it
static bool _missile_warning_is_on(const World& world, const Aircraft& self) {
	return std::any_of(world.projectiles.begin(), world.projectiles.end(), [&](const auto& projectile) { return projectile.target == self.id; });
}

static void _aircraft_loops(const World& world, int index, mu::Vec<AudioLoop>& loops) {
	const auto& self = world.aircrafts[index];
	const auto add = [&](LoopKind kind, mu::StrView name, const AudioSource& source) {
		if (const auto* sound = _sound(world, name)) {
			loops.push_back(AudioLoop { .key = _loop_key(kind, index), .audio = sound, .source = source });
		}
	};
	if (!self.visible || self.damage.destroyed) {
		return;
	}

	if (!self.engine.cutoff && self.mass.fuel > 0) {
		constexpr float ENGINE_GAIN = 0.5f, PROPELLER_GAIN = 0.4f, BURNER_GAIN = 0.4f;
		const int step = self.engine.speed_percent > 0 ? std::min(self.engine.speed_percent, 1.0f) * 9 : 0; // 0 for NaN too
		const auto source = [&](float gain, float near) { return _source_at(self.translation, self.velocity, gain, near); };
		if (self.has_propellers) {
			add(LoopKind::ENGINE, mu::str_tmpf("prop{}", step), source(PROPELLER_GAIN, 50));
		} else {
			add(LoopKind::ENGINE, mu::str_tmpf("engine{}", step), source(ENGINE_GAIN, 100));
			if (aircraft_burner_is_lit(self) && self.has_afterburner) {
				add(LoopKind::BURNER, "burner", source(BURNER_GAIN, 150));
			}
		}
	}
	if (self.controls.flap.actual != self.controls.flap.command) {
		add(LoopKind::MOTOR, "motor", _source_at(self.translation, self.velocity, 0.15f, 10));
	}
	if (&self == world.camera.aircraft) {
		constexpr float HORN_GAIN = 0.6f;
		if (_stall_horn_is_on(self)) {
			add(LoopKind::STALL_HORN, "stallhorn", { .gain = HORN_GAIN });
		}
		if (self.forces.buffet > 0) {
			add(LoopKind::BUFFET, "rumble", { .gain = 0.5f * self.forces.buffet });
		}
		if (_gear_horn_is_on(world, self)) {
			add(LoopKind::GEAR_HORN, "gearhorn", { .gain = HORN_GAIN });
		}
		if (_missile_warning_is_on(world, self)) {
			add(LoopKind::MISSILE_WARNING, "warning", { .gain = HORN_GAIN });
		}
	}
}

// around the camera, when it moves through the air
static void _wind_loop(const World& world, mu::Vec<AudioLoop>& loops) {
	if (glm::length(world.camera.velocity) == 0) {
		return; // a tower has windows
	}
	constexpr float GAIN = 0.5f, SPEED_LOUDEST = 250; // m/s
	const float speed = std::min(glm::length(world.camera.velocity - world.wind) / SPEED_LOUDEST, 1.0f);
	loops.push_back(AudioLoop {
		.key = _loop_key(LoopKind::WIND, 0),
		.audio = _sound(world, "wind"),
		.source = { .gain = GAIN * speed * speed, .pitch = 0.6f + 0.8f * speed },
	});
}

///////////////////////////// once /////////////////////////////

static void _aircraft_changes(World& world, Aircraft& self) {
	auto& heard = self.heard;
	const bool on_ground = aircraft_on_ground(self);
	const float gear = self.controls.gear.command;

	if (heard.is_known && self.visible && !self.damage.destroyed) {
		constexpr float SPEED_MIN = 10; // m/s, slower wheels don't squeal
		constexpr double BOUNCE = 1; // seconds, all that is one landing
		if (on_ground && !heard.on_ground && self.controls.gear.actual > 0.5f && glm::length(self.velocity) > SPEED_MIN
			&& world.sim.time - heard.ground_time > BOUNCE) {
			_play(world, "touchdwn", _source_at(self.translation, self.velocity, 0.7f, 50));
		}
		if (gear != heard.gear && self.has.retractable_gear) {
			_play(world, gear > heard.gear ? "extendldg" : "retractldg", _source_at(self.translation, self.velocity, 0.4f, 20));
		}
	}
	if (on_ground) {
		heard.ground_time = world.sim.time;
	}
	heard.is_known = true;
	heard.on_ground = on_ground;
	heard.gear = gear;
}

static void _damage_sound(World& world, const DamageEvent& event) {
	constexpr float NEAR_EXPLOSION = 300, NEAR_HIT = 50; // m
	switch (event.kind) {
	case DamageEventKind::HIT:
		_play(world, event.is_aircraft && event.index == player_index(world) ? "damage" : "hit",
			_source_at(event.position, event.velocity, 0.7f, NEAR_HIT));
		break;
	case DamageEventKind::DESTROYED: // no file sounds like a splash
		_play(world, damage_is_in_water(world, event) ? "hit" : "blast", _source_at(event.position, {}, 1, NEAR_EXPLOSION));
		break;
	case DamageEventKind::WRECK_LANDED:
		_play(world, damage_is_in_water(world, event) ? "hit" : "blast2", _source_at(event.position, {}, 1, NEAR_EXPLOSION));
		break;
	}
}

static void _weapon_sound(World& world, const WeaponEvent& event) {
	const auto weapon = event.weapon;
	const bool is_missile = weapon_is_aam(weapon) || weapon == WeaponKind::AGM65;
	if (event.kind == WeaponEventKind::EXPLODED) {
		if (is_missile || weapon == WeaponKind::RKT) {
			_play(world, "bang", _source_at(event.position, {}, 1, 200));
		} else if (weapon_is_bomb(weapon)) {
			_play(world, "blast2", _source_at(event.position, {}, 1, 400));
		}
		return; // rounds make World::damage_events, and nobody hears the ones that miss
	}
	const char* sound = weapon == WeaponKind::GUN ? "gun" : is_missile ? "missile" : weapon == WeaponKind::RKT ? "rocket"
		: weapon_is_bomb(weapon) ? "bombsaway" : nullptr;
	if (sound) {
		// what left an aircraft or a gun, the projectile may be much faster already
		const int shooter = world_find_aircraft(world, event.shooter);
		_play(world, sound, _source_at(event.position, shooter == -1 ? glm::vec3{} : world.aircrafts[shooter].velocity, 0.6f, 100));
	}
}

namespace sys {

	void audio_init(World& world) {
		DEF_SYSTEM

		audio_device_init(&world.audio_device);

		// load audio buffers
		auto& buffers = world.audio_buffers;
		buffers["wind"] = audio_buffer_wind();
		buffers["rumble"] = audio_buffer_rumble();
		buffers["motor"] = audio_buffer_motor();
		for (const auto& file_path : dir_files(assets_path("sound"), "", ".wav")) {
			auto base = mu::file_get_base_name(file_path);
			base.remove_suffix(mu::StrView(".wav").length());

			buffers[mu::Str(base)] = audio_buffer_from_wav(file_path);
		}

		mu::Str missing;
		const auto check = [&](mu::StrView name) {
			if (_sound(world, name) == nullptr) {
				mu::str_push(missing, " {}.wav", name);
			}
		};
		for (const auto* name : SOUNDS) {
			check(name);
		}
		for (const auto* name : SOUNDS_BY_POWER) {
			for (int step = 0; step < 10; step++) {
				check(mu::str_tmpf("{}{}", name, step));
			}
		}
		if (!missing.empty()) {
			mu::log_warning("'{}' has no{}, they stay silent", assets_path("sound"), missing);
		}
	}

	void audio_free(World& world) {
		DEF_SYSTEM

		audio_device_free(world.audio_device);
		world.audio_buffers.clear();
	}

	void sounds_update(World& world) {
		DEF_SYSTEM

		// nothing at all is heard behind the main menu, also not the end of what the last flight has played
		const bool is_silent = !world.settings.sound || shell_shows_demo(world);
		audio_device_volume_set(world.audio_device, is_silent ? 0 : world.settings.volume);

		const auto& camera = world.camera;
		audio_device_listener_set(world.audio_device, AudioListener {
			.position = camera.position,
			.velocity = camera.velocity,
			.right = normalize_or_zero(glm::cross(camera.front, camera.up)),
			.is_deaf = world.sim.paused || (world.replay.is_on && world.replay.speed != 1),
		});

		mu::Vec<AudioLoop> loops(mu::memory::tmp());
		if (!shell_shows_demo(world)) {
			for (int i = 0; i < (int) world.aircrafts.size(); i++) {
				_aircraft_loops(world, i, loops);
				_aircraft_changes(world, world.aircrafts[i]);
			}
			_wind_loop(world, loops);
		}
		audio_device_loops_set(world.audio_device, loops);

		for (const auto& event : world.damage_events) {
			_damage_sound(world, event);
		}
		for (const auto& event : world.weapon_events) {
			_weapon_sound(world, event);
		}

		// shortcut: guessed from the name of the file, nothing says when YSFLIGHT plays it
		bool is_new = false;
		for (auto& message : world.instruments.messages) {
			is_new |= !message.is_heard;
			message.is_heard = true;
		}
		if (is_new) {
			_play(world, "notice", { .gain = 0.5f });
		}
		audio_device_update(world.audio_device, world.loop_timer.delta_time);
	}

} // namespace sys
