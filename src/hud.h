#pragma once

#include "instruments.h"

// what the camera shows of the instruments of the aircraft that it follows
struct HudShown {
	bool hud, panel;
	bool on_glass; // the HUD is in front of the pilot, who may look elsewhere, otherwise it lies on the picture
};

HudShown hud_shown(const World& world);

// The camera is where the pilot reads the instrument panel, also if it isn't drawn.
bool hud_panel_in_view(const World& world);

// Radians from the bottom to the top of the picture that the pilot sees: as few as possible with all of the panel in it, but
// not less than in the other views.
float hud_panel_fovy(const World& world);

// what lies below the menu begins here, also if none is open. In the layout of the HUD, see HudPen
float hud_menu_bottom(const World& world);
