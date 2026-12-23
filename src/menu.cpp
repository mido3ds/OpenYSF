#include "menu.h"

#include "world.h"

Menu menu_shown(const World& world) {
	if (player_index(world) == -1) {
		return {};
	}
	if (world.sub_window.menu_is_open) {
		return sub_window_menu();
	}
	return world.instruments.menu_is_open ? nav_menu(world) : pilot_menu(world);
}

bool menu_takes_digit(const World& world, int digit) {
	if (menu_shown(world).rows.empty()) {
		return false;
	}
	// 7 and 8 turn the OBS also while the stations are shown
	return !world.instruments.menu_is_open || digit <= NAV_MENU_ROWS || digit == 9;
}

void menus_close(World& world) {
	world.sub_window.menu_is_open = false;
	world.instruments.menu_is_open = false;
	world.pilot_menu.page = PilotMenu::Page::CLOSED;
}
