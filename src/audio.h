#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <glm/glm.hpp>
#include <mu/utils.h>

// for stream at callback, bigger is slower, should be power of 2
constexpr auto AUDIO_STREAM_SIZE = 512;
constexpr int AUDIO_FREQUENCY = 22050;
constexpr SDL_AudioFormat AUDIO_FORMAT = AUDIO_U16SYS;
constexpr uint8_t AUDIO_CHANNELS = 2;

struct AudioBuffer {
	mu::Str file_path;
	uint8_t* data;
	uint32_t len;
};

AudioBuffer audio_buffer_from_wav(mu::StrView filename);

void audio_buffer_free(AudioBuffer& self);

struct AudioPlayback {
	const AudioBuffer* audio;
	uint32_t pos;
	float gain = 1.0f;
	uint64_t id = 0;
};

struct AudioDevice {
	SDL_AudioDeviceID id; // 0 if there is none, everything else works the same but silently
	mu::Vec<AudioPlayback> playbacks, looped_playbacks;
	uint64_t next_playback_id = 1;
};

constexpr uint32_t min_u32(uint32_t a, uint32_t b) {
	return a < b ? a : b;
}

void audio_device_init(AudioDevice* self);

void audio_device_free(AudioDevice& self);

// `audio` must be alive as long as it's played
void audio_device_play(AudioDevice& self, const AudioBuffer& audio);

// `audio` must be alive as long as it's played
// returns the id of the playback, 0 if there is nothing to play, or nothing to play it with
uint64_t audio_device_play_looped(AudioDevice& self, const AudioBuffer& audio);

void audio_device_set_gain(AudioDevice& self, uint64_t playback_id, float gain);

void audio_device_stop_by_id(AudioDevice& self, uint64_t playback_id);

bool audio_device_is_playing(const AudioDevice& self, const AudioBuffer& audio);

void audio_device_stop(AudioDevice& self, const AudioBuffer& audio);
