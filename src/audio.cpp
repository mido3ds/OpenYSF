#include "world.h"

// silent if the file is missing or malformed
AudioBuffer audio_buffer_from_wav(mu::StrView filename) {
	AudioBuffer self { .file_path = mu::Str(filename) };
	SDL_AudioSpec spec {};
	if (SDL_LoadWAV(self.file_path.c_str(), &spec, &self.data, &self.len) == nullptr) {
		mu::log_error("failed to open wave file '{}', err: {}", filename, SDL_GetError());
		return self;
	}

	// convert
	SDL_AudioCVT cvt;
	int err = SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_FORMAT, AUDIO_CHANNELS, AUDIO_FREQUENCY);
	if (err >= 0 && cvt.needed) {
		cvt.len = self.len;
		cvt.buf = (Uint8*) SDL_malloc((size_t) cvt.len * cvt.len_mult);
		SDL_memcpy(cvt.buf, self.data, cvt.len);
		err = SDL_ConvertAudio(&cvt);

		SDL_FreeWAV(self.data);
		self.data = cvt.buf;
		self.len = cvt.len_cvt;
	}
	if (err < 0) {
		mu::log_error("failed to convert audio '{}', err: {}", filename, SDL_GetError());
		self.len = 0;
	}

	return self;
}

void audio_buffer_free(AudioBuffer& self) {
	SDL_FreeWAV(self.data);
}

void audio_device_init(AudioDevice* self) {
	const SDL_AudioSpec spec {
		.freq = AUDIO_FREQUENCY,
		.format = AUDIO_FORMAT,
		.channels = AUDIO_CHANNELS,
		.samples = AUDIO_STREAM_SIZE,
		.callback = [](void* userdata, uint8_t* stream, int stream_len_int) {
			auto dev = (AudioDevice*) userdata;
			const uint32_t stream_len = stream_len_int;
			const uint32_t num_u16 = stream_len / sizeof(uint16_t);

			float accum[1024];
			mu_assert(num_u16 <= 1024);
			for (uint32_t i = 0; i < num_u16; i++)
				accum[i] = 0.0f;

			// one-shot playbacks
			for (auto& playback : dev->playbacks) {
				mu_assert(playback.pos < playback.audio->len);

				uint32_t to_mix = min_u32(stream_len, playback.audio->len - playback.pos);
				uint32_t num = to_mix / sizeof(uint16_t);
				float gain = glm::clamp(playback.gain, 0.0f, 1.0f);
				uint16_t* src = (uint16_t*)(playback.audio->data + playback.pos);
				for (uint32_t i = 0; i < num; i++) {
					float f = ((int)src[i] - 32767) / 32767.0f;
					accum[i] += f * gain;
				}
				playback.pos += to_mix;
			}
			for (int i = dev->playbacks.size()-1; i >= 0; i--) {
				mu_assert(dev->playbacks[i].pos <= dev->playbacks[i].audio->len);
				if (dev->playbacks[i].pos == dev->playbacks[i].audio->len)
					mu::vec_remove_unordered(dev->playbacks, i);
			}

			// looped playbacks
			for (auto& playback : dev->looped_playbacks) {
				mu_assert(playback.pos < playback.audio->len);

				float gain = glm::clamp(playback.gain, 0.0f, 1.0f);
				uint32_t stream_byte_pos = 0;
				while (stream_byte_pos < stream_len) {
					uint32_t to_mix = min_u32(stream_len - stream_byte_pos, playback.audio->len - playback.pos);
					uint32_t num = to_mix / sizeof(uint16_t);
					uint32_t accum_idx = stream_byte_pos / sizeof(uint16_t);
					uint16_t* src = (uint16_t*)(playback.audio->data + playback.pos);
					for (uint32_t i = 0; i < num; i++) {
						float f = ((int)src[i] - 32767) / 32767.0f;
						accum[accum_idx + i] += f * gain;
					}
					stream_byte_pos += to_mix;
					playback.pos += to_mix;
					playback.pos %= playback.audio->len;
				}
			}

			// convert float accum back to U16
			for (uint32_t i = 0; i < num_u16; i++) {
				float s = glm::clamp(accum[i], -1.0f, 1.0f);
				((uint16_t*)stream)[i] = (uint16_t)((int)(s * 32767.0f) + 32767);
			}
		},
		.userdata = self,
	};

	self->id = SDL_OpenAudioDevice(nullptr, false, &spec, nullptr, 0);
	if (self->id == 0) {
		mu::log_warning("no sound, failed to open the audio device: {}", SDL_GetError());
		return;
	}

	self->playbacks.reserve(32);
	self->looped_playbacks.reserve(32);

	// unpause
	SDL_PauseAudioDevice(self->id, false);
}

void audio_device_free(AudioDevice& self) {
	SDL_PauseAudioDevice(self.id, true);
#ifndef OS_MACOS
	// macOS: SDL_CloseAudioDevice blocks on CoreAudio AudioUnitUninitialize (many ms).
	// SDL_Quit also triggers the same slow teardown, so both slow.
	// Guarding both so the coreaudio close happens only in SDL_Quit (and even that
	// is skipped — see sdl_free). On macOS we just pause and let the process exit;
	// CoreAudio handles cleanup at process death without the long wait.
	SDL_CloseAudioDevice(self.id);
#endif
}

void audio_device_play(AudioDevice& self, const AudioBuffer& audio) {
	if (audio.len == 0 || self.id == 0) {
		return;
	}
	SDL_LockAudioDevice(self.id);
	self.playbacks.push_back(AudioPlayback { .audio = &audio });
    SDL_UnlockAudioDevice(self.id);
}

uint64_t audio_device_play_looped(AudioDevice& self, const AudioBuffer& audio) {
	if (audio.len == 0 || self.id == 0) {
		return 0;
	}
	SDL_LockAudioDevice(self.id);
	uint64_t id = self.next_playback_id++;
	self.looped_playbacks.push_back(AudioPlayback{&audio, 0, 1.0f, id});
	SDL_UnlockAudioDevice(self.id);
	return id;
}

void audio_device_set_gain(AudioDevice& self, uint64_t playback_id, float gain) {
	SDL_LockAudioDevice(self.id);
	for (auto& pb : self.looped_playbacks) {
		if (pb.id == playback_id) {
			pb.gain = gain;
			break;
		}
	}
	SDL_UnlockAudioDevice(self.id);
}

void audio_device_stop_by_id(AudioDevice& self, uint64_t playback_id) {
	SDL_LockAudioDevice(self.id);
	for (int i = self.looped_playbacks.size() - 1; i >= 0; i--) {
		if (self.looped_playbacks[i].id == playback_id) {
			mu::vec_remove_unordered(self.looped_playbacks, i);
			break;
		}
	}
	SDL_UnlockAudioDevice(self.id);
}

bool audio_device_is_playing(const AudioDevice& self, const AudioBuffer& audio) {
	SDL_LockAudioDevice(self.id);
	mu_defer(SDL_UnlockAudioDevice(self.id));

	for (const auto& playback : self.playbacks) {
		if (playback.audio == &audio) {
			return true;
		}
	}
	for (const auto& playback : self.looped_playbacks) {
		if (playback.audio == &audio) {
			return true;
		}
	}
	return false;
}

void audio_device_stop(AudioDevice& self, const AudioBuffer& audio) {
    SDL_LockAudioDevice(self.id);
	mu_defer(SDL_UnlockAudioDevice(self.id));

	for (size_t i = 0; i < self.playbacks.size(); i++) {
		if (self.playbacks[i].audio == &audio) {
			self.playbacks.erase(self.playbacks.begin()+i);
			return;
		}
	}

	for (size_t i = 0; i < self.looped_playbacks.size(); i++) {
		if (self.looped_playbacks[i].audio == &audio) {
			self.looped_playbacks.erase(self.looped_playbacks.begin()+i);
			return;
		}
	}

	mu::log_warning("didn't find audio '{}' to stop", mu::file_get_base_name(audio.file_path));
}

namespace sys {

	void audio_init(World& world) {
		DEF_SYSTEM

		audio_device_init(&world.audio_device);

		// load audio buffers
		auto file_paths = mu::dir_list_files_with(assets_path("sound"), [](const auto& s) { return s.ends_with(".wav"); });
		for (const auto& file_path : file_paths) {
			auto base = mu::file_get_base_name(file_path);
			base.remove_suffix(mu::StrView(".wav").length());

			world.audio_buffers[mu::Str(base)] = audio_buffer_from_wav(file_path);
		}
	}

	void audio_free(World& world) {
		DEF_SYSTEM

		// the callback must not see the buffers after they are freed
		SDL_PauseAudioDevice(world.audio_device.id, true);
		SDL_LockAudioDevice(world.audio_device.id);
		world.audio_device.playbacks.clear();
		world.audio_device.looped_playbacks.clear();
		SDL_UnlockAudioDevice(world.audio_device.id);

		for (auto& [_, buf] : world.audio_buffers) {
			audio_buffer_free(buf);
		}

		audio_device_free(world.audio_device);
#ifdef OS_MACOS
		// audio_device_free leaves it open, but only one can be open, and tests start many games in one process
		if (world.headless) {
			SDL_CloseAudioDevice(world.audio_device.id);
		}
#endif
	}

} // namespace sys
