#include "land_map.h"

#include <algorithm>
#include <cmath>

#include <glm/glm.hpp>

#include "field.h"
#include "shaders.gen.h"
#include "stp.h"
#include "terrain.h"

namespace uniforms {
	using namespace glm;
	#include "shaders/uniforms.h"
}
static_assert(std::size(LandPictures {}.levels) == uniforms::LAND_MAP_LEVELS);

///////////////////////////// what is built /////////////////////////////

// may be a line or a point
struct Triangle {
	glm::vec2 a, b, c;

	glm::vec2 min() const { return glm::min(glm::min(a, b), c); }
	glm::vec2 max() const { return glm::max(glm::max(a, b), c); }
};

static glm::vec2 _on_map(const glm::mat4& m, glm::vec2 p) {
	const auto q = m * glm::vec4{p.x, 0, p.y, 1};
	return {q.x, q.z};
}

static void _add_box(mu::Vec<Triangle>& out, const glm::mat4& m, glm::vec2 min, glm::vec2 max) {
	const auto a = _on_map(m, min), b = _on_map(m, {max.x, min.y}), c = _on_map(m, max), d = _on_map(m, {min.x, max.y});
	out.push_back({a, b, c});
	out.push_back({a, c, d});
}

// do they cover more than some centimetres of each other? https://en.wikipedia.org/wiki/Hyperplane_separation_theorem
static bool _overlap(const Triangle& one, const Triangle& other) {
	const glm::vec2 p[] {one.a, one.b, one.c}, q[] {other.a, other.b, other.c};
	for (const auto* corners : {p, q}) {
		for (int i = 0; i < 3; i++) {
			const auto side = corners[(i+1) % 3] - corners[i];
			const float length = glm::length(side);
			if (length < 0.01f) {
				continue;
			}
			const glm::vec2 across = glm::vec2{-side.y, side.x} / length;
			float p_min = INFINITY, p_max = -INFINITY, q_min = INFINITY, q_max = -INFINITY;
			for (int j = 0; j < 3; j++) {
				const float a = glm::dot(p[j], across), b = glm::dot(q[j], across);
				p_min = std::min(p_min, a);
				p_max = std::max(p_max, a);
				q_min = std::min(q_min, b);
				q_max = std::max(q_max, b);
			}
			if (p_max < q_min + 0.05f || q_max < p_min + 0.05f) {
				return false;
			}
		}
	}
	return true;
}

// Fills LandMap::bend by the distance to the next of these.
static void _bend_make(LandMap& self, mu::Vec<Triangle>& built) {
	constexpr float FAR_AWAY = 1e6f; // metres, no scenery is that big
	std::erase_if(built, [](const Triangle& t) {
		const auto min = t.min(), max = t.max();
		return !(min.x > -FAR_AWAY && min.y > -FAR_AWAY && max.x < FAR_AWAY && max.y < FAR_AWAY); // or not a number
	});
	self.bend.clear();
	self.size = {};
	if (built.empty()) {
		return;
	}

	constexpr float STAYS = 20, BENDS_FULLY = 700, SPACING_MIN = 40; // metres
	constexpr int CELLS_MAX = 4096;
	glm::vec2 min {INFINITY}, max {-INFINITY};
	for (const auto& t : built) {
		min = glm::min(min, t.min());
		max = glm::max(max, t.max());
	}
	const float widest = std::max(max.x - min.x, max.y - min.y);
	self.spacing = std::max(SPACING_MIN, widest / (CELLS_MAX - 2 * (BENDS_FULLY + STAYS) / SPACING_MIN - 8));
	const float margin = STAYS + BENDS_FULLY + 3 * self.spacing;
	self.corner = min - margin;
	self.size = glm::ivec2(glm::ceil((max - min + 2 * margin) / self.spacing));
	const int width = self.size.x, depth = self.size.y;

	// 5 is a step to a neighbour, and 7 one to a diagonal neighbour: https://en.wikipedia.org/wiki/Chamfer_distance
	constexpr uint16_t NOTHING = 60000;
	mu::Vec<uint16_t> steps(size_t(width) * depth, NOTHING);
	for (const auto& t : built) {
		const glm::vec2 p[] {(t.a - self.corner) / self.spacing, (t.b - self.corner) / self.spacing, (t.c - self.corner) / self.spacing};
		const int first = std::min({p[0].y, p[1].y, p[2].y}), last = std::max({p[0].y, p[1].y, p[2].y});
		for (int z = first; z <= last; z++) {
			// what of it is in this row
			float left = INFINITY, right = -INFINITY;
			const auto add = [&](float x) {
				left = std::min(left, x);
				right = std::max(right, x);
			};
			for (int i = 0; i < 3; i++) {
				const auto a = p[i], b = p[(i+1) % 3];
				if (a.y >= z && a.y <= z+1) {
					add(a.x);
				}
				for (const float side : {float(z), float(z+1)}) {
					if ((a.y < side) != (b.y < side)) {
						add(a.x + (b.x - a.x) * (side - a.y) / (b.y - a.y));
					}
				}
			}
			for (int x = std::max(left, 0.0f); x <= std::min(right, width - 1.0f); x++) {
				steps[size_t(z)*width + x] = 0;
			}
		}
	}
	const auto pass = [&](int z, int x, int dz, int dx) {
		auto& here = steps[size_t(z)*width + x];
		const auto look = [&](int z, int x, int step) {
			if (z >= 0 && x >= 0 && z < depth && x < width) {
				here = std::min<int>(here, steps[size_t(z)*width + x] + step);
			}
		};
		look(z, x + dx, 5);
		look(z + dz, x, 5);
		look(z + dz, x - 1, 7);
		look(z + dz, x + 1, 7);
	};
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			pass(z, x, -1, -1);
		}
	}
	for (int z = depth-1; z >= 0; z--) {
		for (int x = width-1; x >= 0; x--) {
			pass(z, x, 1, 1);
		}
	}

	self.bend.resize(steps.size());
	for (size_t i = 0; i < steps.size(); i++) {
		const float distance = (steps[i] / 5.0f - 1) * self.spacing; // it may be at the near end of its square
		self.bend[i] = glm::smoothstep(STAYS, STAYS + BENDS_FULLY, distance) * 255 + 0.5f;
	}
}

glm::vec2 land_map_in_file(const LandMap& self, glm::vec2 at) {
	float strength = 1;
	if (!self.bend.empty()) {
		// same as what the GPU does with bend_texture
		const auto p = glm::clamp((at - self.corner) / self.spacing - 0.5f, glm::vec2(0), glm::vec2(self.size - 1));
		if (!(p.x >= 0 && p.y >= 0)) {
			return at; // not a number
		}
		const glm::ivec2 low(p), high = glm::min(low + 1, self.size - 1);
		const auto part = p - glm::vec2(low);
		const auto value = [&](int x, int z) { return float(self.bend[size_t(z)*self.size.x + x]); };
		strength = glm::mix(glm::mix(value(low.x, low.y), value(high.x, low.y), part.x), glm::mix(value(low.x, high.y), value(high.x, high.y), part.x), part.y) / 255;
	}
	return strength == 0 ? at : at + terrain_coast_bend(at) * strength;
}

///////////////////////////// triangles /////////////////////////////

static LandMap::Vertex _vertex_of(const glm::vec3& color) {
	if (terrain_is_water(color) > 0.5f) {
		return { .shallow = std::clamp(color.r * 1.4f, 0.0f, 1.0f) };
	}
	return { .color = glm::vec4(color, 1), .shallow = 1 };
}

// what of a terrain is above the sea
static void _terrain_add(mu::Vec<LandMap::Vertex>& out, const TerrMesh& mesh, const glm::mat4& m) {
	const auto push = [&](LandMap::Vertex vertex, std::initializer_list<glm::vec2> corners) {
		for (const auto& p : corners) {
			vertex.position = _on_map(m, p * mesh.scale);
			out.push_back(vertex);
		}
	};
	for (size_t z = 0; z < mesh.blocks.size(); z++) {
		for (size_t x = 0; x < mesh.blocks[z].size(); x++) {
			const auto& block = mesh.blocks[z][x];
			const glm::vec2 corner(x, z);
			const auto a = corner, b = corner + glm::vec2{1, 0}, c = corner + glm::vec2{0, 1}, d = corner + glm::vec2{1, 1};
			if (!terrain_is_refined(mesh, x, z)) {
				for (int face = 0; face < 2; face++) {
					if (block.faces_color[face].a != 0) {
						const bool is_right = block.orientation == Block::RIGHT;
						const auto vertex = _vertex_of(block.faces_color[face]);
						is_right ? push(vertex, {a, d, face == 0 ? c : b}) : push(vertex, {b, c, face == 0 ? d : a});
					}
				}
				continue;
			}
			auto vertex = _vertex_of(block.faces_color[block.faces_color[0].a != 0 ? 0 : 1]);
			if (mesh.shape.cell_heights[z * mesh.blocks[z].size() + x].x >= 0) {
				push(vertex, {a, d, c, a, b, d});
				continue;
			}

			// Squares of some metres, cut where the ground goes below the sea: https://en.wikipedia.org/wiki/Marching_squares
			constexpr int COUNT = 32;
			float heights[COUNT+1][COUNT+1];
			for (int j = 0; j <= COUNT; j++) {
				for (int i = 0; i <= COUNT; i++) {
					heights[j][i] = terrain_height_at(mesh, x, z, glm::vec2(i, j) / float(COUNT));
				}
			}
			for (int j = 0; j < COUNT; j++) {
				for (int i = 0; i < COUNT; i++) {
					constexpr int AROUND[4][2] {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
					glm::vec2 polygon[8];
					int count = 0;
					for (int k = 0; k < 4; k++) {
						const auto [x0, z0] = AROUND[k];
						const auto [x1, z1] = AROUND[(k+1) % 4];
						const float from = heights[j+z0][i+x0], to = heights[j+z1][i+x1];
						const glm::vec2 p(i + x0, j + z0), q(i + x1, j + z1);
						if (from >= 0) {
							polygon[count++] = p;
						}
						if ((from >= 0) != (to >= 0)) {
							polygon[count++] = glm::mix(p, q, from / (from - to));
						}
					}
					for (int k = 2; k < count; k++) {
						push(vertex, {corner + polygon[0] / float(COUNT), corner + polygon[k-1] / float(COUNT), corner + polygon[k] / float(COUNT)});
					}
				}
			}
		}
	}
}

static bool _is_at_sea_level(const glm::mat4& m) {
	return std::abs(m[3].y) < 0.01f && m[1].y > 0.9999f;
}

void land_map_make(LandMap& self, const mu::Vec<Field*>& fields, const mu::Vec<StartInfo>& starts) {
	land_map_free(self);
	static int version = 0;
	self.version = ++version;
	self.around = _vertex_of(fields.empty() ? glm::vec3{} : fields[0]->ground_color);

	mu::Vec<LandMap::Vertex> vertices(mu::memory::tmp()), mountains(mu::memory::tmp());
	mu::Vec<Triangle> built(mu::memory::tmp());
	mu::Vec<Triangle> paved(mu::memory::tmp()); // of pictures, that came until now
	for (Field* field : fields) {
		if (!field->visible) {
			continue;
		}
		for (auto& picture : field->pictures) {
			const auto m = field->transformation * transformation_matrix(picture.translation, picture.rotation);
			for (auto& primitive : picture.primitives) {
				primitive.is_in_map = false;
				if (!picture.visible || primitive.vertices.empty()) {
					continue;
				}
				mu::Vec<Triangle> triangles(mu::memory::tmp());
				const bool is_points = primitive.kind == Primitive2D::Kind::POINTS || primitive.kind == Primitive2D::Kind::APPROACH_LIGHTS;
				const bool is_lines = primitive.kind == Primitive2D::Kind::LINES || primitive.kind == Primitive2D::Kind::LINE_SEGMENTS;
				const size_t step = is_points || primitive.kind == Primitive2D::Kind::LINE_SEGMENTS ? 1 : is_lines ? 2 : 3;
				for (size_t i = 0; i + (is_points ? 0 : is_lines ? 1 : 2) < primitive.vertices.size(); i += step) {
					const auto a = _on_map(m, primitive.vertices[i]);
					const auto b = is_points ? a : _on_map(m, primitive.vertices[i+1]);
					triangles.push_back({a, b, is_points || is_lines ? b : _on_map(m, primitive.vertices[i+2])});
				}

				bool is_built = !primitive.is_land || primitive.max_distance > 0 || !_is_at_sea_level(m);
				if (!is_built) {
					// Grass between runways lies on what is paved, so it's drawn as a picture after that. All else is in the map.
					for (const auto& triangle : triangles) {
						const auto min = triangle.min(), max = triangle.max();
						is_built = is_built || std::any_of(paved.begin(), paved.end(), [&](const Triangle& other) {
							const auto other_min = other.min(), other_max = other.max();
							return other_min.x < max.x && other_max.x > min.x && other_min.y < max.y && other_max.y > min.y && _overlap(triangle, other);
						});
					}
					primitive.is_in_map = !is_built;
					const LandMap::Vertex sides[] {_vertex_of(primitive.color),
						_vertex_of(primitive.kind == Primitive2D::Kind::GRADATION_QUAD_STRIPS ? primitive.gradient_color2 : primitive.color)};
					constexpr int SIDE[6] {0, 1, 1, 0, 0, 1}; // see pictures.vert
					for (size_t i = 0; i < triangles.size() * 3; i++) {
						auto vertex = sides[SIDE[i % 6]];
						vertex.position = (&triangles[i / 3].a)[i % 3];
						vertices.push_back(vertex);
					}
				}
				if (is_built) {
					built.insert(built.end(), triangles.begin(), triangles.end());
					if (!is_points) {
						paved.insert(paved.end(), triangles.begin(), triangles.end());
					}
				}
			}
		}
		for (const auto& region : field->regions) {
			_add_box(built, field->transformation * region.transformation, region.min, region.max);
		}
		for (const auto& gob : field->gobs) {
			const auto p = _on_map(field->transformation, {gob.pos.x, gob.pos.z});
			built.push_back({p, p, p});
		}
		for (const auto& path : field->ground_paths) {
			if (path.area == AreaKind::NOAREA) { // else it's a coast
				const auto m = field->transformation * transformation_matrix(path.pos, path.rotation);
				for (size_t i = 0; i + 1 < path.points.size() + path.is_loop; i++) {
					const auto &from = path.points[i], &to = path.points[(i+1) % path.points.size()];
					const auto a = _on_map(m, {from.x, from.z}), b = _on_map(m, {to.x, to.z});
					built.push_back({a, b, b});
				}
			}
		}
		meshes_foreach(field->meshes, [&](const Mesh& mesh) {
			_add_box(built, mesh.transformation, {mesh.bounds.min.x, mesh.bounds.min.z}, {mesh.bounds.max.x, mesh.bounds.max.z});
			return true;
		});
		for (const auto& mesh : field->terr_meshes) {
			const auto m = field->transformation * transformation_matrix(mesh.translation, mesh.rotation);
			if (!mesh.visible) {
				continue;
			}
			if (_is_at_sea_level(m)) {
				_terrain_add(mountains, mesh, m);
			}
			// Mountains don't move with the coast.
			for (size_t z = 0; z < mesh.blocks.size(); z++) {
				for (size_t x = 0; x < mesh.blocks[z].size(); x++) {
					if (mesh.blocks[z][x].faces_color[0].a != 0 || mesh.blocks[z][x].faces_color[1].a != 0) {
						_add_box(built, m, glm::vec2(x, z) * mesh.scale, glm::vec2(x+1, z+1) * mesh.scale);
					}
				}
			}
		}
	}
	for (const auto& start : starts) {
		const glm::vec2 p {start.position.x, start.position.z};
		built.push_back({p, p, p});
	}

	_bend_make(self, built);
	const uint8_t everywhere = 255;
	self.bend_texture = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_R8_UNORM, .size = self.bend.empty() ? glm::ivec2{1, 1} : self.size,
		.repeats_x = false, .repeats_y = false }, self.bend.empty() ? &everywhere : self.bend.data());
	vertices.insert(vertices.end(), mountains.begin(), mountains.end());
	self.triangles = gpu_buf_new(vertices);
}

void land_map_free(LandMap& self) {
	gpu_texture_free(self.bend_texture);
	gpu_buf_free(self.triangles);
	self = {};
}

///////////////////////////// pictures /////////////////////////////

// A level is made for a place on a grid, and not for where the camera is: it stays longer, and doesn't depend on the way there.
constexpr float LEVEL_SIZE = 2048, LEVEL_STEPS = 8; // metres of the smallest one

// What the file has is needed in a bigger square: on each side of the smallest level by COAST_BEND_MAX
constexpr float BORDER = 1.4375f;
constexpr int SAMPLES = 4; // of a pixel of what is in the file, so that coasts are smooth

static void _level_draw(LandPictures& self, const LandMap& map, int layer) {
	const auto& level = self.levels[layer];
	const uniforms::LandMapLook look {
		.center = level.center, .size = level.size, .size_in_file = level.size * BORDER,
		.bend_corner = map.corner, .bend_size = map.bend.empty() ? glm::vec2(1, 1) : glm::vec2(map.size) * map.spacing,
	};
	const glm::vec4 around[] {map.around.color, glm::vec4(map.around.shallow)};
	const auto draw = [&](const GpuPass& pass, bool is_shallow) {
		auto its_look = look;
		its_look.kind = is_shallow;
		gpu_pass_begin(pass);
		if (map.triangles.len > 0) {
			gpu_pipeline_use({ .vertex = &shaders::LAND_MAP_FILE_VERT, .fragment = &shaders::LAND_MAP_FILE_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
			gpu_uniforms_set(GpuStage::VERTEX, 0, its_look);
			gpu_uniforms_set(GpuStage::FRAGMENT, 0, its_look);
			gpu_draw(map.triangles.handle, 0, map.triangles.len);
		}
		gpu_pass_end();
	};
	const bool has_samples = self.file_samples.handle;
	draw({ .color = has_samples ? self.file_samples.handle : self.file.handle, .resolve = has_samples ? self.file.handle : nullptr,
		.samples = has_samples ? SAMPLES : 1, .clears_color = true, .clear_color = around[0] }, false);
	gpu_mipmaps_make(self.file);
	draw({ .color = self.shallow.handle, .clears_color = true, .clear_color = around[1] }, true);

	for (const auto* texture : {&self.colors, &self.shore}) {
		auto its_look = look;
		its_look.kind = texture == &self.shore;
		gpu_pass_begin({ .color = texture->handle, .color_layer = layer, .clears_color = true });
		gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::LAND_MAP_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
		gpu_uniforms_set(GpuStage::FRAGMENT, 0, its_look);
		gpu_textures_use({self.file, self.shallow, map.bend_texture});
		gpu_draw_nothing(3);
		gpu_pass_end();
	}
}

bool land_pictures_update(LandPictures& self, const LandMap& map, glm::vec2 camera, int detail) {
	const int pixels = detail == 0 ? 1024 : 2048;
	if (self.pixels != pixels) {
		land_pictures_free(self);
		self.pixels = pixels;
		const glm::ivec2 size(pixels), size_in_file(pixels * BORDER);
		for (auto* texture : {&self.colors, &self.shore}) {
			*texture = gpu_texture_new({ .size = size, .layers = uniforms::LAND_MAP_LEVELS, .filter = GpuFilter::MIPMAPS, .repeats_x = false, .repeats_y = false, .is_target = true });
		}
		if (gpu_samples_supported(SAMPLES) == SAMPLES) {
			self.file_samples = gpu_texture_new({ .size = size_in_file, .samples = SAMPLES, .is_target = true });
		}
		self.file = gpu_texture_new({ .size = size_in_file, .filter = GpuFilter::MIPMAPS, .repeats_x = false, .repeats_y = false, .is_target = true });
		self.shallow = gpu_texture_new({ .size = size_in_file / 4, .repeats_x = false, .repeats_y = false, .is_target = true });
	}

	bool is_new = false;
	float size = LEVEL_SIZE;
	for (int i = 0; i < uniforms::LAND_MAP_LEVELS; i++, size *= 4) {
		auto& level = self.levels[i];
		const float step = size / LEVEL_STEPS;
		const auto center = glm::round(camera / step) * step;
		if (level.version == map.version && level.center == center) {
			continue;
		}
		level = { .center = center, .size = size, .version = map.version };
		_level_draw(self, map, i);
		is_new = true;
	}
	if (is_new) {
		gpu_mipmaps_make(self.colors);
		gpu_mipmaps_make(self.shore);
	}
	return is_new;
}

void land_pictures_free(LandPictures& self) {
	for (auto* texture : {&self.colors, &self.shore, &self.file_samples, &self.file, &self.shallow}) {
		gpu_texture_free(*texture);
	}
	self = {};
}
