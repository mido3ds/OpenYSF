#include "nav.h"

#include <algorithm>

#include "world.h"

float angle_wrap(float radians) {
	radians = std::fmod(radians, RADIANS_MAX);
	return radians < 0 ? radians + RADIANS_MAX : radians;
}

float angle_between(float from, float to) {
	return std::remainder(to - from, RADIANS_MAX);
}

float nav_bearing(const glm::vec3& from, const glm::vec3& to) {
	return angle_wrap(std::atan2(to.x - from.x, to.z - from.z));
}

NavAid nav_aid_from_dat(const DATMap& dat) {
	NavAid self {};

	// VORRANGE 160km
	// NDBRANGE 60km
	datmap_get_floats(dat, "VORRANGE", {&self.vor_range});
	datmap_get_floats(dat, "NDBRANGE", {&self.ndb_range});
	// DISTMESR TRUE
	self.has_dme = datmap_get_bool(dat, "DISTMESR", false);

	// The file of CARRIER has the ILS of the ground object, after the models:
	// ILS 50m 0m 0m 0deg 3deg 0deg 33336m
	if (const auto acp = datmap_get_str(dat, "CARRIER"); !acp.empty()) {
		mu::Str file;
		parser_try(acp, [&] { file = parser_from_file(assets_path(acp)).str; });
		for (mu::StrView rest = file; !rest.empty();) {
			const auto end = std::min(rest.find('\n'), rest.size());
			const auto line = rest.substr(0, end);
			rest.remove_prefix(std::min(end + 1, rest.size()));
			constexpr mu::StrView KEY = "ILS ";
			if (!line.starts_with(KEY)) {
				continue;
			}
			NavAid ils {};
			auto& pos = ils.ils_pos;
			auto& angles = ils.ils_angles;
			if (dat_parse_floats(line.substr(KEY.size()), acp, {&pos.x, &pos.y, &pos.z, &angles.x, &angles.y, &angles.z, &ils.ils_range})) {
				pos.y = -pos.y; // files have +y up
				self.ils_pos = pos;
				self.ils_angles = glm::radians(angles);
				self.ils_range = ils.ils_range;
			} else {
				mu::log_warning("{}: malformed ILS, skip it", acp);
			}
		}
	}
	return self;
}

std::optional<NavStation> nav_station(const World& world, int ground_obj, bool ndb) {
	if (ground_obj < 0 || ground_obj >= (int) world.ground_objs.size()) {
		return {};
	}
	const auto& obj = world.ground_objs[ground_obj];
	const auto& aid = obj.nav_aid;
	if (obj.damage.destroyed || !obj.visible) {
		return {};
	}

	NavStation self {
		.ground_obj = ground_obj,
		.name = obj.spawn.tag.empty() ? obj.ground_obj_template.short_name : obj.spawn.tag,
		.pos = obj.translation,
	};
	if (ndb) {
		if (!(aid.ndb_range > 0)) {
			return {};
		}
		self.kind = NavKind::NDB;
		self.range = aid.ndb_range;
	} else if (aid.ils_range > 0) {
		self.kind = NavKind::ILS;
		self.range = aid.ils_range;
		self.has_dme = true;
		const auto beam = local_euler_angles_matrix(obj.angles, obj.translation) * transformation_matrix(aid.ils_pos, aid.ils_angles);
		self.pos = beam[3];
		const glm::vec3 direction = beam[2]; // away from the runway
		self.course = nav_bearing(direction, {});
		self.slope = std::asin(clamp(-direction.y, -1.0f, 1.0f));
	} else if (aid.vor_range > 0) {
		self.kind = NavKind::VOR;
		self.range = aid.vor_range;
		self.has_dme = aid.has_dme;
	} else {
		return {};
	}
	return self;
}

mu::Vec<NavStation> nav_stations(const World& world, const glm::vec3& pos, bool ndb) {
	mu::Vec<NavStation> out;
	for (int i = 0; i < (int) world.ground_objs.size(); i++) {
		if (auto station = nav_station(world, i, ndb)) {
			out.push_back(std::move(*station));
		}
	}
	std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
		return glm::distance2(a.pos, pos) < glm::distance2(b.pos, pos);
	});
	return out;
}

NavReading nav_reading(const NavStation& self, const glm::vec3& pos, float course) {
	const float distance = glm::distance(self.pos, pos);
	const float bearing = nav_bearing(pos, self.pos);

	NavReading reading {};
	if (distance > self.range) {
		return reading;
	}
	if (self.kind == NavKind::ILS) {
		// ICAO annex 10: 35 degrees to each side of the beam
		constexpr float LOCALIZER_WIDTH = 35 * RADIANS_MAX / DEGREES_MAX;
		if (std::abs(angle_between(self.course, bearing)) > LOCALIZER_WIDTH) {
			return reading;
		}
		course = self.course;
	}

	reading.received = true;
	reading.bearing = bearing;
	reading.course = angle_wrap(course);
	if (self.has_dme) {
		reading.distance = distance / NAUTICAL_MILE;
	}

	// A VOR sends another signal to each direction, so what counts is the direction from the station. How the nose points
	// doesn't matter. Behind the station the course is on the same side of the pilot who flies it.
	const float off = angle_between(course, bearing);
	reading.to = std::abs(off) <= RADIANS_MAX / 4;
	const float deviation = reading.to ? off : angle_between(off, std::copysign(RADIANS_MAX / 2, off));
	const float full_scale = self.kind == NavKind::ILS ? NAV_LOCALIZER_FULL_SCALE : NAV_VOR_FULL_SCALE;
	reading.deviation = clamp(deviation / full_scale, -1.0f, 1.0f);

	if (self.kind == NavKind::ILS && self.slope > 0) {
		const float elevation = std::atan2(self.pos.y - pos.y, glm::length(glm::vec2{pos.x - self.pos.x, pos.z - self.pos.z}));
		reading.glide_slope = clamp((self.slope - elevation) / (NAV_GLIDE_SLOPE_FULL_SCALE * self.slope), -1.0f, 1.0f);
	}
	return reading;
}
