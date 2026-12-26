#include "radar.h"

#include "hud_pen.h"
#include "world.h"

bool radar_sees(const World& world, const Aircraft& self, const Aircraft& other) {
	if (&other == &self || other.damage.destroyed || !other.visible) {
		return false;
	}
	// What comes back from the target gets weaker with the fourth power of the distance.
	// shortcut: the farthest that the radar sees is its longest range, YSFLIGHT may have more for big aircraft
	constexpr float RANGE_MAX = RADAR_RANGES[std::size(RADAR_RANGES) - 1];
	const float distance = glm::distance(other.translation, self.translation) / NAUTICAL_MILE;
	return distance <= RANGE_MAX * std::pow(aircraft_radar_cross_section(other), 0.25f) && aircraft_on_radar(world, self.translation, other);
}

ObjectId radar_nearest_enemy(const World& world, const Aircraft& self) {
	ObjectId nearest = 0;
	float nearest_distance = INFINITY;
	const auto look_at = [&](ObjectId id, const glm::vec3& pos) {
		if (const float distance = glm::distance(pos, self.translation); distance < nearest_distance) {
			nearest = id;
			nearest_distance = distance;
		}
	};
	for (const auto& other : world.aircrafts) {
		if (other.iff != self.iff && !other.is_traffic && radar_sees(world, self, other)) {
			look_at(other.id, other.translation);
		}
	}
	if (world.mode.is_running) {
		for (const auto& opponent : world.mode.opponents) {
			if (const int i = world_find_ground_obj(world, opponent.id); i != -1 && !world.ground_objs[i].damage.destroyed) {
				look_at(opponent.id, world.ground_objs[i].translation);
			}
		}
	}
	return nearest;
}

mu::Vec<RadarContact> radar_contacts(const World& world, const Aircraft& self, float range) {
	mu::Vec<RadarContact> out(mu::memory::tmp());
	const float heading = glm::radians(attitude_from_orientation(self.orientation).heading);

	const auto add = [&](const glm::vec3& pos, const glm::vec3& front, bool is_aircraft, int iff) {
		const glm::vec2 to {pos.x - self.translation.x, pos.z - self.translation.z};
		const float distance = glm::length(to) / NAUTICAL_MILE;
		if (distance <= range) {
			out.push_back(RadarContact {
				.pos = on_dial({}, distance, std::atan2(to.x, to.y) - heading),
				.heading = heading_of(front) - heading,
				.is_aircraft = is_aircraft,
				.is_friend = iff == self.iff,
			});
		}
	};

	for (const auto& other : world.aircrafts) {
		if (radar_sees(world, self, other)) {
			add(other.translation, glm::length(other.velocity) > 1 ? other.velocity : aircraft_angles(other).front, true, other.iff);
		}
	}
	for (const auto& obj : world.ground_objs) {
		if (!obj.damage.destroyed && obj.visible) {
			add(obj.translation, obj.angles.front, false, obj.spawn.iff);
		}
	}
	return out;
}

void radar_draw(const HudPen& pen, const World& world, const Aircraft& self, RadarMode mode, glm::vec2 center, float half) {
	const float range = self.weapons.radar_range / NAUTICAL_MILE;
	if (range <= 0) {
		return;
	}
	const auto with = [&](const glm::vec3& color) { return pen_with(pen, {color, pen.color.a}); };
	const auto white = with({1, 1, 1}), green = with({0.2f, 1, 0.3f});
	const float text = half * 0.13f;

	pen_fill_rect(pen_with(pen, {0, 0.05f, 0, 0.6f * pen.color.a}), center - half, center + half);
	pen_rect(white, center - half, center + half);
	pen_text(white, mu::str_tmpf("{:.0f} MILES", range), center + glm::vec2{-half * 0.93f, half * 0.8f}, text);
	constexpr const char* MODES[] {"AIR", "GND", "BOM"};
	pen_text(white, MODES[(int) mode], center + glm::vec2{half * 0.93f, half * 0.8f}, text, PenAlign::RIGHT);

	// what is on the ground is in front, and the more of it the better
	const auto origin = center - glm::vec2{0, mode == RadarMode::AIR ? 0 : half * 0.7f};
	const float scale = (mode == RadarMode::AIR ? half : half * 1.7f) / range;

	pen_line(white, origin - glm::vec2{half * 0.08f, 0}, origin + glm::vec2{half * 0.08f, 0});
	pen_line(white, origin - glm::vec2{0, half * 0.12f}, origin + glm::vec2{0, half * 0.08f});
	if (mode == RadarMode::AIR) {
		for (const float side : {-1, 1}) { // where the radar can lock on
			pen_line(white, on_dial(origin, half * 0.15f, side * RADIANS_MAX / 12), on_dial(origin, half * 0.8f, side * RADIANS_MAX / 12));
		}
	}

	const auto is_inside = [&](glm::vec2 p, float margin) {
		return glm::all(glm::lessThanEqual(glm::abs(p - center), glm::vec2{half - margin}));
	};
	const float size = half * 0.045f;
	for (const auto& contact : radar_contacts(world, self, range * 2)) { // the corners are farther than the range
		const auto p = origin + contact.pos * scale;
		if (!is_inside(p, size)) {
			continue;
		}
		const auto& color = contact.is_friend ? white : green;
		if (contact.is_aircraft) {
			pen_rect(color, p - size, p + size);
			pen_line(color, on_dial(p, size, contact.heading), on_dial(p, size * 3, contact.heading));
		} else {
			pen_line(color, p - size, p + size);
			pen_line(color, p + glm::vec2{-size, size}, p + glm::vec2{size, -size});
		}
	}

	glm::vec3 impact;
	if (mode == RadarMode::BOMBING && !aircraft_on_ground(self) && aircraft_bomb_impact(world, self, self.weapons.selected, impact)) {
		const auto to = impact - self.translation;
		const float heading = glm::radians(attitude_from_orientation(self.orientation).heading);
		const auto p = origin + on_dial({}, glm::length(glm::vec2{to.x, to.z}) / NAUTICAL_MILE, heading_of(to) - heading) * scale;
		if (is_inside(p, size * 2)) {
			pen_arc(white, p, size * 2);
		}
	}
}
