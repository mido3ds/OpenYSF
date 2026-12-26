#include "world.h"

#include <algorithm>
#include <optional>

#include "imgui.h"
#include "radar.h"
#include "shell.h"

// The field from above: where one is and can land, or before a flight where one can begin.

// 0 -> water, else the higher the greater
static int _height_band(const GroundSurface& ground) {
	constexpr float METRES[] {60, 200, 450, 900, 1600, 2600}; // where the next one begins
	if (ground.area == AreaKind::WATER) {
		return 0;
	}
	return 1 + (std::upper_bound(std::begin(METRES), std::end(METRES), -ground.y) - std::begin(METRES));
}

// A cell costs some microseconds, so that takes some frames. metres and cells: see UiMap
static void _draw_ground(UiMap& self, const Scenery& scenery) {
	constexpr int CELLS_PER_FRAME = 2000;
	constexpr ImU32 COLORS[] { // as on paper: green, brown, white
		IM_COL32(28, 62, 98, 255), IM_COL32(62, 92, 54, 255), IM_COL32(92, 110, 62, 255), IM_COL32(122, 120, 72, 255),
		IM_COL32(132, 108, 74, 255), IM_COL32(126, 96, 74, 255), IM_COL32(150, 134, 122, 255), IM_COL32(220, 220, 222, 255),
	};
	const int count = self.cells.x * self.cells.y;
	for (int i = 0; i < CELLS_PER_FRAME && (int) self.colors.size() < count; i++) {
		const int cell = self.colors.size();
		const auto from_middle = glm::vec2{cell % self.cells.x, cell / self.cells.x} + 0.5f - glm::vec2(self.cells) / 2.0f;
		const auto at = self.center + glm::vec2{from_middle.x, -from_middle.y} * self.metres;
		self.colors.push_back(COLORS[_height_band(scenery_surface_at(scenery, at.x, at.y))]);
	}
}

static glm::vec2 _xz(const glm::vec3& v) { return {v.x, v.z}; }

static void _add_runways(UiMap& self, const World& world) {
	const auto add = [&self](const Runway& runway) {
		self.marks.push_back({.at = _xz(runway.touchdown - runway.dir * runway.before), .to = _xz(runway.touchdown + runway.dir * runway.after),
			.color = {1, 1, 1, 1}, .label = runway.name});
	};
	for (const auto& runway : world.airports.runways) {
		add(runway);
	}
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (Runway deck; world.ground_objs[i].visible && runway_on_ground_obj(world, i, deck)) {
			add(deck);
		}
	}
}

// the player, and whom his radar sees
static void _add_aircraft(UiMap& self, const World& world, const glm::vec3& pos, const glm::vec3& front) {
	const auto add = [&self](const glm::vec3& pos, const glm::vec3& front, const glm::vec4& color) {
		self.marks.push_back({.at = _xz(pos), .to = _xz(pos + front), .color = color, .is_arrow = true});
	};
	if (const auto* player = world.camera.aircraft) {
		for (const auto& other : world.aircrafts) {
			if (radar_sees(world, *player, other)) {
				add(other.translation, aircraft_angles(other).front, other.iff == player->iff ? glm::vec4{0.6f, 0.8f, 1, 1} : glm::vec4{1, 0.3f, 0.25f, 1});
			}
		}
	}
	add(pos, front, {1, 0.69f, 0.16f, 1}); // above the others
}

// around all that one can land at or begin from
static void _show_all(UiMap& self, const World& world, const glm::vec2* player) {
	constexpr float MARGIN = 1.15f, WIDTH_MIN = 4000; // m
	glm::vec2 min {INFINITY, INFINITY}, max = -min;
	const auto add = [&](glm::vec2 p) {
		min = glm::min(min, p);
		max = glm::max(max, p);
	};
	for (const auto& mark : self.marks) {
		if (!mark.is_arrow) {
			add(mark.at);
			add(mark.to);
		}
	}
	if (player || self.marks.empty()) {
		add(player ? *player : glm::vec2{});
	}
	self.center = (min + max) / 2.0f;
	const auto size = glm::max(max - min, WIDTH_MIN) * MARGIN / glm::vec2(self.cells);
	self.metres = std::max(size.x, size.y);
}

static void _draw(World& world) {
	auto& self = world.shell;
	auto& ui = self.ui;
	auto& map = self.map;
	const bool is_loaded = self.in_flight || (world.scenery.scenery_template.name == self.setup.scenery && !world.scenery.should_be_loaded);
	const int player = player_index(world), vehicle = vehicle_index(world);

	const mu::Vec<mu::Str> ranges {"All of the field", "100 miles", "25 miles", "5 miles"};
	constexpr float MILES[] {0, 100, 25, 5}; // from the lower to the upper edge
	auto& range = self.map_range[self.in_flight];
	ui_choice(ui, "Show", range, ranges);
	ui_default_focus();

	UiMap next;
	mu::Str nobody;
	auto& chosen = self.in_flight ? nobody : self.setup.player.start;
	std::optional<glm::vec2> middle; // what the user looks for
	bool is_player = false;
	if (self.in_flight && (player != -1 || vehicle != -1)) {
		const auto pos = player != -1 ? world.aircrafts[player].translation : world.ground_objs[vehicle].translation;
		const auto front = player != -1 ? aircraft_angles(world.aircrafts[player]).front : world.ground_objs[vehicle].angles.front;
		_add_runways(next, world);
		_add_aircraft(next, world, pos, front);
		middle = _xz(pos);
		is_player = true;
		if (Runway runway; runway_find_nearest(world, pos, 0, false, runway)) {
			const auto way = runway.touchdown - pos;
			ui_label(ui, "Runway to land on", mu::str_tmpf("{} {:.1f} miles, heading {:03}", runway.name, glm::length(_xz(way)) / NAUTICAL_MILE,
				nav_compass_degrees(world, heading_of(way))));
		}
	} else if (is_loaded) {
		shell_draw_start(world);
		for (const auto& start : world.scenery.start_infos) {
			if (start.iff <= 0) { // the others are for enemies, see flight_setup_begin()
				next.marks.push_back({.at = _xz(start.position), .to = _xz(start.position), .color = {0.93f, 0.95f, 0.97f, 1}, .label = start.name, .can_be_chosen = true});
				if (start.name == chosen || !middle) {
					middle = _xz(start.position);
				}
			}
		}
		_add_runways(next, world);
	}
	if (!is_loaded) {
		ui_note(ui, "Loading");
		return;
	}

	next.cells = ui_map_cells(ui);
	if (range == 0 || !middle) {
		_show_all(next, world, is_player ? &*middle : nullptr);
	} else {
		next.metres = MILES[range] * NAUTICAL_MILE / next.cells.y;
		next.center = *middle;
	}
	// the ground is only drawn again when it has to: others in a network game don't wait, so the player moves, and a chosen start may be in view already
	const bool is_same = map.cells == next.cells && self.map_loads == world.scenery.loads && std::abs(map.metres / next.metres - 1) < 0.1f
		&& glm::all(glm::lessThan(glm::abs(next.center - map.center), glm::vec2(next.cells) * next.metres / 3.0f));
	if (is_same) {
		next.center = map.center;
		next.metres = map.metres;
		next.colors = std::move(map.colors);
	}
	self.map_loads = world.scenery.loads;
	map = std::move(next);
	_draw_ground(map, world.scenery);
	ui_map(ui, "Map", map, chosen);
}

void shell_draw_map(World& world) {
	_draw(world);
	ui_footer(world.shell.ui);
	if (ui_button(world.shell.ui, "Back", true, 160)) {
		shell_back(world);
	}
}
