#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "damage.h"
#include "menu.h"

struct World;

// What the player says to the autopilot and to other pilots, by number keys. See Events::menu_digit
struct PilotMenu {
	enum class Page {
		CLOSED,
		AUTOPILOT,
		RADIO,         // to whom
		RADIO_COMMAND, // what
	} page;
	ObjectId receiver;     // of RADIO_COMMAND
	int first;             // of the rows of RADIO, there may be more than fit
};

Menu pilot_menu(const World& world);

// where wingmen fly, metres to the right, down and in front of the leader. index: 0 for the first wingman
glm::vec3 pilot_formation_place(int index);

// the one that this aircraft has already, or the first one that no other wingman of the leader has
glm::vec3 pilot_formation_place_free(const World& world, ObjectId wingman, ObjectId leader);
