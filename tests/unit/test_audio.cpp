#include <SDL3/SDL.h>

#include "tests/fixtures.h"
#include "tests/log_counter.h"
#include "tests/test.h"

// left and right, of so many blocks as SDL asks for
static mu::Vec<float> _render(AudioMixer& mixer, int blocks) {
	mu::Vec<float> out(2 * AUDIO_STREAM_SIZE * blocks);
	for (int i = 0; i < blocks; i++) {
		audio_mix(mixer, out.data() + 2 * AUDIO_STREAM_SIZE * i, AUDIO_STREAM_SIZE);
	}
	return out;
}

// RMS of one side
static float _rms(const mu::Vec<float>& out, int side) {
	double sum = 0;
	for (size_t i = side; i < out.size(); i += 2) {
		sum += out[i] * out[i];
	}
	return std::sqrt(sum / (out.size() / 2));
}

static float _peak(const mu::Vec<float>& out) {
	float peak = 0;
	for (const float s : out) {
		peak = std::max(peak, std::abs(s));
	}
	return peak;
}

// how often it goes up through 0 in a second
static float _frequency(const mu::Vec<float>& out) {
	int waves = 0;
	for (size_t i = 2; i < out.size(); i += 2) {
		waves += out[i-2] < 0 && out[i] >= 0;
	}
	return waves * (float) AUDIO_FREQUENCY / (out.size() / 2);
}

static AudioBuffer _tone(float frequency, float amplitude, float seconds, float offset = 0) {
	AudioBuffer self { .file_path = "tone" };
	for (int i = 0; i < std::lround(seconds * AUDIO_FREQUENCY); i++) {
		self.samples.push_back(offset + amplitude * std::sin(i * frequency / AUDIO_FREQUENCY * RADIANS_MAX));
	}
	return self;
}

TEST_SUITE(test_audio_buffers_are_equally_loud) {
	// an engine and a propeller of YSFLIGHT, and a file that isn't around 0
	for (const auto& [amplitude, offset] : {std::pair{0.02f, 0.0f}, {0.19f, 0.0f}, {0.1f, 0.5f}}) {
		auto audio = _tone(441, amplitude, 1, offset);
		audio_buffer_normalize(audio);
		AudioDevice device {};
		audio_device_play(device, audio);
		const float loudness = _rms(_render(device.mixer, 40), 0);
		mu_test(std::abs(loudness - AUDIO_LOUDNESS) < 0.002f);
	}

	// peaks aren't cut, silence stays silent, and nothing that isn't a number gets through
	AudioBuffer click { .samples = mu::Vec<float>(1000) };
	click.samples[500] = 0.01f;
	click.samples[501] = -0.01f;
	audio_buffer_normalize(click);
	mu_test(std::abs(click.samples[500] - 1) < 0.01f);
	AudioBuffer silence { .samples = mu::Vec<float>(1000) };
	audio_buffer_normalize(silence);
	mu_test(silence.samples[0] == 0);
	AudioBuffer broken { .samples = {NAN, INFINITY, 0.5f, -0.5f} };
	audio_buffer_normalize(broken);
	for (const float s : broken.samples) {
		mu_test(std::isfinite(s) && std::abs(s) <= 1);
	}
	AudioBuffer empty {};
	audio_buffer_normalize(empty);
}

TEST_SUITE(test_audio_made_up_sounds) {
	for (const auto& audio : {audio_buffer_wind(), audio_buffer_rumble(), audio_buffer_motor()}) {
		AudioMixer mixer {};
		mixer.voices.push_back(AudioVoice { .audio = &audio, .is_loop = true, .key = 1, .gains = {1, 1} });
		const auto out = _render(mixer, 2 * audio.samples.size() / AUDIO_STREAM_SIZE + 1);
		mu_test(std::abs(_rms(out, 0) - AUDIO_LOUDNESS) < 0.01f && _peak(out) <= 1);

		// no click where it starts again: not a bigger step than elsewhere
		float step = 0, step_at_end = 0;
		const int size = audio.samples.size();
		for (int i = 1; i < 2 * size; i++) {
			(i == size ? step_at_end : step) = std::max(i == size ? 0 : step, std::abs(out[2*i] - out[2*i-2]));
		}
		mu_test(step_at_end <= step);
	}
}

TEST_SUITE(test_audio_distance_and_direction) {
	auto audio = _tone(441, 1, 1);
	audio_buffer_normalize(audio);
	const auto hear = [&](const AudioSource& source, const AudioListener& listener = {}) {
		AudioDevice device {};
		audio_device_listener_set(device, listener);
		audio_device_play(device, audio, source);
		return _render(device.mixer, 20);
	};
	const auto at = [](glm::vec3 position, glm::vec3 velocity = {}) {
		return AudioSource { .is_everywhere = false, .position = position, .velocity = velocity, .near = 100 };
	};

	const float here = _rms(hear(at({0, 0, 0})), 0);
	mu_test(std::abs(here - AUDIO_LOUDNESS) < 0.003f);
	mu_test(std::abs(_rms(hear(at({0, 0, 100})), 0) / here - 1) < 0.02f);
	mu_test(std::abs(_rms(hear(at({0, 0, 400})), 0) / here - 0.25f) < 0.02f);
	mu_test(_peak(hear(at({0, 0, 20000}))) == 0);
	mu_test(_peak(hear(at({NAN, 0, 0}))) == 0);

	const auto right = hear(at({200, 0, 0})), left = hear(at({-200, 0, 0}));
	mu_test(_rms(right, 1) > 4 * _rms(right, 0) && _rms(right, 0) > 0);
	mu_test(_rms(left, 0) > 4 * _rms(left, 1));
	mu_test(_rms(hear(at({200, 0, 0}), { .right = {-1, 0, 0} }), 0) > 4 * _rms(right, 0)); // the head has turned

	// Doppler: comes, goes, and flies along
	mu_test(std::abs(_frequency(hear(at({0, 0, 200}))) - 441) < 5);
	mu_test(std::abs(_frequency(hear(at({0, 0, 200}, {0, 0, -100}))) - 441 * 340 / 240.0f) < 10);
	mu_test(std::abs(_frequency(hear(at({0, 0, 200}, {0, 0, 100}))) - 441 * 340 / 440.0f) < 5);
	mu_test(std::abs(_frequency(hear(at({0, 0, 200}, {0, 0, 100}), { .velocity = {0, 0, 100} })) - 441) < 5);
	const float supersonic = _frequency(hear(at({0, 0, 200}, {0, 0, -600})));
	mu_test(std::abs(supersonic - 882) < 10);
}

TEST_SUITE(test_audio_limits) {
	const auto audio = _tone(441, 1, 1);
	mu::Vec<AudioBuffer> others;
	for (int i = 0; i < 2 * AUDIO_VOICES_MAX; i++) {
		others.push_back(audio);
	}
	AudioDevice device {};
	auto& voices = device.mixer.voices;

	// the loudest of the same sound win
	for (int i = 0; i < 20; i++) {
		audio_device_play(device, audio, { .gain = 0.1f + 0.01f * i });
	}
	mu_test(voices.size() == AUDIO_SAME_MAX);
	audio_device_play(device, audio, { .gain = 0.05f });
	for (const auto& voice : voices) {
		mu_test(voice.source.gain > 0.25f);
	}
	for (const auto& other : others) {
		audio_device_play(device, other);
	}
	mu_test(voices.size() == AUDIO_VOICES_MAX);

	// all of them at once are as loud as one can be, but not cut off
	const auto out = _render(device.mixer, 20);
	mu_test(_peak(out) <= 1 && _peak(out) > 0.8f);
	int at_the_edge = 0;
	for (const float s : out) {
		at_the_edge += std::abs(s) > 0.99f;
	}
	mu_test(at_the_edge < 100);
	mu_test(device.mixer.limiter < 0.1f);

	// they end by themselves, and after a while it's as loud as before
	_render(device.mixer, 200);
	mu_test(voices.empty() && device.mixer.limiter == 1);
	audio_device_play(device, audio, { .gain = 0.5f });
	mu_test(std::abs(_peak(_render(device.mixer, 2)) - 0.5f) < 0.01f);
}

TEST_SUITE(test_audio_loops) {
	const auto a = _tone(440, 0.5f, 0.1f), b = _tone(880, 0.5f, 0.1f); // whole waves
	AudioDevice device {};
	auto& voices = device.mixer.voices;

	audio_device_loops_set(device, {AudioLoop { .key = 1, .audio = &a }, AudioLoop { .key = 2, .audio = &a }});
	mu_test(voices.size() == 2);
	auto out = _render(device.mixer, 20); // longer than the buffer
	mu_test(std::abs(out[0]) < 0.001f); // fades in
	mu_test(voices.size() == 2 && std::abs(_frequency(out) - 440) < 5);

	// goes on where it was
	const double pos = voices[0].pos;
	audio_device_loops_set(device, {AudioLoop { .key = 1, .audio = &a, .source = { .gain = 0.5f } }});
	_render(device.mixer, 1);
	mu_test(voices.size() == 1 && voices[0].pos != pos && voices[0].source.gain == 0.5f);

	// another sound of the same thing takes over, without a gap or a click
	audio_device_loops_set(device, {AudioLoop { .key = 1, .audio = &b, .source = { .gain = 0.5f } }});
	mu_test(voices.size() == 2);
	out = _render(device.mixer, 20);
	mu_test(voices.size() == 1 && voices[0].audio == &b);
	float step = 0;
	for (size_t i = 2; i < out.size(); i += 2) {
		step = std::max(step, std::abs(out[i] - out[i-2]));
	}
	mu_test(step < 0.2f);

	audio_device_loops_set(device, {});
	_render(device.mixer, 1);
	mu_test(voices.empty());

	// only the loudest of many, and nothing that can't be heard or isn't there
	mu::Vec<AudioLoop> many;
	const AudioBuffer nothing {};
	for (int i = 0; i < 100; i++) {
		many.push_back(AudioLoop { .key = 10u + i, .audio = &a, .source = { .gain = 0.001f * (1 + i % 50) } });
	}
	many.push_back(AudioLoop { .key = 5, .audio = nullptr });
	many.push_back(AudioLoop { .key = 6, .audio = &nothing });
	many.push_back(AudioLoop { .key = 7, .audio = &a, .source = { .is_everywhere = false, .position = {1e6, 0, 0} } });
	audio_device_loops_set(device, many);
	mu_test(voices.size() == AUDIO_VOICES_MAX);
	for (const auto& voice : voices) {
		mu_test(voice.source.gain > 0.03f);
	}

	// a pause is silent and nothing goes on
	audio_device_listener_set(device, { .is_deaf = true });
	mu_test(_peak(_render(device.mixer, 5)) == 0);
	mu_test(voices[0].pos == 0);
}

// without a device everything works but silently, and it doesn't pile up
TEST_SUITE(test_audio_without_device) {
	AudioDevice device {};
	const auto audio = _tone(441, 0.5f, 1), other = audio;
	for (int i = 0; i < 100; i++) {
		audio_device_play(device, audio);
		audio_device_loops_set(device, {AudioLoop { .key = 1, .audio = i % 2 ? &audio : &other }});
	}
	mu_test(device.mixer.voices.size() <= AUDIO_SAME_MAX + 2);
	mu_test(audio_device_is_playing(device, audio));
	audio_device_free(device);
	mu_test(device.mixer.voices.empty());
}

// SDL mixes in its own thread while the game changes everything
TEST_SUITE(test_audio_threads) {
	TEST_NEEDS_THREADS();
	SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
	mu_test(SDL_Init(SDL_INIT_AUDIO));
	AudioDevice device {};
	audio_device_init(&device);
	mu_test(device.stream != nullptr);

	const auto audio = _tone(441, 0.5f, 0.01f), other = _tone(882, 0.5f, 0.02f);
	const auto start = SDL_GetTicks();
	int rounds = 0;
	while (SDL_GetTicks() - start < 500) {
		audio_device_play(device, rounds % 3 ? audio : other, { .is_everywhere = false, .position = {rounds % 100, 0, 0} });
		audio_device_loops_set(device, {AudioLoop { .key = 1u + rounds % 5, .audio = &audio }, AudioLoop { .key = 9, .audio = &other }});
		audio_device_listener_set(device, { .position = {0, 0, rounds % 50} });
		if (rounds % 7 == 0) {
			audio_device_stop(device, audio);
		}
		rounds++;
	}
	mu_test(rounds > 100);

	// the thread is alive: it finishes what is played once
	audio_device_loops_set(device, {});
	bool finished = false;
	for (int i = 0; i < 100 && !finished; i++) {
		SDL_Delay(20);
		finished = !audio_device_is_playing(device, audio) && !audio_device_is_playing(device, other);
	}
	mu_test(finished);
	audio_device_free(device);
}

TEST_SUITE(test_audio_files) {
	const auto audio = audio_buffer_from_wav(fixture_path("sound/engine0.wav"));
	mu_test(std::abs((float) audio.samples.size() / AUDIO_FREQUENCY - 0.1f) < 0.01f);
	LogCounter logs;
	mu_test(audio_buffer_from_wav(fixture_path("sound/no_such_file.wav")).samples.empty());
	mu_test(audio_buffer_from_wav(fixture_path("aircraft/plane.dat")).samples.empty()); // isn't a sound
	mu_test(logs.errors == 2);
}

TEST_SUITE(test_audio_original_files) {
	TEST_NEEDS_ASSETS();
	for (const char* name : {"engine9", "prop9", "burner", "gun", "touchdwn", "stallhorn", "notice"}) {
		const auto audio = audio_buffer_from_wav(assets_path(mu::str_format("sound/{}.wav", name)));
		double sum = 0;
		for (const float s : audio.samples) {
			sum += s * s;
		}
		mu_test(audio.samples.size() > 1000);
		mu_test(std::abs(std::sqrt(sum / audio.samples.size()) - AUDIO_LOUDNESS) < 0.01f);
	}
	mu_test(audio_buffer_from_wav(assets_path("sound/silence.wav")).samples[100] == 0);
}
