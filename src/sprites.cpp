// The pictures of smoke, fire and clouds, see SPRITE_* in canvas.h

#include <filesystem>

#include <SDL.h>
#include <SDL_image.h>

#include "world.h"

// misc/particle_tile.png of YSFLIGHT is a sheet of 8x8 gray pictures: 8 of smoke in the last row, and 5 of fire in the fifth
constexpr int SHEET_TILES = 8, SHEET_SMOKE_ROW = 7, SHEET_FIRE_ROW = 4;

static float _hash(int x, int y, int seed) {
	uint32_t h = x * 374761393u + y * 668265263u + seed * 2147483647u;
	h = (h ^ (h >> 13)) * 1274126177u;
	return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

// smooth random numbers from 0 to 1. It repeats after `period`
static float _noise(float x, float y, int seed, int period) {
	const int x0 = std::floor(x), y0 = std::floor(y);
	float fx = x - x0, fy = y - y0;
	fx *= fx * (3 - 2 * fx);
	fy *= fy * (3 - 2 * fy);
	const auto at = [&](int dx, int dy) { return _hash(mod(x0 + dx, period), mod(y0 + dy, period), seed); };
	return glm::mix(glm::mix(at(0, 0), at(1, 0), fx), glm::mix(at(0, 1), at(1, 1), fx), fy);
}

// x and y go from 0 to 1
static float _fractal_noise(float x, float y, int seed) {
	float sum = 0, weight = 0.5f;
	for (int period = 4; period <= 32; period *= 2) {
		sum += weight * _noise(x * period, y * period, seed, period);
		weight /= 2;
	}
	return sum / 0.9375f;
}

// 1 in the middle of a picture and 0 at its rim. x and y go from 0 to 1
static float _soft_disc(float x, float y) {
	return clamp((1 - 2 * glm::length(glm::vec2(x, y) - 0.5f)) * 3, 0.0f, 1.0f);
}

static float _picture_at(int picture, float x, float y) {
	const float r = 2 * glm::length(glm::vec2(x, y) - 0.5f);
	const float edge = clamp((1 - r) * 4, 0.0f, 1.0f);
	if (picture == SPRITE_GLOW) {
		return std::pow(std::max(1 - r, 0.0f), 2.0f);
	}
	if (picture == SPRITE_TRAIL) {
		const float across = 2 * x - 1;
		return std::pow(1 - across * across, 1.5f) * (0.7f + 0.3f * _fractal_noise(x, y, picture));
	}
	if (picture >= SPRITE_FIRE) {
		return edge * (0.35f + 0.65f * _fractal_noise(x, y, picture));
	}
	return edge * clamp((1 - r) * 1.6f + (_fractal_noise(x, y, picture) - 0.5f) * 2.0f, 0.0f, 1.0f);
}

// null if the user has no such file
static SDL_Surface* _sheet_load() {
	const auto path = assets_path("misc/particle_tile.png");
	std::error_code err;
	if (!std::filesystem::is_regular_file(path.c_str(), err)) {
		return nullptr;
	}
	SDL_Surface* file = IMG_Load(path.c_str());
	SDL_Surface* self = file ? SDL_ConvertSurfaceFormat(file, SDL_PIXELFORMAT_RGBA32, 0) : nullptr;
	SDL_FreeSurface(file);
	if (self == nullptr || self->w < SHEET_TILES || self->h < SHEET_TILES) {
		mu::log_warning("ignore '{}', it has no pictures of smoke: {}", path, SDL_GetError());
		SDL_FreeSurface(self);
		return nullptr;
	}
	return self;
}

GLuint sprites_texture_new() {
	auto sheet = _sheet_load();
	mu_defer(SDL_FreeSurface(sheet));
	const int size = sheet ? 128 : 64; // made up ones are blurry, and take time

	mu::Vec<uint8_t> pixels(size * size * SPRITE_COUNT, 0, mu::memory::tmp());
	const auto draw = [&](int picture, bool from_sheet) {
		int brightest = 0;
		for (int y = 0; y < size; y++) {
			for (int x = 0; x < size; x++) {
				auto& out = pixels[(picture * size + y) * size + x];
				if (from_sheet) {
					const bool is_fire = picture >= SPRITE_FIRE;
					const int column = is_fire ? picture - SPRITE_FIRE : picture, row = is_fire ? SHEET_FIRE_ROW : SHEET_SMOKE_ROW;
					const int sheet_x = (column * size + x) * sheet->w / (SHEET_TILES * size);
					const int sheet_y = (row * size + y) * sheet->h / (SHEET_TILES * size);
					out = ((const uint8_t*) sheet->pixels)[sheet_y * sheet->pitch + sheet_x * 4];
					if (is_fire) {
						out *= _soft_disc((x + 0.5f) / size, (y + 0.5f) / size); // they are balls, and flames have no outline
					}
				} else {
					out = 255 * _picture_at(picture, (x + 0.5f) / size, (y + 0.5f) / size);
				}
				brightest = std::max(brightest, (int) out);
			}
		}
		return brightest > 0;
	};
	for (int picture = 0; picture < SPRITE_COUNT; picture++) {
		// some decoders read what is missing in a damaged file as black, and nobody would see the smoke
		if (!(sheet && picture < SPRITE_GLOW) || !draw(picture, true)) {
			draw(picture, false);
		}
	}

	GLuint self;
	glGenTextures(1, &self);
	glBindTexture(GL_TEXTURE_2D_ARRAY, self);
	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, size, size, SPRITE_COUNT, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
	glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT); // of SPRITE_TRAIL, the others have black edges
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
	return self;
}
