#pragma once

#include <mu/utils.h>

struct World;

// What the number keys do as long as it's open, see Events::menu_digit. The menus of receivers, autopilot, radio, sub window and quick
// configuration share these keys and the place on the picture, so only one is open at a time: who opens one calls menus_close() before.
struct Menu {
	mu::Str title;
	mu::Vec<mu::Str> rows; // "1 CIRCLE", empty if it's closed
};

// the open one, without a player there is none
Menu menu_shown(const World& world);

// false -> the key does what it does otherwise
bool menu_takes_digit(const World& world, int digit);

void menus_close(World& world);
