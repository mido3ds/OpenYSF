#include "world.h"

// what a number key of the menu presses for the camera of the sub window, more than once goes to the next place as it does
// for the big picture
struct SubWindowItem {
	const char* label;
	bool Events::* event;
};

// shortcut: the manual only says that the menu exists and not what is in it. Compare to YSFLIGHT when somebody misses something
static const SubWindowItem ITEMS[] = { // from 1 on, 0 closes the window
	{"COCKPIT",                        &Events::cockpit_cycle},
	{"OUTSIDE",                        &Events::outside_cycle},
	{"FROM COMPUTER AIRPLANE",         &Events::computer_cycle},
	{"MISSILE",                        &Events::weapon_view},
	{"CONTROL TOWER / ILS",            &Events::tower_cycle},
	{"NEXT VIEW-TARGET",               &Events::view_target_cycle},
};

bool sub_window_is_shown(const World& world) {
	return world.sub_window.is_open && world.camera.aircraft != nullptr;
}

bool sub_window_menu_key(World& world, SDL_Keycode key) {
	auto& self = world.sub_window;
	if (!self.menu_is_open) {
		return false;
	}
	const int number = key >= SDLK_0 && key <= SDLK_9 ? key - SDLK_0
		: key == SDLK_KP_0 ? 0 : key >= SDLK_KP_1 && key <= SDLK_KP_9 ? key - SDLK_KP_1 + 1 : -1;
	if (number == 0) {
		self = {};
	} else if (number >= 1 && number <= (int) std::size(ITEMS)) {
		self.is_open = true;
		self.menu_is_open = false;
		self.events.*ITEMS[number - 1].event = true;
	} else if (key == SDLK_ESCAPE) {
		self.menu_is_open = false;
	} else {
		return number != -1; // others mustn't choose weapons as long as it's open
	}
	return true;
}

namespace sys {

	void sub_window_prepare_render(World& world) {
		DEF_SYSTEM

		if (!world.sub_window.menu_is_open) {
			return;
		}
		glm::vec2 p {0.02f, 0.60f};
		const auto add_line = [&](mu::StrView text) {
			canvas_add(world.canvas, canvas::hud::Text {
				.text = mu::Str(text, mu::memory::tmp()),
				.p = p,
				.scale = 0.4f,
				.color = {1, 1, 0, 1},
			});
			p.y -= 0.04f;
		};
		add_line("SUB-WINDOW");
		for (int i = 0; i < (int) std::size(ITEMS); i++) {
			add_line(mu::str_tmpf("{} {}", i + 1, ITEMS[i].label));
		}
		add_line("0 CLOSE");
	}

} // namespace sys
