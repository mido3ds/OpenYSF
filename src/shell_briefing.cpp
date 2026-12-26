#include "world.h"

#include <algorithm>

#include "imgui.h"

#include "field.h"
#include "shell.h"

// The page before a mission: what hook_mission_briefing() says, and the picture of the file.

constexpr int PICTURE_SIZE = 512; // pixels. What is bigger gets smaller, the biggest one of YSFLIGHT has 402

// Files come from others, and one of some bytes can claim to have gigabytes of pixels. Also true if it's no picture at all.
static bool _is_too_big(const mu::Vec<uint8_t>& png) {
	constexpr uint32_t SIDE_MAX = 4096;
	uint32_t size[2]; // at the beginning of each .png file
	if (png.size() < 16 + sizeof(size)) {
		return true;
	}
	memcpy(size, png.data() + 16, sizeof(size));
	return std::max(SDL_Swap32BE(size[0]), SDL_Swap32BE(size[1])) > SIDE_MAX;
}

// Returns how much of ShellBriefing::texture it takes, 0..1, or nothing if it can't be read.
static glm::vec2 _picture_load(ShellBriefing& self) {
	const auto png = base64_decode(self.data.picture, mu::memory::tmp());
	auto* loaded = _is_too_big(png) ? nullptr : SDL_LoadPNG_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
	mu_defer(SDL_DestroySurface(loaded)); // also if it's null
	if (loaded == nullptr) {
		mu::log_warning("the picture of '{}' is too big or can't be read: {}", self.data.title, SDL_GetError());
		return {};
	}
	ui_picture_make(self.texture, PICTURE_SIZE, PICTURE_SIZE);
	auto* target = SDL_CreateSurfaceFrom(PICTURE_SIZE, PICTURE_SIZE, SDL_PIXELFORMAT_RGBA32, self.texture->GetPixels(), self.texture->GetPitch());
	mu_defer(SDL_DestroySurface(target));
	const float fits = std::min(1.0f, PICTURE_SIZE / (float) std::max(loaded->w, loaded->h));
	const SDL_Rect place { .w = std::max((int) (loaded->w * fits), 1), .h = std::max((int) (loaded->h * fits), 1) };
	SDL_ClearSurface(target, 0, 0, 0, 0);
	SDL_SetSurfaceBlendMode(loaded, SDL_BLENDMODE_NONE);
	if (!SDL_BlitSurfaceScaled(loaded, nullptr, target, &place, SDL_SCALEMODE_LINEAR)) {
		mu::log_warning("the picture of '{}' can't be shown: {}", self.data.title, SDL_GetError());
		return {};
	}
	ui_picture_changed(*self.texture);
	return {place.w / (float) PICTURE_SIZE, place.h / (float) PICTURE_SIZE};
}

void shell_draw_briefing(World& world) {
	auto& shell = world.shell;
	auto& ui = shell.ui;
	auto& self = shell.briefing;
	const auto& data = self.data;
	ui_scroll_by_arrows(ui);
	if (const auto& error = data.why_not.empty() ? shell.error : data.why_not; !error.empty()) {
		ui_note(ui, error, true);
	}
	if (!data.text.empty()) {
		ui_paragraph(ui, "Briefing", data.text);
		ui_gap(ui);
	}
	ui_label(ui, "Your task", data.goals);
	ui_gap(ui);
	for (const auto& fact : data.facts) {
		ui_label(ui, fact.label, fact.value);
	}
	if (!data.picture.empty()) {
		if (!self.picture_is_loaded) {
			self.picture_is_loaded = true;
			self.picture_part = _picture_load(self);
		}
		if (self.picture_part.x > 0) {
			ui_gap(ui);
			ui_picture(ui, *self.texture, self.picture_part);
		}
	}

	ui_footer(ui);
	if (ui_button(ui, "Back", true, 160)) {
		shell_back(world);
	}
	ui_same_line(ui);
	if (ui_button(ui, "Fly", data.why_not.empty(), 160)) {
		shell.request = ShellRequest::OPEN;
	}
	if (data.why_not.empty()) {
		ui_default_focus();
	}
}
