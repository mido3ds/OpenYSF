#include "model.h"

#include <float.h>

#include <algorithm>
#include <functional>
#include <numeric>
#include <tuple>

#include "parser.h"

void meshes_find_twins(mu::Vec<Mesh>& meshes) {
	struct Seen {
		const Mesh* mesh;
		Face* face;
		glm::vec3 normal;
	};
	mu::Map<mu::Str, mu::Vec<Seen>> faces_at(mu::memory::tmp()); // by their corners in any order

	const std::function<void(mu::Vec<Mesh>&, const glm::mat4&)> visit = [&](mu::Vec<Mesh>& meshes, const glm::mat4& parent) {
		for (auto& mesh : meshes) {
			const auto placed = parent * transformation_matrix(mesh.translation, mesh.rotation);

			for (auto& face : mesh.faces) {
				face.twin = FaceTwin::NONE;

				// Tenths of a millimetre, more than files write. The same place in two meshes isn't the same float.
				// What is further away than an int can say is at the edge, NaN too.
				constexpr float EDGE = 2e9f;
				mu::Vec<glm::ivec3> corners(mu::memory::tmp());
				for (auto id : face.vertices_ids) {
					const auto corner = glm::vec3(placed * glm::vec4{mesh.vertices[id], 1}) * 1e4f;
					const auto to_int = [&](float v) { return (int) std::round(std::min(std::max(-EDGE, v), EDGE)); };
					corners.push_back({to_int(corner.x), to_int(corner.y), to_int(corner.z)});
				}
				std::sort(corners.begin(), corners.end(), [](const auto& a, const auto& b) {
					return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
				});
				corners.erase(std::unique(corners.begin(), corners.end()), corners.end()); // triangles share corners

				const mu::StrView bytes((const char*) corners.data(), corners.size() * sizeof(corners[0]));
				auto& others = faces_at.try_emplace(mu::Str(bytes, mu::memory::tmp())).first->second;
				const auto normal = glm::mat3(placed) * face.normal;

				for (auto& other : others) {
					if (glm::dot(normal, other.normal) < 0) {
						face.twin = other.face->twin = FaceTwin::BACK;
					} else if (other.mesh == &mesh) { // others may be hidden, or move somewhere else
						face.twin = FaceTwin::COPY;
						break;
					}
				}
				if (face.twin != FaceTwin::COPY) {
					others.push_back(Seen { &mesh, &face, normal });
				}
			}

			visit(mesh.children, placed);
		}
	};
	visit(meshes, glm::identity<glm::mat4>());
}

// MeshVertex::layer of each face. Files have markings exactly in the plane of what they are painted on, some after it and some before.
static mu::Vec<int> _faces_layers(const Mesh& self) {
	struct Flat {
		glm::vec3 center, normal, min, max;
		float area;
		int face;
	};
	mu::Vec<Flat> flats(mu::memory::tmp());
	for (int i = 0; i < (int) self.faces.size(); i++) {
		const auto& ids = self.faces[i].vertices_ids;
		Flat flat { .min = glm::vec3(INFINITY), .max = glm::vec3(-INFINITY), .face = i };
		for (size_t k = 0; k+2 < ids.size(); k += 3) {
			const auto &a = self.vertices[ids[k]], &b = self.vertices[ids[k+1]], &c = self.vertices[ids[k+2]];
			const auto cross = glm::cross(b - a, c - a);
			const float area = glm::length(cross);
			flat.normal += glm::dot(cross, flat.normal) < 0 ? -cross : cross;
			flat.center += area * (a + b + c) / 3.0f;
			flat.area += area;
			flat.min = glm::min(flat.min, glm::min(a, glm::min(b, c)));
			flat.max = glm::max(flat.max, glm::max(a, glm::max(b, c)));
		}
		flat.center /= flat.area;
		if (flat.area > 0 && std::isfinite(flat.center.z)) {
			flat.normal = glm::normalize(flat.normal);
			flats.push_back(flat);
		}
	}
	std::sort(flats.begin(), flats.end(), [](const auto& a, const auto& b) { return a.center.z < b.center.z; });

	mu::Vec<int> layers(self.faces.size(), 0, mu::memory::tmp());
	for (const auto& big : flats) {
		const auto& ids = self.faces[big.face].vertices_ids;
		auto it = std::lower_bound(flats.begin(), flats.end(), big.min.z, [](const auto& flat, float z) { return flat.center.z < z; });
		for (; it != flats.end() && it->center.z <= big.max.z; it++) {
			constexpr float SAME_PLANE = 1e-4f; // metres
			if (it->area >= big.area || std::abs(glm::dot(it->center - big.center, big.normal)) > SAME_PLANE
				|| std::abs(glm::dot(it->normal, big.normal)) < 0.9998f) {
				continue;
			}
			bool inside = false;
			for (size_t k = 0; k+2 < ids.size() && !inside; k += 3) {
				bool left = true, right = true;
				for (int j = 0; j < 3; j++) {
					const auto &a = self.vertices[ids[k+j]], &b = self.vertices[ids[k+(j+1)%3]];
					const float side = glm::dot(glm::cross(b - a, it->center - a), big.normal);
					left = left && side >= 0;
					right = right && side <= 0;
				}
				inside = left || right;
			}
			layers[it->face] += inside;
		}
	}
	return layers;
}

// Normals of round surfaces: at each corner of a face, of all faces around it, big ones count more.
struct SmoothNormals {
	struct Corner {
		glm::vec3 place, normal; // the normal is as long as the area
		uint32_t vertex;
		auto key() const { return std::tie(place.x, place.y, place.z); }
	};
	mu::Vec<Corner> corners {mu::memory::tmp()}; // those at the same place are next to each other
	float cos_max; // of the angle between faces with different vertices at the same place

	explicit SmoothNormals(const Mesh& mesh) : cos_max(std::cos(glm::radians(mesh.is_smooth_by_angle ? 28.0f : 50.0f))) {
		for (const auto& face : mesh.faces) {
			for (size_t i = 0; i+2 < face.vertices_ids.size(); i += 3) {
				const uint32_t* ids = &face.vertices_ids[i];
				const float area = glm::length(glm::cross(mesh.vertices[ids[1]] - mesh.vertices[ids[0]], mesh.vertices[ids[2]] - mesh.vertices[ids[0]]));
				const auto normal = normalize_or_zero(face.normal) * area;
				for (int j = 0; j < 3; j++) {
					const auto& place = mesh.vertices[ids[j]];
					if ((mesh.is_smooth_by_angle || mesh.vertices_has_smooth_shading[ids[j]]) && std::isfinite(place.x + place.y + place.z)) {
						corners.push_back({ .place = place, .normal = normal, .vertex = ids[j] });
					}
				}
			}
		}
		std::stable_sort(corners.begin(), corners.end(), [](const Corner& a, const Corner& b) { return a.key() < b.key(); });
	}

	// Files say which vertices are round, but where the color changes they have two of them, and one would see the seam.
	glm::vec3 at(const Mesh& mesh, uint32_t vertex, const glm::vec3& face_normal) const {
		const Corner here { .place = mesh.vertices[vertex] };
		glm::vec3 sum {0, 0, 0};
		auto it = std::lower_bound(corners.begin(), corners.end(), here, [](const Corner& a, const Corner& b) { return a.key() < b.key(); });
		for (; it != corners.end() && it->place == here.place; it++) {
			const bool is_same_vertex = it->vertex == vertex && !mesh.is_smooth_by_angle;
			if (is_same_vertex || glm::dot(it->normal, face_normal) > cos_max * glm::length(it->normal)) {
				sum += it->normal;
			}
		}
		return normalize_or_zero(sum);
	}
};

mu::Vec<MeshVertex> mesh_vertices(Mesh& self) {
	const SmoothNormals smooth_normals(self);

	const auto layers = _faces_layers(self);
	mu::Vec<MeshVertex> buffer(mu::memory::tmp());
	self.num_opaque_vertices = 0;
	self.transparent_faces.clear();
	for (const bool transparent : {false, true}) {
		for (size_t f = 0; f < self.faces.size(); f++) {
			const auto& face = self.faces[f];
			if (transparent != (face.color.a < 1) || face.twin == FaceTwin::COPY) {
				continue;
			}

			const uint32_t first = buffer.size();
			glm::vec3 center {0, 0, 0};
			for (size_t i = 0; i+2 < face.vertices_ids.size(); i += 3) {
				uint32_t ids[3] {face.vertices_ids[i], face.vertices_ids[i+1], face.vertices_ids[i+2]};

				// Order the corners so that the GPU sees the front of the triangle where its normal points to.
				const auto winding_normal = normalize_or_zero(glm::cross(self.vertices[ids[1]] - self.vertices[ids[0]], self.vertices[ids[2]] - self.vertices[ids[0]]));
				auto face_normal = normalize_or_zero(face.normal);
				if (face_normal == glm::vec3{0, 0, 0}) {
					face_normal = winding_normal;
				} else if (glm::dot(face_normal, winding_normal) < 0) {
					std::swap(ids[1], ids[2]);
				}

				for (auto id : ids) {
					auto normal = face_normal;
					if (face.bright) {
						normal = {0, 0, 0};
					} else if (self.is_smooth_by_angle || self.vertices_has_smooth_shading[id]) {
						// the other side of a thin wing has the same vertices, but isn't the same surface
						const auto smooth_normal = smooth_normals.at(self, id, face_normal);
						if (glm::dot(smooth_normal, face_normal) > 0) {
							normal = smooth_normal;
						}
					}
					buffer.push_back(MeshVertex {
						.position = self.vertices[id],
						.color = face.color,
						.normal = normal,
						.uv = {0, 0},
						.one_sided = face.twin == FaceTwin::BACK ? 1.0f : 0.0f,
						.layer = (float) layers[f],
						.glass = face.is_glass ? 1.0f : 0.0f,
						.at_rest = glm::vec3(self.at_rest * glm::vec4(self.vertices[id], 1)),
					});
					center += self.vertices[id];
				}
			}

			const uint32_t len = buffer.size() - first;
			if (!transparent) {
				self.num_opaque_vertices += len;
			} else if (len > 0) {
				self.transparent_faces.push_back(TransparentFace { .center = center / (float) len, .first = first, .len = len });
			}
		}
	}
	return buffer;
}

void mesh_load_to_gpu(Mesh& self) {
	self.gpu_buf = gpu_buf_new(mesh_vertices(self));
	self.bounds = { glm::vec3{+FLT_MAX}, glm::vec3{-FLT_MAX} };
	for (const auto& v : self.vertices) {
		self.bounds = { glm::min(self.bounds.min, v), glm::max(self.bounds.max, v) };
	}

	for (auto& child : self.children) {
		mesh_load_to_gpu(child);
	}
}

void mesh_unload_from_gpu(Mesh& self) {
	gpu_buf_free(self.gpu_buf);
	gpu_buf_free(self.facade);
	gpu_buf_free(self.round_buf);

	for (auto& child : self.children) {
		mesh_unload_from_gpu(child);
	}
}

void meshes_foreach(mu::Vec<Mesh>& meshes, std::function<bool(Mesh&)> f) {
	mu::Vec<Mesh*> stack(mu::memory::tmp());
	for (auto& mesh : meshes) {
		stack.push_back(&mesh);
	}
	while (stack.empty() == false) {
		Mesh& mesh = *stack.back();
		stack.pop_back();
		if (f(mesh) == false) continue;
		for (auto& child : mesh.children) {
			stack.push_back(&child);
		}
	}
}

void meshes_foreach(const mu::Vec<Mesh>& meshes, std::function<bool(const Mesh&)> f) {
	mu::Vec<const Mesh*> stack(mu::memory::tmp());
	for (const auto& mesh : meshes) {
		stack.push_back(&mesh);
	}
	while (stack.empty() == false) {
		const Mesh& mesh = *stack.back();
		stack.pop_back();
		if (f(mesh) == false) continue;
		for (auto& child : mesh.children) {
			stack.push_back(&child);
		}
	}
}

void mesh_animate(Mesh& self, size_t from, size_t to, float alpha) {
	if (std::max(from, to) >= self.animation_states.size()) {
		return;
	}
	const auto& a = self.animation_states[from];
	const auto& b = self.animation_states[to];
	alpha = clamp(alpha, 0.0f, 1.0f);

	const auto rotation = glm::slerp(
		glm::quat_cast(transformation_matrix({}, a.rotation)), glm::quat_cast(transformation_matrix({}, b.rotation)), alpha);
	self.animation = glm::translate(glm::identity<glm::mat4>(), glm::mix(a.translation, b.translation, alpha)) * glm::mat4_cast(rotation);
	self.visible = alpha == 0 ? a.visible : alpha == 1 ? b.visible : a.visible || b.visible;
}

void mesh_animate_switch(Mesh& self, bool on) {
	self.visible = self.initial_state.visible;
	mesh_animate(self, 0, 1, on);
	self.visible = self.visible && on;
}

void meshes_transform(mu::Vec<Mesh>& meshes, const glm::mat4& parent) {
	for (auto& mesh : meshes) {
		mesh.transformation = parent
			* transformation_matrix(mesh.translation, mesh.rotation)
			* mesh.animation;
		meshes_transform(mesh.children, mesh.transformation);
	}
}

AABB aabb_from_meshes(const mu::Vec<Mesh>& meshes) {
	AABB aabb {
		.min={+FLT_MAX, +FLT_MAX, +FLT_MAX},
		.max={-FLT_MAX, -FLT_MAX, -FLT_MAX},
	};

	meshes_foreach(meshes, [&aabb](const Mesh& mesh) {
		for (auto& v : mesh.vertices) {
			const auto model_v = glm::vec3(mesh.transformation * glm::vec4(v, 1.0));
			aabb.min = glm::min(aabb.min, model_v);
			aabb.max = glm::max(aabb.max, model_v);
		}
		return true;
	});

	return aabb;
}

Mesh _mesh_from_srf_str(Parser& parser, mu::StrView name) {
	// aircraft/cessna172r.dnm has Surf instead of SURF (and .fld files use Surf)
	if (parser_accept(parser, "SURF") == false) {
		parser_expect(parser, "Surf");
	}
	// aircraft/cessna172_cockpit.srf has nothing after that, not even a new line
	if (parser_finished(parser) == false) {
		parser_expect(parser, '\n');
	}

	Mesh mesh { .name = mu::Str(name) };

	// The hangars, the tower and few more files of ground/ have the long names of the keywords.
	// V {x} {y} {z}[ R]\n
	while (parser_accept(parser, "V ") || parser_accept(parser, "VER ")) {
		glm::vec3 v {};

		v.x = parser_token_float(parser);
		parser_expect(parser, ' ');
		v.y = -parser_token_float(parser);
		parser_expect(parser, ' ');
		v.z = parser_token_float(parser);
		bool smooth_shading = parser_accept(parser, " R");

		// aircraft/cessna172r.dnm has spaces after end if V
		while (parser_accept(parser, " ")) {}

		parser_expect(parser, '\n');

		mesh.vertices.push_back(v);
		mesh.vertices_has_smooth_shading.push_back(smooth_shading);
	}
	if (mesh.vertices.size() == 0) {
		mu::log_error("'{}': doesn't have any vertices!", name);
	}

	// <Face>+
	while (parser_accept(parser, "F\n") || parser_accept(parser, "FAC\n")) {
		Face face {};
		bool parsed_color = false,
			parsed_normal = false;
		mu::Vec<uint32_t> polygon_vertices_ids(mu::memory::tmp());

		while (!parser_accept(parser, "E\n") && !parser_accept(parser, "END\n")) {
			if (parser_accept(parser, "C ") || parser_accept(parser, "COL ")) {
				if (parsed_color) {
					parser_panic(parser, "'{}': found more than one color", name);
				}
				parsed_color = true;
				face.color.a = 1.0f;

				const auto num = parser_token_u64(parser);

				if (parser_accept(parser, ' ')) {
					face.color.r = num / 255.0f;
					face.color.g = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					face.color.b = parser_token_u8(parser) / 255.0f;

					// aircraft/cessna172r.dnm allows alpha value in color
					// otherwise, maybe overwritten in ZA line
					if (parser_accept(parser, ' ')) {
						face.color.a = parser_token_u8(parser) / 255.0f;
					}
				} else {
					// 5 bits each: green, red, blue. 16392 is the green of tanks and hangars, 17376 the orange of ILS antennas
					face.color.g = ((num >> 10) & 31) / 31.0f;
					face.color.r = ((num >> 5) & 31) / 31.0f;
					face.color.b = (num & 31) / 31.0f;
				}

				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "N ") || parser_accept(parser, "NOR ")) {
				if (parsed_normal) {
					parser_panic(parser, "'{}': found more than one normal", name);
				}
				parsed_normal = true;

				face.center.x = parser_token_float(parser);
				parser_expect(parser, ' ');
				face.center.y = -parser_token_float(parser);
				parser_expect(parser, ' ');
				face.center.z = parser_token_float(parser);
				parser_expect(parser, ' ');

				face.normal.x = parser_token_float(parser);
				parser_expect(parser, ' ');
				face.normal.y = -parser_token_float(parser);
				parser_expect(parser, ' ');
				face.normal.z = parser_token_float(parser);
				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "VER") || parser_accept(parser, 'V')) {
				// V {id}...\n
				// hanger.srf and tower.srf have a line for each id
				while (parser_accept(parser, ' ')) {
					auto id = parser_token_u64(parser);
					if (id >= mesh.vertices.size()) {
						parser_panic(parser, "'{}': id={} out of bounds={}", name, id, mesh.vertices.size());
					}
					polygon_vertices_ids.push_back((uint32_t) id);
				}
				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "B\n")) {
				if (face.bright) {
					mu::log_error("'{}': found more than 1 B for same face", name);
				}
				face.bright = true;
			} else {
				parser_panic(parser, "'{}': unexpected line", name);
			}
		}

		if (!parsed_color) {
			mu::log_error("'{}': face has no color", name);
		}
		if (!parsed_normal && !polygon_vertices_ids.empty()) {
			// no face of aircraft/cessna172r.dnm has a line for the center and the normal. Lights are drawn at the center,
			// and mesh_load_to_gpu() calculates the normal
			for (const auto id : polygon_vertices_ids) {
				face.center += mesh.vertices[id] / (float) polygon_vertices_ids.size();
			}
		}
		if (polygon_vertices_ids.size() < 3) {
			mu::log_error("'{}': face has count of ids={}, it should be >= 3", name, polygon_vertices_ids.size());
		}
		face.vertices_ids = polygons_to_triangles(mesh.vertices, polygon_vertices_ids, face.center);

		mesh.faces.push_back(face);
	}

	size_t zz_count = 0;
	while (true) {
		if (parser_accept(parser, '\n')) {
			// nothing
		} else if (parser_accept(parser, "GE") || parser_accept(parser, "ZE") || parser_accept(parser, "GL")) {
			// Groups of edges (pairs of vertices) that the modelling tool made, and a number for each. They draw nothing.
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, "GF")) { // [GF< {u64}>+\n]+
			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					// ground/elvrw1000x60_{coll,deck}.srf, groups only matter to editors
					mu::log_warning("'{}': skip out of range faceid={} of GF, range={}", name, id, mesh.faces.size());
					continue;
				}
				mesh.gfs.push_back(id);
			}
			parser_expect(parser, '\n');
		} else if (parser_accept(parser, "ZA")) { // [ZA< {u64} {u8}>+\n]+
			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					parser_panic(parser, "'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
				}
				parser_expect(parser, ' ');
				mesh.faces[id].color.a = (255 - parser_token_u8(parser)) / 255.0f;
				// because alpha came as: 0 -> obaque, 255 -> clear
				// we revert it so it becomes: 1 -> obaque, 0 -> clear
			}
			parser_expect(parser, '\n');
		} else if (parser_accept(parser, "ZL")) { // [ZL< {u64}>+\n]
			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					parser_panic(parser, "'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
				}
				mesh.zls.push_back(id);
			}
			parser_expect(parser, '\n');
		} else if  (parser_accept(parser, "ZZ")) { // [ZZ< {u64}>+\n]
			zz_count++;
			if (zz_count > 1) {
				parser_panic(parser, "'{}': found {} > 1 ZZs", name, zz_count);
			}

			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					parser_panic(parser, "'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
				}
				mesh.zzs.push_back(id);
			}
			parser_expect(parser, '\n');
		} else {
			break;
		}
	}

	mesh.is_light_source = std::all_of(mesh.faces.begin(), mesh.faces.end(), [](const Face& face) { return face.bright; });

	return mesh;
}

// A stripe along an airliner has the blue of its windows. Glass that hangs together and is long but not high is one.
static void _stripes_arent_glass(Mesh& mesh, float model_length) {
	struct Corner {
		glm::vec3 place;
		size_t face;
		auto key() const { return std::tie(place.x, place.y, place.z); }
	};
	mu::Vec<Corner> corners(mu::memory::tmp());
	for (size_t f = 0; f < mesh.faces.size(); f++) {
		for (const auto id : mesh.faces[f].vertices_ids) {
			if (const auto& place = mesh.vertices[id]; mesh.faces[f].is_glass && std::isfinite(place.x + place.y + place.z)) {
				corners.push_back({ place, f });
			}
		}
	}
	std::sort(corners.begin(), corners.end(), [](const Corner& a, const Corner& b) { return a.key() < b.key(); });

	// faces that share a corner belong to the same piece, which has the name of one of them
	mu::Vec<size_t> next(mesh.faces.size(), 0, mu::memory::tmp());
	std::iota(next.begin(), next.end(), 0);
	const auto piece_of = [&next](size_t face) {
		while (next[face] != face) {
			face = next[face] = next[next[face]];
		}
		return face;
	};
	for (size_t i = 1; i < corners.size(); i++) {
		if (corners[i].place == corners[i-1].place) {
			next[piece_of(corners[i].face)] = piece_of(corners[i-1].face);
		}
	}
	mu::Vec<AABB> boxes(mesh.faces.size(), AABB { glm::vec3(INFINITY), glm::vec3(-INFINITY) }, mu::memory::tmp());
	for (const auto& corner : corners) {
		auto& box = boxes[piece_of(corner.face)];
		box.min = glm::min(box.min, corner.place);
		box.max = glm::max(box.max, corner.place);
	}
	for (size_t f = 0; f < mesh.faces.size(); f++) {
		const auto& box = boxes[piece_of(f)];
		const auto size = box.max - box.min;
		mesh.faces[f].is_glass = mesh.faces[f].is_glass && !(size.z > 0.5f * model_length && size.y < 0.1f * size.z);
	}
}

static bool _is_blue(const glm::vec4& c) {
	return c.a == 1 && c.b > 0.505f && c.r <= 0.55f * c.b && c.g <= 0.55f * c.b;
}

// Files have no word for glass, but nearly all aircraft have blue canopies and windows. The roundels of the RAF are darker, and where much
// of an aircraft is blue it's paint. shortcut: other small blue things count too, meshes_correct_glass() has the aircraft where one sees that
void meshes_find_glass(mu::Vec<Mesh>& meshes) {
	constexpr float SHARE_MAX = 0.2f; // of the area of the model
	const auto area_of = [](const Mesh& mesh, const Face& face) {
		float area = 0;
		for (size_t i = 0; i+2 < face.vertices_ids.size(); i += 3) {
			const auto &a = mesh.vertices[face.vertices_ids[i]], &b = mesh.vertices[face.vertices_ids[i+1]], &c = mesh.vertices[face.vertices_ids[i+2]];
			area += glm::length(glm::cross(b - a, c - a));
		}
		return area;
	};
	struct Blue {
		glm::vec4 color;
		float area;
	};
	mu::Vec<Blue> blues(mu::memory::tmp()); // a model has few
	const auto blue_of = [&blues](const glm::vec4& color) {
		return std::find_if(blues.begin(), blues.end(), [&color](const Blue& blue) { return blue.color == color; });
	};
	float all = 0, length = 0;
	meshes_foreach(meshes, [&](Mesh& mesh) {
		float first = INFINITY, last = -INFINITY;
		for (const auto& vertex : mesh.vertices) {
			first = std::min(first, vertex.z);
			last = std::max(last, vertex.z);
		}
		length = std::max(length, last - first);
		for (const auto& face : mesh.faces) {
			const float area = area_of(mesh, face);
			all += area;
			if (_is_blue(face.color)) {
				auto blue = blue_of(face.color);
				blue = blue == blues.end() ? blues.insert(blue, Blue { face.color }) : blue;
				blue->area += area;
			}
		}
		return true;
	});
	meshes_foreach(meshes, [&](Mesh& mesh) {
		for (auto& face : mesh.faces) {
			const auto blue = _is_blue(face.color) ? blue_of(face.color) : blues.end();
			face.is_glass = blue != blues.end() && blue->area < SHARE_MAX * all;
		}
		_stripes_arent_glass(mesh, length);
		return true;
	});
}

void meshes_correct_glass(mu::Vec<Mesh>& meshes, mu::StrView aircraft) {
	// All types were looked at from both sides and above, these are the wrong ones. Only what reaches so high and is so far ahead is glass, in metres
	static constexpr struct {
		mu::StrView aircraft;
		float above, ahead;
		bool is_painted_blue; // so much that its canopy counted as paint too
	} CANOPIES[] {
		{ "F-15DJ_EAGLE_SOTOAO", 1.2f, 1.9f, true },
		{ "F-16C_THUNDERBIRDS", 0.8f, 0.9f, true },
		{ "MIG-23_FLOGGER", 0.5f, 4, false }, // not the fin below the tail
		{ "P-51_MUSTANG", 0.8f, -0.8f, false }, // not the stars
		{ "SU-27_FLANKER", 1.25f, 2.9f, false }, // not the nose
		{ "T-400", 0.8f, 2, false }, // not the engines
	};
	for (const auto& canopy : CANOPIES) {
		if (canopy.aircraft != aircraft) {
			continue;
		}
		meshes_foreach(meshes, [&canopy](Mesh& mesh) {
			for (auto& face : mesh.faces) {
				float top = INFINITY, back = INFINITY; // y is down
				for (const auto vertex : face.vertices_ids) {
					top = std::min(top, mesh.vertices[vertex].y);
					back = std::min(back, mesh.vertices[vertex].z);
				}
				face.is_glass = (face.is_glass || (canopy.is_painted_blue && _is_blue(face.color))) && top < -canopy.above && back > canopy.ahead;
			}
			return true;
		});
	}
}

void _model_adjust_after_loading(Model& self) {
	// CNT is the pivot of the mesh in the coordinates of its vertices, POS is where the pivot goes to in the parent.
	// POS of children is in the coordinates of the parent's vertices, so its CNT comes off them as well.
	meshes_foreach(self.meshes, [](Mesh& mesh) {
		for (auto& v : mesh.vertices) {
			v -= mesh.cnt;
			if (mesh.animation_type == AnimationClass::AIRCRAFT_ROTATING_WHEELS) {
				mesh.wheel_radius = std::max(mesh.wheel_radius, glm::length(glm::vec2(v.y, v.z)));
			}
		}
		for (auto& face : mesh.faces) {
			face.center -= mesh.cnt;
		}
		for (auto& child : mesh.children) {
			child.translation -= mesh.cnt;
			child.initial_state.translation -= mesh.cnt;
		}
		return true;
	});

	meshes_transform(self.meshes, glm::identity<glm::mat4>());
	meshes_foreach(self.meshes, [](Mesh& mesh) {
		mesh.at_rest = mesh.transformation;
		return true;
	});
	meshes_find_twins(self.meshes);
	meshes_find_glass(self.meshes);

	bool is_any_smooth = false;
	meshes_foreach(self.meshes, [&is_any_smooth](Mesh& mesh) {
		is_any_smooth = is_any_smooth || std::find(mesh.vertices_has_smooth_shading.begin(), mesh.vertices_has_smooth_shading.end(), true) != mesh.vertices_has_smooth_shading.end();
		return true;
	});
	meshes_foreach(self.meshes, [is_any_smooth](Mesh& mesh) {
		mesh.is_smooth_by_angle = !is_any_smooth;
		return true;
	});
}

// move the mesh out of the map, and its children with it
static Mesh _mesh_take(mu::Map<mu::Str, Mesh>& meshes, const mu::Map<mu::Str, mu::Vec<mu::Str>>& children_names_of,
	const mu::Str& name, int depth = 0) {
	constexpr int MAX_DEPTH = 100; // the stack isn't endless, and no model needs more than a few
	Mesh mesh = std::move(meshes.at(name));
	meshes.erase(name);

	for (const auto& child_name : children_names_of.at(name)) {
		if (depth == MAX_DEPTH) {
			mu::log_warning("SURF {}: child {} is too deep, it becomes a mesh of its own", name, child_name);
		} else if (meshes.contains(child_name)) {
			mesh.children.push_back(_mesh_take(meshes, children_names_of, child_name, depth+1));
		} else if (child_name != name) {
			mu::log_warning("SURF {}: child {} doesn't exist, or belongs to another one", name, child_name);
		}
	}
	return mesh;
}

Model _model_from_dnm_str(Parser& parser) {
	Model model {};

	parser_expect(parser, "DYNAMODEL\nDNMVER ");
	const uint8_t dnm_version = parser_token_u8(parser);
	if (dnm_version > 2) {
		parser_panic(parser, "unsupported version {}", dnm_version);
	}
	parser_expect(parser, '\n');

	mu::Map<mu::Str, Mesh> surfs; // by FIL
	while (parser_accept(parser, "PCK ")) {
		auto name = parser_token_str(parser, mu::memory::tmp());
		parser_expect(parser, ' ');
		const auto pck_expected_no_lines = parser_token_u64(parser);
		parser_expect(parser, '\n');

		const auto pck_first_lineno = parser.curr_line;

		auto subparser = parser_fork(parser, pck_expected_no_lines);
		surfs[name] = _mesh_from_srf_str(subparser, name);
		while (parser_accept(parser, "\n")) {}

		const auto current_lineno = parser.curr_line;
		const auto pck_found_linenos = current_lineno - pck_first_lineno - 1;
		if (pck_found_linenos != pck_expected_no_lines) {
			mu::log_error("'{}':{} expected {} lines in PCK, found {}", name, current_lineno, pck_expected_no_lines, pck_found_linenos);
		}
	}

	mu::Map<mu::Str, Mesh> meshes; // by name
	mu::Map<mu::Str, mu::Vec<mu::Str>> children_names_of(mu::memory::tmp());
	mu::Vec<mu::Str> names(mu::memory::tmp()); // in the order of the file
	while (parser_accept(parser, "SRF ")) {
		auto name = parser_token_str(parser);
		if (!(name.starts_with("\"") && name.ends_with("\""))) {
			parser_panic(parser, "name must be in \"\" found={}", name);
		}
		_str_unquote(name);
		parser_expect(parser, '\n');

		parser_expect(parser, "FIL ");
		auto fil = parser_token_str(parser, mu::memory::tmp());
		parser_expect(parser, '\n');
		auto it = surfs.find(fil);
		if (it == surfs.end()) {
			parser_panic(parser, "'{}': line referenced undeclared surf={}", name, fil);
		}
		auto surf = it->second; // a copy, more than one SRF may use the same FIL
		surf.name = name;

		parser_expect(parser, "CLA ");
		surf.animation_type = (AnimationClass) parser_token_u8(parser);
		parser_expect(parser, '\n');

		parser_expect(parser, "NST ");
		auto num_stas = parser_token_u64(parser);
		parser_expect(parser, '\n');

		for (size_t i = 0; i < num_stas; i++) {
			parser_expect(parser, "STA ");

			AnimationState sta {};
			sta.translation.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			sta.translation.y = -parser_token_float(parser);
			parser_expect(parser, ' ');
			sta.translation.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			// aircraft/cessna172r.dnm is the only one with float rotations (all 0)
			sta.rotation.x = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			sta.rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			sta.rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');

			uint8_t visible = parser_token_u8(parser);
			if (visible == 1 || visible == 0) {
				sta.visible = (visible == 1);
			} else {
				mu::log_error("'{}':{} invalid visible token, found {} expected either 1 or 0", name, parser.curr_line+1, visible);
			}
			parser_expect(parser, '\n');

			surf.animation_states.push_back(sta);
		}

		bool read_pos = false, read_cnt = false, read_nch = false;
		mu::Vec<mu::Str> children_names(mu::memory::tmp());
		while (true) {
			if (parser_accept(parser, "POS ")) {
				read_pos = true;

				surf.translation.x = parser_token_float(parser);
				parser_expect(parser, ' ');
				surf.translation.y = -parser_token_float(parser);
				parser_expect(parser, ' ');
				surf.translation.z = parser_token_float(parser);
				parser_expect(parser, ' ');

				// aircraft/cessna172r.dnm is the only one with float rotations (all 0)
				surf.rotation.x = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
				parser_expect(parser, ' ');
				surf.rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
				parser_expect(parser, ' ');
				surf.rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;

				// aircraft/cessna172r.dnm is the only file with no visibility
				if (parser_accept(parser, ' ')) {
					uint8_t visible = parser_token_u8(parser);
					if (visible == 1 || visible == 0) {
						surf.visible = (visible == 1);
					} else {
						mu::log_error("'{}':{} invalid visible token, found {} expected either 1 or 0", name, parser.curr_line+1, visible);
					}
				} else {
					surf.visible = true;
				}

				parser_expect(parser, '\n');
				surf.initial_state.translation = surf.translation;
				surf.initial_state.rotation = surf.rotation;
				surf.initial_state.visible = surf.visible;
			} else if (parser_accept(parser, "CNT ")) {
				read_cnt = true;

				surf.cnt.x = parser_token_float(parser);
				parser_expect(parser, ' ');
				surf.cnt.y = -parser_token_float(parser);
				parser_expect(parser, ' ');
				surf.cnt.z = parser_token_float(parser);
				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "PAX")) {
				// The axis that the modelling tool turned the mesh around, or zeros. The STAs already say all about how it moves.
				parser_skip_after(parser, '\n');
			} else if (parser_accept(parser, "REL DEP\n")) {
				// "relative, dependent": the mesh moves with its parent. No file has anything else, and the few without it
				// (cessna172r.dnm, fixed_checkpoint_500ft.dnm) need the same
			} else if (parser_accept(parser, "NCH ")) {
				read_nch = true;

				const auto num_children = parser_token_u64(parser);
				parser_expect(parser, '\n');

				for (size_t i = 0; i < num_children; i++) {
					parser_expect(parser, "CLD ");
					auto child_name = parser_token_str(parser);
					if (!(child_name.starts_with("\"") && child_name.ends_with("\""))) {
						parser_panic(parser, "'{}': child_name must be in \"\" found={}", name, child_name);
					}
					_str_unquote(child_name);
					children_names.push_back(child_name);
					parser_expect(parser, '\n');
				}
			} else {
				break;
			}
		}

		if (read_pos == false) {
			parser_panic(parser, "failed to find POS");
		}
		if (read_cnt == false) {
			parser_panic(parser, "failed to find CNT");
		}
		if (read_nch == false) {
			parser_panic(parser, "failed to find NCH");
		}

		parser_expect(parser, "END\n");

		if (meshes.contains(name)) {
			mu::log_warning("'{}': found more than one SRF with the same name, ignore all but the first", name);
			continue;
		}
		names.push_back(name);
		children_names_of[name] = std::move(children_names);
		meshes[name] = std::move(surf);
	}
	// aircraft/cessna172r.dnm doesn't have final END
	if (parser_finished(parser) == false) {
		parser_expect(parser, "END\n");
	}

	// top level nodes = nodes without parents
	mu::Set<mu::Str> has_parent(mu::memory::tmp());
	for (const auto& name : names) {
		for (const auto& child_name : children_names_of.at(name)) {
			if (child_name == name) {
				mu::log_warning("SURF {} references itself", name);
			} else {
				has_parent.insert(child_name);
			}
		}
	}
	for (const auto& name : names) {
		if (!has_parent.contains(name)) {
			model.meshes.push_back(_mesh_take(meshes, children_names_of, name));
		}
	}
	// what remains are circles, or too deep
	for (const auto& name : names) {
		if (meshes.contains(name)) {
			mu::log_warning("SURF {} is a child of its own child, or too deep", name);
			model.meshes.push_back(_mesh_take(meshes, children_names_of, name));
		}
	}

	_model_adjust_after_loading(model);

	return model;
}

Model model_from_dnm_file(mu::StrView dnm_file_abs_path) {
	Model model {};
	parser_try(dnm_file_abs_path, [&] {
		auto parser = parser_from_file(dnm_file_abs_path, mu::memory::tmp());
		model = _model_from_dnm_str(parser);
	});
	return model;
}

Model model_from_srf_file(mu::StrView srf_file_abs_path) {
	Model model {};
	parser_try(srf_file_abs_path, [&] {
		auto parser = parser_from_file(srf_file_abs_path, mu::memory::tmp());
		const mu::StrView file_name = mu::file_get_base_name(srf_file_abs_path);
		model.meshes.push_back(_mesh_from_srf_str(parser, file_name.substr(0, file_name.rfind('.'))));
		model.meshes[0].visible = true; // only DNM can hide meshes
		_model_adjust_after_loading(model);
	});
	return model;
}
