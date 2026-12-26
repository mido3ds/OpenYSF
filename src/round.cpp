#include "round.h"

#include <algorithm>
#include <cmath>
#include <tuple>

using Key = std::tuple<int, int, int>;

// Tenths of a millimetre, more than files write. The same place in two meshes isn't the same float.
static Key _key_of(const glm::vec3& place) {
	const auto to_int = [](float v) { return (int) std::round(std::min(std::max(-2e9f, v * 1e4f), 2e9f)); }; // NaN is -2e9 too
	return { to_int(place.x), to_int(place.y), to_int(place.z) };
}

// A line between two corners, bent to a curve (Bezier) where the two faces beside it are one round surface.
struct Edge {
	glm::vec3 from, to;
	glm::vec3 off_from = {}, off_to = {}; // how far the control points are away from the straight line
	int splits = 0; // how often it's halved, 0 if it's straight
	float bulge = 0; // metres, about how far the curve is away from the straight line

	glm::vec3 near_from() const { return glm::mix(from, to, 1 / 3.0f) + off_from; }
	glm::vec3 near_to() const { return glm::mix(from, to, 2 / 3.0f) + off_to; }

	glm::vec3 at(float t) const {
		const float s = 1 - t;
		return s*s*s * from + 3*s*s*t * near_from() + 3*s*t*t * near_to() + t*t*t * to;
	}

	void bend(const glm::vec3& at_from, const glm::vec3& at_to, float tolerance) {
		constexpr int SPLITS_MAX = 3;
		*this = { .from = from, .to = to, .bulge = 0.75f * std::max(glm::length(at_from), glm::length(at_to)) };
		for (float left = bulge; left > tolerance && splits < SPLITS_MAX; left /= 4) {
			splits++;
		}
		if (splits > 0) {
			off_from = at_from;
			off_to = at_to;
		} else {
			bulge = 0;
		}
	}
};

struct Triangle {
	const MeshVertex* corners; // 3 of them
	glm::vec3 normal;
	float face_area; // of all triangles of its face
	int mesh;
	bool stays_flat, is_lit_flat;
	int edges[3];    // from corner i to the next one
	bool turned[3];  // the edge goes from the next one to corner i
};

// A corner of a triangle that is lit as a part of something round
struct Corner {
	Key place;
	int triangle;
	float weight; // more for a big face, and the same however it's cut into triangles
};

// They are sorted by their places
static mu::Vec<Corner> _corners_of(const mu::Vec<Triangle>& triangles) {
	mu::Vec<Corner> out(mu::memory::tmp());
	for (int t = 0; t < (int) triangles.size(); t++) {
		for (int i = 0; i < 3 && !triangles[t].is_lit_flat; i++) {
			const auto* corners = triangles[t].corners;
			const auto a = corners[(i + 1) % 3].position - corners[i].position, b = corners[(i + 2) % 3].position - corners[i].position;
			out.push_back({ _key_of(corners[i].at_rest), t, std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b)) * triangles[t].face_area });
		}
	}
	std::sort(out.begin(), out.end(), [](const Corner& a, const Corner& b) { return std::tie(a.place, a.triangle) < std::tie(b.place, b.triangle); });
	return out;
}

// Between two triangles of a mesh. The light has a normal there too, but it's round across the end of a tube, and the whole tube would swell by it.
struct Between {
	const mu::Vec<Triangle>& triangles;
	const mu::Vec<Corner>& corners;
	const Triangle &a, &b;

	// of the round surface at a corner, by the triangles around it that look to about the same side, but not those that rather look to the other one
	glm::vec3 normal_at(const Key& place, const glm::vec3& side, const glm::vec3& other_side) const {
		constexpr float SAME_SIDE = 0.42f; // shortcut: cosine of 65 degrees, so a tube of 6 faces is round and a box isn't. Something round of 5 stays as it is
		glm::vec3 sum {0, 0, 0};
		auto it = std::lower_bound(corners.begin(), corners.end(), place, [](const Corner& c, const Key& place) { return c.place < place; });
		for (; it != corners.end() && it->place == place; it++) {
			const auto& near = triangles[it->triangle];
			const float same = glm::dot(near.normal, side);
			if (near.mesh == a.mesh && same > SAME_SIDE && same >= glm::dot(near.normal, other_side)) {
				sum += near.normal * it->weight;
			}
		}
		return normalize_or_zero(sum);
	}

	// The way to the next corner as it begins at this one, on the surface. Where two of them meet, like at the rim of an engine, it goes along both.
	glm::vec3 way_at(const Key& place, const glm::vec3& way) const {
		constexpr float ANGLE_MIN = 0.34f; // sine of 20 degrees. Thin things like wings have two sides that say nothing about their edge either
		const auto along = glm::cross(a.normal, b.normal);
		if (glm::length(along) < ANGLE_MIN) {
			const auto side = normalize_or_zero(a.normal + b.normal), normal = normal_at(place, side, side);
			return a.is_lit_flat || b.is_lit_flat || glm::dot(a.normal, b.normal) < 0 ? way : way - glm::dot(way, normal) * normal;
		}
		const auto both = glm::cross(a.is_lit_flat ? a.normal : normal_at(place, a.normal, b.normal), b.is_lit_flat ? b.normal : normal_at(place, b.normal, a.normal));
		return glm::length(both) < ANGLE_MIN ? way : glm::dot(way, both) * both / glm::dot(both, both);
	}
};

static bool _is_flat_between(const Triangle& a, const Triangle& b) {
	return glm::dot(a.normal, b.normal) > 0.9994f; // 2 degrees
}

static Edge _straight_edge(const Triangle& self, int edge) {
	return { .from = self.corners[(edge + self.turned[edge]) % 3].position, .to = self.corners[(edge + !self.turned[edge]) % 3].position };
}

static Edge _edge_between(const Between& self, int edge_of_a, int edge_of_b, const Key& from, const Key& to, float tolerance) {
	auto out = _straight_edge(self.a, edge_of_a);
	const auto way = out.to - out.from;
	const auto width = [&](const Triangle& triangle, int edge) { return glm::length(glm::cross(way, triangle.corners[(edge + 2) % 3].position - out.from)) / glm::length(way); };
	// How long the line is for the narrower one of its triangles. A narrow strip along the front of a wing has normals that are only nearly the same,
	// and would move farther than it's wide. A rim is narrow too, but turns much more.
	// shortcut: these numbers suit the files, a rim of more than 40 corners would stay as it is
	constexpr float SLENDER = 12, SLENDER_MAX = 30, TURN_OF_RIM = 0.15f; // sine of 9 degrees
	const float slender = glm::length(way) / std::min(width(self.a, edge_of_a), width(self.b, edge_of_b));
	if (!self.a.stays_flat && !self.b.stays_flat && slender < SLENDER_MAX) {
		const auto off_from = (self.way_at(from, way) - way) / 3.0f, off_to = (way - self.way_at(to, way)) / 3.0f;
		// An arc is as steep at both ends. Where one is steeper only that much of it is, and a wave is none: long flat sides would swell just
		// because something else begins there.
		const float steep_from = glm::length(off_from), steep_to = glm::length(off_to), steep = std::min(steep_from, steep_to);
		if (glm::dot(off_from, off_to) > 0 && (slender < SLENDER || 3 * steep > TURN_OF_RIM * glm::length(way))) {
			out.bend(off_from * (steep / steep_from), off_to * (steep / steep_to), tolerance);
		}
	}
	return out;
}

// Does something lie on the triangle, or end at it? It would sink into a round one: markings, windows, and corners of others in the middle of an edge.
// points: all corners of the model, by z
static bool _carries_something(const Triangle& self, const mu::Vec<glm::vec3>& points, float bulge) {
	constexpr float NEAR = 0.02f, SAME = 0.001f; // metres
	const glm::vec3 a = self.corners[0].at_rest, b = self.corners[1].at_rest, c = self.corners[2].at_rest;
	const auto normal = normalize_or_zero(glm::cross(b - a, c - a));
	const auto reach = glm::vec3(bulge + NEAR), min = glm::min(a, glm::min(b, c)) - reach, max = glm::max(a, glm::max(b, c)) + reach;
	for (auto it = std::lower_bound(points.begin(), points.end(), min.z, [](const glm::vec3& p, float z) { return p.z < z; }); it != points.end() && it->z <= max.z; it++) {
		const auto& p = *it;
		if (p.x < min.x || p.x > max.x || p.y < min.y || p.y > max.y || std::abs(glm::dot(p - a, normal)) > reach.x) {
			continue;
		}
		bool is_inside = true;
		for (const auto& [from, to] : {std::pair{a, b}, {b, c}, {c, a}}) {
			is_inside = is_inside && glm::distance(p, from) > SAME && glm::dot(glm::cross(normal, normalize_or_zero(to - from)), p - from) > -SAME;
		}
		if (is_inside) {
			return true;
		}
	}
	return false;
}

// A triangle and the curves around it. Weights say how near a place is to each of the corners
struct Patch {
	const Triangle& triangle;
	const mu::Vec<Edge>& edges;
	const glm::mat4& at_rest;
	glm::vec3 middle; // control point

	Patch(const Triangle& triangle, const mu::Vec<Edge>& edges, const glm::mat4& at_rest) : triangle(triangle), edges(edges), at_rest(at_rest), middle() {
		for (int i = 0; i < 3; i++) {
			const auto& edge = edges[triangle.edges[i]];
			middle += (edge.near_from() + edge.near_to()) / 4.0f - triangle.corners[i].position / 6.0f;
		}
	}

	glm::vec3 position(const glm::vec3& weights) const {
		glm::vec3 out = 6 * weights.x * weights.y * weights.z * middle;
		for (int i = 0; i < 3; i++) {
			const auto& edge = edges[triangle.edges[i]];
			const float here = weights[i], there = weights[(i + 1) % 3];
			if (weights[(i + 2) % 3] == 0) { // to the last bit where the neighbour has it too, or there were cracks
				return here == 1 ? triangle.corners[i].position : there == 1 ? triangle.corners[(i + 1) % 3].position : edge.at(triangle.turned[i] ? here : there);
			}
			const auto near_here = triangle.turned[i] ? edge.near_to() : edge.near_from(), near_there = triangle.turned[i] ? edge.near_from() : edge.near_to();
			out += here*here*here * triangle.corners[i].position + 3*here*here*there * near_here + 3*here*there*there * near_there;
		}
		return out;
	}

	// splits: how often each edge has to be halved, from corner i to the next one
	void add(const glm::vec3 (&corners)[3], const glm::ivec3& splits, mu::Vec<MeshVertex>& out) const {
		const int most = std::max({splits.x, splits.y, splits.z}), inner = most - 1; // of lines inside, both sides know the same
		if (most == 0) {
			for (const auto& weights : corners) {
				auto vertex = triangle.corners[0];
				vertex.position = position(weights);
				vertex.normal = normalize_or_zero(weights.x * triangle.corners[0].normal + weights.y * triangle.corners[1].normal + weights.z * triangle.corners[2].normal);
				vertex.at_rest = glm::vec3(at_rest * glm::vec4(vertex.position, 1));
				out.push_back(vertex);
			}
			return;
		}
		// turn it until the last edge is halved, and the first one isn't if there is such an edge
		int i = 0;
		while (splits[(i + 2) % 3] == 0 || (splits[i] != 0 && splits[(i + 1) % 3] * splits[(i + 2) % 3] == 0)) {
			i++;
		}
		const auto &a = corners[i % 3], &b = corners[(i + 1) % 3], &c = corners[(i + 2) % 3];
		const int ab = splits[i % 3], bc = splits[(i + 1) % 3], ca = splits[(i + 2) % 3];
		const auto half_ab = (a + b) / 2.0f, half_bc = (b + c) / 2.0f, half_ca = (c + a) / 2.0f;
		if (bc == 0) {
			add({a, b, half_ca}, {ab, inner, ca - 1}, out);
			add({half_ca, b, c}, {inner, bc, ca - 1}, out);
		} else if (ab == 0) {
			add({a, b, half_bc}, {ab, bc - 1, inner}, out);
			add({a, half_bc, half_ca}, {inner, inner, ca - 1}, out);
			add({half_ca, half_bc, c}, {inner, bc - 1, ca - 1}, out);
		} else {
			add({a, half_ab, half_ca}, {ab - 1, inner, ca - 1}, out);
			add({half_ab, b, half_bc}, {ab - 1, bc - 1, inner}, out);
			add({half_ca, half_bc, c}, {inner, bc - 1, ca - 1}, out);
			add({half_ab, half_bc, half_ca}, {inner, inner, inner}, out);
		}
	}
};

mu::Vec<mu::Vec<MeshVertex>> meshes_round(mu::Vec<Mesh>& meshes) {
	mu::Vec<mu::Vec<MeshVertex>> flat(mu::memory::tmp()), out(mu::memory::tmp());
	mu::Vec<glm::mat4> at_rest(mu::memory::tmp());
	mu::Vec<size_t> opaque(mu::memory::tmp());
	mu::Vec<glm::vec3> points(mu::memory::tmp());
	meshes_foreach(meshes, [&](Mesh& mesh) {
		flat.push_back(mesh_vertices(mesh));
		opaque.push_back(mesh.num_opaque_vertices);
		at_rest.push_back(mesh.at_rest);
		for (const auto& vertex : flat.back()) {
			points.push_back(vertex.at_rest);
		}
		return true;
	});
	const auto before = [](const glm::vec3& a, const glm::vec3& b) { return std::tie(a.z, a.x, a.y) < std::tie(b.z, b.x, b.y); };
	std::erase_if(points, [](const glm::vec3& p) { return !std::isfinite(p.x + p.y + p.z); });
	std::sort(points.begin(), points.end(), before);
	points.erase(std::unique(points.begin(), points.end()), points.end());
	out.resize(flat.size());
	if (points.empty()) {
		return out;
	}
	const float tolerance = (points.back().z - points.front().z) / 2500; // shortcut: as if all of it was in the picture, from a cockpit beside it one sees corners again

	struct Side {
		Key from, to;
		int triangle, edge;
	};
	mu::Vec<Triangle> triangles(mu::memory::tmp());
	mu::Vec<Side> sides(mu::memory::tmp());
	for (int m = 0; m < (int) flat.size(); m++) {
		for (size_t v = 0; v + 2 < flat[m].size(); v += 3) {
			Triangle triangle { .corners = &flat[m][v], .mesh = m };
			const auto across = glm::cross(triangle.corners[1].position - triangle.corners[0].position, triangle.corners[2].position - triangle.corners[0].position);
			triangle.normal = normalize_or_zero(across);
			triangle.face_area = glm::length(across) / 2;
			triangle.is_lit_flat = triangle.corners[0].normal == triangle.corners[1].normal && triangle.corners[0].normal == triangle.corners[2].normal;
			triangle.stays_flat = v >= opaque[m] || triangle.corners[0].layer > 0 || triangle.corners[0].normal == glm::vec3{0, 0, 0};
			for (int i = 0; i < 3; i++) {
				auto from = _key_of(triangle.corners[i].at_rest), to = _key_of(triangle.corners[(i + 1) % 3].at_rest);
				triangle.turned[i] = to < from;
				if (triangle.turned[i]) {
					std::swap(from, to);
				}
				sides.push_back({ from, to, (int) triangles.size(), i });
			}
			triangles.push_back(triangle);
		}
	}
	// those of a face come one after the other
	for (size_t i = 0, end; i < triangles.size(); i = end) {
		float area = 0;
		for (end = i; end < triangles.size() && (end == i || (triangles[end].mesh == triangles[i].mesh && _is_flat_between(triangles[end], triangles[i]))); end++) {
			area += triangles[end].face_area;
		}
		for (size_t k = i; k < end; k++) {
			triangles[k].face_area = area;
		}
	}
	std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return std::tie(a.from, a.to, a.triangle, a.edge) < std::tie(b.from, b.to, b.triangle, b.edge); });

	const auto corners = _corners_of(triangles);
	mu::Vec<Edge> edges(mu::memory::tmp());
	mu::Vec<std::pair<int, int>> beside(mu::memory::tmp()); // each edge
	for (size_t i = 0, end; i < sides.size(); i = end) {
		for (end = i + 1; end < sides.size() && sides[end].from == sides[i].from && sides[end].to == sides[i].to; end++) {}
		const auto &a = sides[i], &b = sides[end - 1];
		if (end - i == 2 && triangles[a.triangle].mesh == triangles[b.triangle].mesh) {
			edges.push_back(_edge_between({ triangles, corners, triangles[a.triangle], triangles[b.triangle] }, a.edge, b.edge, a.from, a.to, tolerance));
			beside.push_back({ a.triangle, b.triangle });
			triangles[a.triangle].edges[a.edge] = triangles[b.triangle].edges[b.edge] = edges.size() - 1;
			continue;
		}
		for (size_t k = i; k < end; k++) { // each has its own, because places in another mesh are other numbers
			edges.push_back(_straight_edge(triangles[sides[k].triangle], sides[k].edge));
			beside.push_back({ sides[k].triangle, sides[k].triangle });
			triangles[sides[k].triangle].edges[sides[k].edge] = edges.size() - 1;
		}
	}

	for (auto& triangle : triangles) {
		float bulge = 0;
		for (const int edge : triangle.edges) {
			bulge = std::max(bulge, edges[edge].bulge);
		}
		triangle.stays_flat = triangle.stays_flat || (bulge > 0 && _carries_something(triangle, points, bulge));
	}
	for (size_t i = 0; i < edges.size(); i++) {
		if (triangles[beside[i].first].stays_flat || triangles[beside[i].second].stays_flat) {
			edges[i].bend({}, {}, tolerance);
		}
	}
	// The line across a face of 4 corners follows from the curves around it (Coons patch), or a narrow face would fold
	const auto is_across = [&](int edge) {
		const auto &a = triangles[beside[edge].first], &b = triangles[beside[edge].second];
		return &a != &b && !a.stays_flat && !b.stays_flat && _is_flat_between(a, b);
	};
	for (int i = 0; i < (int) edges.size(); i++) {
		glm::vec3 off_from {}, off_to {};
		bool follows = is_across(i);
		for (const auto* triangle : {&triangles[beside[i].first], &triangles[beside[i].second]}) {
			const int here = std::find(triangle->edges, triangle->edges + 3, i) - triangle->edges;
			const int next = (here + 1) % 3, last = (here + 2) % 3;
			follows = follows && !is_across(triangle->edges[next]) && !is_across(triangle->edges[last]);
			const auto &after = edges[triangle->edges[next]], &before = edges[triangle->edges[last]];
			(triangle->turned[here] ? off_from : off_to) += triangle->turned[next] ? after.off_to : after.off_from;
			(triangle->turned[here] ? off_to : off_from) += triangle->turned[last] ? before.off_from : before.off_to;
		}
		if (follows) {
			edges[i].bend(off_from, off_to, tolerance);
		}
	}

	for (const auto& triangle : triangles) {
		if (triangle.corners >= &flat[triangle.mesh][0] + opaque[triangle.mesh]) {
			continue;
		}
		const glm::ivec3 splits { edges[triangle.edges[0]].splits, edges[triangle.edges[1]].splits, edges[triangle.edges[2]].splits };
		Patch(triangle, edges, at_rest[triangle.mesh]).add({{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, splits, out[triangle.mesh]);
	}
	for (size_t m = 0; m < out.size(); m++) {
		if (out[m].size() == opaque[m]) {
			out[m].clear();
		}
	}
	return out;
}

void model_load_round_to_gpu(Model& self) {
	if (self.has_round_bufs) {
		return;
	}
	self.has_round_bufs = true;
	const auto round = meshes_round(self.meshes);
	size_t i = 0;
	meshes_foreach(self.meshes, [&](Mesh& mesh) {
		if (const auto& vertices = round[i++]; !vertices.empty()) {
			mesh.round_buf = gpu_buf_new(vertices);
		}
		return true;
	});
}
