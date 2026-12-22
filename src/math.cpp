#include "math.h"

bool lines_intersect(const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec3& p4) {
	const glm::vec3 p43 = p4 - p3;
	if (almost_equal(p43, {0,0,0})) {
		return false;
	}

	const glm::vec3 p21 = p2 - p1;
	if (almost_equal(p21, {0,0,0})) {
		return false;
	}

	const glm::vec3 p13 = p1 - p3;
	const double d1343 = glm::dot(p13, p43);
	const double d4321 = glm::dot(p43, p21);
	const double d1321 = glm::dot(p13, p21);
	const double d4343 = glm::dot(p43, p43);
	const double d2121 = glm::dot(p21, p21);

	const double denom = d2121 * d4343 - d4321 * d4321;
	if (almost_equal(denom, 0)) {
		return false;
	}
	const double numer = d1343 * d4321 - d1321 * d4343;

	const double mua = numer / denom;
	const double mub = (d1343 + d4321 * (mua)) / d4343;

	return mua >= 0 && mua <= 1 && mub >= 0 && mub <= 1;
}

bool lines2d_intersect(const glm::vec2& p1, const glm::vec2& p2, const glm::vec2& p3, const glm::vec2& p4) {
	const glm::vec2 p43 = p4 - p3;
	if (almost_equal(p43, {0,0})) {
		return false;
	}

	const glm::vec2 p21 = p2 - p1;
	if (almost_equal(p21, {0,0})) {
		return false;
	}

	const glm::vec2 p13 = p1 - p3;
	const double d1343 = glm::dot(p13, p43);
	const double d4321 = glm::dot(p43, p21);
	const double d1321 = glm::dot(p13, p21);
	const double d4343 = glm::dot(p43, p43);
	const double d2121 = glm::dot(p21, p21);

	const double denom = d2121 * d4343 - d4321 * d4321;
	if (almost_equal(denom, 0)) {
		return false;
	}
	const double numer = d1343 * d4321 - d1321 * d4343;

	const double mua = numer / denom;
	const double mub = (d1343 + d4321 * (mua)) / d4343;

	return mua >= 0 && mua <= 1 && mub >= 0 && mub <= 1;
}

mu::Vec<uint32_t> polygons_to_triangles(const mu::Vec<glm::vec3>& vertices, const mu::Vec<uint32_t>& orig_indices, const glm::vec3& center) {
	// dbl_indices -> orig_indices -> vertices
	// vertex = vertices[orig_indices[dbl_indices[i]]]
	// indices to indices to vertices
	// sort dbl_indices from farthest from center to nearst
	mu::Vec<size_t> dbl_indices(mu::memory::tmp());
	for (size_t i = 0; i < orig_indices.size(); i++) {
		dbl_indices.push_back(i);
	}
	mu::Vec<double> dist_from_center(mu::memory::tmp());
	for (const auto& v : vertices) {
		dist_from_center.push_back(glm::distance(center, v));
	}
	std::sort(dbl_indices.begin(), dbl_indices.end(), [&](size_t a, size_t b) {
		return dist_from_center[orig_indices[a]] > dist_from_center[orig_indices[b]];
	});

	mu::Vec<uint32_t> out{};
	auto indices = orig_indices;

	// limit no of iterations to avoid inf loop
	size_t k = indices.size() + 1;
	while (k > 0 && indices.size() > 3) {
		k--;

		for (size_t j = 0; j < dbl_indices.size(); j++) {
			auto i = dbl_indices[j];

			// indices
			const uint32_t iv0 = indices[mod(i-1, indices.size())];
			const uint32_t iv2 = indices[mod(i+1, indices.size())];

			bool is_ear = true;

			// segment: (v0, v2) must not intersect with any other edge in polygon
			// for edge in edges:
			//   if not share_vertex(segment, edge):
			//     if intersects(segment, edge): return false
			for (size_t j = 0; j < indices.size(); j++) {
				// edge
				const uint32_t jv0 = indices[j];
				const uint32_t jv1 = indices[mod(j+1, indices.size())];

				// don't test the edge if it shares a vertex with it
				if ((jv0 != iv0 && jv0 != iv2) && (jv1 != iv0 && jv1 != iv2)) {
					if (lines_intersect(vertices[jv0], vertices[jv1], vertices[iv0], vertices[iv2])) {
						is_ear = false;
						break;
					}
				}
			}

			if (is_ear) {
				out.push_back(indices[mod(i-1, indices.size())]);
				out.push_back(indices[i]);
				out.push_back(indices[mod(i+1, indices.size())]);

				indices.erase(indices.begin()+i);
				dbl_indices.erase(dbl_indices.begin()+j);

				for (auto& id : dbl_indices) {
					if (id > i) {
						id--;
					}
				}

				// exit the loop so that we check again the first vertex of the loop, maybe it became now a convex one
				break;
			}
		}
	}

	if (indices.size() != 3) {
		mu::log_error("failed to tesselate");
	}
	// a fan of what is left, whole triangles even if it isn't one: what comes next in the buffer needs that
	for (size_t i = 2; i < indices.size(); i++) {
		out.push_back(indices[0]);
		out.push_back(indices[i-1]);
		out.push_back(indices[i]);
	}
	return out;
}

mu::Vec<uint32_t> polygons2d_to_triangles(const mu::Vec<glm::vec2>& vertices, mu::memory::Allocator* allocator) {
	glm::vec2 center {};
	for (const auto& vertex : vertices) {
		center += vertex;
	}
	center /= vertices.size();

	mu::Vec<uint32_t> orig_indices(mu::memory::tmp());
	orig_indices.reserve(vertices.size());
	for (int i = 0; i < vertices.size(); i++) {
		orig_indices.push_back(i);
	}

	// dbl_indices -> orig_indices -> vertices
	// vertex = vertices[orig_indices[dbl_indices[i]]]
	// indices to indices to vertices
	// sort dbl_indices from farthest from center to nearst
	mu::Vec<size_t> dbl_indices(mu::memory::tmp());
	for (size_t i = 0; i < orig_indices.size(); i++) {
		dbl_indices.push_back(i);
	}
	mu::Vec<double> dist_from_center(mu::memory::tmp());
	for (const auto& v : vertices) {
		dist_from_center.push_back(glm::distance(center, v));
	}
	std::sort(dbl_indices.begin(), dbl_indices.end(), [&](size_t a, size_t b) {
		return dist_from_center[orig_indices[a]] > dist_from_center[orig_indices[b]];
	});

	mu::Vec<uint32_t> out(allocator);
	auto indices = orig_indices;

	// limit no of iterations to avoid inf loop
	size_t k = indices.size() + 1;
	while (k > 0 && indices.size() > 3) {
		k--;

		for (size_t j = 0; j < dbl_indices.size(); j++) {
			auto i = dbl_indices[j];

			// indices
			const uint32_t iv0 = indices[mod(i-1, indices.size())];
			const uint32_t iv2 = indices[mod(i+1, indices.size())];

			bool is_ear = true;

			// segment: (v0, v2) must not intersect with any other edge in polygon
			// for edge in edges:
			//   if not share_vertex(segment, edge):
			//     if intersects(segment, edge): return false
			for (size_t j = 0; j < indices.size(); j++) {
				// edge
				const uint32_t jv0 = indices[j];
				const uint32_t jv1 = indices[mod(j+1, indices.size())];

				// don't test the edge if it shares a vertex with it
				if ((jv0 != iv0 && jv0 != iv2) && (jv1 != iv0 && jv1 != iv2)) {
					if (lines2d_intersect(vertices[jv0], vertices[jv1], vertices[iv0], vertices[iv2])) {
						is_ear = false;
						break;
					}
				}
			}

			if (is_ear) {
				out.push_back(indices[mod(i-1, indices.size())]);
				out.push_back(indices[i]);
				out.push_back(indices[mod(i+1, indices.size())]);

				indices.erase(indices.begin()+i);
				dbl_indices.erase(dbl_indices.begin()+j);

				for (auto& id : dbl_indices) {
					if (id > i) {
						id--;
					}
				}

				// exit the loop so that we check again the first vertex of the loop, maybe it became now a convex one
				break;
			}
		}
	}

	if (indices.size() != 3) {
		mu::log_error("failed to tesselate");
	}
	// a fan of what is left, whole triangles even if it isn't one: what comes next in the buffer needs that
	for (size_t i = 2; i < indices.size(); i++) {
		out.push_back(indices[0]);
		out.push_back(indices[i-1]);
		out.push_back(indices[i]);
	}
	return out;
}

AABB aabb_transform(const AABB& self, const glm::mat4& m) {
	if (glm::any(glm::greaterThan(self.min, self.max))) {
		return self;
	}

	// each axis of the box adds to the extents of the new box on its own
	AABB out { .min = glm::vec3(m[3]), .max = glm::vec3(m[3]) };
	for (int axis = 0; axis < 3; axis++) {
		const auto a = glm::vec3(m[axis]) * self.min[axis];
		const auto b = glm::vec3(m[axis]) * self.max[axis];
		out.min += glm::min(a, b);
		out.max += glm::max(a, b);
	}
	return out;
}

glm::mat4 transformation_matrix(glm::vec3 translation, glm::vec3 rotation) {
	auto m = glm::translate(glm::identity<glm::mat4>(), translation);
	m = glm::rotate(m, -rotation[0], glm::vec3{0, 1, 0});
	m = glm::rotate(m, rotation[1], glm::vec3{1, 0, 0});
	m = glm::rotate(m, -rotation[2], glm::vec3{0, 0, 1});
	return m;
}

glm::mat4 local_euler_angles_matrix(const LocalEulerAngles& self, glm::vec3 pos) {
	const auto& up = self.up;
	const auto& front = self.front;
	const auto right = glm::cross(up, front);
	return glm::mat4{
		-right.x, -right.y, -right.z,   0.0f,
		-up.x,     -up.y,     -up.z,    0.0f,
		+front.x,  +front.y,  +front.z, 0.0f,
		+pos.x,    +pos.y,    +pos.z,   1.0f
	};
}

void local_euler_angles_rotate(LocalEulerAngles& self, float delta_yaw, float delta_pitch, float delta_roll) {
	auto right = glm::cross(self.up, self.front);

	const glm::mat3 yaw_m = glm::rotate(delta_yaw, self.up);
	right = yaw_m * right;
	const glm::mat3 pitch_m = glm::rotate(delta_pitch, right);
	self.front = pitch_m * yaw_m * self.front;
	const glm::mat3 roll_m = glm::rotate(delta_roll, self.front);
	right = roll_m * right;
	self.up = glm::cross(self.front, right);

	self.front = glm::normalize(self.front);
	self.up = glm::normalize(self.up);

	self.yaw += delta_yaw;
	self.pitch += delta_pitch;
	self.roll += delta_roll;
}

mu::Vec<glm::vec2> line_segments_to_lines(const mu::Vec<glm::vec2>& line_segments) {
	if (line_segments.size() == 0) {
		return {};
	}
	if (line_segments.size() == 1) {
		mu::panic("can't be a single point");
	}

	mu::Vec<glm::vec2> lines;
	lines.reserve(2 + (line_segments.size() - 2)*2);

	lines.push_back(line_segments.front());
	for (int i = 1; i < line_segments.size()-1; i++) {
		lines.push_back(line_segments[i]);
		lines.push_back(line_segments[i]);
	}
	lines.push_back(line_segments.back());

	return lines;
}

QuadraticFuncConsts quad_func_new(glm::vec2 c, glm::vec2 p) {
	glm::vec2 t { c.x-p.x, p.y }; // 3rd point is mirrored
	glm::mat3 M {
		c.x*c.x, c.x, 1,
		p.x*p.x, p.x, 1,
		t.x*t.x, t.x, 1,
	};
	glm::vec3 y { c.y, p.y, t.y };
	return glm::inverse(glm::transpose(M)) * y;
}

LinearFuncConsts linear_func_new(glm::vec2 p1, glm::vec2 p2) {
	glm::mat2 M {
		p1.x, 1,
		p2.x, 1,
	};
	glm::vec2 y { p1.y, p2.y };
	return glm::inverse(glm::transpose(M)) * y;
}
