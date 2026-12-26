#include "world.h"

#include <algorithm>

#include "imgui.h"
#include <imgui_internal.h>

#include "nav.h"
#include "radar.h"
#include "shell.h"

// North is up. The land is a picture of what scenery_surface_at() says, all else are lines and letters above it.

constexpr int WIDTH = 960, HEIGHT = 640; // pixels of that picture
constexpr float MARGIN = 1.25f;          // it's that much bigger than what one sees of it, so it can be dragged a little
constexpr int STEP_FIRST = 8;            // pixels, power of two
constexpr float SPAN_MIN = 2e3f, SPAN_MAX = 2e6f; // metres that one sees

static uint32_t _land_color(const Scenery& scenery, glm::vec2 at) {
	constexpr glm::vec3 WATER {0.12f, 0.27f, 0.40f}, LOW {0.33f, 0.42f, 0.27f}, HIGH {0.55f, 0.50f, 0.38f}, SNOW {0.86f, 0.87f, 0.88f};
	const auto ground = scenery_surface_at(scenery, at.x, at.y);
	glm::vec3 color = WATER;
	if (ground.area != AreaKind::WATER) {
		const glm::vec3 LIGHT = glm::normalize(glm::vec3{-1, -1.4f, 1}); // from the north west, as on all maps
		color = glm::mix(LOW, HIGH, glm::smoothstep(50.0f, 1200.0f, -ground.y));
		color = glm::mix(color, SNOW, glm::smoothstep(1800.0f, 3000.0f, -ground.y));
		color *= glm::clamp(1 + 1.3f * (glm::dot(ground.normal, LIGHT) + LIGHT.y), 0.35f, 1.5f); // 1 where it is level
	}
	color = glm::clamp(color, 0.0f, 1.0f);
	return ImGui::ColorConvertFloat4ToU32({color.r, color.g, color.b, 1});
}

// Goes on with the picture for some milliseconds: first a few of its pixels, then all that are between them.
static void _land_update(ShellMap& self, const Scenery& scenery, float pixel) {
	constexpr uint64_t BUDGET = 8'000'000; // ns of each frame
	auto& next = self.next;
	const auto seen = glm::abs(self.center - next.center) + self.seen / 2.0f;
	if (next.pixel != pixel || next.loads != scenery.loads || seen.x > WIDTH * pixel / 2 || seen.y > HEIGHT * pixel / 2) {
		next = { .center = self.center, .pixel = pixel, .loads = scenery.loads };
		self.step = STEP_FIRST;
		self.row = 0;
		self.pixels.resize(WIDTH * HEIGHT);
	}
	const uint64_t begin = SDL_GetTicksNS();
	while (self.step > 0 && SDL_GetTicksNS() - begin < BUDGET) {
		const int step = self.step, y = self.row;
		for (int x = 0; x < WIDTH; x += step) {
			if (step < STEP_FIRST && x % (2 * step) == 0 && y % (2 * step) == 0) {
				continue; // it's there since the last time
			}
			const auto color = _land_color(scenery, next.center + glm::vec2{x + step / 2 - WIDTH / 2, HEIGHT / 2 - y - step / 2} * pixel);
			for (int i = 0; i < step; i++) {
				std::fill_n(&self.pixels[(y + i) * WIDTH + x], step, color);
			}
		}
		self.row += step;
		if (self.row < HEIGHT) {
			continue;
		}
		self.row = 0;
		self.step /= 2;
		if (step > 2 && self.shown.loads == next.loads && self.shown.pixel > 0) {
			continue; // the one of before is better
		}
		auto& picture = *self.picture;
		std::copy(self.pixels.begin(), self.pixels.end(), (uint32_t*) picture.GetPixels());
		if (picture.Status == ImTextureStatus_OK) {
			picture.UsedRect = picture.UpdateRect = {0, 0, WIDTH, HEIGHT};
			picture.Updates.push_back(picture.UpdateRect);
			picture.SetStatus(ImTextureStatus_WantUpdates);
		}
		self.shown = next;
	}
}

static void _picture_make(ShellMap& self) {
	if (!self.picture) {
		self.picture = std::make_shared<ImTextureData>();
		self.picture->Create(ImTextureFormat_RGBA32, WIDTH, HEIGHT);
		self.picture->UseColors = true;
		self.picture->SetStatus(ImTextureStatus_WantCreate);
		ImGui::RegisterUserTexture(self.picture.get());
	}
}

// where the user is in a flight, false if nowhere
static bool _user_place(const World& world, glm::vec3& place, glm::vec3& front) {
	if (const auto* aircraft = world.camera.aircraft) {
		place = aircraft->translation;
		front = aircraft->orientation * glm::vec3{0, 0, 1};
		return true;
	}
	if (const int i = world_find_ground_obj(world, world.vehicle.id); i != -1) {
		place = world.ground_objs[i].translation;
		front = glm::vec3(local_euler_angles_matrix(world.ground_objs[i].angles, {})[2]);
		return true;
	}
	return false;
}

static bool _is_for_user(const StartInfo& start) { return start.iff <= 0; } // the others are for enemies, see flight_setup_begin()

// Around the user, or all places to begin at and all runways. size: of the map, points
static void _view_begin(const World& world, ShellMap& self, glm::vec2 size) {
	constexpr float SPAN_IN_FLIGHT = 25e3f, SPAN = 8e3f, BORDER = 1.2f; // metres, metres at least
	glm::vec3 place {}, front;
	if (world.shell.in_flight && _user_place(world, place, front)) {
		self.center = self.user = {place.x, place.z};
		self.scale = SPAN_IN_FLIGHT / std::min(size.x, size.y);
		return;
	}
	glm::vec2 min {INFINITY}, max {-INFINITY};
	const auto add = [&](const glm::vec3& pos) {
		min = glm::min(min, glm::vec2{pos.x, pos.z});
		max = glm::max(max, glm::vec2{pos.x, pos.z});
	};
	for (const auto& start : world.scenery.start_infos) {
		if (_is_for_user(start)) { add(start.position); }
	}
	for (const auto& runway : world.airports.runways) { add(runway.touchdown); }
	if (!(min.x <= max.x)) {
		min = max = {0, 0};
	}
	self.center = (min + max) / 2.0f;
	const auto needed = glm::max((max - min) * BORDER, SPAN) / size;
	self.scale = std::max(needed.x, needed.y);
}

const StartInfo* map_start_at(const mu::Vec<StartInfo>& starts, glm::vec2 at, float radius, mu::StrView chosen) {
	const auto distance = [](const StartInfo& start, glm::vec2 from) { return glm::distance(from, {start.position.x, start.position.z}); };
	const StartInfo* nearest = nullptr;
	for (const auto& start : starts) {
		if (_is_for_user(start) && distance(start, at) <= radius && (!nearest || distance(start, at) < distance(*nearest, at))) {
			nearest = &start;
		}
	}
	const StartInfo* first = nullptr;
	bool is_next = false;
	for (const auto& start : starts) {
		if (!nearest || !_is_for_user(start) || distance(start, {nearest->position.x, nearest->position.z}) > radius / 4) {
			continue;
		}
		if (is_next) {
			return &start;
		}
		first = first ? first : &start;
		is_next = start.name == chosen;
	}
	return is_next ? first : nearest;
}

// a round number that is at most `most`
static float _round_below(float most) {
	const float power = std::pow(10.0f, std::floor(std::log10(most)));
	return most >= 5 * power ? 5 * power : most >= 2 * power ? 2 * power : power;
}

static void _draw_map(World& world, glm::vec2 size) {
	auto& shell = world.shell;
	auto& self = shell.map;
	const auto& starts = world.scenery.start_infos;
	const auto& io = ImGui::GetIO();
	const float unit = shell.ui.scale;
	const auto corner = self.corner = {ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y};
	if (self.scale == 0) {
		_view_begin(world, self, size);
	}
	glm::vec3 place, front;
	const bool has_user = shell.in_flight && _user_place(world, place, front);
	if (has_user) { // others in a network game don't wait, so he may move
		self.center += glm::vec2{place.x, place.z} - self.user;
		self.user = {place.x, place.z};
	}

	ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true); // keys choose from the list above it
	ImGui::InvisibleButton("map", {size.x, size.y});
	ImGui::PopItemFlag();
	const bool is_held = ImGui::IsItemActive();
	const auto at = [&](glm::vec2 point) { // world x and z
		const auto from_middle = point - corner - size / 2.0f;
		return self.center + glm::vec2{from_middle.x, -from_middle.y} * self.scale;
	};
	const glm::vec2 mouse {io.MousePos.x, io.MousePos.y};
	const float near = 16 * unit * self.scale, dragged = 6 * unit;
	shell.ui.finger.is_on_value |= is_held; // the map moves with the finger and not the menu
	const auto* pointed = !shell.in_flight && ImGui::IsItemHovered() ? map_start_at(starts, at(mouse), near, shell.setup.player.start) : nullptr;
	if (is_held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, dragged)) {
		self.center += glm::vec2{-io.MouseDelta.x, io.MouseDelta.y} * self.scale;
	} else if (ImGui::IsItemDeactivated() && io.MouseDragMaxDistanceSqr[0] < dragged * dragged && pointed) {
		shell.setup.player.start = pointed->name;
	}
	if (ImGui::IsItemHovered() && io.MouseWheel != 0) {
		const auto below = at(mouse);
		self.scale *= std::pow(1.2f, -io.MouseWheel);
		self.scale = glm::clamp(self.scale, SPAN_MIN / size.x, SPAN_MAX / size.x);
		self.center += below - at(mouse); // which stays there
	}
	self.scale = glm::clamp(self.scale, SPAN_MIN / size.x, SPAN_MAX / size.x);
	self.seen = size * self.scale;

	_picture_make(self);
	_land_update(self, world.scenery, MARGIN * std::max(self.seen.x / WIDTH, self.seen.y / HEIGHT));

	auto& draw = *ImGui::GetWindowDrawList();
	auto* font = ImGui::GetFont();
	const float text_size = 13 * unit;
	const auto accent = ImGui::GetColorU32(ImGuiCol_CheckMark), white = ImGui::GetColorU32(ImGuiCol_Text), black = IM_COL32(0, 0, 0, 200);
	const auto to_point = [&](glm::vec2 pos) {
		const auto from_middle = (pos - self.center) / self.scale;
		return ImVec2 {corner.x + size.x / 2 + from_middle.x, corner.y + size.y / 2 - from_middle.y};
	};
	const auto text = [&](ImVec2 point, ImU32 color, mu::StrView str) {
		draw.AddText(font, text_size, {point.x + unit, point.y + unit}, black, str.data(), str.data() + str.size());
		draw.AddText(font, text_size, point, color, str.data(), str.data() + str.size());
	};
	draw.PushClipRect({corner.x, corner.y}, {corner.x + size.x, corner.y + size.y}, true);
	draw.AddRectFilled({corner.x, corner.y}, {corner.x + size.x, corner.y + size.y}, IM_COL32(20, 32, 44, 255));
	if (self.shown.loads == world.scenery.loads && self.shown.pixel > 0) {
		const auto half = glm::vec2{WIDTH, HEIGHT} * self.shown.pixel / 2.0f;
		draw.AddImage(self.picture->GetTexRef(), to_point(self.shown.center + glm::vec2{-half.x, half.y}), to_point(self.shown.center + glm::vec2{half.x, -half.y}));
	}

	mu::Vec<ImRect> labels(mu::memory::tmp());
	const auto label = [&](ImVec2 point, ImU32 color, mu::StrView name) { // false if another one is there already
		if (name.empty()) {
			return false;
		}
		const ImVec2 begin {point.x + 11 * unit, point.y - text_size / 2}, letters = font->CalcTextSizeA(text_size, FLT_MAX, 0, name.data(), name.data() + name.size());
		const ImRect box {begin, {begin.x + letters.x, begin.y + letters.y}};
		if (std::any_of(labels.begin(), labels.end(), [&](const ImRect& other) { return other.Overlaps(box); })) {
			return false;
		}
		labels.push_back(box);
		text(begin, color, name);
		return true;
	};
	auto runways = world.airports.runways;
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (Runway deck; world.ground_objs[i].visible && runway_on_ground_obj(world, i, deck)) {
			runways.push_back(deck);
		}
	}
	const auto begin_of = [](const Runway& runway) {
		return glm::vec2{runway.touchdown.x, runway.touchdown.z} + glm::vec2{runway.dir.z, -runway.dir.x} * runway.middle - glm::vec2{runway.dir.x, runway.dir.z} * runway.before;
	};
	for (const auto& runway : runways) {
		const auto begin = to_point(begin_of(runway)), end = to_point(begin_of(runway) + glm::vec2{runway.dir.x, runway.dir.z} * (runway.before + runway.after));
		const float width = std::max(runway.width / self.scale, 2.5f * unit);
		draw.AddLine(begin, end, black, width + 2 * unit);
		draw.AddLine(begin, end, IM_COL32(235, 235, 235, 255), width);
	}

	if (shell.in_flight) {
		const auto arrow = [&](const glm::vec3& place, const glm::vec3& front, ImU32 color) {
			const auto middle = to_point({place.x, place.z});
			const auto ahead = normalize_or_zero(glm::vec3{front.x, 0, front.z}) * 11.0f * unit;
			const ImVec2 f {ahead.x, -ahead.z}, r {-f.y, f.x}; // on the screen
			const ImVec2 points[] {{middle.x + f.x, middle.y + f.y}, {middle.x - (f.x - r.x) * 0.7f, middle.y - (f.y - r.y) * 0.7f},
				{middle.x - (f.x + r.x) * 0.7f, middle.y - (f.y + r.y) * 0.7f}};
			draw.AddTriangleFilled(points[0], points[1], points[2], color);
			draw.AddTriangle(points[0], points[1], points[2], black, unit);
		};
		if (const auto* player = world.camera.aircraft) {
			for (const auto& other : world.aircrafts) {
				if (radar_sees(world, *player, other)) {
					arrow(other.translation, other.orientation * glm::vec3{0, 0, 1}, other.iff == player->iff ? IM_COL32(110, 190, 255, 255) : IM_COL32(255, 77, 64, 255));
				}
			}
		}
		if (has_user) {
			arrow(place, front, accent);
		}
	} else {
		const auto point_of = [&](const StartInfo& start) { return to_point({start.position.x, start.position.z}); };
		const auto& chosen = shell.setup.player.start;
		const StartInfo* shown = nullptr; // the first one if nothing is chosen
		for (const auto& start : starts) {
			if (_is_for_user(start)) {
				draw.AddCircleFilled(point_of(start), 5 * unit, black);
				draw.AddCircleFilled(point_of(start), 3.5f * unit, white);
				if (!shown || (start.name == chosen && shown->name != chosen)) {
					shown = &start;
				}
			}
		}
		if (shown) { // above all the others
			draw.AddCircleFilled(point_of(*shown), 8 * unit, black);
			draw.AddCircleFilled(point_of(*shown), 6 * unit, accent);
			label(point_of(*shown), accent, shown->name);
		}
		if (pointed && pointed != shown) {
			if (const auto point = point_of(*pointed); !label(point, white, pointed->name)) {
				label({point.x, point.y + text_size}, white, pointed->name); // the next one at the same place
			}
		}
		for (const auto& start : starts) {
			if (_is_for_user(start) && &start != shown && &start != pointed) {
				label(point_of(start), white, start.name);
			}
		}
	}
	for (const auto& runway : runways) {
		label(to_point(begin_of(runway)), white, runway.name);
	}

	const float length = _round_below(size.x / 4 * self.scale);
	const ImVec2 left {corner.x + 14 * unit, corner.y + size.y - 14 * unit}, right {left.x + length / self.scale, left.y};
	draw.AddLine(left, right, black, 5 * unit);
	draw.AddLine(left, right, white, 2 * unit);
	text({left.x, left.y - text_size - 5 * unit}, white, length >= 1000 ? mu::str_tmpf("{} km", length / 1000) : mu::str_tmpf("{} m", length));
	const ImVec2 north {corner.x + size.x - 22 * unit, corner.y + 14 * unit};
	draw.AddTriangleFilled({north.x, north.y}, {north.x + 6 * unit, north.y + 14 * unit}, {north.x - 6 * unit, north.y + 14 * unit}, white);
	text({north.x - 4 * unit, north.y + 16 * unit}, white, "N");
	draw.PopClipRect();
}

void shell_draw_map(World& world) {
	auto& shell = world.shell;
	auto& self = shell.map;
	if (!shell.in_flight && (world.scenery.scenery_template.name != shell.setup.scenery || world.scenery.should_be_loaded)) {
		self.scale = 0;
		ui_note(shell.ui, "Loading");
	} else {
		glm::vec3 place, front;
		if (Runway runway; shell.in_flight && _user_place(world, place, front) && runway_find_nearest(world, place, 0, false, runway)) {
			const auto way = runway.touchdown - place;
			ui_label(shell.ui, "Runway to land on", mu::str_tmpf("{} {:.1f} miles, heading {:03}", runway.name,
				glm::length(glm::vec2{way.x, way.z}) / NAUTICAL_MILE, nav_compass_degrees(world, heading_of(way))));
		}
		if (!shell.in_flight) {
			const auto before = shell.setup.player.start;
			shell_draw_start_choice(world);
			const auto& starts = world.scenery.start_infos;
			const auto chosen = std::find_if(starts.begin(), starts.end(), [&](const StartInfo& start) { return start.name == shell.setup.player.start; });
			if (shell.setup.player.start != before && chosen != starts.end()) {
				const glm::vec2 pos {chosen->position.x, chosen->position.z}, away = glm::abs(pos - self.center);
				self.center = away.x > self.seen.x / 2 || away.y > self.seen.y / 2 ? pos : self.center;
			}
		}
		const auto left = ImGui::GetContentRegionAvail();
		_draw_map(world, {std::max(left.x, 50.0f), std::max(left.y, 50.0f)});
	}
	ui_footer(shell.ui);
	if (ui_button(shell.ui, "Back", true, 160)) {
		shell_back(world);
	}
	constexpr float ZOOM = 1.6f;
	ui_same_line(shell.ui);
	if (ui_button(shell.ui, "Zoom in", true, 120)) {
		self.scale /= ZOOM;
	}
	ui_same_line(shell.ui);
	if (ui_button(shell.ui, "Zoom out", true, 120)) {
		self.scale *= ZOOM;
	}
}
