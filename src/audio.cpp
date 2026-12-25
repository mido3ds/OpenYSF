#include "audio.h"

#include <algorithm>

#include "math.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

constexpr float SPEED_OF_SOUND = 340; // m/s
constexpr float DISTANCE_MAX = 10000; // m, nothing is heard from farther away

// quieter than that is the same as nothing, 16 bits can't say it
constexpr float SILENT = 1 / 32768.0f;

constexpr float LIMIT = 0.95f;

///////////////////////////// buffers /////////////////////////////

void audio_buffer_normalize(AudioBuffer& self) {
	auto& samples = self.samples;
	double sum = 0;
	for (auto& s : samples) {
		s = std::isfinite(s) ? s : 0; // of a file with floats
		sum += s;
	}
	const float mean = samples.empty() ? 0 : sum / samples.size();
	double squares = 0;
	float peak = 0;
	for (auto& s : samples) {
		s -= mean;
		squares += s * s;
		peak = std::max(peak, std::abs(s));
	}
	if (peak <= SILENT) {
		return;
	}
	const float gain = std::min(AUDIO_LOUDNESS / (float) std::sqrt(squares / samples.size()), 1 / peak);
	for (auto& s : samples) {
		s *= gain;
	}
}

// silent if the file is missing or malformed
AudioBuffer audio_buffer_from_wav(mu::StrView filename) {
	AudioBuffer self { .file_path = mu::Str(filename) };
	SDL_AudioSpec spec {};
	uint8_t* data = nullptr;
	uint32_t len = 0;
	if (!SDL_LoadWAV(self.file_path.c_str(), &spec, &data, &len)) {
		mu::log_error("failed to open wave file '{}', err: {}", filename, SDL_GetError());
		return self;
	}
	mu_defer(SDL_free(data));

	const SDL_AudioSpec to { .format = SDL_AUDIO_F32, .channels = 1, .freq = AUDIO_FREQUENCY };
	uint8_t* converted = nullptr;
	int converted_len = 0;
	if (len > INT32_MAX || !SDL_ConvertAudioSamples(&spec, data, len, &to, &converted, &converted_len)) {
		mu::log_error("failed to convert audio '{}', err: {}", filename, SDL_GetError());
		return self;
	}
	mu_defer(SDL_free(converted));
	self.samples.resize(converted_len / sizeof(float));
	memcpy(self.samples.data(), converted, self.samples.size() * sizeof(float));
	audio_buffer_normalize(self);
	return self;
}

// noise that repeats without a seam, with less of the high tones the smaller `share` (0..1) is
static AudioBuffer _audio_buffer_noise(mu::StrView name, float share) {
	constexpr int LENGTH = 3 * AUDIO_FREQUENCY, OVERLAP = AUDIO_FREQUENCY / 2;
	mu::Vec<float> noise(LENGTH + OVERLAP);
	uint32_t random = 1;
	float low = 0;
	for (auto& s : noise) {
		random = random * 1664525 + 1013904223; // Numerical Recipes
		const float white = random / (float) UINT32_MAX * 2 - 1;
		low += (white - low) * share;
		s = low;
	}

	// what comes after the end fades into the beginning
	AudioBuffer self { .file_path = mu::Str(name) };
	self.samples.assign(noise.begin(), noise.begin() + LENGTH);
	for (int i = 0; i < OVERLAP; i++) {
		const float t = (float) i / OVERLAP;
		self.samples[i] = noise[i] * std::sqrt(t) + noise[LENGTH + i] * std::sqrt(1 - t);
	}
	audio_buffer_normalize(self);
	return self;
}

AudioBuffer audio_buffer_wind() {
	return _audio_buffer_noise("wind (made up)", 0.15f); // air has more of the low tones
}

AudioBuffer audio_buffer_rumble() {
	return _audio_buffer_noise("rumble (made up)", 0.02f); // below some 70 Hz
}

AudioBuffer audio_buffer_motor() {
	AudioBuffer self { .file_path = "motor (made up)" };
	self.samples.resize(AUDIO_FREQUENCY); // a second has whole waves of every tone
	for (size_t i = 0; i < self.samples.size(); i++) {
		const float t = (float) i / AUDIO_FREQUENCY * RADIANS_MAX;
		for (int tone = 1; tone <= 5; tone++) {
			self.samples[i] += std::sin(t * 140 * tone) / tone;
		}
		self.samples[i] *= 1 + 0.3f * std::sin(t * 12);
	}
	audio_buffer_normalize(self);
	return self;
}

///////////////////////////// mixer /////////////////////////////

struct Heard {
	glm::vec2 gains; // left, right
	float pitch;
};

static Heard _hear(const AudioListener& self, const AudioSource& source) {
	Heard heard { .gains = glm::vec2{source.gain}, .pitch = source.pitch };
	if (!source.is_everywhere) {
		const auto way = source.position - self.position;
		const float distance = glm::length(way);
		const auto direction = normalize_or_zero(way);

		heard.gains *= source.near / std::max(distance, source.near) * std::max(1 - distance / DISTANCE_MAX, 0.0f);
		// what is near is on both sides, and one ear always hears a bit of what is on the other side
		const float side = 0.8f * glm::dot(direction, self.right) * std::min(distance / source.near, 1.0f);
		heard.gains *= glm::vec2{std::min(1 - side, 1.0f), std::min(1 + side, 1.0f)};

		// https://en.wikipedia.org/wiki/Doppler_effect
		// shortcut: what comes faster than its sound is heard at twice the pitch, and nothing is heard later because it's far
		// away. Give voices a delay when sonic booms are wanted.
		const float receiver = SPEED_OF_SOUND + glm::dot(self.velocity, direction);
		const float sender   = SPEED_OF_SOUND + glm::dot(source.velocity, direction);
		heard.pitch *= sender > 0 ? glm::clamp(receiver / sender, 0.5f, 2.0f) : 2;
	}
	if (!(heard.gains.x + heard.gains.y > SILENT) || !std::isfinite(heard.gains.x + heard.gains.y) || !std::isfinite(heard.pitch)) {
		return { .pitch = 1 };
	}
	heard.pitch = glm::clamp(heard.pitch, 0.1f, 8.0f);
	return heard;
}

static float _loudness(const AudioListener& self, const AudioSource& source) {
	const auto gains = _hear(self, source).gains;
	return gains.x + gains.y;
}

// false if it's over
static bool _voice_mix(AudioVoice& self, const AudioListener& listener, float* out, int frames) {
	const auto& samples = self.audio->samples;
	const double size = samples.size();
	auto heard = _hear(listener, self.source);
	if (self.is_ending) {
		heard.gains = {0, 0};
	}
	const auto from = self.gains;
	self.gains = heard.gains;

	if (from + heard.gains == glm::vec2{0, 0}) { // time goes on
		self.pos += (double) heard.pitch * frames;
	} else {
		for (int i = 0; i < frames && self.pos < size; i++) {
			const size_t index = self.pos;
			const float next = index + 1 < samples.size() ? samples[index + 1] : self.is_loop ? samples[0] : 0;
			const float sample = glm::mix(samples[index], next, float(self.pos - index));
			const auto gains = glm::mix(from, heard.gains, (i + 1.0f) / frames);
			out[2*i + 0] += sample * gains.x;
			out[2*i + 1] += sample * gains.y;
			self.pos += heard.pitch;
			if (self.is_loop && self.pos >= size) {
				self.pos = std::fmod(self.pos, size);
			}
		}
	}
	if (self.is_loop) {
		self.pos = std::fmod(self.pos, size);
		return !self.is_ending;
	}
	return self.pos < size && !self.is_ending;
}

void audio_mix(AudioMixer& self, float* out, int frames) {
	std::fill_n(out, 2 * frames, 0.0f);
	if (self.listener.is_deaf || frames <= 0) {
		return;
	}

	for (int i = (int) self.voices.size() - 1; i >= 0; i--) {
		if (!_voice_mix(self.voices[i], self.listener, out, frames)) {
			mu::vec_remove_unordered(self.voices, i);
		}
	}

	// too loud together: at once quieter, and slowly back
	constexpr float RECOVERY = 0.5f / AUDIO_FREQUENCY; // of the whole, for each frame
	constexpr float FADE_FRAMES = 32;
	float peak = 0;
	for (int i = 0; i < 2 * frames; i++) {
		peak = std::max(peak, std::abs(out[i]));
	}
	const float allowed = peak > LIMIT ? LIMIT / peak : 1;
	const float from = self.limiter;
	self.limiter = std::min(allowed, self.limiter + RECOVERY * frames);
	const float fade = self.limiter < from ? FADE_FRAMES : frames;
	for (int i = 0; i < 2 * frames; i++) {
		out[i] = self.volume * glm::clamp(out[i] * glm::mix(from, self.limiter, std::min((i/2 + 1) / fade, 1.0f)), -1.0f, 1.0f);
	}
}

///////////////////////////// device /////////////////////////////

struct AudioLock {
	SDL_AudioStream* stream;
	AudioLock(const AudioDevice& device) : stream(device.stream) { SDL_LockAudioStream(stream); } // does nothing if it's null
	~AudioLock() { SDL_UnlockAudioStream(stream); }
	AudioLock(const AudioLock&) = delete;
};

void audio_device_init(AudioDevice* self) {
	self->mixer.voices.reserve(2 * AUDIO_VOICES_MAX);
#ifdef __EMSCRIPTEN__
	self->is_on_page = SDL_WasInit(SDL_INIT_AUDIO);
	return;
#endif
	const SDL_AudioSpec spec { .format = SDL_AUDIO_F32, .channels = 2, .freq = AUDIO_FREQUENCY };
	const auto callback = [](void* userdata, SDL_AudioStream* stream, int needed, int) {
		float block[2 * AUDIO_STREAM_SIZE];
		for (; needed > 0; needed -= sizeof(block)) { // gains change within a block, so all have the same size
			audio_mix(((AudioDevice*) userdata)->mixer, block, AUDIO_STREAM_SIZE);
			SDL_PutAudioStreamData(stream, block, sizeof(block));
		}
	};

	SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, mu::str_tmpf("{}", AUDIO_STREAM_SIZE).c_str());
	self->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, callback, self);
	if (self->stream == nullptr) {
		mu::log_warning("no sound, failed to open the audio device: {}", SDL_GetError());
		return;
	}
	SDL_ResumeAudioStreamDevice(self->stream);
}

void audio_device_free(AudioDevice& self) {
	{ // the callback must not see the buffers after they are freed
		const AudioLock lock(self);
		self.mixer.voices.clear();
	}
	SDL_DestroyAudioStream(self.stream); // closes the device too
	self.stream = nullptr;
}

void audio_device_play(AudioDevice& self, const AudioBuffer& audio, const AudioSource& source, bool is_loop) {
	if (audio.samples.empty()) {
		return;
	}
	const AudioLock lock(self);
	auto& mixer = self.mixer;
	const float loudness = _loudness(mixer.listener, source);
	if (loudness <= 0 && !is_loop) {
		return; // too far away
	}

	int same = 0;
	AudioVoice *quietest = nullptr, *quietest_same = nullptr;
	const auto is_quieter = [&](const AudioVoice& a, const AudioVoice* b) {
		return b == nullptr || _loudness(mixer.listener, a.source) < _loudness(mixer.listener, b->source);
	};
	int count = 0;
	for (auto& voice : mixer.voices) {
		if (voice.key != 0) {
			continue; // audio_device_loops_set() counts them
		}
		count++;
		if (is_quieter(voice, quietest)) {
			quietest = &voice;
		}
		if (voice.audio == &audio) {
			same++;
			if (is_quieter(voice, quietest_same)) {
				quietest_same = &voice;
			}
		}
	}

	const AudioVoice voice { .audio = &audio, .source = source, .is_loop = is_loop, .gains = _hear(mixer.listener, source).gains };
	if (auto* other = same >= AUDIO_SAME_MAX ? quietest_same : count >= AUDIO_VOICES_MAX ? quietest : nullptr) {
		if (loudness >= _loudness(mixer.listener, other->source)) {
			*other = voice;
		}
	} else {
		mixer.voices.push_back(voice);
	}
}

void audio_device_loops_set(AudioDevice& self, const mu::Vec<AudioLoop>& loops) {
	const AudioLock lock(self);
	auto& mixer = self.mixer;

	// the loudest of them
	mu::Vec<std::pair<float, const AudioLoop*>> heard(mu::memory::tmp());
	for (const auto& loop : loops) {
		const float loudness = loop.audio && !loop.audio->samples.empty() ? _loudness(mixer.listener, loop.source) : 0;
		if (loudness > 0) {
			heard.push_back({loudness, &loop});
		}
	}
	if (heard.size() > AUDIO_VOICES_MAX) {
		std::nth_element(heard.begin(), heard.begin() + AUDIO_VOICES_MAX, heard.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
		heard.resize(AUDIO_VOICES_MAX);
	}

	for (int i = (int) mixer.voices.size() - 1; i >= 0; i--) {
		auto& voice = mixer.voices[i];
		if (voice.is_ending && voice.gains == glm::vec2{0, 0}) { // nobody mixes them if there is no device
			mu::vec_remove_unordered(mixer.voices, i);
		} else {
			voice.is_ending = voice.is_ending || voice.key != 0;
		}
	}
	for (const auto& [_, loop] : heard) {
		const auto voice = std::find_if(mixer.voices.begin(), mixer.voices.end(), [&](const auto& voice) {
			return voice.key == loop->key && voice.audio == loop->audio;
		});
		if (voice != mixer.voices.end()) {
			voice->source = loop->source;
			voice->is_ending = false;
		} else {
			mixer.voices.push_back(AudioVoice { .audio = loop->audio, .source = loop->source, .is_loop = true, .key = loop->key });
		}
	}
}

void audio_device_volume_set(AudioDevice& self, float volume) {
	const AudioLock lock(self);
	self.mixer.volume = volume;
}

void audio_device_listener_set(AudioDevice& self, const AudioListener& listener) {
	const AudioLock lock(self);
	self.mixer.listener = listener;
}

void audio_device_update([[maybe_unused]] AudioDevice& self, [[maybe_unused]] float seconds) {
#ifdef __EMSCRIPTEN__
	struct WebVoice { // page.js reads it, 4 bytes each
		uint32_t serial;
		const float* samples;
		uint32_t size, is_loop;
		float left, right, pitch;
	};
	constexpr float LATE = 0.25f; // s, that the browser may be behind us, or the end of a sound would be missing
	auto& mixer = self.mixer;
	const bool is_deaf = mixer.listener.is_deaf;
	mu::Vec<WebVoice> shown(mu::memory::tmp());
	for (int i = (int) mixer.voices.size() - 1; i >= 0; i--) {
		auto& voice = mixer.voices[i];
		const auto& samples = voice.audio->samples;
		if (voice.is_ending || (!voice.is_loop && voice.pos > samples.size() + LATE * AUDIO_FREQUENCY)) {
			mu::vec_remove_unordered(mixer.voices, i); // the page lets it fade when it's missing
			continue;
		}
		const auto heard = _hear(mixer.listener, voice.source);
		voice.gains = heard.gains;
		voice.pos += is_deaf || voice.is_loop ? 0 : heard.pitch * seconds * AUDIO_FREQUENCY; // loops never end
		voice.serial = voice.serial ? voice.serial : ++self.last_serial;
		shown.push_back({ voice.serial, samples.data(), (uint32_t) samples.size(), voice.is_loop, heard.gains.x, heard.gains.y, is_deaf ? 0 : heard.pitch });
	}
	if (self.is_on_page) {
		EM_ASM({
			const begin = $0 >> 2;
			const end = begin + $1 * $2;
			Module.sound_update?.(HEAPU32.subarray(begin, end), HEAPF32.subarray(begin, end), $2, $3, $4);
		}, shown.data(), shown.size(), sizeof(WebVoice) / 4, is_deaf ? 0 : mixer.volume, AUDIO_FREQUENCY);
	}
#endif
}

bool audio_device_is_playing(const AudioDevice& self, const AudioBuffer& audio) {
	const AudioLock lock(self);
	const auto& voices = self.mixer.voices;
	return std::any_of(voices.begin(), voices.end(), [&](const auto& voice) { return voice.audio == &audio && !voice.is_ending; });
}

void audio_device_stop(AudioDevice& self, const AudioBuffer& audio) {
	const AudioLock lock(self);
	for (auto& voice : self.mixer.voices) {
		voice.is_ending = voice.is_ending || voice.audio == &audio;
	}
}
