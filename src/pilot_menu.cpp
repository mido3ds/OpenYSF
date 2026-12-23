#include "world.h"

#include <algorithm>

constexpr struct { PilotTask task; const char* name; } AUTOPILOT_ROWS[] = {
	{PilotTask::CIRCLE,   "CIRCLE"},
	{PilotTask::STRAIGHT, "STRAIGHT & LEVEL"},
	{PilotTask::LAND,     "LANDING"},
	{PilotTask::HEADING,  "FLY HEADING BUG"},
	{PilotTask::NONE,     "EXIT AUTOPILOT"},
};

constexpr struct { PilotTask task; const char* name; } RADIO_ROWS[] = {
	{PilotTask::DOGFIGHT,      "BREAK AND ATTACK"},
	{PilotTask::GROUND_ATTACK, "ATTACK GROUND TARGET"},
	{PilotTask::COVER,         "COVER ME"},
	{PilotTask::FORMATION,     "FORM ON MY WING"},
	{PilotTask::LAND,          "RETURN TO BASE"},
	{PilotTask::CIRCLE,        "STAY IN HOLDING PATTERN"},
};

constexpr int RECEIVERS_MAX = 8; // at once, 9 shows the next ones

using Page = PilotMenu::Page;

glm::vec3 pilot_formation_place(int index) {
	constexpr float SIDE = 45, BEHIND = 45, BELOW = 5;
	const float step = (float) (index / 2 + 1);
	return {index % 2 == 0 ? step * SIDE : -step * SIDE, step * BELOW, -step * BEHIND};
}

glm::vec3 pilot_formation_place_free(const World& world, ObjectId wingman, ObjectId leader) {
	const auto is_taken = [&](const glm::vec3& place) {
		constexpr float NEAR = 20;
		return std::any_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const Aircraft& other) {
			const auto& order = other.pilot.order;
			return other.id != wingman && order.target == leader && !other.damage.destroyed
				&& (order.task == PilotTask::COVER || order.task == PilotTask::FORMATION) && glm::distance(order.position, place) < NEAR;
		});
	};
	if (const int index = world_find_aircraft(world, wingman); index != -1) {
		const auto& order = world.aircrafts[index].pilot.order;
		if (order.target == leader && (order.task == PilotTask::COVER || order.task == PilotTask::FORMATION) && !is_taken(order.position)) {
			return order.position;
		}
	}
	int i = 0;
	while (is_taken(pilot_formation_place(i))) {
		i++;
	}
	return pilot_formation_place(i);
}

// where it is too, because wingmen often have the same type
static mu::Str _receiver_name(const Aircraft& player, const Aircraft& other) {
	const auto way = other.translation - player.translation;
	const float angle = angle_between(heading_of(aircraft_angles(player).front), heading_of(way));
	const int hour = mod((int) std::lround(angle / (RADIANS_MAX / 12)), 12);
	return mu::str_tmpf("{}{}{} {} O'CLOCK {:.1f}NM", other.aircraft_template.short_name, other.tag.empty() ? "" : " ", other.tag,
		hour ? hour : 12, glm::length(way) / NAUTICAL_MILE);
}

static mu::Vec<int> _receivers(const World& world, int player) {
	mu::Vec<int> all;
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		const auto& other = world.aircrafts[i];
		if (i != player && !other.is_remote && other.iff == world.aircrafts[player].iff && !other.pilot.ignores_radio && pilot_why_not(world, other, PilotTask::NONE).empty()) {
			all.push_back(i);
		}
	}
	return all;
}

Menu pilot_menu(const World& world) {
	const auto& self = world.pilot_menu;
	const int player = player_index(world);
	Menu menu;
	if (self.page == Page::CLOSED || player == -1) {
		return menu;
	}
	const auto add = [&menu](mu::StrView row) {
		menu.rows.push_back(mu::str_format("{} {}", menu.rows.size() + 1, row));
	};
	if (self.page == Page::AUTOPILOT) {
		menu.title = "AUTOPILOT";
		for (const auto& row : AUTOPILOT_ROWS) {
			add(row.name);
		}
	} else if (self.page == Page::RADIO) {
		menu.title = "RADIO: TO";
		const auto all = _receivers(world, player);
		for (int i = self.first; i < std::min((int) all.size(), self.first + RECEIVERS_MAX); i++) {
			add(_receiver_name(world.aircrafts[player], world.aircrafts[all[i]]));
		}
		if ((int) all.size() > RECEIVERS_MAX) {
			menu.rows.push_back("9 MORE");
		}
		if (all.empty()) {
			menu.rows.push_back("NOBODY");
		}
	} else {
		const int index = world_find_aircraft(world, self.receiver);
		menu.title = mu::str_format("RADIO: {}", index == -1 ? "NOBODY" : _receiver_name(world.aircrafts[player], world.aircrafts[index]));
		for (const auto& row : RADIO_ROWS) {
			add(row.name);
		}
	}
	return menu;
}

static void _choose_autopilot(World& world, Aircraft& self, PilotTask task, mu::StrView name) {
	if (task == PilotTask::NONE) {
		pilot_disengage(self);
		message_show(world, "AUTOPILOT OFF");
		return;
	}
	auto why_not = pilot_why_not(world, self, task);
	if (why_not.empty() && aircraft_on_ground(self)) {
		why_not = "on the ground";
	}
	if (!why_not.empty()) {
		message_show(world, mu::str_tmpf("AUTOPILOT: {}", why_not));
		return;
	}
	pilot_command(self, {.task = task, .follows_heading_bug = task == PilotTask::HEADING});
	message_show(world, mu::str_tmpf("AUTOPILOT: {}", name));
}

static bool _is_enemy(const World& world, const Aircraft& self, ObjectId target, bool on_ground) {
	const int index = on_ground ? world_find_ground_obj(world, target) : world_find_aircraft(world, target);
	return index != -1 && (on_ground ? world.ground_objs[index].spawn.iff : world.aircrafts[index].iff) != self.iff;
}

static void _choose_command(World& world, const Aircraft& self, PilotTask task, mu::StrView name) {
	const int index = world_find_aircraft(world, world.pilot_menu.receiver);
	if (index == -1 || world.aircrafts[index].damage.destroyed) {
		message_show(world, "NO ANSWER");
		return;
	}
	auto& other = world.aircrafts[index];
	if (Runway runway; task == PilotTask::LAND && !pilot_find_base(world, other, false, runway)) {
		message_show(world, mu::str_tmpf("{}: NO BASE HERE", _receiver_name(self, other)));
		return; // it goes on with what it does
	}
	PilotOrder order { .task = task };
	if (task == PilotTask::COVER || task == PilotTask::FORMATION) {
		order.target = self.id;
		order.position = pilot_formation_place_free(world, other.id, self.id);
	} else if ((task == PilotTask::DOGFIGHT || task == PilotTask::GROUND_ATTACK)
		&& _is_enemy(world, self, self.weapons.locked_target, task == PilotTask::GROUND_ATTACK)) {
		order.target = self.weapons.locked_target; // the one that the player looks at
	}
	pilot_command(other, order);
	other.pilot.returns_to_base = task != PilotTask::FORMATION && task != PilotTask::COVER;
	message_show(world, mu::str_tmpf("{}: {}", _receiver_name(self, other), name));
}

namespace sys {

	void pilot_menu_update(World& world) {
		DEF_SYSTEM

		auto& self = world.pilot_menu;
		const auto& events = world.events;
		const int player = player_index(world);
		if (player == -1 || world.aircrafts[player].damage.destroyed) {
			self.page = Page::CLOSED;
			return;
		}
		if (events.autopilot_menu) {
			const auto page = self.page == Page::AUTOPILOT ? Page::CLOSED : Page::AUTOPILOT;
			menus_close(world);
			self.page = page;
		}
		if (events.radio_menu) {
			const auto page = self.page == Page::RADIO || self.page == Page::RADIO_COMMAND ? Page::CLOSED : Page::RADIO;
			menus_close(world);
			self.page = page;
			self.first = 0;
		}
		if (self.page == Page::CLOSED || !events.menu_digit) {
			return;
		}
		const int row = *events.menu_digit - 1; // 0 is no row

		switch (self.page) {
		case Page::CLOSED:
			break;
		case Page::AUTOPILOT:
			if (row >= 0 && row < (int) std::size(AUTOPILOT_ROWS)) {
				self.page = Page::CLOSED;
				_choose_autopilot(world, world.aircrafts[player], AUTOPILOT_ROWS[row].task, AUTOPILOT_ROWS[row].name);
			}
			break;
		case Page::RADIO: {
			const auto all = _receivers(world, player);
			if (row == RECEIVERS_MAX) {
				self.first = self.first + RECEIVERS_MAX < (int) all.size() ? self.first + RECEIVERS_MAX : 0;
			} else if (row >= 0 && self.first + row < (int) all.size()) {
				self.receiver = world.aircrafts[all[self.first + row]].id;
				self.page = Page::RADIO_COMMAND;
			}
			break;
		}
		case Page::RADIO_COMMAND:
			if (row >= 0 && row < (int) std::size(RADIO_ROWS)) {
				self.page = Page::CLOSED;
				_choose_command(world, world.aircrafts[player], RADIO_ROWS[row].task, RADIO_ROWS[row].name);
			}
			break;
		}
	}

} // namespace sys
