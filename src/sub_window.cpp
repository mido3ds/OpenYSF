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

Menu sub_window_menu() {
	Menu menu { .title = "SUB-WINDOW" };
	for (int i = 0; i < (int) std::size(ITEMS); i++) {
		menu.rows.push_back(mu::str_format("{} {}", i + 1, ITEMS[i].label));
	}
	menu.rows.push_back("0 CLOSE");
	return menu;
}

void sub_window_menu_choose(World& world) {
	auto& self = world.sub_window;
	if (!self.menu_is_open || !world.events.menu_digit) {
		return;
	}
	const int digit = *world.events.menu_digit;
	world.events.menu_digit.reset();
	if (digit == 0) {
		self = {};
	} else if (digit <= (int) std::size(ITEMS)) {
		self.is_open = true;
		self.menu_is_open = false;
		self.events.*ITEMS[digit - 1].event = true;
		self.events.cycle_backward = world.events.cycle_backward;
	}
}
