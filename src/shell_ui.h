#pragma once

#include <mu/utils.h>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

struct ImFont;
struct World;

// Widgets of the menus: one look, usable by mouse, keyboard and game controller, and scripts see and press them by their labels.
// Two widgets of a screen never have the same label.

enum class ShellWidgetKind { BUTTON, TAB, TOGGLE, NUMBER, CHOICE, LIST, TEXT, LABEL, MAP }; // SHELL_WIDGET_KINDS has their names
constexpr const char* SHELL_WIDGET_KINDS[] {"button", "tab", "toggle", "number", "choice", "list", "text", "label", "map"};

struct ShellWidget {
	ShellWidgetKind kind;
	mu::Str label, value;
	bool enabled, focused;
};

struct ShellUi {
	mu::Vec<ShellWidget> widgets; // of the last frame

	// what a script does to a widget in the next frame, as if the user did
	struct {
		bool is_waiting;
		mu::Str label, value;
		bool has_value; // else it's a press
		mu::Str error;  // why it didn't work
	} action;

	float scale = 1;       // points of the window for one unit of the menus, 720 are the height of a usual window
	bool takes_escape;     // a list is open or somebody types, Escape ends that first
	mu::Str search;        // in the list that is shown

	// A finger that is dragged up or down scrolls what is below it, there is no wheel.
	struct {
		unsigned int window;  // ImGuiID of what scrolls now, 0 -> none
		float scroll;         // of that window when it began
		bool is_on_value;     // a slider or a field to type in, which moves with the finger itself
	} finger;

	ImFont* font; // null until ui_scale_update()
};

// Rasterize the letters for the pixels of this window, if they aren't yet. Before each ImGui frame.
void ui_scale_update(World& world);

// all widgets are between these two
void ui_begin(ShellUi& self);
void ui_end(ShellUi& self);

// Parts of the picture that the panel covers, 0..1. The last lines are always visible, at the bottom: begin them by ui_footer().
void ui_panel_begin(ShellUi& self, const char* id, const char* title, glm::vec2 from, glm::vec2 to, bool has_footer = true);
void ui_footer(ShellUi& self);
void ui_panel_end(ShellUi& self, bool has_footer = true);

// the last widget has the focus when the panel has just appeared, else the first one gets it
void ui_default_focus();

bool ui_button(ShellUi& self, mu::StrView label, bool enabled = true, float width = 0); // true if pressed, width 0 -> the whole row
void ui_same_line(ShellUi& self);
bool ui_tabs(ShellUi& self, std::initializer_list<const char*> labels, int& selected); // these return true if the user changed it
bool ui_toggle(ShellUi& self, mu::StrView label, bool& value, bool enabled = true);
bool ui_number(ShellUi& self, mu::StrView label, float& value, float min, float max, const char* format, bool enabled = true);
bool ui_number(ShellUi& self, mu::StrView label, int& value, int min, int max, const char* format, bool enabled = true);
bool ui_choice(ShellUi& self, mu::StrView label, int& index, const mu::Vec<mu::Str>& names, bool enabled = true);
bool ui_choice(ShellUi& self, mu::StrView label, mu::Str& name, const mu::Vec<mu::Str>& names, bool enabled = true); // one of them
bool ui_text(ShellUi& self, mu::StrView label, mu::Str& value, int length_max);

// One of many names, with a field to search in them. height: units, 0 -> all that is left of the panel
bool ui_list(ShellUi& self, mu::StrView label, mu::Str& name, const mu::Vec<mu::Str>& names, float height);
bool ui_matches(mu::StrView name, mu::StrView search); // has all words of it, in any case

// Something seen from above, north is up. All places are X,Z in the world.
struct UiMap {
	glm::vec2 center;
	float metres;             // that a cell is wide
	glm::ivec2 cells;         // see ui_map_cells()
	mu::Vec<uint32_t> colors; // ImU32 of the cells from the north west on, the rest stays dark until it's there

	struct Mark {
		glm::vec2 at, to; // a line, a point if they are the same, or an arrow at the first one
		glm::vec4 color;
		mu::Str label;    // the first ones are shown, as long as there is place for them
		bool is_arrow, can_be_chosen;
	};
	mu::Vec<Mark> marks;
};
glm::ivec2 ui_map_cells(const ShellUi& self); // for all that is left of the panel

// A click chooses the label of a mark, and the next click there another one that is at the same place. The keyboard skips it, so a screen
// needs an ui_choice() too. Scripts click by "<x> <y>", from 0 0 in the north west to 1 1.
bool ui_map(ShellUi& self, mu::StrView label, const UiMap& map, mu::Str& chosen);

// a function with its key, true if the user wants another one. The second one is the button at the end of that row.
bool ui_binding(ShellUi& self, mu::StrView label, const char* keys, bool enabled = true);
bool ui_binding_clear(ShellUi& self, mu::StrView label);

void ui_heading(ShellUi& self, mu::StrView text);
void ui_label(ShellUi& self, mu::StrView label, mu::StrView value); // to read only
void ui_note(ShellUi& self, mu::StrView text, bool is_error = false);
void ui_gap(ShellUi& self);
