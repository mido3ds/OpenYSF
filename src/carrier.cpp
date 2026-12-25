#include "carrier.h"

#include <algorithm>

#include "world.h"

// shortcut: guessed, no file has a number about catapults and wires
constexpr float CATAPULT_SPEED = 1.35f;          // times the stall speed, at the bow
constexpr float CATAPULT_ACCEL_MIN = 10, CATAPULT_ACCEL_MAX = 60; // m/s^2
constexpr float WIRE_LENGTH = 70;                // m, that the aircraft rolls on until it stands
constexpr float WIRE_ACCEL_MIN = 10, WIRE_ACCEL_MAX = 60;
constexpr float WIRE_SPEED_MIN = 5;              // m/s over the deck, who rolls slower over it isn't landing

static bool _is_wide(const CollisionModel& area) {
	constexpr float WIDTH_MIN = 2; // m
	return std::any_of(area.vertices.begin(), area.vertices.end(), [&](const glm::vec3& v) { return glm::distance(v, area.vertices[0]) > WIDTH_MIN; });
}

CarrierGear carrier_gear_from_dat(const DATMap& dat) {
	CarrierGear self {};
	const auto acp = datmap_get_str(dat, "CARRIER");
	if (acp.empty()) {
		return self;
	}
	parser_try(acp, [&] {
		auto parser = parser_from_file(assets_path(acp), mu::memory::tmp());
		for (int line = 0; !parser_finished(parser); line++) {
			auto text = parser_token_str_with(parser, [](char c) { return c != '\n'; }, mu::memory::tmp());
			while (!text.empty() && isspace((unsigned char) text.back())) {
				text.pop_back();
			}
			if ((line == 1 || line == 2) && text.ends_with(".srf")) {
				auto area = collision_model_from_file(assets_path(text));
				// islands have null.srf there, some centimetres in the middle of the rock
				if (_is_wide(area)) {
					(line == 1 ? self.wires : self.catapult) = std::move(area);
				}
			}
			// ARRESTINGWIRE -18.6m 30.5m -95.1m 0.8m 30.5m -95.1m
			constexpr mu::StrView WIRE = "ARRESTINGWIRE ";
			CarrierGear::Wire wire;
			auto& [a, b] = wire;
			if (text.starts_with(WIRE) && dat_parse_floats(text.substr(WIRE.size()), acp, {&a.x, &a.y, &a.z, &b.x, &b.y, &b.z})) {
				a.y = -a.y; // files have +y up
				b.y = -b.y;
				self.shown.push_back(wire);
			}
			parser_skip_after(parser, '\n');
		}
	});
	return self;
}

static glm::vec3 _on_ship(const GroundObj& ship, const glm::vec3& pos) {
	return glm::vec3(glm::inverse(local_euler_angles_matrix(ship.angles, ship.translation)) * glm::vec4(pos, 1));
}

// pos: in the ship
static bool _is_over(const CollisionModel& area, const glm::vec3& pos) {
	constexpr float HEIGHT = 5;
	float t;
	glm::vec3 normal;
	return !area.vertices.empty() && collision_model_segment_hit(area, pos - glm::vec3{0, HEIGHT, 0}, pos + glm::vec3{0, HEIGHT, 0}, t, normal);
}

bool carrier_on_catapult(const World& world, const Aircraft& self) {
	if (self.deck == -1 || self.rotor.exists || self.damage.destroyed) {
		return false;
	}
	const auto& ship = world.ground_objs[self.deck];
	constexpr float AIMED = 0.97f; // cosine of 14 degrees
	return _is_over(ship.carrier.catapult, _on_ship(ship, self.translation)) && glm::dot(aircraft_angles(self).front, ship.angles.front) > AIMED;
}

DeckPlace carrier_bring_to_take_off(World& world, Aircraft& self) {
	if (self.deck == -1 || self.rotor.exists || self.damage.destroyed) {
		return DeckPlace::NONE;
	}
	const auto& ship = world.ground_objs[self.deck];
	const auto to_world = local_euler_angles_matrix(ship.angles, ship.translation);
	const auto& area = ship.carrier.catapult.vertices;
	mu::Vec<glm::vec3> places(mu::memory::tmp());
	for (size_t i = 0; i + 2 < area.size(); i += 3) {
		places.push_back(to_world * glm::vec4((area[i] + area[i+1] + area[i+2]) / 3.0f, 1));
	}
	if (Runway runway; places.empty() && runway_on_ground_obj(world, self.deck, runway)) {
		// an island: the end of its runway from where it's the longest to the front
		constexpr float FROM_EDGE = 25; // m
		const bool lands_to_front = glm::dot(runway.dir, ship.angles.front) > 0;
		places.push_back(runway.touchdown + (lands_to_front ? FROM_EDGE - runway.before : runway.after - FROM_EDGE) * runway.dir);
	}
	const bool stands_there = std::any_of(places.begin(), places.end(), [&self](const glm::vec3& pos) {
		constexpr float NEAR = 5; // m
		return glm::length(glm::vec2(pos.x, pos.z) - glm::vec2(self.translation.x, self.translation.z)) < NEAR;
	});
	if (places.empty() || stands_there) {
		return DeckPlace::NONE;
	}
	for (const auto& pos : places) {
		const bool is_free = std::none_of(world.aircrafts.begin(), world.aircrafts.end(), [&](const Aircraft& other) {
			constexpr float MARGIN = 3; // m
			return other.id != self.id && other.visible && glm::distance(other.translation, pos) < self.half_span + other.half_span + MARGIN;
		});
		if (is_free) {
			self.translation = pos;
			self.orientation = glm::quat_cast(glm::mat3(to_world));
			aircraft_park(self, world_surface_at(world, pos - glm::vec3{0, 1, 0}));
			self.velocity = self.deck_velocity = ground_obj_velocity_at(ship, pos);
			self.angular_velocity = {};
			self.step_start = {self.translation, self.velocity, self.orientation}; // it touched nobody on the way
			return DeckPlace::THERE;
		}
	}
	return DeckPlace::OCCUPIED;
}

// m of the deck in front of it
static float _deck_ahead(const World& world, const Aircraft& self, const glm::vec3& dir) {
	constexpr float STEP = 5, MAX = 500;
	float length = 0;
	while (length < MAX && world_surface_at(world, self.translation + (length + STEP) * dir).deck == self.deck) {
		length += STEP;
	}
	return length;
}

static void _say(World& world, const Aircraft& self, mu::StrView text) {
	if (&self == world.camera.aircraft) {
		message_show(world, text);
	}
}

glm::vec3 carrier_pull(World& world, Aircraft& self) {
	auto& pull = self.carrier_pull;
	using Kind = CarrierPull::Kind;
	const int deck = self.deck;
	const auto& controls = self.controls;
	const auto along = self.velocity - self.deck_velocity;
	const float speed = glm::length(along);

	// on the ship, or a jump above it with the wire
	const int ship_index = pull.kind == Kind::NONE ? deck : world_find_ground_obj(world, pull.ship);
	if (ship_index == -1 || self.damage.destroyed) {
		pull = {};
		return {};
	}
	const auto& ship = world.ground_objs[ship_index];
	const auto nose = aircraft_angles(self).front;

	switch (pull.kind) {
	case Kind::NONE: {
		const bool ready = carrier_on_catapult(world, self);
		constexpr float THROTTLE = 0.9f, STANDS = 3; // m/s
		if (ready && controls.throttle > THROTTLE && !controls.wheel_brake && speed < 2 * STANDS) {
			// the wind and the ship do a part of it
			const float air_density = air_density_at(world.scenery.root_fld.base_elevation - self.translation.y);
			// a parked F-14 looks down, so its nose points to where the deck seems to end after two thirds of the way
			const auto dir = self.is_realistic ? normalize_or_zero(glm::vec3{nose.x, 0, nose.z}) : nose;
			const float needed = CATAPULT_SPEED * aircraft_stall_speed(self, air_density) - glm::dot(self.deck_velocity - self.wind, dir);
			const float length = std::max(0.9f * _deck_ahead(world, self, dir), 10.0f);
			pull = { .kind = Kind::CATAPULT, .ship = ship.id,
				.accel = clamp(needed * needed / (2 * length), CATAPULT_ACCEL_MIN, CATAPULT_ACCEL_MAX) };
			_say(world, self, "CATAPULT LAUNCH");
			break;
		}
		if (ready && !pull.was_ready && speed < STANDS) {
			// real wings fly much slower with them, and it throws nobody faster than he needs
			const bool lacks_flaps = self.is_realistic && self.cl_consts.by_flap > 0 && controls.flap.command < 0.5f;
			_say(world, self, mu::str_tmpf("ON THE CATAPULT: {}{}", lacks_flaps ? "FLAPS DOWN, " : "",
				controls.wheel_brake ? "FULL THROTTLE, THEN RELEASE THE BRAKE" : "FULL THROTTLE TO LAUNCH"));
		}
		pull.was_ready = ready;
		if (ready && controls.wheel_brake && speed < STANDS) {
			// a bar holds it back, many engines are stronger than the brakes of the wheels
			const float pushes = glm::dot(aircraft_forces_total(self), nose) / aircraft_mass_total(self) + glm::dot(along, nose) / (float) SIM_DT;
			return -std::max(pushes, 0.0f) * nose;
		}

		const auto hook = _on_ship(ship, self.translation + self.orientation * self.hook);
		const bool over_wires = speed > WIRE_SPEED_MIN && _is_over(ship.carrier.wires, hook);
		if (over_wires && !pull.was_over_wires && controls.arrester.command < 0.5f) {
			_say(world, self, "NO WIRE: BRAKE BEFORE YOU LAND, THAT LOWERS THE HOOK");
		}
		pull.was_over_wires = over_wires;
		if (over_wires && controls.arrester.actual > 0.5f) {
			const float length = std::min(WIRE_LENGTH, 0.8f * _deck_ahead(world, self, along / speed));
			pull = { .kind = Kind::WIRE, .ship = ship.id,
				.accel = clamp(speed * speed / (2 * std::max(length, 1.0f)), WIRE_ACCEL_MIN, WIRE_ACCEL_MAX) };
			_say(world, self, "CAUGHT THE WIRE");
		}
		break;
	}

	case Kind::CATAPULT:
		if (deck == -1 || controls.throttle < 0.5f || controls.wheel_brake) {
			pull = {};
		}
		break;

	case Kind::WIRE:
		if (controls.arrester.command < 0.5f || glm::length(self.velocity - ground_obj_velocity_at(ship, self.translation)) < 0.5f) {
			pull = {};
		}
		break;
	}

	if (pull.kind == Kind::CATAPULT) {
		// the engines do a part of it. With real thrust they would throw it off the ship at one and a half times the speed that it needs.
		const float engines = self.is_realistic ? glm::dot(aircraft_forces_total(self), nose) / aircraft_mass_total(self) : 0;
		return std::max(pull.accel - engines, 0.0f) * nose;
	}
	if (pull.kind == Kind::WIRE) {
		auto back = ground_obj_velocity_at(ship, self.translation) - self.velocity;
		if (back.y > 0) {
			back.y = 0; // it holds it down, and doesn't lift it
		}
		const float rolls = glm::length(back);
		return back * std::min(pull.accel / std::max(rolls, 0.01f), 1 / (float) SIM_DT);
	}
	return {};
}

namespace sys {

	void carriers_prepare_render(World& world) {
		DEF_SYSTEM

		constexpr glm::vec4 COLOR {0.1f, 0.1f, 0.1f, 1};
		for (const auto& ship : world.ground_objs) {
			if (ship.carrier.shown.empty() || !ship.visible) {
				continue;
			}
			const auto to_world = local_euler_angles_matrix(ship.angles, glm::mix(ship.step_start.translation, ship.translation, sim_step_shown(world)));
			const Aircraft* caught = nullptr;
			for (const auto& aircraft : world.aircrafts) {
				caught = aircraft.carrier_pull.kind == CarrierPull::Kind::WIRE && aircraft.carrier_pull.ship == ship.id ? &aircraft : caught;
			}
			for (const auto& [a, b] : ship.carrier.shown) {
				const auto p0 = glm::vec3(to_world * glm::vec4(a, 1)), p1 = glm::vec3(to_world * glm::vec4(b, 1));
				if (caught) {
					const auto pose = aircraft_pose_shown(world, *caught);
					const auto hook = pose.translation + pose.orientation * caught->hook;
					canvas_add(world.canvas, canvas::Line { .p0 = p0, .p1 = hook, .color = COLOR });
					canvas_add(world.canvas, canvas::Line { .p0 = hook, .p1 = p1, .color = COLOR });
				} else {
					canvas_add(world.canvas, canvas::Line { .p0 = p0, .p1 = p1, .color = COLOR });
				}
			}
		}
	}

} // namespace sys
