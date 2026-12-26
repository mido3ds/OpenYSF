#include "world.h"

#include <algorithm>

#include "imgui.h"
#include <imgui_internal.h>

#include "shell_ui.h"

static const ImVec4 ACCENT {1, 0.69f, 0.16f, 1};
static ImVec4 _accent(float alpha) { return {ACCENT.x, ACCENT.y, ACCENT.z, alpha}; }

static ImGuiStyle g_style_outside; // of the debug windows

// for scale 1
static ImGuiStyle _shell_style() {
	ImGuiStyle style;
	ImGui::StyleColorsDark(&style);
	style.WindowPadding = {28, 24};
	style.FramePadding = {11, 8};
	style.ItemSpacing = {10, 8};
	style.ItemInnerSpacing = {8, 6};
	style.ScrollbarSize = 12;
	style.GrabMinSize = 14;
	style.WindowRounding = 0;
	style.ChildRounding = style.FrameRounding = style.PopupRounding = style.GrabRounding = style.ScrollbarRounding = 5;
	style.WindowBorderSize = style.ChildBorderSize = style.FrameBorderSize = 0;
	style.PopupBorderSize = 1;

	auto* colors = style.Colors;
	colors[ImGuiCol_Text] = {0.93f, 0.95f, 0.97f, 1};
	colors[ImGuiCol_TextDisabled] = {0.60f, 0.67f, 0.75f, 1};
	colors[ImGuiCol_WindowBg] = {0.04f, 0.07f, 0.12f, 0.88f};
	colors[ImGuiCol_ChildBg] = {0, 0, 0, 0};
	colors[ImGuiCol_PopupBg] = {0.06f, 0.10f, 0.16f, 0.98f};
	colors[ImGuiCol_Border] = {1, 1, 1, 0.12f};
	colors[ImGuiCol_FrameBg] = {1, 1, 1, 0.09f};
	colors[ImGuiCol_FrameBgHovered] = {1, 1, 1, 0.15f};
	colors[ImGuiCol_FrameBgActive] = {1, 1, 1, 0.20f};
	colors[ImGuiCol_Button] = {1, 1, 1, 0.09f};
	colors[ImGuiCol_ButtonHovered] = _accent(0.35f);
	colors[ImGuiCol_ButtonActive] = _accent(0.55f);
	colors[ImGuiCol_Header] = _accent(0.35f);
	colors[ImGuiCol_HeaderHovered] = _accent(0.25f);
	colors[ImGuiCol_HeaderActive] = _accent(0.50f);
	colors[ImGuiCol_CheckMark] = ACCENT;
	colors[ImGuiCol_SliderGrab] = _accent(0.45f); // the number has to be readable on it
	colors[ImGuiCol_SliderGrabActive] = _accent(0.65f);
	colors[ImGuiCol_Separator] = {1, 1, 1, 0.12f};
	colors[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
	colors[ImGuiCol_NavCursor] = ACCENT;
	return style;
}

constexpr float TEXT_SIZE = 16, TITLE_SIZE = 34, SMALL_SIZE = 13; // units

void ui_scale_update(World& world) {
	auto& self = world.shell.ui;
	glm::ivec2 points = world.headless_size;
	if (!world.headless) {
		SDL_GetWindowSize(world.sdl_window, &points.x, &points.y);
	}
	if (points.x <= 0 || points.y <= 0) {
		return; // minimized
	}
	const float fits = std::min(points.x / 1080.0f, points.y / 720.0f) * world.settings.ui_scale;
	self.scale = glm::clamp(std::round(fits * 20) / 20, 0.5f, 8.0f); // steps, else it draws all letters again for each pixel of a resize

	if (self.font == nullptr) {
		auto& atlas = *ImGui::GetIO().Fonts;
		if (atlas.Fonts.empty()) {
			atlas.AddFontDefault(); // the first one is that of the debug windows
		}
		ImFontConfig config;
		config.Flags |= ImFontFlags_NoLoadError;
		self.font = atlas.AddFontFromFileTTF(OPENYSF_FONT_FILE, 0, &config);
		self.font = self.font ? self.font : atlas.Fonts[0];
	}
}

// shortcut: it stops when the finger leaves, let it run out when somebody misses that in the long lists
static void _scroll_by_finger(ShellUi& self) {
	constexpr float DISTANCE = 10; // that nobody moves by mistake, points
	auto& finger = self.finger;
	const auto& io = ImGui::GetIO();
	if (!io.MouseDown[0] || io.MouseSource != ImGuiMouseSource_TouchScreen) {
		finger = {};
		return;
	}
	const auto way = ImGui::GetMouseDragDelta(0, 0);
	if (finger.window == 0 && !finger.is_on_value && std::abs(way.y) > std::max(DISTANCE, std::abs(way.x))) {
		auto* window = GImGui->HoveredWindow;
		while (window && window->ScrollMax.y == 0 && (window->Flags & ImGuiWindowFlags_ChildWindow)) {
			window = window->ParentWindow;
		}
		if (window && window->ScrollMax.y > 0) {
			finger.window = window->ID;
			finger.scroll = window->Scroll.y;
			ImGui::ClearActiveID(); // it doesn't press what it began on
		}
	}
	if (auto* window = finger.window ? ImGui::FindWindowByID(finger.window) : nullptr) {
		ImGui::SetScrollY(window, glm::clamp(finger.scroll - way.y, 0.0f, window->ScrollMax.y));
	}
}

void ui_begin(ShellUi& self) {
	_scroll_by_finger(self);
	g_style_outside = ImGui::GetStyle();
	auto style = _shell_style();
	style.ScaleAllSizes(self.scale);
	ImGui::GetStyle() = style;
	ImGui::PushFont(self.font, TEXT_SIZE * self.scale);
	self.widgets.clear();
}

void ui_end(ShellUi& self) {
	self.takes_escape = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ImGui::GetIO().WantTextInput;
	if (self.action.is_waiting) {
		self.action.is_waiting = false;
		self.action.error = mu::str_format("there is no '{}' on this screen", self.action.label);
	}
	ImGui::PopFont();
	ImGui::GetStyle() = g_style_outside;
}

///////////////////////////// panel /////////////////////////////

static float _row_height() {
	return ImGui::GetFrameHeightWithSpacing();
}

void ui_panel_begin(ShellUi& self, const char* id, const char* title, glm::vec2 from, glm::vec2 to, bool has_footer) {
	const auto screen = ImGui::GetIO().DisplaySize;
	ImGui::SetNextWindowPos({from.x * screen.x, from.y * screen.y});
	ImGui::SetNextWindowSize({(to.x - from.x) * screen.x, (to.y - from.y) * screen.y});
	ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
	if (ImGui::IsWindowAppearing()) {
		ImGui::SetNavCursorVisible(true); // the keyboard works, show where it is
	}
	const float title_size = TITLE_SIZE * self.scale;
	const float title_width = self.font->CalcTextSizeA(title_size, FLT_MAX, 0, title).x;
	const float fits = glm::clamp(ImGui::GetContentRegionAvail().x / title_width, 0.1f, 1.0f);
	ImGui::PushFont(self.font, std::floor(title_size * fits)); // ImGui rounds it, and up would be too wide
	ImGui::TextUnformatted(title);
	ImGui::PopFont();
	const auto line = ImGui::GetCursorScreenPos();
	ImGui::GetWindowDrawList()->AddRectFilled(line, {line.x + 64 * self.scale, line.y + 3 * self.scale}, ImGui::GetColorU32(ACCENT));
	ImGui::Dummy({0, 10 * self.scale});

	const float footer = has_footer ? _row_height() + ImGui::GetStyle().ItemSpacing.y * 2 : 0;
	ImGui::BeginChild("content", {0, -footer}, ImGuiChildFlags_NavFlattened);
}

void ui_footer(ShellUi&) {
	ImGui::EndChild();
	ImGui::Separator();
	ImGui::Dummy({0, 0});
	ImGui::BeginChild("footer", {0, 0}, ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
}

void ui_panel_end(ShellUi&, bool has_footer) {
	if (!has_footer) { // else the footer comes after the last one
		ImGui::NavMoveRequestTryWrapping(ImGui::GetCurrentWindow(), ImGuiNavMoveFlags_LoopY);
	}
	ImGui::EndChild();
	ImGui::End();
}

void ui_default_focus() {
	ImGui::SetItemDefaultFocus();
}

///////////////////////////// widgets /////////////////////////////

// Remember it for scripts. Returns if one does something to it now, with the value in ShellUi::action.
static bool _is_acted_on(ShellUi& self, ShellWidgetKind kind, mu::StrView label, mu::StrView value, bool enabled) {
	self.widgets.push_back(ShellWidget { .kind = kind, .label = mu::Str(label), .value = mu::Str(value), .enabled = enabled });
	auto& action = self.action;
	if (!action.is_waiting || action.label != label) {
		return false;
	}
	action.is_waiting = false;
	action.error = enabled ? mu::Str() : mu::str_format("'{}' can't be used now", label);
	return enabled;
}

static void _remember_focus(ShellUi& self) {
	self.widgets.back().focused = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
}

static void _wrong_value(ShellUi& self) {
	self.action.error = mu::str_format("'{}' can't be '{}'", self.action.label, self.action.value);
}

// -1 or 1 if Left or Right was pressed on the last item: they change it, and the focus stays
static int _step_by_arrows() {
	auto& g = *GImGui;
	if (!ImGui::IsItemFocused() || ImGui::IsItemActive() || !g.NavMoveSubmitted || (g.NavMoveDir != ImGuiDir_Left && g.NavMoveDir != ImGuiDir_Right)) {
		return 0;
	}
	const int step = g.NavMoveDir == ImGuiDir_Left ? -1 : 1;
	ImGui::NavMoveRequestCancel();
	return step;
}

// the label on the left, and the next item gets the rest of the row
static void _row_label(mu::StrView label, bool enabled) {
	constexpr float PART = 0.45f;
	const float width = ImGui::GetContentRegionAvail().x;
	const float left = ImGui::GetCursorPosX();
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled));
	ImGui::TextUnformatted(label.data(), label.data() + label.size());
	ImGui::PopStyleColor();
	const float text_width = ImGui::GetItemRectSize().x + ImGui::GetStyle().ItemSpacing.x;
	ImGui::SameLine(left + std::max(width * PART, text_width));
	ImGui::SetNextItemWidth(-1);
}

static mu::Str _id(mu::StrView label) {
	return mu::Str(mu::str_tmpf("##{}", label), mu::memory::tmp());
}

bool ui_button(ShellUi& self, mu::StrView label, bool enabled, float width) {
	const bool scripted = _is_acted_on(self, ShellWidgetKind::BUTTON, label, "", enabled);
	const mu::Str text(label, mu::memory::tmp());
	ImGui::BeginDisabled(!enabled);
	const bool pressed = ImGui::Button(text.c_str(), {width == 0 ? -1 : width * self.scale, 0});
	ImGui::EndDisabled();
	_remember_focus(self);
	return (pressed && enabled) || scripted;
}

void ui_same_line(ShellUi&) {
	ImGui::SameLine();
}

bool ui_tabs(ShellUi& self, std::initializer_list<const char*> labels, int& selected) {
	const int before = selected;
	int i = 0;
	for (const char* label : labels) {
		const auto& style = ImGui::GetStyle();
		const float width = ImGui::CalcTextSize(label).x + 2 * style.FramePadding.x;
		if (i > 0 && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width < ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) {
			ImGui::SameLine();
		}
		const bool scripted = _is_acted_on(self, ShellWidgetKind::TAB, label, i == selected ? "true" : "false", true);
		ImGui::PushStyleColor(ImGuiCol_Button, i == before ? _accent(0.45f) : ImGui::GetStyleColorVec4(ImGuiCol_Button));
		if (ImGui::Button(label) || scripted) {
			selected = i;
			self.search.clear();
		}
		ImGui::PopStyleColor();
		_remember_focus(self);
		i++;
	}
	ui_gap(self);
	return selected != before;
}

bool ui_toggle(ShellUi& self, mu::StrView label, bool& value, bool enabled) {
	const bool before = value;
	if (_is_acted_on(self, ShellWidgetKind::TOGGLE, label, value ? "true" : "false", enabled)) {
		const auto& action = self.action;
		if (action.has_value && action.value != "true" && action.value != "false") {
			_wrong_value(self);
		} else {
			value = action.has_value ? action.value == "true" : !value;
		}
	}
	_row_label(label, enabled);
	ImGui::BeginDisabled(!enabled);
	ImGui::Checkbox(_id(label).c_str(), &value);
	ImGui::EndDisabled();
	_remember_focus(self);
	if (enabled && _step_by_arrows() != 0) {
		value = !value;
	}
	return value != before;
}

template<typename T, typename Slider>
static bool _number(ShellUi& self, mu::StrView label, T& value, T min, T max, T arrow_step, bool enabled, Slider slider) {
	const T before = value;
	if (_is_acted_on(self, ShellWidgetKind::NUMBER, label, mu::str_tmpf("{}", value), enabled)) {
		char* end;
		const double number = strtod(self.action.value.c_str(), &end);
		if (self.action.value.empty() || *end != '\0' || !(number >= min && number <= max)) {
			_wrong_value(self);
		} else {
			value = (T) number;
		}
	}
	_row_label(label, enabled);
	ImGui::BeginDisabled(!enabled);
	slider(_id(label).c_str());
	self.finger.is_on_value |= ImGui::IsItemActive();
	ImGui::EndDisabled();
	_remember_focus(self);
	if (enabled) {
		value += _step_by_arrows() * arrow_step;
	}
	value = glm::clamp(value, min, max); // they can be typed too
	return value != before;
}

bool ui_number(ShellUi& self, mu::StrView label, float& value, float min, float max, const char* format, bool enabled) {
	return _number(self, label, value, min, max, (max - min) / 20, enabled, [&](const char* id) {
		ImGui::SliderFloat(id, &value, min, max, format, ImGuiSliderFlags_AlwaysClamp);
	});
}

bool ui_number(ShellUi& self, mu::StrView label, int& value, int min, int max, const char* format, bool enabled) {
	const bool typed = max - min > 1000; // too many for a slider
	return _number(self, label, value, min, max, typed ? 1 : std::max((max - min) / 20, 1), enabled, [&](const char* id) {
		if (typed) {
			ImGui::InputInt(id, &value, 0);
		} else {
			ImGui::SliderInt(id, &value, min, max, format, ImGuiSliderFlags_AlwaysClamp);
		}
	});
}

bool ui_choice(ShellUi& self, mu::StrView label, int& index, const mu::Vec<mu::Str>& names, bool enabled) {
	const int before = index, count = names.size();
	enabled = enabled && count > 0;
	index = glm::clamp(index, 0, std::max(count - 1, 0));
	const char* shown = count > 0 ? names[index].c_str() : "-";
	if (_is_acted_on(self, ShellWidgetKind::CHOICE, label, shown, enabled)) {
		const auto chosen = std::find(names.begin(), names.end(), self.action.value);
		if (!self.action.has_value) {
			index = (index + 1) % count;
		} else if (chosen == names.end()) {
			_wrong_value(self);
		} else {
			index = chosen - names.begin();
		}
	}

	_row_label(label, enabled);
	ImGui::BeginDisabled(!enabled);
	if (ImGui::BeginCombo(_id(label).c_str(), shown, ImGuiComboFlags_HeightLarge)) {
		for (int i = 0; i < count; i++) {
			ImGui::PushID(i);
			if (ImGui::Selectable(names[i].c_str(), i == index)) {
				index = i;
			}
			if (i == index) {
				ImGui::SetItemDefaultFocus();
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	} else {
		_remember_focus(self);
		if (const int step = enabled ? _step_by_arrows() : 0; step != 0) {
			index = (index + step + count) % count;
		}
	}
	ImGui::EndDisabled();
	return index != before;
}

bool ui_choice(ShellUi& self, mu::StrView label, mu::Str& name, const mu::Vec<mu::Str>& names, bool enabled) {
	const auto found = std::find(names.begin(), names.end(), name);
	int index = found == names.end() ? 0 : found - names.begin();
	const bool changed = ui_choice(self, label, index, names, enabled);
	if (changed) {
		name = names[index];
	}
	return changed;
}

bool ui_text(ShellUi& self, mu::StrView label, mu::Str& value, int length_max) {
	const auto before = value;
	if (_is_acted_on(self, ShellWidgetKind::TEXT, label, value, true)) {
		if (!self.action.has_value || (int) self.action.value.size() > length_max) {
			_wrong_value(self);
		} else {
			value = self.action.value;
		}
	}
	char buffer[512];
	snprintf(buffer, sizeof buffer, "%s", value.c_str());
	_row_label(label, true);
	if (ImGui::InputText(_id(label).c_str(), buffer, std::min<size_t>(sizeof buffer, length_max + 1))) {
		value = buffer;
	}
	self.finger.is_on_value |= ImGui::IsItemActive();
	_remember_focus(self);
	return value != before;
}

constexpr float CLEAR_WIDTH = 90; // units

bool ui_binding(ShellUi& self, mu::StrView label, const char* keys, bool enabled) {
	const bool scripted = _is_acted_on(self, ShellWidgetKind::BUTTON, label, keys, enabled);
	_row_label(label, enabled);
	ImGui::BeginDisabled(!enabled);
	ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5f});
	const auto id = mu::str_format("{}##{}", keys, label);
	const float width = ImGui::GetContentRegionAvail().x - CLEAR_WIDTH * self.scale - ImGui::GetStyle().ItemSpacing.x;
	const bool pressed = ImGui::Button(id.c_str(), {std::max(width, 1.0f), 0});
	ImGui::PopStyleVar();
	ImGui::EndDisabled();
	_remember_focus(self);
	return (pressed && enabled) || scripted;
}

bool ui_binding_clear(ShellUi& self, mu::StrView label) {
	ImGui::SameLine();
	const auto name = mu::str_format("Clear {}", label);
	const bool scripted = _is_acted_on(self, ShellWidgetKind::BUTTON, name, "", true);
	const bool pressed = ImGui::Button(mu::str_format("Clear##{}", label).c_str(), {CLEAR_WIDTH * self.scale, 0});
	_remember_focus(self);
	return pressed || scripted;
}

///////////////////////////// list /////////////////////////////

bool ui_matches(mu::StrView name, mu::StrView search) {
	const auto same = [](unsigned char a, unsigned char b) { return tolower(a) == tolower(b); };
	while (!search.empty()) {
		const size_t end = std::min(search.find(' '), search.size());
		const auto word = search.substr(0, end);
		if (std::search(name.begin(), name.end(), word.begin(), word.end(), same) == name.end()) {
			return false;
		}
		search.remove_prefix(std::min(end + 1, search.size()));
	}
	return true;
}

bool ui_list(ShellUi& self, mu::StrView label, mu::Str& name, const mu::Vec<mu::Str>& names, float height) {
	const auto before = name;
	ui_text(self, "Search", self.search, 60);
	if (_is_acted_on(self, ShellWidgetKind::LIST, label, name, true)) {
		if (self.action.has_value && std::find(names.begin(), names.end(), self.action.value) != names.end()) {
			name = self.action.value;
		} else {
			_wrong_value(self);
		}
	}

	ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0, 0, 0, 0.25f});
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * self.scale, 8 * self.scale});
	ImGui::BeginChild(_id(label).c_str(), {0, height * self.scale}, ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding);
	int shown = 0;
	for (const auto& other : names) {
		if (!ui_matches(other, self.search)) {
			continue;
		}
		shown++;
		if (ImGui::Selectable(other.c_str(), other == name)) {
			name = other;
		}
		if (other == name && ImGui::IsWindowAppearing()) {
			ImGui::SetScrollHereY();
		}
	}
	if (shown == 0) {
		ImGui::TextDisabled("Nothing has that name");
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();
	return name != before;
}

///////////////////////////// map /////////////////////////////

constexpr float MAP_CELL = 5; // units

glm::ivec2 ui_map_cells(const ShellUi& self) {
	const auto space = ImGui::GetContentRegionAvail();
	return glm::max(glm::ivec2(glm::vec2{space.x, space.y} / (MAP_CELL * self.scale)), 1);
}

// from: of the click to the north west corner, in cells. null if there is nothing
static const UiMap::Mark* _map_pick(const UiMap& map, glm::vec2 from, mu::StrView chosen) {
	constexpr float FINGER = 7, SAME_PLACE = 1.5f; // cells
	const auto place = [&map](const UiMap::Mark& mark) { return glm::vec2{mark.at.x - map.center.x, map.center.y - mark.at.y} / map.metres + glm::vec2(map.cells) / 2.0f; };
	const UiMap::Mark* nearest = nullptr;
	for (const auto& mark : map.marks) {
		const float distance = glm::distance(place(mark), from);
		if (mark.can_be_chosen && distance < FINGER && (!nearest || distance < glm::distance(place(*nearest), from))) {
			nearest = &mark;
		}
	}
	if (!nearest) {
		return nullptr;
	}
	const UiMap::Mark* first = nullptr;
	bool is_next = false;
	for (const auto& mark : map.marks) {
		if (!mark.can_be_chosen || glm::distance(place(mark), place(*nearest)) > SAME_PLACE) {
			continue;
		}
		if (is_next) {
			return &mark;
		}
		first = first ? first : &mark;
		is_next = mark.label == chosen;
	}
	return is_next ? first : nearest;
}

static void _map_draw(const ShellUi& self, const UiMap& map, glm::vec2 corner, mu::StrView chosen) {
	auto& list = *ImGui::GetWindowDrawList();
	const float cell = MAP_CELL * self.scale;
	const auto im = [](glm::vec2 p) { return ImVec2{p.x, p.y}; };
	const auto size = glm::vec2(map.cells) * cell;
	list.PushClipRect(im(corner), im(corner + size), true);
	list.AddRectFilled(im(corner), im(corner + size), IM_COL32(0, 0, 0, 90));

	// Neighbours of the same color are one rectangle, that is some thousands for the wildest coasts. WebGL can't draw more than 65536 corners.
	for (size_t begin = 0; begin < map.colors.size() && list.VtxBuffer.Size < 60000;) {
		size_t end = begin + 1;
		while (end < map.colors.size() && end % map.cells.x != 0 && map.colors[end] == map.colors[begin]) {
			end++;
		}
		// AddRectFilled() makes soft edges, and what is behind them shows between two rows
		const auto edge = [&](size_t x, size_t y) { return im(corner + glm::vec2{x, y} * cell); };
		const size_t x = begin % map.cells.x, y = begin / map.cells.x;
		list.PrimReserve(6, 4);
		list.PrimRect(edge(x, y), edge(x + end - begin, y + 1), map.colors[begin]);
		begin = end;
	}

	const auto place = [&](glm::vec2 at) { return corner + size / 2.0f + glm::vec2{at.x - map.center.x, map.center.y - at.y} / map.metres * cell; };
	const float unit = self.scale;
	const auto is_chosen = [&](const UiMap::Mark& mark) { return mark.can_be_chosen && mark.label == chosen; };
	const auto color_of = [&](const UiMap::Mark& mark) {
		return is_chosen(mark) ? ImGui::GetColorU32(ACCENT) : ImGui::GetColorU32({mark.color.r, mark.color.g, mark.color.b, mark.color.a});
	};
	const auto draw = [&](const UiMap::Mark& mark) {
		const auto p = place(mark.at), to = place(mark.to);
		const auto color = color_of(mark);
		if (mark.is_arrow) {
			constexpr float LENGTH = 13, WIDTH = 7;
			const auto front = (to - p) / std::max(glm::length(to - p), 1e-6f), side = glm::vec2{-front.y, front.x};
			const glm::vec2 corners[] {p + front * LENGTH * unit, p - (front * 0.6f * LENGTH + side * WIDTH) * unit, p - (front * 0.6f * LENGTH - side * WIDTH) * unit};
			list.AddTriangleFilled(im(corners[0]), im(corners[1]), im(corners[2]), color);
			list.AddTriangle(im(corners[0]), im(corners[1]), im(corners[2]), IM_COL32_BLACK, unit);
		} else if (mark.can_be_chosen) {
			const float radius = (is_chosen(mark) ? 7 : 5) * unit;
			list.AddCircleFilled(im(p), radius, color);
			list.AddCircle(im(p), radius, IM_COL32_BLACK, 0, unit);
		} else {
			list.AddLine(im(p), im(to), IM_COL32_BLACK, 5 * unit);
			list.AddLine(im(p), im(to), color, 3 * unit);
			list.AddRectFilled(im(p - 2 * unit), im(p + 2 * unit), color); // it may be shorter than a pixel
		}
	};
	mu::Vec<ImRect> labels(mu::memory::tmp());
	const auto draw_label = [&](const UiMap::Mark& mark) {
		if (mark.label.empty()) {
			return;
		}
		const float height = SMALL_SIZE * unit;
		const auto text = self.font->CalcTextSizeA(height, FLT_MAX, 0, mark.label.c_str());
		const auto at = im(place(mark.at) + glm::vec2{9 * unit, -height / 2});
		const ImRect box(at, {at.x + text.x, at.y + text.y});
		if (std::none_of(labels.begin(), labels.end(), [&box](const ImRect& other) { return other.Overlaps(box); })) {
			labels.push_back(box);
			list.AddText(self.font, height, {at.x + unit, at.y + unit}, IM_COL32_BLACK, mark.label.c_str());
			list.AddText(self.font, height, at, color_of(mark), mark.label.c_str());
		}
	};
	// what is chosen is above the others, and its label has its place before theirs
	for (const bool chosen_ones : {false, true}) {
		for (const auto& mark : map.marks) {
			if (is_chosen(mark) == chosen_ones) {
				draw(mark);
			}
		}
	}
	for (const bool chosen_ones : {true, false}) {
		for (const auto& mark : map.marks) {
			if (is_chosen(mark) == chosen_ones) {
				draw_label(mark);
			}
		}
	}
	list.PopClipRect();
}

bool ui_map(ShellUi& self, mu::StrView label, const UiMap& map, mu::Str& chosen) {
	const float cell = MAP_CELL * self.scale;
	const auto corner = ImGui::GetCursorScreenPos();
	const UiMap::Mark* picked = nullptr;
	if (_is_acted_on(self, ShellWidgetKind::MAP, label, chosen, true)) {
		glm::vec2 at;
		if (sscanf(self.action.value.c_str(), "%f %f", &at.x, &at.y) == 2) {
			picked = _map_pick(map, at * glm::vec2(map.cells), chosen);
		} else {
			_wrong_value(self);
		}
	}
	ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
	if (ImGui::InvisibleButton(_id(label).c_str(), {map.cells.x * cell, map.cells.y * cell})) {
		const auto mouse = ImGui::GetMousePos();
		picked = _map_pick(map, glm::vec2{mouse.x - corner.x, mouse.y - corner.y} / cell, chosen);
	}
	ImGui::PopItemFlag();
	const bool changed = picked && picked->label != chosen;
	if (changed) {
		chosen = picked->label;
	}
	_map_draw(self, map, {corner.x, corner.y}, chosen);
	return changed;
}

///////////////////////////// to read /////////////////////////////

void ui_heading(ShellUi& self, mu::StrView text) {
	ui_gap(self);
	ImGui::PushStyleColor(ImGuiCol_Text, ACCENT);
	ImGui::TextUnformatted(text.data(), text.data() + text.size());
	ImGui::PopStyleColor();
}

void ui_label(ShellUi& self, mu::StrView label, mu::StrView value) {
	self.widgets.push_back(ShellWidget { .kind = ShellWidgetKind::LABEL, .label = mu::Str(label), .value = mu::Str(value), .enabled = true });
	_row_label(label, true);
	ImGui::PushTextWrapPos(0);
	ImGui::TextUnformatted(value.data(), value.data() + value.size());
	ImGui::PopTextWrapPos();
}

void ui_note(ShellUi& self, mu::StrView text, bool is_error) {
	self.widgets.push_back(ShellWidget { .kind = ShellWidgetKind::LABEL, .label = is_error ? "error" : "note", .value = mu::Str(text), .enabled = true });
	ImGui::PushFont(self.font, SMALL_SIZE * self.scale);
	ImGui::PushStyleColor(ImGuiCol_Text, is_error ? ImVec4{1, 0.45f, 0.40f, 1} : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::PushTextWrapPos(0);
	ImGui::TextUnformatted(text.data(), text.data() + text.size());
	ImGui::PopTextWrapPos();
	ImGui::PopStyleColor();
	ImGui::PopFont();
}

void ui_gap(ShellUi& self) {
	ImGui::Dummy({0, 4 * self.scale});
}
