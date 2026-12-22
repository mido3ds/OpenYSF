#include "imgui.h"

#include "world.h"

constexpr float IMGUI_WNDS_BG_ALPHA = 0.8f;

constexpr float MIN_SPEED = 0.0f;
constexpr float MAX_SPEED = 50.0f;

// the start that the user has just chosen, or nullptr
static const StartInfo* _start_info_combo(const World& world) {
	static const StartInfo ORIGIN { .name = "-NULL-" };
	const StartInfo* chosen = nullptr;
	if (ImGui::BeginCombo("Start Pos", "move to..")) {
		if (ImGui::Selectable(ORIGIN.name.c_str())) {
			chosen = &ORIGIN;
		}
		for (const auto& start_info : world.scenery.start_infos) {
			if (ImGui::Selectable(start_info.name.c_str())) {
				chosen = &start_info;
			}
		}
		ImGui::EndCombo();
	}
	return chosen;
}

// the template called `name`, which the user can change, or end() if there are none
template<typename Templates>
static auto _template_combo(const char* label, const Templates& templates, mu::Str& name) {
	auto selected = templates.find(name);
	if (selected == templates.end()) {
		selected = templates.begin();
	}
	if (ImGui::BeginCombo(label, selected == templates.end() ? "" : selected->first.c_str())) {
		for (auto it = templates.begin(); it != templates.end(); it++) {
			if (ImGui::Selectable(it->first.c_str(), it == selected)) {
				name = it->first;
				selected = it;
			}
		}
		ImGui::EndCombo();
	}
	return selected;
}

namespace sys {

	void imgui_init(World& world) {
		DEF_SYSTEM

		IMGUI_CHECKVERSION();
		if (ImGui::CreateContext() == nullptr) {
			mu::panic("failed to create imgui context");
		}
		if (ImPlot::CreateContext() == nullptr) {
			mu::panic("failed to create implot context");
		}

		ImGui::StyleColorsDark();

		if (!ImGui_ImplSDL2_InitForOpenGL(world.sdl_window, world.sdl_gl_context)) {
			mu::panic("failed to init imgui implementation for SDL2");
		}

		if (!ImGui_ImplOpenGL3_Init("#version 330")) {
			mu::panic("failed to init imgui implementation for OpenGL3");
		}

		world.imgui_ini_file_path = mu::str_format("{}/{}", mu::folder_config(mu::memory::tmp()), "open-ysf-imgui.ini");
		// headless runs must not change where the user left the windows
		ImGui::GetIO().IniFilename = world.headless ? nullptr : world.imgui_ini_file_path.c_str();
	}

	void imgui_free(World& world) {
		DEF_SYSTEM

		ImGui_ImplOpenGL3_Shutdown();
		ImGui_ImplSDL2_Shutdown();
		ImPlot::DestroyContext();
		ImGui::DestroyContext();
	}

	void imgui_rendering_begin(World& world) {
		DEF_SYSTEM

		ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
		if (world.headless) {
			// the hidden window has another size, and no real mouse over it
			auto& io = ImGui::GetIO();
			io.DisplaySize = ImVec2(world.headless_size.x, world.headless_size.y);
			io.DisplayFramebufferScale = {1, 1};
			io.MousePos = ImVec2(world.events.mouse_pos.x, world.events.mouse_pos.y);
		}
        ImGui::NewFrame();
	}

	void imgui_rendering_end(World& world) {
		DEF_SYSTEM

		ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
	}

	void imgui_logs_window(World& world) {
		DEF_SYSTEM

		ImGui::SetNextWindowBgAlpha(IMGUI_WNDS_BG_ALPHA);
		if (ImGui::Begin("Logs")) {
			ImGui::Checkbox("Auto-Scroll", &world.imgui_window_logger.auto_scrolling);
			ImGui::SameLine();
			ImGui::Checkbox("Wrapped", &world.imgui_window_logger.wrapped);
			ImGui::SameLine();
			if (ImGui::Button("Clear")) {
				world.imgui_window_logger.logs.clear();
				arena_reset(world.imgui_window_logger._arena);
				world.imgui_window_logger.last_scrolled_line = 0;
			}

			if (ImGui::BeginChild("logs child", {}, false, world.imgui_window_logger.wrapped? 0:ImGuiWindowFlags_HorizontalScrollbar)) {
				ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2 {0, 0});
				ImGuiListClipper clipper(world.imgui_window_logger.logs.size());
				while (clipper.Step()) {
					for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
						if (world.imgui_window_logger.wrapped) {
							ImGui::TextWrapped("%s", world.imgui_window_logger.logs[i].c_str());
						} else {
							auto log = world.imgui_window_logger.logs[i];
							ImGui::TextUnformatted(&log[0], &log[log.size()-1]);
						}
					}
				}
				ImGui::PopStyleVar();

				// scroll
				if (world.imgui_window_logger.auto_scrolling) {
					if (world.imgui_window_logger.last_scrolled_line != world.imgui_window_logger.logs.size()) {
						world.imgui_window_logger.last_scrolled_line = world.imgui_window_logger.logs.size();
						ImGui::SetScrollHereY();
					}
				}
			}
			ImGui::EndChild();
		}
		ImGui::End();
	}

	void imgui_overlay_text(World& world) {
		DEF_SYSTEM

		const float PAD = 10.0f;
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		ImVec2 work_pos = viewport->WorkPos; // Use work area to avoid menu-bar/task-bar, if any!
		const ImVec2 window_pos {
			work_pos.x + viewport->WorkSize.x - PAD,
			work_pos.y + PAD,
		};
		const ImVec2 window_pos_pivot { 1.0f, 0.0f };
		ImGui::SetNextWindowPos(window_pos, ImGuiCond_Always, window_pos_pivot);
		ImGui::SetNextWindowSize(ImVec2 {300, 0}, ImGuiCond_Always);
		ImGui::SetNextWindowBgAlpha(0.35f);

		if (ImGui::Begin("Overlay Info", nullptr, ImGuiWindowFlags_NoDecoration
			| ImGuiWindowFlags_NoSavedSettings
			| ImGuiWindowFlags_NoFocusOnAppearing
			| ImGuiWindowFlags_NoNav
			| ImGuiWindowFlags_NoMove)) {
			for (const auto& line : world.text_overlay_list) {
				ImGui::TextWrapped("%s", mu::str_tmpf("> {}", line).c_str());
			}
		}
		ImGui::End();
	}

	void imgui_debug_window(World& world) {
		DEF_SYSTEM

		ImGui::SetNextWindowBgAlpha(IMGUI_WNDS_BG_ALPHA);
		if (ImGui::Begin("Debug")) {
			if (ImGui::TreeNode("Window")) {
				ImGui::Checkbox("Limit FPS", &world.settings.should_limit_fps);
				ImGui::BeginDisabled(!world.settings.should_limit_fps); {
					ImGui::InputInt("FPS", &world.settings.fps_limit, 1, 5);
				}
				ImGui::EndDisabled();

				int size[2];
				SDL_GetWindowSize(world.sdl_window, &size[0], &size[1]);
				const bool width_changed = ImGui::InputInt("Width", &size[0]);
				const bool height_changed = ImGui::InputInt("Height", &size[1]);
				if (width_changed || height_changed) {
					signal_fire(world.signals.wnd_configs_changed);
					SDL_SetWindowSize(world.sdl_window, size[0], size[1]);
				}

				MyImGui::EnumsCombo("Angle Max", &world.settings.current_angle_max, {
					{DEGREES_MAX, "DEGREES_MAX"},
					{RADIANS_MAX, "RADIANS_MAX"},
					{YS_MAX,      "YS_MAX"},
				});

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Projection")) {
				if (ImGui::Button("Reset")) {
					world.projection = {};
					signal_fire(world.signals.wnd_configs_changed);
				}

				ImGui::InputFloat("near", &world.projection.near, 1, 10);
				ImGui::InputFloat("far", &world.projection.far, 1, 10);
				ImGui::DragFloat("fovy (1/zoom)", &world.projection.fovy, 1, 1, 45);

				if (ImGui::Checkbox("custom aspect", &world.settings.custom_aspect_ratio) && !world.settings.custom_aspect_ratio) {
					signal_fire(world.signals.wnd_configs_changed);
				}
				ImGui::BeginDisabled(!world.settings.custom_aspect_ratio);
					ImGui::InputFloat("aspect", &world.projection.aspect, 1, 10);
				ImGui::EndDisabled();

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Camera")) {
				if (ImGui::Button("Reset")) {
					// these come from the world, not from the user
					world.camera = { .aircraft = world.camera.aircraft, .tower_viewpoints = std::move(world.camera.tower_viewpoints) };
				}

				const int tracked_model_index = player_index(world);
				if (ImGui::BeginCombo("Tracked Model", world.camera.aircraft ? mu::str_tmpf("Model[{}]", tracked_model_index).c_str() : "-NULL-")) {
					if (ImGui::Selectable("-NULL-", world.camera.aircraft == nullptr)) {
						world.camera.aircraft = nullptr;
					}
					for (size_t j = 0; j < world.aircrafts.size(); j++) {
						if (ImGui::Selectable(mu::str_tmpf("Model[{}]", j).c_str(), (int) j == tracked_model_index)) {
							world.camera.aircraft = &world.aircrafts[j];
						}
					}

					ImGui::EndCombo();
				}

				if (world.camera.aircraft) {
					ImGui::DragFloat("zoom", &world.camera.zoom_multiplier, 1, 5, 100);

					ImGui::Checkbox("Rotate Around", &world.camera.enable_rotating_around);
				} else {
					if (const auto* start = _start_info_combo(world)) {
						world.camera.position = start->position;
					}

					ImGui::DragFloat("movement_speed", &world.camera.movement_speed, 5, 50, 1000);
					ImGui::DragFloat("mouse_sensitivity", &world.camera.mouse_sensitivity, 1, 0.5, 10);
					ImGui::DragFloat3("world_up", glm::value_ptr(world.camera.world_up), 1, -100, 100);
					ImGui::DragFloat3("front", glm::value_ptr(world.camera.front), 0.1, -1, 1);
					ImGui::DragFloat3("right", glm::value_ptr(world.camera.right), 1, -100, 100);
					ImGui::DragFloat3("up", glm::value_ptr(world.camera.up), 1, -100, 100);

				}

				ImGui::SliderAngle("yaw", &world.camera.yaw, -89, 89);
				ImGui::SliderAngle("pitch", &world.camera.pitch, -179, 179);

				ImGui::DragFloat3("position", glm::value_ptr(world.camera.position), 1, -100, 100);

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Rendering")) {
				if (ImGui::Button("Reset")) {
					world.settings.rendering = {};
				}

				MyImGui::EnumsCombo("Polygon Mode", &world.settings.rendering.polygon_mode, {
					{GL_POINT, "GL_POINT"},
					{GL_LINE,  "GL_LINE"},
					{GL_FILL,  "GL_FILL"},
				});

				MyImGui::EnumsCombo("Regular Mesh Primitives", &world.settings.rendering.primitives_type, {
					{GL_POINTS,          "GL_POINTS"},
					{GL_LINES,           "GL_LINES"},
					{GL_LINE_LOOP,       "GL_LINE_LOOP"},
					{GL_LINE_STRIP,      "GL_LINE_STRIP"},
					{GL_TRIANGLES,       "GL_TRIANGLES"},
					{GL_TRIANGLE_STRIP,  "GL_TRIANGLE_STRIP"},
					{GL_TRIANGLE_FAN,    "GL_TRIANGLE_FAN"},
				});

				MyImGui::EnumsCombo("Anti-aliasing", &world.settings.rendering.samples, {
					{0, "off"}, {2, "2x"}, {4, "4x"}, {8, "8x"},
				});
				ImGui::DragFloat("HUD Line Width", &world.settings.rendering.hud_line_width, 0.1f, 0.5f, 100);

				ImGui::Separator();
				ImGui::Checkbox("Shadows", &world.settings.rendering.shadows);
				ImGui::Checkbox("Lighting", &world.settings.rendering.lighting);
				if (world.settings.rendering.lighting) {
					ImGui::ColorEdit3("Ambient", (float*)&world.settings.rendering.ambient_color);
					ImGui::DragFloat3("Light Dir", (float*)&world.settings.rendering.light_dir, 0.01f, -1.0f, 1.0f);
				}

			ImGui::Separator();
			ImGui::Checkbox("Fog", &world.settings.rendering.fog_enabled);
			ImGui::DragFloat("Visibility (m)", &world.environment.visibility, 100, 50, 100000);
			ImGui::Checkbox("Night", &world.environment.night);

			auto& clouds = world.environment.clouds;
			for (int i = 0; i < (int) clouds.size(); i++) {
				ImGui::PushID(i);
				ImGui::SliderFloat("Cloud Coverage", &clouds[i].coverage, 0, 1);
				ImGui::DragFloatRange2("Cloud Bottom, Top (m)", &clouds[i].bottom, &clouds[i].top, 10, 0, 20000);
				const bool remove = ImGui::Button("Remove Clouds");
				ImGui::PopID();
				if (remove) {
					clouds.erase(clouds.begin() + i--);
				}
			}
			if (ImGui::Button("Add Clouds")) {
				clouds.push_back(CloudLayer { .coverage = 0.5f, .bottom = 1000, .top = 1200 });
			}
			ImGui::Checkbox("Solid Clouds", &world.settings.rendering.solid_clouds);
			ImGui::DragFloat3("Wind (m/s to east, down, north)", glm::value_ptr(world.wind), 0.1f, -100, 100);
			ImGui::DragFloat("Turbulence (m/s)", &world.environment.turbulence, 0.1f, 0, 30);
			ImGui::DragFloat("Smoke Time (s)", &world.settings.rendering.smoke_secs, 1, 1, 300);
			ImGui::SliderInt("Smoke Steps", &world.settings.rendering.smoke_steps, 1, 30);
			ImGui::Text("%d particles, %d trail points", effects_count_particles(world), effects_count_trail_points(world));

			ImGui::TreePop();
			}

			if (ImGui::TreeNode("HUD")) {
				if (ImGui::Button("Reset")) {
					world.settings.hud = {};
				}

				ImGui::Checkbox("Enable HUD", &world.settings.hud.enabled);
				ImGui::Checkbox("Geoms Demo", &world.settings.hud.geoms_demo);

				ImGui::Separator();
				ImGui::Text("Heading Indicator");
				ImGui::DragFloat2("Pos##hdg", glm::value_ptr(world.settings.hud.heading.position), 0.005f, 0.0f, 1.0f);
				ImGui::DragFloat("Radius##hdg", &world.settings.hud.heading.radius, 0.002f, 0.01f, 0.5f);
				ImGui::ColorEdit4("Color##hdg", glm::value_ptr(world.settings.hud.heading.color));

				ImGui::Separator();
				ImGui::Text("VSI");
				ImGui::DragFloat2("Pos##vsi", glm::value_ptr(world.settings.hud.vsi.position), 0.005f, 0.0f, 1.0f);
				ImGui::DragFloat("Radius##vsi", &world.settings.hud.vsi.radius, 0.002f, 0.01f, 0.5f);
				ImGui::ColorEdit4("Color##vsi", glm::value_ptr(world.settings.hud.vsi.color));
				ImGui::ColorEdit4("Arc Bg##vsi", glm::value_ptr(world.settings.hud.vsi.arc_color));

				ImGui::Separator();
				ImGui::Text("ADI");
				ImGui::DragFloat2("Pos##adi", glm::value_ptr(world.settings.hud.adi.position), 0.005f, 0.0f, 1.0f);
				ImGui::DragFloat("Radius##adi", &world.settings.hud.adi.radius, 0.002f, 0.01f, 0.5f);
				ImGui::ColorEdit4("Outline##adi", glm::value_ptr(world.settings.hud.adi.color));

				ImGui::Separator();
				ImGui::Text("AoA Indicator");
				ImGui::DragFloat2("Pos##aoa", glm::value_ptr(world.settings.hud.aoa.position), 0.005f, 0.0f, 1.0f);
				ImGui::DragFloat("Height##aoa", &world.settings.hud.aoa.height, 0.005f, 0.05f, 0.5f);
				ImGui::ColorEdit4("Ticks##aoa", glm::value_ptr(world.settings.hud.aoa.tick_color));
				ImGui::ColorEdit4("Labels##aoa", glm::value_ptr(world.settings.hud.aoa.label_color));
				ImGui::ColorEdit4("Indicator##aoa", glm::value_ptr(world.settings.hud.aoa.indicator_color));
				ImGui::DragFloat2("Tri Offset##aoa", glm::value_ptr(world.settings.hud.aoa.indicator_offset), 0.002f, -0.1f, 0.1f);

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Axes Rendering")) {
				ImGui::Checkbox("On Top", &world.canvas.axes.on_top);
				ImGui::DragFloat("Line Width", &world.canvas.axes.line_width, 0.1f, 0.5f, 100);

				ImGui::BulletText("World Axis:");
				if (ImGui::Button("Reset")) {
					world.settings.world_axis = {};
				}
				ImGui::Checkbox("Enabled", &world.settings.world_axis.enabled);
				ImGui::DragFloat2("Position", glm::value_ptr(world.settings.world_axis.position), 0.05, -1, 1);
				ImGui::DragFloat("Scale", &world.settings.world_axis.scale, .05, 0, 1);

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Lines Rendering")) {
				ImGui::DragFloat("Line Width", &world.canvas.lines.line_width, 0.1f, 0.5f, 100);
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Physics")) {
				ImGui::Checkbox("Handle Collision", &world.settings.handle_collision);
				ImGui::Checkbox("Mid Air Collision", &world.settings.mid_air_collision);
				ImGui::Checkbox("No Tail Strike Accident", &world.settings.no_tail_strike);
				ImGui::Checkbox("Can Land Anywhere", &world.settings.can_land_anywhere);
				ImGui::Checkbox("Break By Overstress", &world.settings.overstress);
				ImGui::SliderFloat("Brake Coeff", &world.settings.brake_coeff, 0.0f, 1.0f);
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Audio")) {
				for (const auto& [_, buf] : world.audio_buffers) {
					ImGui::PushID(buf.file_path.c_str());

					if (ImGui::Button("Play")) {
						audio_device_play(world.audio_device, buf);
					}

					ImGui::SameLine();
					if (ImGui::Button("Loop")) {
						audio_device_play_looped(world.audio_device, buf);
					}

					ImGui::SameLine();
					ImGui::BeginDisabled(audio_device_is_playing(world.audio_device, buf) == false);
					if (ImGui::Button("Stop")) {
						audio_device_stop(world.audio_device, buf);
					}
					ImGui::EndDisabled();

					ImGui::SameLine();
					ImGui::TextUnformatted(mu::Str(mu::file_get_base_name(buf.file_path), mu::memory::tmp()).c_str());

					ImGui::PopID();
				}

				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Systems")) {
				int enabled_count = 0;
				uint64_t total_latency = 0;
				uint64_t max_latency = 0;
				for (auto& sysinfo : world.sysmon.systems) {
					if (sysinfo.enabled) {
						enabled_count++;
						total_latency += sysinfo.latency_micros;
						max_latency = std::max(max_latency, sysinfo.latency_micros);
					}
				}

				ImGui::TextUnformatted(mu::str_tmpf("Total Systems: {}", world.sysmon.systems.size()).c_str());
				ImGui::TextUnformatted(mu::str_tmpf("Enabled: {}", enabled_count).c_str());
				ImGui::TextUnformatted(mu::str_tmpf("Total Latency: {}", total_latency).c_str());
				ImGui::TextUnformatted(mu::str_tmpf("Max Latest Avg: {}", max_latency).c_str());

				for (auto& sysinfo : world.sysmon.systems) {
					if (ImGui::TreeNode(sysinfo.name.c_str())) {
						ImGui::TextUnformatted(mu::str_tmpf("latency (micros): last {}, avg {}, min {}, max {}",
							sysinfo.latency_micros, sysinfo.latency_micros_avg, sysinfo.latency_micros_min, sysinfo.latency_micros_max).c_str());
						ImGui::Checkbox("enabled", &sysinfo.enabled);

						ImGui::TreePop();
					}
				}

				ImGui::TreePop();
			}

			ImGui::Separator();
			ImGui::Text("Scenery");

			if (ImGui::BeginCombo("##scenery.name", world.scenery.scenery_template.name.c_str())) {
				for (const auto& [name, scenery_template] : world.scenery_templates) {
					if (ImGui::Selectable(name.c_str(), scenery_template.name == world.scenery.scenery_template.name)) {
						world.scenery.scenery_template = scenery_template;
						world.scenery.should_be_loaded = true;
					}
				}

				ImGui::EndCombo();
			}
			ImGui::SameLine();
			if (ImGui::Button("Reload")) {
				world.scenery.should_be_loaded = true;
			}

			std::function<void(Field&)> render_field_imgui;
			render_field_imgui = [&render_field_imgui, current_angle_max=world.settings.current_angle_max](Field& field) {
				if (ImGui::TreeNode(mu::str_tmpf("Field {}", field.name).c_str())) {
					MyImGui::EnumsCombo("ID", &field.id, {
						{FieldID::NONE, "NONE"},
						{FieldID::RUNWAY, "RUNWAY"},
						{FieldID::TAXIWAY, "TAXIWAY"},
						{FieldID::AIRPORT_AREA, "AIRPORT_AREA"},
						{FieldID::ENEMY_TANK_GENERATOR, "ENEMY_TANK_GENERATOR"},
						{FieldID::FRIENDLY_TANK_GENERATOR, "FRIENDLY_TANK_GENERATOR"},
						{FieldID::TOWER, "TOWER"},
						{FieldID::VIEW_POINT, "VIEW_POINT"},
					});

					MyImGui::EnumsCombo("Default Area", &field.default_area, {
						{AreaKind::LAND, "LAND"},
						{AreaKind::WATER, "WATER"},
						{AreaKind::NOAREA, "NOAREA"},
					});
					ImGui::ColorEdit3("Sky Color", glm::value_ptr(field.sky_color));
					ImGui::ColorEdit3("GND Color", glm::value_ptr(field.ground_color));
					ImGui::Checkbox("GND Specular", &field.ground_specular);

					ImGui::Checkbox("Visible", &field.visible);

					ImGui::DragFloat3("Translation", glm::value_ptr(field.translation));
					MyImGui::SliderAngle3("Rotation", &field.rotation, current_angle_max);

					ImGui::BulletText("Sub Fields:");
					for (auto& subfield : field.subfields) {
						render_field_imgui(subfield);
					}

					ImGui::BulletText("TerrMesh: %d", (int)field.terr_meshes.size());
					for (auto& terr_mesh : field.terr_meshes) {
						if (ImGui::TreeNode(terr_mesh.name.c_str())) {
							ImGui::Text("Tag: %s", terr_mesh.tag.c_str());

							MyImGui::EnumsCombo("ID", &terr_mesh.id, {
								{FieldID::NONE, "NONE"},
								{FieldID::RUNWAY, "RUNWAY"},
								{FieldID::TAXIWAY, "TAXIWAY"},
								{FieldID::AIRPORT_AREA, "AIRPORT_AREA"},
								{FieldID::ENEMY_TANK_GENERATOR, "ENEMY_TANK_GENERATOR"},
								{FieldID::FRIENDLY_TANK_GENERATOR, "FRIENDLY_TANK_GENERATOR"},
								{FieldID::TOWER, "TOWER"},
								{FieldID::VIEW_POINT, "VIEW_POINT"},
							});

							ImGui::Checkbox("Visible", &terr_mesh.visible);

							ImGui::DragFloat3("Translation", glm::value_ptr(terr_mesh.translation));
							MyImGui::SliderAngle3("Rotation", &terr_mesh.rotation, current_angle_max);

							ImGui::TreePop();
						}
					}

					ImGui::BulletText("Pict2: %d", (int)field.pictures.size());
					for (auto& picture : field.pictures) {
						if (ImGui::TreeNode(picture.name.c_str())) {
							MyImGui::EnumsCombo("ID", &picture.id, {
								{FieldID::NONE, "NONE"},
								{FieldID::RUNWAY, "RUNWAY"},
								{FieldID::TAXIWAY, "TAXIWAY"},
								{FieldID::AIRPORT_AREA, "AIRPORT_AREA"},
								{FieldID::ENEMY_TANK_GENERATOR, "ENEMY_TANK_GENERATOR"},
								{FieldID::FRIENDLY_TANK_GENERATOR, "FRIENDLY_TANK_GENERATOR"},
								{FieldID::TOWER, "TOWER"},
								{FieldID::VIEW_POINT, "VIEW_POINT"},
							});

							ImGui::Checkbox("Visible", &picture.visible);

							ImGui::DragFloat3("Translation", glm::value_ptr(picture.translation));
							MyImGui::SliderAngle3("Rotation", &picture.rotation, current_angle_max);

							ImGui::TreePop();
						}
					}

					ImGui::BulletText("Meshes: %d", (int)field.meshes.size());
					for (auto& mesh : field.meshes) {
						ImGui::Text("%s", mesh.name.c_str());
					}

					ImGui::BulletText("Ground Objects: %d", (int)field.gobs.size());
					for (const auto& gob : field.gobs) {
						ImGui::Text("%s", gob.name.c_str());
					}

					ImGui::TreePop();
				}
			};
			render_field_imgui(world.scenery.root_fld);

			ImGui::Separator();
			ImGui::TextUnformatted(mu::str_tmpf("Aircrafts {}:", world.aircrafts.size()).c_str());

			{
				static mu::Str aircraft_to_add;
				const auto it = _template_combo("##new_aircraft", world.aircraft_templates, aircraft_to_add);
				ImGui::SameLine();
				if (ImGui::Button("Add##aircraft") && it != world.aircraft_templates.end()) {
					aircraft_add(world, it->second);
				}
			}

			for (int i = 0; i < (int) world.aircrafts.size(); i++) {
				Aircraft& aircraft = world.aircrafts[i];

				if (ImGui::TreeNode(mu::str_tmpf("[{}] {}", i, aircraft.aircraft_template.short_name).c_str())) {
					if (ImGui::BeginCombo("##aircraft_to_load", aircraft.aircraft_template.short_name.c_str())) {
						for (const auto& [_name, aircraft_template] : world.aircraft_templates) {
							if (ImGui::Selectable(aircraft_template.short_name.c_str(), aircraft_template.short_name == world.aircrafts[i].aircraft_template.short_name)) {
								world.aircrafts[i].aircraft_template = aircraft_template;
								world.aircrafts[i].should_be_loaded = true;
							}
						}

						ImGui::EndCombo();
					}
					ImGui::SameLine();

					if (ImGui::Button("Reload")) {
						world.aircrafts[i].should_be_loaded = true;
					}
					if (ImGui::Button("Remove")) {
						aircraft.should_be_removed = true;
					}
					if (ImGui::Button("Respawn")) {
						aircraft_respawn(world, i);
					}
					ImGui::BulletText("%s", mu::str_tmpf("Damage: {} of {}, cause: {}", aircraft.damage.taken,
						aircraft.damage.strength, damage_cause_name(aircraft.damage.cause)).c_str());

					if (const auto* start = _start_info_combo(world)) {
						aircraft_set_start(aircraft, *start);
					}

					ImGui::Checkbox("visible", &aircraft.visible);
					ImGui::DragFloat3("translation", glm::value_ptr(aircraft.translation));

					{
						auto current_angles = aircraft_angles(aircraft);
						glm::vec3 now_rotation {
							current_angles.roll,
							current_angles.pitch,
							current_angles.yaw,
						};
						if (MyImGui::SliderAngle3("rotation", &now_rotation, world.settings.current_angle_max)) {
							auto right = glm::cross(current_angles.up, current_angles.front);
							float dy = now_rotation.z - current_angles.yaw;
							float dp = now_rotation.y - current_angles.pitch;
							float dr = now_rotation.x - current_angles.roll;
							glm::quat q_yaw = glm::angleAxis(dy, current_angles.up);
							glm::quat q_pitch = glm::angleAxis(dp, right);
							glm::quat q_roll = glm::angleAxis(dr, current_angles.front);
							aircraft.orientation = glm::normalize(q_roll * q_pitch * q_yaw * aircraft.orientation);
						}
					}

					{
						auto ang = aircraft_angles(aircraft);
						ImGui::BeginDisabled();
						auto x = glm::cross(ang.up, ang.front);
						ImGui::DragFloat3("right", glm::value_ptr(x));
						ImGui::DragFloat3("up", glm::value_ptr(ang.up));
						ImGui::DragFloat3("front", glm::value_ptr(ang.front));
						ImGui::EndDisabled();
					}

					ImGui::Checkbox("Render AABB", &aircraft.render_aabb);
					ImGui::DragFloat3("AABB.min", glm::value_ptr(aircraft.current_aabb.min));
					ImGui::DragFloat3("AABB.max", glm::value_ptr(aircraft.current_aabb.max));

					ImGui::Checkbox("Render Axes", &aircraft.render_axes);

					if (ImGui::TreeNodeEx("Control", ImGuiTreeNodeFlags_DefaultOpen)) {
						ImGui::Checkbox("Burner", &aircraft.controls.afterburner);
						ImGui::Checkbox("Brakes", &aircraft.controls.wheel_brake);

						ImGui::SliderFloat("Landing Gear (1=down)", &aircraft.controls.gear.command, 0, 1);
						ImGui::SliderFloat("Throttle", &aircraft.controls.throttle, 0.0f, 1.0f);
						ImGui::SliderFloat("Friction Coeff", &aircraft.friction_coeff, 0.0f, 1.0f);

						if (ImGui::TreeNode("Aerodynamic Coefficients")) {
							if (ImPlot::BeginPlot("Aerodynamic Coefficients", {-1,0}, ImPlotFlags_Crosshairs)) {
								ImPlot::SetupAxes("AoA", "C", ImPlotAxisFlags_AutoFit);

								mu::Arr<glm::vec2, 1001> p;
								for (int i = 0; i < (int) p.size(); i++) {
									p[i].x = -180 + (i / float(p.size())) * 360;
								}

								for (int i = 0; i < (int) p.size(); i++) {
									p[i].y = aircraft_calc_drag_coeff(aircraft, p[i].x, aircraft_airspeed(aircraft), 1e6f);
								}
								ImPlot::PlotLine("Cd", &p[0].x, &p[0].y, p.size(), 0, 0, sizeof(glm::vec2));

								for (int i = 0; i < (int) p.size(); i++) {
									p[i].y = aircraft_calc_lift_coeff(aircraft, p[i].x);
								}
								ImPlot::PlotLine("Cl", &p[0].x, &p[0].y, p.size(), 0, 0, sizeof(glm::vec2));

								float aoa = aircraft_angle_of_attack(aircraft);
								ImPlot::PlotInfLines("AoA", &aoa, 1);

								ImPlot::EndPlot();
							}

							ImGui::DragFloat("Cd.zero", &aircraft.cd_consts.zero, 0.001f, 0, 1, "%.4f");
							ImGui::DragFloat("Cd.induced", &aircraft.cd_consts.induced, 0.0001f, 0, 1, "%.5f");
							ImGui::DragFloat("Cl.zero", &aircraft.cl_consts.zero, 0.01f, -1, 5);
							ImGui::DragFloat("Cl.slope", &aircraft.cl_consts.slope, 0.01f, 0, 1);
							ImGui::DragFloat("Cl.AoA_crit-", &aircraft.cl_consts.aoa_crit_neg, 1, -90, 0);
							ImGui::DragFloat("Cl.AoA_crit+", &aircraft.cl_consts.aoa_crit_pos, 1, 0, 90);

							ImGui::TreePop();
						}

						ImGui::BeginDisabled();
							ImGui::SliderFloat("Engine Speed %%", &aircraft.engine.speed_percent, 0.0f, 1.0f);

							auto accel = glm::length(aircraft.acceleration);
							auto vel = glm::length(aircraft.velocity);
							ImGui::DragFloat("Acceleration", &accel);
							ImGui::DragFloat("Velocity", &vel);

						ImGui::EndDisabled();

						ImGui::Text("Forces (newtons)");
						ImGui::Checkbox("Render Total", &aircraft.render_total_force);
						ImGui::BeginDisabled();
							ImGui::DragFloat("Thrust", &aircraft.forces.thrust);
							ImGui::DragFloat("Drag", &aircraft.forces.drag);
							ImGui::DragFloat("Airlift", &aircraft.forces.airlift);
							ImGui::DragFloat("Side", &aircraft.forces.side);
							ImGui::DragFloat("Weight", &aircraft.forces.weight);
							ImGui::DragFloat("Ground", &aircraft.forces.ground);
						ImGui::EndDisabled();

						ImGui::Text("Fuel Consumption (kg/s)");
						ImGui::DragFloat("Mil", &aircraft.engine.fuel_mili, 0.05f, 0, 50);
						ImGui::DragFloat("AB", &aircraft.engine.fuel_abrn, 0.05f, 0, 50);

						ImGui::TreePop();
					}

					if (ImGui::TreeNode("Mass (kg)")) {
						ImGui::DragFloat("Clean", &aircraft.mass.clean, 10, 1, 1e6);
						ImGui::DragFloat("Fuel", &aircraft.mass.fuel, 10, 0, 1e6);
						ImGui::DragFloat("Load", &aircraft.mass.load, 10, 0, 1e6);
						ImGui::DragFloat("Smoke Oil", &aircraft.mass.smoke_oil, 1, 0, 1e4);

						ImGui::BeginDisabled();
						float eff_rate = aircraft.engine.fuel_mili + (aircraft.controls.afterburner ? aircraft.engine.fuel_abrn : 0);
						float burn_rate_kgs = aircraft.engine.cutoff ? 0.0f : eff_rate * aircraft.engine.speed_percent;
						ImGui::DragFloat("Burn Rate (kg/s)", &burn_rate_kgs);
						ImGui::EndDisabled();

						ImGui::BeginDisabled();
						auto total = aircraft_mass_total(aircraft);
						ImGui::DragFloat("Total", &total);
						ImGui::EndDisabled();

						ImGui::TreePop();
					}

					size_t light_sources_count = 0;
					meshes_foreach(aircraft.model.meshes, [&](const Mesh& mesh) {
						if (mesh.is_light_source) {
							light_sources_count++;
						}
						return true;
					});

					ImGui::BulletText("%s", mu::str_tmpf("Meshes: (root: {}, light: {})", aircraft.model.meshes.size(), light_sources_count).c_str());

					std::function<void(Mesh&)> render_mesh_ui;
					render_mesh_ui = [&aircraft, &render_mesh_ui, current_angle_max=world.settings.current_angle_max](Mesh& mesh) {
						if (ImGui::TreeNode(mu::str_tmpf("{}", mesh.name).c_str())) {
							ImGui::Checkbox("light source", &mesh.is_light_source);
							ImGui::Checkbox("visible", &mesh.visible);

							ImGui::Checkbox("POS Gizmos", &mesh.render_pos_axis);
							ImGui::Checkbox("CNT Gizmos", &mesh.render_cnt_axis);

							ImGui::BeginDisabled();
								ImGui::DragFloat3("CNT", glm::value_ptr(mesh.cnt), 5, 0, 180);
							ImGui::EndDisabled();

							ImGui::DragFloat3("translation", glm::value_ptr(mesh.translation));
							MyImGui::SliderAngle3("rotation", &mesh.rotation, current_angle_max);

							ImGui::TextUnformatted(mu::str_tmpf("{}", mesh.animation_type).c_str());

							ImGui::BulletText("%s", mu::str_tmpf("Children: ({})", mesh.children.size()).c_str());
							ImGui::Indent();
							for (auto& child : mesh.children) {
								render_mesh_ui(child);
							}
							ImGui::Unindent();

							if (ImGui::TreeNode(mu::str_tmpf("Faces: ({})", mesh.faces.size()).c_str())) {
								for (size_t i = 0; i < mesh.faces.size(); i++) {
									if (ImGui::TreeNode(mu::str_tmpf("{}", i).c_str())) {
										ImGui::TextWrapped("Vertices: %s", mu::str_tmpf("{}", mesh.faces[i].vertices_ids).c_str());

										bool changed = false;
										changed = changed || ImGui::DragFloat3("center", glm::value_ptr(mesh.faces[i].center), 0.1, -1, 1);
										changed = changed || ImGui::DragFloat3("normal", glm::value_ptr(mesh.faces[i].normal), 0.1, -1, 1);
										changed = changed || ImGui::ColorEdit4("color", glm::value_ptr(mesh.faces[i].color));
										if (changed) {
											for (auto& mesh : aircraft.model.meshes) {
												mesh_unload_from_gpu(mesh);
												mesh_load_to_gpu(mesh);
											}
										}

										ImGui::TreePop();
									}
								}

								ImGui::TreePop();
							}

							ImGui::TreePop();
						}
					};

					ImGui::Indent();
					for (auto& child : aircraft.model.meshes) {
						render_mesh_ui(child);
					}
					ImGui::Unindent();

					ImGui::TreePop();
				}
			}

			ImGui::Separator();
			ImGui::TextUnformatted(mu::str_tmpf("Ground Objs {}:", world.ground_objs.size()).c_str());

			{
				static mu::Str gro_obj_to_add;
				const auto it = _template_combo("##new_ground_obj", world.ground_obj_templates, gro_obj_to_add);
				ImGui::SameLine();
				if (ImGui::Button("Add##gro_obj") && it != world.ground_obj_templates.end()) {
					world.ground_objs.push_back(ground_obj_new(it->second, transformation_matrix({}, {})));
				}
			}

			for (int i = 0; i < (int) world.ground_objs.size(); i++) {
				auto& gro = world.ground_objs[i];

				if (ImGui::TreeNode(mu::str_tmpf("[{}] {}", i, gro.ground_obj_template.short_name).c_str())) {
					if (ImGui::BeginCombo("Name", gro.ground_obj_template.short_name.c_str())) {
						for (const auto& [name, gro_obj_template] : world.ground_obj_templates) {
							if (ImGui::Selectable(name.c_str(), gro_obj_template.short_name == gro.ground_obj_template.short_name)) {
								gro.ground_obj_template = gro_obj_template;
								gro.should_be_loaded = true;
							}
						}

						ImGui::EndCombo();
					}

					if (ImGui::Button("Reload")) {
						gro.should_be_loaded = true;
					}
					if (ImGui::Button("Remove")) {
						gro.should_be_removed = true;
					}

					if (const auto* start = _start_info_combo(world)) {
						gro.translation = start->position;
					}

					ImGui::Checkbox("visible", &gro.visible);
					ImGui::DragFloat3("translation", glm::value_ptr(gro.translation));

					glm::vec3 now_rotation {
						gro.angles.roll,
						gro.angles.pitch,
						gro.angles.yaw,
					};
					if (MyImGui::SliderAngle3("rotation", &now_rotation, world.settings.current_angle_max)) {
						local_euler_angles_rotate(
							gro.angles,
							now_rotation.z - gro.angles.yaw,
							now_rotation.y - gro.angles.pitch,
							now_rotation.x - gro.angles.roll
						);
					}

					ImGui::BeginDisabled();
					auto x = glm::cross(gro.angles.up, gro.angles.front);
					ImGui::DragFloat3("right", glm::value_ptr(x));
					ImGui::DragFloat3("up", glm::value_ptr(gro.angles.up));
					ImGui::DragFloat3("front", glm::value_ptr(gro.angles.front));
					ImGui::EndDisabled();

					ImGui::DragFloat("Speed", &gro.speed, 0.05f, MIN_SPEED, MAX_SPEED);

					ImGui::Checkbox("Render AABB", &gro.render_aabb);
					ImGui::DragFloat3("AABB.min", glm::value_ptr(gro.current_aabb.min));
					ImGui::DragFloat3("AABB.max", glm::value_ptr(gro.current_aabb.max));

					size_t light_sources_count = 0;
					meshes_foreach(gro.model.meshes, [&](const Mesh& mesh) {
						if (mesh.is_light_source) {
							light_sources_count++;
						}
						return true;
					});

					ImGui::BulletText("%s", mu::str_tmpf("Meshes: (root: {}, light: {})", gro.model.meshes.size(), light_sources_count).c_str());

					std::function<void(Mesh&)> render_mesh_ui;
					render_mesh_ui = [&gro, &render_mesh_ui, current_angle_max=world.settings.current_angle_max](Mesh& mesh) {
						if (ImGui::TreeNode(mu::str_tmpf("{}", mesh.name).c_str())) {
							ImGui::Checkbox("light source", &mesh.is_light_source);
							ImGui::Checkbox("visible", &mesh.visible);

							ImGui::Checkbox("POS Gizmos", &mesh.render_pos_axis);
							ImGui::Checkbox("CNT Gizmos", &mesh.render_cnt_axis);

							ImGui::BeginDisabled();
								ImGui::DragFloat3("CNT", glm::value_ptr(mesh.cnt), 5, 0, 180);
							ImGui::EndDisabled();

							ImGui::DragFloat3("translation", glm::value_ptr(mesh.translation));
							MyImGui::SliderAngle3("rotation", &mesh.rotation, current_angle_max);

							ImGui::TextUnformatted(mu::str_tmpf("{}", mesh.animation_type).c_str());

							ImGui::BulletText("%s", mu::str_tmpf("Children: ({})", mesh.children.size()).c_str());
							ImGui::Indent();
							for (auto& child : mesh.children) {
								render_mesh_ui(child);
							}
							ImGui::Unindent();

							if (ImGui::TreeNode(mu::str_tmpf("Faces: ({})", mesh.faces.size()).c_str())) {
								for (size_t i = 0; i < mesh.faces.size(); i++) {
									if (ImGui::TreeNode(mu::str_tmpf("{}", i).c_str())) {
										ImGui::TextWrapped("Vertices: %s", mu::str_tmpf("{}", mesh.faces[i].vertices_ids).c_str());

										bool changed = false;
										changed = changed || ImGui::DragFloat3("center", glm::value_ptr(mesh.faces[i].center), 0.1, -1, 1);
										changed = changed || ImGui::DragFloat3("normal", glm::value_ptr(mesh.faces[i].normal), 0.1, -1, 1);
										changed = changed || ImGui::ColorEdit4("color", glm::value_ptr(mesh.faces[i].color));
										if (changed) {
											for (auto& mesh : gro.model.meshes) {
												mesh_unload_from_gpu(mesh);
												mesh_load_to_gpu(mesh);
											}
										}

										ImGui::TreePop();
									}
								}

								ImGui::TreePop();
							}

							ImGui::TreePop();
						}
					};

					ImGui::Indent();
					for (auto& child : gro.model.meshes) {
						render_mesh_ui(child);
					}
					ImGui::Unindent();

					ImGui::TreePop();
				}
			}
		}
		ImGui::End();
	}

	void hud_geoms_demo(World& world) {
		DEF_SYSTEM

		if (!world.settings.hud.geoms_demo) {
			return;
		}

		auto& c = world.canvas;
		canvas_add(c, canvas::hud::Circle{{0.5f, 0.5f}, 0.4f, {0,1,1,0.8f}});
		canvas_add(c, canvas::hud::Circle{{0.2f, 0.2f}, 0.15f, {1,1,0,0.6f}});

		canvas_add(c, canvas::hud::Line{{0.05f,0.05f}, {0.45f,0.45f}, {0,1,0,0.8f}});
		canvas_add(c, canvas::hud::Line{{0.55f,0.05f}, {0.95f,0.45f}, {0,1,0,0.5f}});

		canvas_add(c, canvas::hud::LineStrip{
			{1,0,0,0.8f},
			{{0.05f,0.7f}, {0.25f,0.85f}, {0.45f,0.7f}, {0.65f,0.85f}, {0.85f,0.7f}}
		});

		canvas_add(c, canvas::hud::FilledArc{{0.7f, 0.7f}, 0.2f, 0.0f, glm::pi<float>(), {0.5f,0,0.5f,0.7f}});
		canvas_add(c, canvas::hud::FilledArc{{0.7f, 0.7f}, 0.12f, -glm::pi<float>()/2.0f, glm::pi<float>()/2.0f, {1,0.5f,0,0.7f}});
		canvas_add(c, canvas::hud::FilledArc{{0.7f, 0.7f}, 0.06f, 0.0f, 2.0f*glm::pi<float>(), {1,1,1,0.7f}});

		canvas_add(c, canvas::hud::FilledTriangle{{0.2f,0.55f}, {0.4f,0.95f}, {0.5f,0.6f}, {0,1,0,0.6f}});
		canvas_add(c, canvas::hud::FilledTriangle{{0.55f,0.2f}, {0.65f,0.45f}, {0.9f,0.15f}, {0,0.5f,1,0.6f}});
	}

} // namespace sys
