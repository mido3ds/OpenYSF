#include "collision_model.h"

#include <float.h>

#include "model.h"

CollisionModel collision_model_new(mu::Vec<glm::vec3>&& vertices) {
	CollisionModel self {
		.vertices = std::move(vertices),
		.aabb = { .min = glm::vec3(FLT_MAX), .max = glm::vec3(-FLT_MAX) },
	};
	for (const auto& v : self.vertices) {
		self.aabb.min = glm::min(self.aabb.min, v);
		self.aabb.max = glm::max(self.aabb.max, v);
		self.radius = std::max(self.radius, glm::length(v));
	}
	return self;
}

CollisionModel collision_model_from_box(const AABB& box) {
	if (glm::any(glm::greaterThan(box.min, box.max))) {
		return collision_model_new({});
	}
	const auto corner = [&](int i) {
		return glm::vec3{i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z};
	};
	mu::Vec<glm::vec3> vertices;
	for (const int i : {0,1,3, 0,3,2, 4,5,7, 4,7,6, 0,1,5, 0,5,4, 2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,3,7, 1,7,5}) {
		vertices.push_back(corner(i));
	}
	return collision_model_new(std::move(vertices));
}

CollisionModel collision_model_from_file(mu::StrView path) {
	if (path.empty()) {
		return collision_model_new({});
	}
	return collision_model_from_model(path.ends_with(".dnm") ? model_from_dnm_file(path) : model_from_srf_file(path));
}

CollisionModel collision_model_from_model(const Model& model) {
	mu::Vec<glm::vec3> vertices;
	meshes_foreach(model.meshes, [&](const Mesh& mesh) {
		for (const auto& face : mesh.faces) {
			for (const auto id : face.vertices_ids) {
				vertices.push_back(glm::vec3(mesh.transformation * glm::vec4(mesh.vertices[id], 1)));
			}
		}
		return true;
	});
	return collision_model_new(std::move(vertices));
}

// where the segment p-q goes through a triangle, 0 at p and 1 at q. Not if it lies in its plane.
// Moeller and Trumbore, Fast, Minimum Storage Ray/Triangle Intersection, 1997
static bool _segment_hits_triangle(const glm::vec3& p, const glm::vec3& q, const glm::vec3* triangle, float& t) {
	constexpr float MARGIN = 1e-5f; // of the sizes of both, otherwise something may slip between two triangles

	const auto d = q - p;
	const auto e1 = triangle[1] - triangle[0];
	const auto e2 = triangle[2] - triangle[0];
	const auto n = glm::cross(d, e2);
	const float det = glm::dot(e1, n);
	if (!(det * det > 1e-12f * glm::length2(d) * glm::length2(e1) * glm::length2(e2))) { // also if something isn't a number
		return false;
	}

	const auto s = p - triangle[0];
	const auto m = glm::cross(s, e1);
	const float u = glm::dot(s, n) / det;
	const float v = glm::dot(d, m) / det;
	t = glm::dot(e2, m) / det;
	return u >= -MARGIN && v >= -MARGIN && u + v <= 1 + MARGIN && t >= -MARGIN && t <= 1 + MARGIN;
}

static AABB _aabb_union(const AABB& a, const AABB& b) {
	return AABB { .min = glm::min(a.min, b.min), .max = glm::max(a.max, b.max) };
}

static AABB _aabb_of_triangle(const glm::vec3* v) {
	return AABB { .min = glm::min(glm::min(v[0], v[1]), v[2]), .max = glm::max(glm::max(v[0], v[1]), v[2]) };
}

static mu::Vec<glm::vec3> _transformed(const mu::Vec<glm::vec3>& vertices, const glm::mat4& m) {
	mu::Vec<glm::vec3> out;
	out.reserve(vertices.size());
	for (const auto& v : vertices) {
		out.push_back(glm::vec3(m * glm::vec4(v, 1)));
	}
	return out;
}

// Two surfaces begin to touch where a vertex meets a face or an edge meets an edge, and surfaces that touch
// at the end have an edge of one that goes through the other.
bool collision_models_touch(const CollisionModel& a, const CollisionModel& b, const glm::mat4& from, const glm::mat4& to, glm::vec3& point) {
	const auto from_inverse = glm::inverse(from), to_inverse = glm::inverse(to);

	// the box around the path of a along the axes of b, then the other way around
	if (!aabbs_intersect(_aabb_union(aabb_transform(a.aabb, from), aabb_transform(a.aabb, to)), b.aabb)
		|| !aabbs_intersect(_aabb_union(aabb_transform(b.aabb, from_inverse), aabb_transform(b.aabb, to_inverse)), a.aabb)) {
		return false;
	}

	const bool moves = from != to;
	const auto a_from = _transformed(a.vertices, from), a_to = _transformed(a.vertices, to); // seen from b
	const auto b_from = _transformed(b.vertices, from_inverse), b_to = _transformed(b.vertices, to_inverse); // seen from a

	const auto hits = [&point](const glm::vec3& p, const glm::vec3& q, const glm::vec3* triangle) {
		float t;
		const bool hit = _segment_hits_triangle(p, q, triangle, t);
		if (hit) {
			point = glm::mix(p, q, t);
		}
		return hit;
	};

	for (size_t i = 0; i + 2 < a.vertices.size(); i += 3) {
		const auto a_box = _aabb_union(_aabb_of_triangle(&a_from[i]), _aabb_of_triangle(&a_to[i]));
		if (!aabbs_intersect(a_box, b.aabb)) {
			continue;
		}
		for (size_t j = 0; j + 2 < b.vertices.size(); j += 3) {
			const auto* b_triangle = &b.vertices[j];
			if (!aabbs_intersect(a_box, _aabb_of_triangle(b_triangle))) {
				continue;
			}
			for (int k = 0; k < 3; k++) {
				const int next = (k + 1) % 3;
				if (hits(a_to[i+k], a_to[i+next], b_triangle) || hits(b_triangle[k], b_triangle[next], &a_to[i])) {
					return true;
				}
				if (!moves) {
					continue;
				}
				if (hits(a_from[i+k], a_to[i+k], b_triangle)) {
					return true;
				}
				if (hits(b_from[j+k], b_to[j+k], &a.vertices[i])) {
					point = b_triangle[k];
					return true;
				}
				// what the edge sweeps
				const glm::vec3 quad[2][3] {
					{a_from[i+k], a_from[i+next], a_to[i+next]},
					{a_from[i+k], a_to[i+next], a_to[i+k]},
				};
				for (int edge = 0; edge < 3; edge++) {
					const auto& p = b_triangle[edge];
					const auto& q = b_triangle[(edge + 1) % 3];
					if (hits(p, q, quad[0]) || hits(p, q, quad[1])) {
						return true;
					}
				}
			}
		}
	}
	return false;
}

bool collision_model_segment_hit(const CollisionModel& self, const glm::vec3& from, const glm::vec3& to, float& t, glm::vec3& normal) {
	if (!aabbs_intersect(AABB { .min = glm::min(from, to), .max = glm::max(from, to) }, self.aabb)) {
		return false;
	}

	bool hit = false;
	for (size_t i = 0; i + 2 < self.vertices.size(); i += 3) {
		const auto* v = &self.vertices[i];
		float triangle_t;
		if (_segment_hits_triangle(from, to, v, triangle_t) && (!hit || triangle_t < t)) {
			hit = true;
			t = triangle_t;
			normal = glm::normalize(glm::cross(v[1] - v[0], v[2] - v[0]));
		}
	}
	if (hit) {
		t = clamp(t, 0.0f, 1.0f);
		normal = glm::dot(normal, to - from) > 0 ? -normal : normal;
	}
	return hit;
}
