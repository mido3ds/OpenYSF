#include "world.h"

namespace sys {

	void hud_prepare_render(World& world) {
		DEF_SYSTEM

		if (world.camera.aircraft == nullptr || !world.camera.aircraft->visible
			|| !world.settings.hud.enabled || world.camera.mode == CameraMode::Tower) {
			return;
		}
		const Aircraft& aircraft = *world.camera.aircraft;

		// Lengths and radii are parts of the width of the picture, as in canvas::hud::Circle, but places go from 0 to 1 in
		// both directions.
		const auto on_screen = [&](glm::vec2 v) { return glm::vec2{v.x, v.y * world.projection.aspect}; };

		float airspeed_kt = aircraft_airspeed(aircraft) * 1.94384f;
		const float ground_y = world_surface_at(world, aircraft.translation).y;
		float altitude_ft = aircraft_altitude(aircraft, ground_y) * 3.28084f;

		canvas_add(world.canvas, canvas::hud::Text {
			.text = mu::str_tmpf("SPD {:0.2f} kt", airspeed_kt),
			.p = {0.02f, 0.95f},
			.scale = 0.5f,
			.color = {1,1,1,0.8f}
		});
		canvas_add(world.canvas, canvas::hud::Text {
			.text = mu::str_tmpf("ALT {:3.2f} ft", altitude_ft),
			.p = {0.02f, 0.90f},
			.scale = 0.5f,
			.color = {1,1,1,0.8f}
		});
		canvas_add(world.canvas, canvas::hud::Text {
			.text = mu::str_tmpf("THR {:0.0f}%", aircraft.controls.throttle * 100.0f),
			.p = {0.02f, 0.85f},
			.scale = 0.5f,
			.color = {1,1,1,0.8f}
		});
		canvas_add(world.canvas, canvas::hud::Text {
			.text = mu::str_tmpf("GEAR {}", aircraft.controls.gear.actual < 0.5f ? "UP" : "DOWN"),
			.p = {0.02f, 0.80f},
			.scale = 0.5f,
			.color = {1,1,1,0.8f}
		});
		if (aircraft.controls.wheel_brake) {
			canvas_add(world.canvas, canvas::hud::Text {
				.text = mu::str_tmpf("BRK"),
				.p = {0.02f, 0.75f},
				.scale = 0.5f,
				.color = {1,0.2f,0.2f,0.8f}
			});
		}

		if (aircraft.damage.taken > 0) {
			canvas_add(world.canvas, canvas::hud::Text {
				.text = mu::str_tmpf("DMG {:0.0f}% {}", std::min(100 * aircraft.damage.taken / aircraft.damage.strength, 100.0f),
					damage_cause_name(aircraft.damage.cause)),
				.p = {0.02f, 0.70f},
				.scale = 0.5f,
				.color = {1,0.2f,0.2f,0.8f}
			});
		}

		// The mouse is the stick, but nobody sees the cursor. In the middle of the picture is the middle of the stick.
		if (world.input.elevator_by_mouse || world.input.aileron_by_mouse) {
			const glm::vec2 stick {aircraft.controls.aileron, aircraft.controls.elevator};
			canvas_add(world.canvas, canvas::hud::Circle{0.5f + on_screen(stick * world.settings.hud.adi.radius), 0.006f, {1,1,0,0.9f}});
		}

		// AoA indicator — vertical strip gauge
		{
			auto& aoa_st = world.settings.hud.aoa;
			float aoa = aircraft_angle_of_attack(aircraft);
			float aoa_min = -5.0f, aoa_max = 25.0f;
			float bar_x = aoa_st.position.x;
			float bar_bot = aoa_st.position.y - aoa_st.height * 0.5f;
			float bar_h = aoa_st.height;
			auto aoa_y = [&](float deg) { return bar_bot + bar_h * (deg - aoa_min) / (aoa_max - aoa_min); };

			float aoa_labels[] = {-5.0f, 0.0f, 10.0f, 20.0f, 25.0f};
			for (float deg : aoa_labels) {
				float y = aoa_y(deg);
				bool major = (deg == 0.0f || deg == 10.0f || deg == 20.0f);
				float tick_w = major ? 0.012f : 0.007f;
				canvas_add(world.canvas, canvas::hud::Line{
					.p0 = {bar_x - tick_w, y},
					.p1 = {bar_x + tick_w, y},
					.color = aoa_st.tick_color,
				});
				if (major) {
					canvas_add(world.canvas, canvas::hud::Text{
						.text = mu::str_tmpf("{:.0f}", deg),
						.p = {bar_x + 0.014f, y - 0.01f},
						.scale = 0.3f,
						.color = aoa_st.label_color,
					});
				}
			}

			float clamped_aoa = glm::clamp(aoa, aoa_min, aoa_max);
			float iy = aoa_y(clamped_aoa);
			float tri_h = 0.012f;
			float tx = bar_x + aoa_st.indicator_offset.x;
			float ty = iy + aoa_st.indicator_offset.y;
			canvas_add(world.canvas, canvas::hud::FilledTriangle{
				.p0 = {tx, ty},
				.p1 = {tx + tri_h, ty + tri_h * 0.6f},
				.p2 = {tx + tri_h, ty - tri_h * 0.6f},
				.color = aoa_st.indicator_color,
			});
		}

		// Heading indicator (compass rose)
		auto ang = aircraft_angles(aircraft);
		float heading_rad = std::atan2(ang.front.x, ang.front.z);
		if (heading_rad < 0) heading_rad += RADIANS_MAX;

		auto& hdg = world.settings.hud.heading;

		canvas_add(world.canvas, canvas::hud::Circle{hdg.position, hdg.radius, hdg.color});

		for (int i = 0; i < 36; i++) {
			float tick_compass_rad = (i * 10.0f) / 360.0f * RADIANS_MAX;
			float screen_angle = RADIANS_MAX/4 - tick_compass_rad + heading_rad; // y is up here, and the nose is at the top
			bool major = (i % 3 == 0);
			float inner = major ? hdg.radius * 0.78f : hdg.radius * 0.88f;
			glm::vec2 dir = on_screen({std::cos(screen_angle), std::sin(screen_angle)});
			canvas_add(world.canvas, canvas::hud::Line{
				.p0 = hdg.position + dir * inner,
				.p1 = hdg.position + dir * hdg.radius,
				.color = hdg.color,
			});
		}

		const char* card_names[] = {"N", "E", "S", "W"};
		for (int c = 0; c < 4; c++) {
			float card_compass_rad = (c * 90.0f) / 360.0f * RADIANS_MAX;
			float screen_angle = RADIANS_MAX/4 - card_compass_rad + heading_rad;
			glm::vec2 lp = hdg.position + on_screen({std::cos(screen_angle), std::sin(screen_angle)}) * (hdg.radius * 0.68f);
			canvas_add(world.canvas, canvas::hud::Text{
				.text = mu::str_tmpf("{}", card_names[c]),
				.p = lp - glm::vec2{0.012f, 0.018f},
				.scale = 0.4f,
				.color = {1,0,0,0.9f},
			});
		}

		float heading_deg = heading_rad / RADIANS_MAX * 360.0f;
		canvas_add(world.canvas, canvas::hud::Text{
			.text = mu::str_tmpf("{:03.0f}", heading_deg),
			.p = {hdg.position.x - 0.02f, hdg.position.y - on_screen({0, hdg.radius}).y - 0.03f},
			.scale = 0.4f,
			.color = hdg.color,
		});

		// VSI (Vertical Speed Indicator)
		float vsi_ftmin = -aircraft.velocity.y * 196.8504f;
		auto& vsi = world.settings.hud.vsi;

		canvas_add(world.canvas, canvas::hud::FilledArc{
			.center = vsi.position, .radius = vsi.radius,
			.start_angle = 3*RADIANS_MAX/8, .end_angle = 5*RADIANS_MAX/8,
			.color = vsi.arc_color,
		});

		for (int t = 0; t <= 12; t++) {
			float val = (t - 6) * 1.0f;
			float angle = RADIANS_MAX/2 - val / 6.0f * RADIANS_MAX/8;
			bool major = (val == 0 || val == 6 || val == -6);
			float inner = major ? vsi.radius * 0.78f : vsi.radius * 0.88f;
			glm::vec2 dir = on_screen({std::cos(angle), std::sin(angle)});
			canvas_add(world.canvas, canvas::hud::Line{
				.p0 = vsi.position + dir * inner,
				.p1 = vsi.position + dir * vsi.radius,
				.color = vsi.color,
			});
			if (val != 0) {
				canvas_add(world.canvas, canvas::hud::Text{
					.text = mu::str_tmpf("{:.0f}", std::abs(val)),
					.p = vsi.position + dir * (vsi.radius * 0.65f) - glm::vec2{0.01f, 0.012f},
					.scale = 0.3f,
					.color = vsi.color,
				});
			}
		}

		float vsi_angle = RADIANS_MAX/2 - glm::clamp(vsi_ftmin, -6000.0f, 6000.0f) / 6000.0f * RADIANS_MAX/8;
		glm::vec2 needle_dir = on_screen({std::cos(vsi_angle), std::sin(vsi_angle)});
		canvas_add(world.canvas, canvas::hud::Line{
			.p0 = vsi.position - needle_dir * 0.008f,
			.p1 = vsi.position + needle_dir * vsi.radius * 0.85f,
			.color = {1,0.8f,0.2f,0.9f},
		});
		canvas_add(world.canvas, canvas::hud::Circle{vsi.position, 0.008f, {1,0.8f,0.2f,0.9f}});

		// ADI (Artificial Horizon)
		{
			auto ang = aircraft_angles(aircraft);

			float pitch_rad = std::asin(glm::clamp(-ang.front.y, -1.0f, 1.0f));
			float pitch_deg = pitch_rad / RADIANS_MAX * 360.0f;

			glm::vec3 world_up = {0,-1,0};
			glm::vec3 right_dir = glm::normalize(glm::cross(ang.front, world_up));
			glm::vec3 vert_dir = glm::normalize(glm::cross(right_dir, ang.front));
			float roll_rad = std::atan2(glm::dot(ang.up, right_dir), glm::dot(ang.up, vert_dir));

			auto& adi = world.settings.hud.adi;

			float pitch_scale = adi.radius * 0.85f / 30.0f;
			float horizon_off = -pitch_deg * pitch_scale;
			glm::vec2 up_dir = on_screen({-std::sin(roll_rad), std::cos(roll_rad)});
			glm::vec2 h_dir = on_screen({std::cos(roll_rad), std::sin(roll_rad)});
			glm::vec2 h_center = adi.position + up_dir * glm::clamp(horizon_off, -adi.radius, adi.radius);
			canvas_add(world.canvas, canvas::hud::Line{
				.p0 = h_center - h_dir * (adi.radius * 0.95f),
				.p1 = h_center + h_dir * (adi.radius * 0.95f),
				.color = adi.color,
			});

			for (int rel = -25; rel <= 25; rel += 5) {
				if (rel == 0) continue;
				float off = -(pitch_deg - rel) * pitch_scale;
				if (std::abs(off) > adi.radius * 1.1f) continue;
				glm::vec2 lc = adi.position + up_dir * off;
				bool is_10 = (std::abs(rel) % 10 == 0);
				float hl = is_10 ? adi.radius * 0.35f : adi.radius * 0.20f;
				canvas_add(world.canvas, canvas::hud::Line{
					.p0 = lc - h_dir * hl,
					.p1 = lc + h_dir * hl,
					.color = adi.color,
				});
			}

			glm::vec2 ct = adi.position + up_dir * (adi.radius + 0.012f);
			float cs = 0.012f;
			canvas_add(world.canvas, canvas::hud::FilledTriangle{
				.p0 = ct,
				.p1 = ct - up_dir * cs + h_dir * cs * 0.7f,
				.p2 = ct - up_dir * cs - h_dir * cs * 0.7f,
				.color = {1,0.6f,0,0.9f},
			});
			canvas_add(world.canvas, canvas::hud::Circle{adi.position, adi.radius, adi.color});
		}
	}

} // namespace sys
