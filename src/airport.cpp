#include "world.h"

#include <algorithm>

#include "parser.h"

// ILS -6.5m 30.3m -137m 190deg 5deg 0deg 6000m
// place, heading, pitch and bank of the beam, and how far away it can be received
GlideSlope glide_slope_from_dat(const DATMap& dat, const CollisionModel& deck) {
	GlideSlope self {};
	const auto acp = datmap_get_str(dat, "CARRIER");
	if (acp.empty()) {
		return self;
	}
	parser_try(acp, [&] {
		auto parser = parser_from_file(assets_path(acp), mu::memory::tmp());
		while (!parser_finished(parser)) {
			if (parser_accept(parser, "ILS ")) {
				glm::vec3 rotation {};
				float range = 0;
				const auto line = parser_token_str_with(parser, [](char c) { return c != '\n'; }, mu::memory::tmp());
				if (dat_parse_floats(line, acp, {&self.pos.x, &self.pos.y, &self.pos.z, &rotation.x, &rotation.y, &rotation.z, &range})
					&& range > 0) {
					self.pos.y = -self.pos.y; // files have +y up
					self.dir = glm::mat3(transformation_matrix({}, glm::radians(rotation))) * glm::vec3{0, 0, 1};
					self.range = range;
				}
			}
			parser_skip_after(parser, '\n');
		}
	});

	const auto on_deck = [&](const glm::vec3& pos) {
		constexpr float HEIGHT = 5;
		float t;
		glm::vec3 normal;
		return collision_model_segment_hit(deck, pos - glm::vec3{0, HEIGHT, 0}, pos + glm::vec3{0, HEIGHT, 0}, t, normal);
	};
	if (self.range > 0 && !deck.vertices.empty()) {
		constexpr float STEP = 5, MAX = 5000;
		const auto ahead = -normalize_or_zero({self.dir.x, 0, self.dir.z});
		for (; self.after < MAX && on_deck(self.pos + ahead * (self.after + STEP)); self.after += STEP) {}
		for (; self.before < MAX && on_deck(self.pos - ahead * (self.before + STEP)); self.before += STEP) {}
	}
	return self;
}

static glm::vec3 _level(const glm::vec3& v) {
	return normalize_or_zero({v.x, 0, v.z});
}

static Runway _runway_from_glide_slope(const GroundObj& ground_obj) {
	const auto m = local_euler_angles_matrix(ground_obj.angles, ground_obj.translation);
	const auto& slope = ground_obj.glide_slope;
	const auto dir = glm::mat3(m) * slope.dir;
	return Runway {
		.name = ground_obj.spawn.tag,
		.touchdown = glm::vec3(m * glm::vec4(slope.pos, 1)),
		.dir = -_level(dir),
		.glide = std::asin(clamp(-dir.y, -1.0f, 1.0f)),
		.before = slope.before,
		.after = slope.after,
		.width = 30,
		.has_ils = true,
	};
}

bool runway_on_ground_obj(const World& world, int index, Runway& runway) {
	const auto& ground_obj = world.ground_objs[index];
	constexpr float MIN_LENGTH = 100; // else it's for helicopters
	if (ground_obj.glide_slope.after < MIN_LENGTH || ground_obj.damage.destroyed) {
		return false;
	}
	runway = _runway_from_glide_slope(ground_obj);
	runway.carrier_id = ground_obj.id;
	runway.velocity = ground_obj.angles.front * ground_obj.speed;
	return true;
}

// a strip that aircraft use, in the world
struct Strip {
	glm::vec3 center, dir;
	float half_length, half_width;
};

static mu::Vec<Strip> _strips(const Field& root, const mu::Vec<const Field*>& fields) {
	mu::Vec<Strip> out;
	for (const auto* field : fields) {
		for (const auto& region : field->regions) {
			if (region.id != FieldID::RUNWAY) {
				continue;
			}
			const auto m = field->transformation * region.transformation;
			const auto size = glm::abs(region.max - region.min) / 2.0f;
			const auto center = (region.max + region.min) / 2.0f;
			const bool along_x = size.x > size.y;
			out.push_back(Strip {
				.center = glm::vec3(m * glm::vec4{center.x, 0, center.y, 1}),
				.dir = _level(glm::mat3(m) * (along_x ? glm::vec3{1, 0, 0} : glm::vec3{0, 0, 1})),
				.half_length = along_x ? size.x : size.y,
				.half_width = along_x ? size.y : size.x,
			});
		}
	}
	return out;
}

// finds how much runway there is around the touchdown, false if it isn't on one
static bool _runway_fit(Runway& self, const mu::Vec<Strip>& strips) {
	constexpr float MAX_ANGLE_COS = 0.996f; // 5 degrees, magnetic headings are rounded
	bool found = false;
	for (const auto& strip : strips) {
		const auto offset = self.touchdown - strip.center;
		const float cos = glm::dot(strip.dir, self.dir);
		const float along = glm::dot(offset, self.dir);
		const auto across = offset - glm::dot(offset, strip.dir) * strip.dir;
		if (std::abs(cos) < MAX_ANGLE_COS || std::abs(along) > strip.half_length
			|| glm::length(glm::vec2(across.x, across.z)) > strip.half_width + 30) {
			continue;
		}
		if (strip.half_length - along > self.after) {
			self.after = strip.half_length - along;
			self.before = strip.half_length + along;
			self.width = 2 * strip.half_width;
			// the box of the ILS isn't exactly where it should be, the middle of the runway is
			self.touchdown -= glm::vec3{across.x, 0, across.z};
			self.dir = strip.dir * (cos > 0 ? 1.0f : -1.0f);
			found = true;
		}
	}
	return found;
}

Airports airports_from_scenery(const World& world) {
	Airports self;
	const auto& scenery = world.scenery;
	const auto ground = [&](glm::vec3 pos) {
		pos.y = scenery_surface_at(scenery, pos.x, pos.z).y;
		return pos;
	};

	mu::Vec<const Field*> fields;
	for (const auto* field : field_list_recursively(const_cast<Field&>(scenery.root_fld), mu::memory::tmp())) {
		if (field->visible) {
			fields.push_back(field);
		}
	}
	const auto strips = _strips(scenery.root_fld, fields);

	for (const auto& ground_obj : world.ground_objs) {
		if (ground_obj.glide_slope.range > 0 && ground_obj.glide_slope.after <= 0) {
			auto runway = _runway_from_glide_slope(ground_obj);
			if (_runway_fit(runway, strips)) {
				runway.touchdown = ground(runway.touchdown);
				self.runways.push_back(std::move(runway));
			}
		}
	}

	for (const auto* field : fields) {
		for (const auto& region : field->regions) {
			if (!region.tag.empty() && (region.id == FieldID::AIRPORT_AREA || region.id == FieldID::FIX)) {
				const auto center = (region.min + region.max) / 2.0f;
				self.places.push_back({
					.tag = region.tag,
					.pos = ground(glm::vec3(field->transformation * region.transformation * glm::vec4{center.x, 0, center.y, 1})),
					.radius = glm::length(region.max - region.min) / 2,
				});
			}
		}

		for (const auto& path : field->ground_paths) {
			constexpr int FROM_RUNWAY = 10, TO_RUNWAY = 11, PATTERN = 12;
			if (path.points.size() < 2 || ((int) path.id != FROM_RUNWAY && (int) path.id != TO_RUNWAY && (int) path.id != PATTERN)) {
				continue;
			}
			const auto m = field->transformation * transformation_matrix(path.pos, path.rotation);
			TaxiPath taxi_path;
			for (const auto& point : path.points) {
				taxi_path.points.push_back(ground(glm::vec3(m * glm::vec4(point, 1))));
			}
			if ((int) path.id != PATTERN) {
				((int) path.id == TO_RUNWAY ? self.to_runway : self.from_runway).push_back(std::move(taxi_path));
				continue;
			}
			// shortcut: all of them are a line on the runway, fly along the other points when one has more than that
			const auto& points = taxi_path.points;
			Runway runway {
				.name = path.tag, .touchdown = points[points.size()-2], .dir = _level(points.back() - points[points.size()-2]),
				.glide = glm::radians(3.0f),
			};
			if (_runway_fit(runway, strips)) {
				self.runways.push_back(std::move(runway));
			}
		}
	}

	// runways without anything that guides to them
	for (const auto& strip : strips) {
		constexpr float MIN_LENGTH = 400;
		if (2 * strip.half_length < MIN_LENGTH || strip.half_length < 5 * strip.half_width) {
			continue;
		}
		for (const float sign : {-1.0f, 1.0f}) {
			const float before = std::min(0.15f * 2 * strip.half_length, 300.0f);
			Runway runway {
				.touchdown = ground(strip.center - sign * strip.dir * (strip.half_length - before)),
				.dir = sign * strip.dir,
				.glide = glm::radians(3.0f),
				.before = before,
				.after = 2 * strip.half_length - before,
				.width = 2 * strip.half_width,
			};
			const bool known = std::any_of(self.runways.begin(), self.runways.end(), [&](const Runway& other) {
				return glm::distance(other.touchdown, runway.touchdown) < other.before + other.after && glm::dot(other.dir, runway.dir) > 0.99f
					&& std::abs(glm::dot(other.touchdown - runway.touchdown, glm::cross(runway.dir, glm::vec3{0, 1, 0}))) < other.width;
			});
			if (!known) {
				self.runways.push_back(std::move(runway));
			}
		}
	}

	mu::log_debug("{} runways, {} taxiways, {} places", self.runways.size(), self.to_runway.size() + self.from_runway.size(), self.places.size());
	return self;
}

bool runway_find(const World& world, mu::StrView name, Runway& runway) {
	if (name.empty()) {
		return false;
	}
	for (const auto& other : world.airports.runways) {
		if (other.name == name) {
			runway = other;
			return true;
		}
	}
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (world.ground_objs[i].spawn.tag == name && runway_on_ground_obj(world, i, runway)) {
			return true;
		}
	}
	return false;
}

bool runway_find_nearest(const World& world, const glm::vec3& pos, float min_length, bool needs_ils, Runway& runway) {
	float best = INFINITY;
	for (const auto& other : world.airports.runways) {
		if (other.after < min_length || (needs_ils && !other.has_ils)) {
			continue;
		}
		// metres, one that has the wind from behind is worse than the other direction of it, and so is a turn before it
		constexpr float WIND_COST = 2000;
		const auto way = other.touchdown - pos;
		const float cost = glm::length(way) + WIND_COST * glm::dot(world.wind, other.dir) - glm::dot(_level(way), other.dir) * 1000;
		if (cost < best) {
			best = cost;
			runway = other;
		}
	}
	return best < INFINITY;
}

bool airport_place_find(const World& world, mu::StrView tag, glm::vec3& pos) {
	for (const auto& place : world.airports.places) {
		if (place.tag == tag) {
			pos = place.pos;
			return true;
		}
	}
	for (const auto& ground_obj : world.ground_objs) {
		if (ground_obj.spawn.tag == tag) {
			pos = ground_obj.translation;
			return true;
		}
	}
	return false;
}
