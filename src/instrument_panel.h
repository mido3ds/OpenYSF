#pragma once

#include <glm/glm.hpp>

#include <mu/utils.h>

#include "dat.h"
#include "instruments.h"
#include "model.h"

struct HudPen;

enum class GaugeKind {
	AIRSPEED, ATTITUDE, ALTITUDE, VERTICAL_SPEED, HEADING, HSI, THROTTLE, TACHOMETER, TURN, ILS, VOR, ADF, AMMO, CROSSHAIR,
	FUEL, FLAP, SPOILER, GEAR, LOAD, BRAKE,
};

struct Gauge {
	GaugeKind kind;
	glm::vec2 min, max; // on the panel, y is up. Round ones touch all sides
	int tachometer;     // index in InstrumentPanel::tachometers
};

struct Tachometer {
	float rpm_min, rpm_max = 100;
	glm::vec2 green {0, 0}; // the good ones
	float red = 0;          // too many from here on, 0 if there is no such place
	mu::Vec<float> ticks;
	float angle_min = -RADIANS_MAX * 3/8, angle_max = RADIANS_MAX * 3/8; // clockwise from 12 o'clock
};

// what the pilot of an aircraft with INSTPANL looks at
struct InstrumentPanel {
	bool exists;
	bool in_cockpit; // or only for some EXCAMERAs
	bool with_hud;   // the aircraft has both

	bool in_aircraft;          // has a place there, otherwise it covers the lower half of the picture
	glm::mat4 transformation;  // from the panel, y is up and z to the front, to the aircraft

	glm::vec2 min {-1, -1}, max {1, -0.37f};
	mu::Vec<Gauge> gauges;
	mu::Vec<Tachometer> tachometers;

	// scale of the airspeed indicator in kt: with flaps, normal, never faster, end of the scale. 0 if the file doesn't say.
	float speed_flaps, speed_normal, speed_never, speed_range;
	float speed_arc = RADIANS_MAX * 300 / 360; // of the whole scale
	bool shows_mach;

	Mesh board; // behind the gauges, y is down. Empty if the cockpit has one. Set by instrument_panel_board_load()
};

// Reads .ist files. What it doesn't understand is skipped with a warning.
InstrumentPanel instrument_panel_from_str(mu::StrView str, mu::StrView file_path);

// The panel that INSTPANL and the ISPNL* keys describe, it doesn't exist without INSTPANL
InstrumentPanel instrument_panel_from_dat(const DATMap& dat);

// For who has no cockpit model, and for panels that cover the picture, which no cockpit has a board for.
void instrument_panel_board_load(InstrumentPanel& self, const Model& cockpit);

bool instrument_panel_has(const InstrumentPanel& self, GaugeKind kind);

void instrument_panel_board_prepare_render(World& world); // of the player, where instrument_panel_draw() is called too
void instrument_panel_draw(World& world, const Aircraft& aircraft, const FlightData& data, float alpha);

// what the HUD has too
void gauge_nav_draw(const HudPen& pen, const World& world, NavSource source, glm::vec2 center, float radius);
