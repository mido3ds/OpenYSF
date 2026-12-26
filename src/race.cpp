#include "race.h"

#include <algorithm>

#include "hud_pen.h"
#include "world.h"

// shortcut: guessed. The name says 500 ft, and the thing to fly at is that high above its origin
constexpr float GATE_HEIGHT = 137; // m
// m around a gate, at any height, for everybody. HTRADIUS of the files is a third of it. shortcut: computers turn too wide for
// that and fly over the hills, take the real size for all when they plan their turns ahead
constexpr float PASS_RADIUS = 500;

///////////////////////////// the course /////////////////////////////

static float _distance(const Race::Gate& a, const Race::Gate& b) {
	return glm::distance(a.pos, b.pos);
}

// The nearest one next, then turn parts of the course around as long as that makes it shorter.
static void _sort(mu::Vec<Race::Gate>& gates) {
	const int count = gates.size();
	for (int i = 1; i < count; i++) {
		const auto next = std::min_element(gates.begin() + i, gates.end(),
			[&](const auto& a, const auto& b) { return _distance(gates[i-1], a) < _distance(gates[i-1], b); });
		std::iter_swap(gates.begin() + i, next);
	}
	bool better = true;
	for (int tries = 0; better && tries < 100; tries++) {
		better = false;
		for (int i = 0; i < count - 1; i++) {
			for (int j = i + 2; j < count; j++) {
				const auto &a = gates[i], &b = gates[i+1], &c = gates[j], &d = gates[(j+1) % count];
				if (_distance(a, c) + _distance(b, d) < _distance(a, b) + _distance(c, d) - 0.01f) {
					std::reverse(gates.begin() + i + 1, gates.begin() + j + 1);
					better = true;
				}
			}
		}
	}
}

bool race_prepare(const World& world, Race& self, const glm::vec3& start, const glm::vec3& front) {
	self.gates.clear();
	for (const auto& ground_obj : world.ground_objs) {
		if (ground_obj.race_gate_radius > 0) {
			self.gates.push_back({ground_obj.translation, ground_obj.race_gate_radius});
		}
	}
	const int count = self.gates.size();
	if (count < 2) {
		return false;
	}
	_sort(self.gates);

	// begin with the one that is nearest ahead
	const auto cost = [&](const Race::Gate& gate) {
		const auto way = gate.pos - start;
		return glm::length(way) * (2 - glm::dot(normalize_or_zero(way), front));
	};
	std::rotate(self.gates.begin(), std::min_element(self.gates.begin(), self.gates.end(),
		[&](const auto& a, const auto& b) { return cost(a) < cost(b); }), self.gates.end());
	// to where that goes on without a turn back
	const auto in = normalize_or_zero(self.gates[0].pos - start);
	const auto ahead = [&](const Race::Gate& gate) { return glm::dot(normalize_or_zero(gate.pos - self.gates[0].pos), in); };
	if (ahead(self.gates[1]) < ahead(self.gates[count-1])) {
		std::reverse(self.gates.begin() + 1, self.gates.end());
	}

	// they don't follow the valleys, see PASS_RADIUS
	self.altitude = -INFINITY;
	for (int i = 0; i < count; i++) {
		const auto from = self.gates[i].pos, way = self.gates[(i+1) % count].pos - from;
		const auto across = normalize_or_zero(glm::vec3{way.z, 0, -way.x}) * PASS_RADIUS;
		constexpr int STEPS = 20;
		for (int step = 0; step < STEPS; step++) {
			for (const float side : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
				const auto pos = from + (float) step / STEPS * way + side * across;
				self.altitude = std::max(self.altitude, -scenery_surface_at(world.scenery, pos.x, pos.z).y);
			}
		}
	}
	self.altitude += GATE_HEIGHT;
	return true;
}

///////////////////////////// fly it /////////////////////////////

const Race::Gate& race_next_gate(const Race& self, const Race::Racer& racer) {
	return self.gates[racer.passed % self.gates.size()];
}

PilotOrder race_order(const Race& self, const Race::Racer& racer, float speed) {
	return {.task = PilotTask::FLY_OVER, .position = race_next_gate(self, racer).pos, .altitude = self.altitude, .speed = speed};
}

static bool _is_passed(const Race::Gate& gate, const glm::vec3& from, const glm::vec3& to) {
	const auto way = to - from;
	const auto level = glm::vec2(way.x, way.z), start = glm::vec2(from.x, from.z) - glm::vec2(gate.pos.x, gate.pos.z);
	const float t = clamp(-glm::dot(start, level) / std::max(glm::length2(level), 1e-6f), 0.0f, 1.0f);
	return glm::length(start + t * level) < std::max(gate.radius, PASS_RADIUS);
}

void race_update(World& world, Race& self) {
	const int count = self.gates.size();
	const int player = player_index(world);
	for (auto& racer : self.racers) {
		const int index = world_find_aircraft(world, racer.id);
		if (racer.finished || index == -1 || world.aircrafts[index].damage.destroyed) {
			continue;
		}
		auto& aircraft = world.aircrafts[index];
		if (racer.passed > 0) {
			racer.time = world.sim.time - racer.begin;
		}
		const bool is_player = index == player;
		const auto gate = race_next_gate(self, racer);
		if (!_is_passed(gate, aircraft.step_start.translation, aircraft.translation)) {
			continue;
		}

		if (racer.passed == 0) {
			racer.begin = racer.lap_begin = world.sim.time;
		} else if (racer.passed % count == 0) {
			racer.last_lap = world.sim.time - racer.lap_begin;
			racer.best_lap = racer.best_lap > 0 ? std::min(racer.best_lap, racer.last_lap) : racer.last_lap;
			racer.lap_begin = world.sim.time;
			racer.finished = racer.passed == count * self.laps;
			if (is_player) {
				const bool is_best = record_offer(world, world.flight_result.record, racer.last_lap);
				message_show(world, mu::str_tmpf("LAP {}: {}{}", racer.passed / count, race_time_text(racer.last_lap), is_best ? ", YOUR BEST" : ""));
			}
		}
		racer.passed++;
		if (!is_player && !racer.finished) {
			pilot_command(aircraft, race_order(self, racer, aircraft.pilot.order.speed));
		}
	}
}

int race_place(const Race& self, int racer) {
	int place = 1;
	for (int i = 0; i < (int) self.racers.size(); i++) {
		const auto& other = self.racers[i];
		place += i != racer && other.finished && other.time < self.racers[racer].time;
	}
	return place;
}

///////////////////////////// show it /////////////////////////////

mu::Str race_time_text(float seconds) {
	const int tenths = std::max((int) std::lround(seconds * 10), 0);
	return mu::str_format("{}:{:02d}.{}", tenths / 600, tenths / 10 % 60, tenths % 10);
}

mu::Str race_status_text(const Race& self) {
	const int count = self.gates.size();
	const auto& player = self.racers[0];
	const int lap = std::max(player.passed - 1, 0) / count;
	return mu::str_format("LAP {}/{}  GATE {}/{}  {}", std::min(lap + 1, self.laps), self.laps, player.passed % count + 1, count,
		race_time_text(player.time));
}

void way_ring_draw(World& world, const HudPen& pen, const glm::vec3& pos, float radius) {
	const auto way = pos - world.camera.position;
	const auto level = normalize_or_zero(glm::vec3{way.x, 0, way.z});
	const auto ring = hud_pen_in_world(world, pen.color, way, glm::vec3{level.z, 0, -level.x} * radius, glm::vec3{0, -1, 0} * radius);
	pen_arc(ring, {0, 0}, 1);
}

void way_arrow_draw(World& world, const HudPen& pen, const glm::vec3& pos, mu::StrView label) {
	// as on a compass, up is ahead
	constexpr glm::vec2 CENTER {0.6f, 0.7f}; // between the bank scale and the radar
	constexpr float RADIUS = 0.05f;
	pen_pointer(pen, CENTER, RADIUS, heading_of(pos - world.camera.position) - heading_of(world.camera.front));
	pen_text(pen, label, {CENTER.x, CENTER.y - 0.11f}, 0.04f, PenAlign::CENTER);
}

void race_draw(World& world, const Race& self, const HudPen& pen) {
	const auto& player = self.racers[0];
	if (player.finished) {
		return;
	}
	const auto& gate = race_next_gate(self, player);
	const auto pos = gate.pos + glm::vec3{0, -GATE_HEIGHT, 0};
	constexpr float SIZE = 0.3f; // of the radius, so it's something to aim at
	way_ring_draw(world, pen, pos, gate.radius * SIZE);
	way_arrow_draw(world, pen, pos, mu::str_tmpf("{:.1f} KM", glm::distance(pos, world.camera.position) / 1000));
}
