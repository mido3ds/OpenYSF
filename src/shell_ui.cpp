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

void ui_scroll_by_arrows(ShellUi&) {
	constexpr float ROWS = 3;
	const auto& g = *GImGui;
	if (ImGui::GetCurrentWindow()->Appearing) {
		ImGui::SetScrollY(0); // it was another text
	} else if (g.NavMoveSubmitted && (g.NavMoveDir == ImGuiDir_Up || g.NavMoveDir == ImGuiDir_Down)) {
		const float way = ROWS * ImGui::GetTextLineHeightWithSpacing() * (g.NavMoveDir == ImGuiDir_Up ? -1 : 1);
		ImGui::SetScrollY(glm::clamp(ImGui::GetScrollY() + way, 0.0f, ImGui::GetScrollMaxY()));
		ImGui::NavMoveRequestCancel();
	}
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

bool ui_list(ShellUi& self, mu::StrView label, mu::Str& name, const mu::Vec<mu::Str>& names, float height, const mu::Vec<mu::Str>& notes) {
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
	for (size_t i = 0; i < names.size(); i++) {
		const auto& other = names[i];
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
		if (i < notes.size() && !notes[i].empty()) {
			const float left = ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(notes[i].c_str()).x;
			ImGui::SameLine(std::max(left, ImGui::CalcTextSize(other.c_str()).x + ImGui::GetStyle().ItemSpacing.x));
			ImGui::TextDisabled("%s", notes[i].c_str());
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
	ImGui::PushFont(self.font, SMALL_SIZE * self.scale);
	ImGui::PushStyleColor(ImGuiCol_Text, is_error ? ImVec4{1, 0.45f, 0.40f, 1} : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ui_paragraph(self, is_error ? "error" : "note", text);
	ImGui::PopStyleColor();
	ImGui::PopFont();
}

void ui_paragraph(ShellUi& self, mu::StrView label, mu::StrView text) {
	self.widgets.push_back(ShellWidget { .kind = ShellWidgetKind::LABEL, .label = mu::Str(label), .value = mu::Str(text), .enabled = true });
	ImGui::PushTextWrapPos(0);
	ImGui::TextUnformatted(text.data(), text.data() + text.size());
	ImGui::PopTextWrapPos();
}

void ui_gap(ShellUi& self) {
	ImGui::Dummy({0, 4 * self.scale});
}

///////////////////////////// pictures /////////////////////////////

void ui_picture_make(std::shared_ptr<ImTextureData>& self, int width, int height) {
	if (!self) {
		self = std::make_shared<ImTextureData>();
		self->Create(ImTextureFormat_RGBA32, width, height);
		self->UseColors = true;
		self->SetStatus(ImTextureStatus_WantCreate);
		ImGui::RegisterUserTexture(self.get());
	}
}

void ui_picture_changed(ImTextureData& self) {
	if (self.Status == ImTextureStatus_OK) {
		self.UsedRect = self.UpdateRect = {0, 0, (unsigned short) self.Width, (unsigned short) self.Height};
		self.Updates.push_back(self.UpdateRect);
		self.SetStatus(ImTextureStatus_WantUpdates);
	}
}

void ui_picture(ShellUi& self, ImTextureData& picture, glm::vec2 part) {
	const ImVec2 size {picture.Width * part.x * self.scale, picture.Height * part.y * self.scale};
	const float fits = std::min(1.0f, ImGui::GetContentRegionAvail().x / size.x);
	ImGui::Image(picture.GetTexRef(), {size.x * fits, size.y * fits}, {0, 0}, {part.x, part.y});
}
