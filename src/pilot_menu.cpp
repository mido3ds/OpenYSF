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

PilotMenuText pilot_menu_text(const World& world) {
	const auto& self = world.pilot_menu;
	const int player = player_index(world);
	PilotMenuText text;
	if (self.page == Page::CLOSED || player == -1) {
		return text;
	}
	const auto add = [&text](mu::StrView row) {
		text.rows.push_back(mu::str_format("{} {}", text.rows.size() + 1, row));
	};
	if (self.page == Page::AUTOPILOT) {
		text.title = "AUTOPILOT";
		for (const auto& row : AUTOPILOT_ROWS) {
			add(row.name);
		}
	} else if (self.page == Page::RADIO) {
		text.title = "RADIO: TO";
		const auto all = _receivers(world, player);
		for (int i = self.first; i < std::min((int) all.size(), self.first + RECEIVERS_MAX); i++) {
			const auto& other = world.aircrafts[all[i]];
			add(mu::str_tmpf("{} {}", other.aircraft_template.short_name, other.tag));
		}
		if ((int) all.size() > RECEIVERS_MAX) {
			text.rows.push_back("9 MORE");
		}
		if (all.empty()) {
			text.rows.push_back("NOBODY");
		}
	} else {
		const int index = world_find_aircraft(world, self.receiver);
		text.title = mu::str_format("RADIO: {}", index == -1 ? "NOBODY" : world.aircrafts[index].aircraft_template.short_name);
		for (const auto& row : RADIO_ROWS) {
			add(row.name);
		}
	}
	return text;
}

static void _say(World& world, mu::StrView message) {
	constexpr double SECONDS = 5;
	world.pilot_menu.message = message;
	world.pilot_menu.message_until = world.sim.time + SECONDS;
}

static void _choose_autopilot(World& world, Aircraft& self, PilotTask task, mu::StrView name) {
	if (task == PilotTask::NONE) {
		pilot_disengage(self);
		_say(world, "AUTOPILOT OFF");
		return;
	}
	auto why_not = pilot_why_not(world, self, task);
	if (why_not.empty() && aircraft_on_ground(self)) {
		why_not = "on the ground";
	}
	if (!why_not.empty()) {
		_say(world, mu::str_tmpf("AUTOPILOT: {}", why_not));
		return;
	}
	// shortcut: the heading of now, because the receivers of the HUD have the heading bug. Take theirs when both are in one branch
	pilot_command(self, {.task = task, .heading = heading_of(aircraft_angles(self).front)});
	_say(world, mu::str_tmpf("AUTOPILOT: {}", name));
}

static bool _is_enemy(const World& world, const Aircraft& self, ObjectId target, bool on_ground) {
	const int index = on_ground ? world_find_ground_obj(world, target) : world_find_aircraft(world, target);
	return index != -1 && (on_ground ? world.ground_objs[index].spawn.iff : world.aircrafts[index].iff) != self.iff;
}

static void _choose_command(World& world, const Aircraft& self, PilotTask task, mu::StrView name) {
	const int index = world_find_aircraft(world, world.pilot_menu.receiver);
	if (index == -1 || world.aircrafts[index].damage.destroyed) {
		_say(world, "NO ANSWER");
		return;
	}
	PilotOrder order { .task = task };
	if (task == PilotTask::COVER || task == PilotTask::FORMATION) {
		order.target = self.id;
		int others = 0;
		for (const auto& other : world.aircrafts) {
			others += other.id != world.aircrafts[index].id && other.pilot.order.target == self.id && !other.damage.destroyed
				&& (other.pilot.order.task == PilotTask::COVER || other.pilot.order.task == PilotTask::FORMATION);
		}
		order.position = pilot_formation_place(others);
	} else if ((task == PilotTask::DOGFIGHT || task == PilotTask::GROUND_ATTACK)
		&& _is_enemy(world, self, self.weapons.locked_target, task == PilotTask::GROUND_ATTACK)) {
		order.target = self.weapons.locked_target; // the one that the player looks at
	}
	auto& other = world.aircrafts[index];
	pilot_command(other, order);
	other.pilot.returns_to_base = task != PilotTask::FORMATION && task != PilotTask::COVER;
	_say(world, mu::str_tmpf("{}: {}", other.aircraft_template.short_name, name));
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
			self.page = self.page == Page::AUTOPILOT ? Page::CLOSED : Page::AUTOPILOT;
		}
		if (events.radio_menu) {
			self.page = self.page == Page::RADIO || self.page == Page::RADIO_COMMAND ? Page::CLOSED : Page::RADIO;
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

	void pilot_menu_prepare_render(World& world) {
		DEF_SYSTEM

		constexpr float LEFT = 0.6f, TOP = 0.89f, ROW = 0.04f, SCALE = 0.35f;
		const auto add = [&world](mu::StrView text, glm::vec2 p) {
			canvas_add(world.canvas, canvas::hud::Text {
				.text = mu::Str(text, mu::memory::tmp()), .p = p, .scale = SCALE, .color = {0.4f, 1, 0.4f, 1},
			});
		};
		const auto text = pilot_menu_text(world);
		float y = TOP;
		if (!text.rows.empty()) {
			add(text.title, {LEFT, y});
			for (const auto& row : text.rows) {
				add(row, {LEFT, y -= ROW});
			}
		}
		if (world.sim.time < world.pilot_menu.message_until) {
			add(world.pilot_menu.message, {LEFT, TOP + 1.5f * ROW});
		}
	}

} // namespace sys
