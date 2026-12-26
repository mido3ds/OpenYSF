#include "world.h"

#include <algorithm>

#include "realism.h"
#include "shell.h"

static const mu::Vec<mu::Str>& _starts(World& world) {
	auto& self = world.shell;
	if (self.starts_of != self.setup.scenery || self.starts.empty()) {
		self.starts_of = self.setup.scenery;
		self.starts = {};
		if (const auto it = world.scenery_templates.find(self.setup.scenery); it != world.scenery_templates.end()) {
			for (const auto& start : start_info_from_stp_file(it->second.stp)) {
				self.starts.push_back(start.name);
			}
		}
	}
	return self.starts;
}

static mu::Vec<mu::Str> _with_first(const char* first, const mu::Vec<mu::Str>& names) {
	mu::Vec<mu::Str> all {first};
	all.insert(all.end(), names.begin(), names.end());
	return all;
}

// one of the names, or the first one for an empty string
static bool _choice_or(ShellUi& ui, mu::StrView label, mu::Str& name, const char* nothing, const mu::Vec<mu::Str>& names, bool enabled = true) {
	auto shown = name.empty() ? mu::Str(nothing) : name;
	const bool changed = ui_choice(ui, label, shown, _with_first(nothing, names), enabled);
	if (changed) {
		name = shown == nothing ? mu::Str() : shown;
	}
	return changed;
}

static void _field_changed(Shell& self) {
	self.setup.runway = -1;
	self.setup.player.start.clear();
	for (auto& member : self.setup.wingmen) { member.start.clear(); }
	for (auto& member : self.setup.enemies) { member.start.clear(); }
}

// all that the user can control and that `is_wanted`
static mu::Vec<mu::Str> _vehicle_names(const World& world, bool (*is_wanted)(const DATMap&)) {
	mu::Vec<mu::Str> names;
	for (const auto& [name, ground_obj_template] : world.ground_obj_templates) {
		if (is_wanted(datmap_from_dat_file(ground_obj_template.dat))) {
			names.push_back(name);
		}
	}
	std::sort(names.begin(), names.end());
	return names;
}

void shell_draw_start_choice(World& world) {
	auto& self = world.shell;
	_choice_or(self.ui, "Start position", self.setup.player.start, "The first one", _starts(world));
}

void shell_draw_start(World& world) {
	shell_draw_start_choice(world);
	if (ui_button(world.shell.ui, "Map", !world.shell.is_joining)) {
		shell_open(world, ShellScreen::MAP);
	}
}

///////////////////////////// tabs /////////////////////////////

static void _draw_general(World& world) {
	auto& self = world.shell;
	auto& setup = self.setup;
	constexpr float LIST_HEIGHT = 250;
	ui_heading(self.ui, "Field");
	if (ui_list(self.ui, "Field", setup.scenery, shell_scenery_names(world), LIST_HEIGHT)) {
		_field_changed(self);
	}
	if (const auto best = hook_mode_record(world, setup); !best.empty()) {
		ui_label(self.ui, "Your best score", best);
	}
	ui_gap(self.ui);
	shell_draw_start(world);
	ui_label(self.ui, "Your aircraft", setup.player.aircraft);
	if (setup.mode == FlightMode::COMBAT) {
		ui_toggle(self.ui, "Use missiles", setup.missiles);
	} else {
		if (self.drivable.empty()) {
			self.drivable = _vehicle_names(world, vehicle_can_drive);
		}
		_choice_or(self.ui, "Drive a vehicle", setup.drives, "No, fly", self.drivable);
	}
}

static void _draw_aircraft(World& world) {
	auto& self = world.shell;
	if (self.categories.empty()) {
		for (const auto& [name, aircraft_template] : world.aircraft_templates) {
			self.categories[name] = datmap_get_str(aircraft_dat(aircraft_template, world.settings.realistic_flight), "CATEGORY");
		}
	}
	mu::Vec<mu::Str> categories, names;
	for (const auto& name : shell_aircraft_names(world)) {
		const auto& category = self.categories[name];
		if (!category.empty() && std::find(categories.begin(), categories.end(), category) == categories.end()) {
			categories.push_back(category);
		}
		if (self.category.empty() || category == self.category) {
			names.push_back(name);
		}
	}
	std::sort(categories.begin(), categories.end());
	_choice_or(self.ui, "Category", self.category, "All", categories);
	if (ui_list(self.ui, "Aircraft type", self.setup.player.aircraft, names, 0)) {
		self.setup.player.loadout = {};
	}
}

// Returns if the user changed it. aircraft: it tells what there is place for. offer: what can be changed
static bool _draw_loading(ShellUi& ui, Aircraft& aircraft, FlightLoadout& loadout, const SupplyOffer& offer) {
	constexpr WeaponKind KINDS[] {
		WeaponKind::AIM9, WeaponKind::AIM9X, WeaponKind::AIM120, WeaponKind::AGM65, WeaponKind::RKT, WeaponKind::B500, WeaponKind::B250,
		WeaponKind::B500HD, WeaponKind::FLR, WeaponKind::FUEL,
	};
	constexpr int FLARES_MAX = 100;
	bool changed = ui_number(ui, "Fuel", loadout.fuel, 0, 100, "%d%%", offer.fuel);
	ui_heading(ui, "Weapons");
	for (const auto kind : KINDS) {
		auto& count = loadout.counts[(int) kind];
		const int max = std::max(flight_loadout_max(aircraft, loadout, kind), count);
		if (max > 0) {
			const char* label = kind == WeaponKind::FLR ? "Pods of flares" : kind == WeaponKind::FUEL ? "Fuel tanks" : weapon_spec(kind).label;
			changed = ui_number(ui, label, count, 0, max, "%d", offer.ammo) || changed;
		}
	}
	changed = ui_number(ui, "Flares", loadout.flares, 0, std::max(FLARES_MAX, loadout.flares), "%d", offer.ammo) || changed;
	ui_heading(ui, "Smoke");
	changed = ui_toggle(ui, "Smoke oil", loadout.has_smoke, offer.ammo) || changed;
	mu::Vec<mu::Str> colors;
	for (const auto& color : SMOKE_COLORS) {
		colors.push_back(color.name);
	}
	return ui_choice(ui, "Smoke color", loadout.smoke_color, colors, loadout.has_smoke && offer.ammo) || changed;
}

static void _draw_player_loading(World& world) {
	auto& self = world.shell;
	auto& member = self.setup.player;
	auto* shown = world.camera.aircraft;
	if (self.in_flight || shown == nullptr || shown->aircraft_template.short_name != member.aircraft) {
		ui_note(self.ui, "This aircraft can't be loaded");
		return;
	}
	auto loadout = member.loadout.is_custom ? member.loadout : flight_loadout_of(*shown);
	if (_draw_loading(self.ui, *shown, loadout, {.fuel = true, .ammo = true})) {
		loadout.is_custom = true;
		member.loadout = flight_loadout_apply(*shown, loadout);
	}
	ui_gap(self.ui);
	if (ui_button(self.ui, "As it comes", member.loadout.is_custom, 160)) {
		member.loadout = {};
		self.demo_is_there = false; // a new one has the usual loading again
	}
}

static void _draw_members(World& world, mu::StrView who, const char* where_else, FlightMember* members, int count) {
	auto& self = world.shell;
	const auto names = shell_aircraft_names(world);
	for (int i = 0; i < count; i++) {
		auto& member = members[i];
		_choice_or(self.ui, mu::str_tmpf("{} {}", who, i + 1), member.aircraft, "Nobody", names);
		if (!member.aircraft.empty()) {
			_choice_or(self.ui, mu::str_tmpf("{} {} starts", who, i + 1), member.start, where_else, _starts(world));
		}
	}
}

static void _draw_weather(ShellUi& ui, FlightConditions& conditions) {
	mu::Vec<mu::Str> times(mu::memory::tmp());
	for (int i = 0; i < 48; i++) {
		times.push_back(mu::str_tmpf("{:02}:{:02}", i / 2, i % 2 * 30));
	}
	int time = (int) std::round(conditions.hour * 2) % 48;
	if (ui_choice(ui, "Time", time, times)) {
		conditions.hour = time / 2.0f;
	}
	ui_number(ui, "Wind from", conditions.wind_from, 0, 359, "%.0f degrees");
	ui_number(ui, "Wind speed", conditions.wind_speed, 0, 60, "%.0f kt");
	float miles = conditions.visibility / NAUTICAL_MILE;
	if (ui_number(ui, "Visibility", miles, 0.5f, 30, "%.1f miles")) {
		conditions.visibility = miles * NAUTICAL_MILE;
	}
	ui_choice(ui, "Clouds", conditions.clouds, {"None", "Some", "Many", "Overcast"});
	ui_number(ui, "Turbulence", conditions.turbulence, 0, 10, "%.0f m/s");
}

///////////////////////////// screens /////////////////////////////

static void _footer(World& world) {
	auto& self = world.shell;
	ui_footer(self.ui);
	if (ui_button(self.ui, "Back", true, 160)) {
		shell_back(world);
	}
	ui_same_line(self.ui);
	if (ui_button(self.ui, "Fly", true, 160)) {
		self.request = ShellRequest::FLY;
	}
}

void shell_draw_flight_setup(World& world) {
	auto& self = world.shell;
	auto& setup = self.setup;
	const bool combat = setup.mode == FlightMode::COMBAT;
	enum Tab { GENERAL, AIRCRAFT, LOADING, WINGMEN, WEATHER, ENEMIES };
	if (combat) {
		ui_tabs(self.ui, {"General", "Aircraft", "Loading", "Wingmen", "Weather", "Enemies"}, self.tab);
	} else {
		ui_tabs(self.ui, {"General", "Aircraft", "Loading", "Wingmen", "Weather"}, self.tab);
	}
	if (!self.error.empty()) {
		ui_note(self.ui, self.error, true);
	}

	switch (self.tab) {
	case GENERAL:  _draw_general(world); break;
	case AIRCRAFT: _draw_aircraft(world); break;
	case LOADING:  _draw_player_loading(world); break;
	case WINGMEN: {
		int formation = (int) setup.formation;
		if (ui_choice(self.ui, "Formation", formation, {"None", "Diamond", "Delta"})) {
			setup.formation = (FlightFormation) formation;
		}
		_draw_members(world, "Wingman", "Next to you", setup.wingmen, std::size(setup.wingmen));
		break;
	}
	case WEATHER:  _draw_weather(self.ui, setup.conditions); break;
	case ENEMIES:  _draw_members(world, "Enemy", "In front of you", setup.enemies, std::size(setup.enemies)); break;
	default: break;
	}
	_footer(world);
}

static void _draw_runway_choice(World& world) {
	auto& self = world.shell;
	mu::Vec<mu::Str> names {"The best one"};
	if (world.scenery.scenery_template.name == self.setup.scenery) { // else shell_update() is about to load it
		for (const auto& runway : world.airports.runways) {
			names.push_back(mu::str_format("{}, heading {:03}, {:.0f} m", runway.name.empty() ? mu::Str("No name") : runway.name,
				nav_compass_degrees(world, heading_of(runway.dir)), runway.after));
		}
	}
	int chosen = self.setup.runway + 1;
	if (ui_choice(self.ui, "Runway", chosen, names)) {
		self.setup.runway = chosen - 1;
	}
}

// what the command line of the manual has for these: Airplane Field Stealth Escort HeavyBomber Bomb NEnemy NWingmen WingmenLvl
void shell_draw_mode_setup(World& world) {
	auto& self = world.shell;
	auto& setup = self.setup;
	auto& ui = self.ui;
	constexpr int WINGMEN_MAX = 2, LEVEL_MAX = 5, LAPS_MAX = 10;
	const auto mode = setup.mode;
	const bool waves = mode == FlightMode::INTERCEPT || mode == FlightMode::GROUND_TO_AIR;
	if (!self.error.empty()) {
		ui_note(ui, self.error, true);
	}
	switch (mode) {
	case FlightMode::ENDURANCE:         ui_note(ui, "Enemies come one after the other. How many do you shoot down in 15 minutes?"); break;
	case FlightMode::INTERCEPT:         ui_note(ui, "Bombers are on their way. Take off and protect your base."); break;
	case FlightMode::CLOSE_AIR_SUPPORT: ui_note(ui, "Tanks drive to your base. Stop them."); break;
	case FlightMode::GROUND_TO_AIR:     ui_note(ui, "Protect the base from the ground, by an anti-aircraft vehicle."); break;
	case FlightMode::RACE:              ui_note(ui, "Through all the gates, faster than the others."); break;
	case FlightMode::LANDING:           ui_note(ui, "You begin 5 km before the runway, on the way down, with gear and flaps out."); break;
	default: break;
	}
	ui_gap(ui);

	auto fields = shell_scenery_names(world);
	if (mode == FlightMode::RACE) {
		std::erase_if(fields, [&world](const mu::Str& name) { return !world.scenery_templates.at(name).is_airrace; });
		if (!fields.empty() && std::find(fields.begin(), fields.end(), setup.scenery) == fields.end()) {
			setup.scenery = fields[0];
			_field_changed(self);
		}
	}
	if (ui_choice(ui, "Field", setup.scenery, fields)) {
		_field_changed(self);
	}
	if (const auto best = hook_mode_record(world, setup); !best.empty()) {
		ui_label(ui, mode == FlightMode::RACE ? "Your best lap" : "Your best score", best);
	}
	if (mode == FlightMode::LANDING) {
		_draw_runway_choice(world);
	}
	if (mode == FlightMode::GROUND_TO_AIR) {
		if (self.vehicles.empty()) {
			self.vehicles = _vehicle_names(world, vehicle_can_shoot);
			const auto drives = std::find_if(self.vehicles.begin(), self.vehicles.end(), [&world](const mu::Str& name) {
				return vehicle_can_drive(datmap_from_dat_file(world.ground_obj_templates.at(name).dat)); // better than one that only stands there
			});
			setup.vehicle = drives != self.vehicles.end() ? *drives : self.vehicles.empty() ? mu::Str() : self.vehicles[0];
		}
		ui_choice(ui, "Vehicle", setup.vehicle, self.vehicles);
	} else if (ui_choice(ui, "Aircraft", setup.player.aircraft, shell_aircraft_names(world))) {
		setup.player.loadout = {};
	}

	if (mode == FlightMode::RACE) {
		ui_number(ui, "Others in the race", setup.num_enemies, 1, FLIGHT_ENEMIES_MAX, "%d");
		ui_number(ui, "Laps", setup.laps, 1, LAPS_MAX, "%d");
	} else if (mode != FlightMode::LANDING) {
		if (mode != FlightMode::GROUND_TO_AIR) {
			ui_number(ui, "Wingmen", setup.num_wingmen, 0, WINGMEN_MAX, "%d");
			ui_number(ui, "Level of wingmen", setup.wingman_level, 1, LEVEL_MAX, "%d", setup.num_wingmen > 0);
		}
		ui_number(ui, "Enemies at once", setup.num_enemies, 1, FLIGHT_ENEMIES_MAX, "%d");
	}
	if (mode != FlightMode::CLOSE_AIR_SUPPORT && mode != FlightMode::LANDING) { // tanks have none
		ui_number(ui, mode == FlightMode::RACE ? "Level of the others" : "Level of enemies", setup.enemy_level, 1, LEVEL_MAX, "%d");
	}
	if (mode == FlightMode::ENDURANCE) {
		ui_toggle(ui, "Use missiles", setup.missiles);
	}
	if (waves) {
		ui_toggle(ui, "Stealth aircraft", setup.stealth);
		ui_toggle(ui, "Fighter escort", setup.escort);
		ui_toggle(ui, "Heavy bombers", setup.heavy_bombers);
		ui_toggle(ui, "Bombs", setup.bombs);
	}
	ui_heading(ui, "Weather");
	_draw_weather(ui, setup.conditions);
	_footer(world);
}

void shell_draw_supply(World& world) {
	auto& self = world.shell;
	auto* player = world.camera.aircraft;
	const auto offer = hook_supply(world);
	if (!offer.why_not.empty()) {
		ui_note(self.ui, offer.why_not, true);
	}
	if (player) {
		_draw_loading(self.ui, *player, self.supply, offer);
	}
	ui_footer(self.ui);
	if (ui_button(self.ui, "Cancel", true, 160)) {
		shell_back(world);
	}
	ui_same_line(self.ui);
	if (ui_button(self.ui, "OK", player && offer.why_not.empty(), 160)) {
		supply_take(world, player_index(world), self.supply);
		self.request = ShellRequest::RESUME;
	}
}
