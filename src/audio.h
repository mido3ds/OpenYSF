#pragma once

#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <mu/utils.h>

// for stream at callback, bigger is slower, should be power of 2
constexpr auto AUDIO_STREAM_SIZE = 512;
constexpr int AUDIO_FREQUENCY = 22050;

// RMS of every buffer, 1 is the loudest wave there is. Files of YSFLIGHT have from 0.01 to 0.14, so propellers drowned
// everything else.
constexpr float AUDIO_LOUDNESS = 0.1f;

constexpr int AUDIO_VOICES_MAX = 32; // that are mixed at once
constexpr int AUDIO_SAME_MAX = 4;    // of them play the same buffer once

struct AudioBuffer {
	mu::Str file_path;
	mu::Vec<float> samples; // one channel, AUDIO_FREQUENCY, -1..1. Empty if there is nothing to play
};

// remove what is constant, and make it as loud as AUDIO_LOUDNESS
void audio_buffer_normalize(AudioBuffer& self);

AudioBuffer audio_buffer_from_wav(mu::StrView filename);

// that go on without a click when they are repeated
AudioBuffer audio_buffer_wind();
AudioBuffer audio_buffer_rumble();
AudioBuffer audio_buffer_motor(); // of flaps

// what makes a sound
struct AudioSource {
	float gain = 1;  // at `near` metres or less
	float pitch = 1; // how fast it's played
	bool is_everywhere = true; // a horn next to the pilot, all that follows is for the others
	glm::vec3 position, velocity;
	float near = 50; // m, twice as far away is half as loud
};

struct AudioVoice {
	const AudioBuffer* audio;
	AudioSource source;
	bool is_loop;
	bool is_ending; // fades out, then it's gone
	uint64_t key;   // AudioLoop::key, 0 if nobody updates it
	double pos;     // in samples
	glm::vec2 gains; // left and right, that it had last
	uint32_t serial; // what page.js knows it by, 0 if it doesn't yet
};

// a sound that goes on as long as it's in the list that audio_loops_set() gets
struct AudioLoop {
	uint64_t key; // not 0, of whatever makes the sound
	const AudioBuffer* audio;
	AudioSource source;
};

struct AudioListener {
	glm::vec3 position, velocity, right {1, 0, 0};
	bool is_deaf; // everything stands still, in a pause
};

// It adds up voices as floats and knows nothing of SDL, so tests can render it to a buffer.
struct AudioMixer {
	mu::Vec<AudioVoice> voices;
	AudioListener listener;
	float limiter = 1; // what everything is multiplied by, less than 1 if it's too loud together
	float volume = 1;  // after that, 0..1
};

// next `frames` pairs of left and right, all of them -1..1
void audio_mix(AudioMixer& self, float* out, int frames);

// SDL calls audio_mix() in its own thread, with the lock of the stream. All functions below take that lock too.
// A page has no such thread for us. There the browser adds up the voices in its own, see sound_update() of page.js, and audio_mix() is
// only for tests.
struct AudioDevice {
	SDL_AudioStream* stream; // null if there is no device, everything else works the same but silently
	AudioMixer mixer;
	bool is_on_page;
	uint32_t last_serial;
};

void audio_device_init(AudioDevice* self);
void audio_device_free(AudioDevice& self);

// `audio` must be alive as long as it's played. If too many play already, the quietest one gives way or this one isn't played.
void audio_device_play(AudioDevice& self, const AudioBuffer& audio, const AudioSource& source = {}, bool is_loop = false);

// Start, move and stop loops, so that these are the ones that are heard. Loops with the same key and buffer go on.
void audio_device_loops_set(AudioDevice& self, const mu::Vec<AudioLoop>& loops);

void audio_device_listener_set(AudioDevice& self, const AudioListener& listener);
void audio_device_volume_set(AudioDevice& self, float volume);

// Tells the browser what has changed in the `seconds` since the last call, once for each picture. Does nothing elsewhere.
void audio_device_update(AudioDevice& self, float seconds);

bool audio_device_is_playing(const AudioDevice& self, const AudioBuffer& audio);

// all of its voices
void audio_device_stop(AudioDevice& self, const AudioBuffer& audio);
