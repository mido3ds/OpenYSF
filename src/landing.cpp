#include "world.h"

#include <algorithm>

struct Grade { const char* word; int points; };

// shortcut: guessed, only the one of damage.cpp where it hurts is a bit more than that
static Grade _grade(float sink, bool on_deck) {
	const float allowed = on_deck ? 2 : 1; // nobody flares above a ship
	return sink < 0.6f * allowed ? Grade{"very soft", 200} : sink < 1.5f * allowed ? Grade{"smooth", 150} : sink < 2.5f * allowed ? Grade{"firm", 100}
		: sink < 5 ? Grade{"hard", 50} : Grade{"far too hard", 0};
}

static void _tell(World& world, const Aircraft& aircraft) {
	auto& self = world.landing;
	const int bounces = self.touches - 1;
	const auto grade = _grade(self.sink, self.on_deck);
	self.text = mu::str_format("{}, {}", grade.word, sink_text(self.sink));
	constexpr int BOUNCE_POINTS = 50;
	self.points = self.on_runway || aircraft.rotor.exists ? std::max(grade.points - BOUNCE_POINTS * bounces, 0) : -1;
	if (bounces > 0) {
		self.text += mu::str_format(", {} bounce{}", bounces, bounces == 1 ? "" : "s");
	}
	if (!self.on_runway && !aircraft.rotor.exists) {
		self.text += ", not on a runway";
	}
	if (self.on_runway && bounces == 0
		&& record_offer(world, mu::str_format("landing {}", aircraft.aircraft_template.short_name), self.sink)) {
		self.text += ", your best";
	}
	auto text = mu::str_format("LANDING: {}", self.text);
	std::transform(text.begin(), text.end(), text.begin(), ::toupper);
	message_show(world, text);
}

namespace sys {

	void landing_update(World& world) {
		DEF_SYSTEM

		constexpr float HIGH = 10;            // m
		constexpr double BOUNCE_SECONDS = 0.3; // in the air, less is only the suspension
		constexpr double TELL_SECONDS = 2;    // after the last touch

		auto& self = world.landing;
		const auto* aircraft = world.camera.aircraft;
		if (!aircraft || aircraft->id != self.id || aircraft->damage.destroyed || aircraft->pilot.order.task != PilotTask::NONE) {
			const bool goes_on = aircraft && aircraft->id == self.id && !aircraft->damage.destroyed;
			self = {.id = aircraft ? aircraft->id : 0, .text = goes_on ? self.text : mu::Str()};
			return;
		}

		const auto surface = world_surface_at(world, aircraft->translation);
		if (!aircraft_on_ground(*aircraft)) {
			self.was_high = self.was_high || aircraft_altitude(*aircraft, surface.y) > HIGH;
			self.points = self.was_high ? -1 : self.points;
		} else {
			const bool is_first = self.touches == 0 && self.was_high;
			if (is_first) {
				self.on_deck = surface.deck != -1;
				self.on_runway = self.on_deck || surface.region == FieldID::RUNWAY;
				self.sink = 0;
			}
			if (is_first || (self.touches > 0 && world.sim.time - self.contact_time > BOUNCE_SECONDS)) {
				self.touches++;
				self.touch_time = world.sim.time;
				// the wheels have stopped it already
				self.sink = std::max(self.sink, -glm::dot(aircraft->step_start.velocity - aircraft->deck_velocity, surface.normal));
			}
			self.was_high = false;
			self.contact_time = world.sim.time;
		}
		if (self.touches > 0 && world.sim.time - self.touch_time > TELL_SECONDS) {
			_tell(world, *aircraft);
			self.touches = 0;
			flight_landed(world);
		}
	}

} // namespace sys
