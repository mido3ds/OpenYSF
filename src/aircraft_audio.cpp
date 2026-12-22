#include "world.h"

namespace sys {

	void aircrafts_update_audio(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			// engine sound — runs for every aircraft, not just tracked
			int audio_index = aircraft.engine.speed_percent * 9;

			AudioBuffer* audio;
			if (aircraft.has_propellers) {
				audio = &world.audio_buffers.at(mu::str_tmpf("prop{}", audio_index));
			} else if (aircraft.controls.afterburner && aircraft.has_afterburner) {
				audio = &world.audio_buffers.at("burner");
			} else {
				audio = &world.audio_buffers.at(mu::str_tmpf("engine{}", audio_index));
			}

			if (aircraft.engine_sound != audio) {
				if (aircraft.audio_playback_id != 0) {
					audio_device_stop_by_id(world.audio_device, aircraft.audio_playback_id);
				}
				aircraft.engine_sound = audio;
				aircraft.audio_playback_id = audio_device_play_looped(world.audio_device, *aircraft.engine_sound);
				audio_device_set_gain(world.audio_device, aircraft.audio_playback_id, 0.0f);
			}

			if (aircraft.engine.cutoff || aircraft.mass.fuel <= 0) {
				if (aircraft.audio_playback_id != 0) {
					audio_device_stop_by_id(world.audio_device, aircraft.audio_playback_id);
					aircraft.audio_playback_id = 0;
					aircraft.engine_sound = nullptr;
				}
			}
		}

		// distance-based audio gain
		constexpr float MAX_AUDIBLE_DIST = 5000.0f;
		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];
			if (aircraft.audio_playback_id == 0) continue;
			float dist = glm::distance(world.camera.position, aircraft.translation);
			float gain = world.sim.paused ? 0.0f : 1.0f - glm::clamp(dist / MAX_AUDIBLE_DIST, 0.0f, 1.0f);
			audio_device_set_gain(world.audio_device, aircraft.audio_playback_id, gain);
		}
	}

} // namespace sys
