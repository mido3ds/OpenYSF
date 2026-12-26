#include "terrain.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include <glm/glm.hpp>

#include "shaders.gen.h"
#include "world.h"

namespace uniforms {
	using namespace glm;
	#include "shaders/uniforms.h"
}
namespace { // other files have the same
namespace shape {
	using namespace glm;
	#include "shaders/terrain.h"
	#include "shaders/nature.h"
}
}

///////////////////////////// shape /////////////////////////////

// how far a coast moves at the foot of a mountain
constexpr float COAST_MOVES_MAX = 220; // metres

static size_t _blocks_x(const TerrMesh& self) {
	return self.blocks.empty() ? 0 : self.blocks[0].size();
}

static shape::TerrainCell _cell(const TerrMesh& self, size_t x, size_t z) {
	const size_t row = _blocks_x(self) + 1;
	const auto *node = &self.shape.nodes[z * row + x], *edge = &self.shape.edges[z * row + x];
	return shape::TerrainCell {
		.n00 = node[0], .n10 = node[1], .n01 = node[row], .n11 = node[row+1],
		.edges = {edge[0].x, edge[row].x, edge[0].y, edge[1].y}, .middle = edge[0].z,
		.corner = glm::vec2(x, z) * self.scale, .size = self.scale, .wave = self.shape.wave,
	};
}

// which of the two faces of a block a point is in, 0 to 1 along both sides
static int _face_at(const Block& self, glm::vec2 at) {
	return (self.orientation == Block::RIGHT ? at.y >= at.x : at.x + at.y >= 1) ? 0 : 1;
}

void terrain_shape_make(TerrMesh& self, const mu::Vec<glm::vec2>& keep, const std::function<bool(glm::vec2)>& is_sea) {
	auto& shape = self.shape;
	shape = {};
	const int width = _blocks_x(self), depth = self.blocks.size(), row = width + 1;
	const float shortest = std::min(self.scale.x, self.scale.y), longest = std::max(self.scale.x, self.scale.y);
	constexpr int TEXTURE_MAX = 8192;
	constexpr float WIDEST = 1e7; // metres, beyond that floats have no place for what is finer
	if (width == 0 || !(shortest >= TERRAIN_CELL_MIN) || std::max(width, depth) >= TEXTURE_MAX || !(longest * std::max(width, depth) <= WIDEST)) {
		return;
	}

	mu::Vec<float> heights;
	for (const auto& nodes : self.nodes_height) {
		heights.insert(heights.end(), nodes.begin(), nodes.end());
	}
	const auto height = [&](int x, int z) { return heights[z*row + x]; };
	auto& is_refined = shape.is_refined;
	is_refined.resize(width * depth);
	const auto has = [&](int x, int z) { return x >= 0 && z >= 0 && x < width && z < depth; };
	const auto is_seen = [&](int x, int z, int face) { return has(x, z) && self.blocks[z][x].faces_color[face].a != 0; };
	const auto is_half = [&](int x, int z) { return is_seen(x, z, 0) != is_seen(x, z, 1); };
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			const float a = height(x, z), b = height(x+1, z), c = height(x, z+1), d = height(x+1, z+1);
			is_refined[z*width + x] = (is_seen(x, z, 0) || is_seen(x, z, 1)) && !(a == b && a == c && a == d) && std::isfinite(a + b + c + d);
		}
	}
	for (const auto& place : keep) {
		const auto cell = place / self.scale;
		if (cell.x >= 0 && cell.y >= 0 && cell.x < width && cell.y < depth) {
			is_refined[(int) cell.y * width + (int) cell.x] = false;
		}
	}

	// Of what one sees of a block when only one of its faces is there, this corner isn't a part: x + 2z.
	const auto hidden_corner = [&](int x, int z) {
		const bool is_right = self.blocks[z][x].orientation == Block::RIGHT, is_first = !is_seen(x, z, 0);
		return is_right ? (is_first ? 2 : 1) : (is_first ? 3 : 0);
	};

	// Corners of the file that are at 0 may sink. HIDDEN: nothing that one sees reaches it, so nobody knows where the ground is there.
	// COAST: all around it is refined or water.
	enum : uint8_t { STAYS, HIDDEN, COAST };
	mu::Vec<uint8_t> sinks(row * (depth+1), STAYS);
	for (int z = 0; z <= depth; z++) {
		for (int x = 0; x <= width; x++) {
			int hidden = 0, wet = 0;
			constexpr int DIRECTIONS = 12;
			for (int i = 0; i < DIRECTIONS && height(x, z) == 0; i++) {
				const float angle = (i + 0.5f) * glm::radians(360.0f / DIRECTIONS);
				const auto at = glm::vec2(x, z) + 0.2f * glm::vec2{std::cos(angle), std::sin(angle)};
				const auto cell = glm::floor(at);
				if (!has(cell.x, cell.y) || !is_seen(cell.x, cell.y, _face_at(self.blocks[cell.y][cell.x], at - cell))) {
					hidden++;
					wet += is_sea && is_sea(at * self.scale);
				}
			}
			sinks[z*row + x] = hidden == DIRECTIONS ? HIDDEN : hidden > 0 && wet == hidden ? COAST : STAYS;
		}
	}
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			if (is_half(x, z)) {
				// The hidden half goes down from two corners at 0 to one that sinks, else it has to stay a hole. Only at sea level is what is below 0 not there.
				const int hidden = hidden_corner(x, z);
				const auto is_low = [&](int corner) { return height(x + corner % 2, z + corner / 2) == 0; };
				if (!is_sea || sinks[(z + hidden / 2) * row + x + hidden % 2] != HIDDEN || !is_low(hidden ^ 1) || !is_low(hidden ^ 2)) {
					is_refined[z*width + x] = false;
				}
			}
		}
	}
	const auto stays = [&](int x, int z) { return has(x, z) && !is_refined[z*width + x] && (is_seen(x, z, 0) || is_seen(x, z, 1)); };
	for (int z = 0; z <= depth; z++) {
		for (int x = 0; x <= width; x++) {
			if (sinks[z*row + x] == COAST && (stays(x, z) || stays(x-1, z) || stays(x, z-1) || stays(x-1, z-1))) {
				sinks[z*row + x] = STAYS;
			}
		}
	}

	shape.wave = std::clamp(shortest * 0.6f, 1.0f, 900.0f);
	for (int z = 0; z <= depth; z++) {
		for (int x = 0; x <= width; x++) {
			if (sinks[z*row + x] == STAYS) {
				continue;
			}
			float top = 0;
			for (int i = 0; i < 9; i++) {
				const int other_x = x + i % 3 - 1, other_z = z + i / 3 - 1;
				if (other_x >= 0 && other_z >= 0 && other_x <= width && other_z <= depth) {
					top = std::max(top, self.nodes_height[other_z][other_x]);
				}
			}
			const float part = 0.06f + 0.16f * shape::scattered(glm::vec2(x, z) + glm::vec2(row, depth)).x;
			// as low as the opposite corner is high: that way it's at 0 between the other two
			heights[z*row + x] = -std::max(sinks[z*row + x] == HIDDEN ? top : top * std::min(part, COAST_MOVES_MAX / longest), 0.5f);
		}
	}

	shape.nodes.resize(row * (depth+1));
	bool any = false;

	// how deep gullies should be in a cell
	const auto deep_in = [&](int x, int z) {
		if (!has(x, z) || !is_refined[z*width + x]) {
			return 0.0f;
		}
		const float a = height(x, z), b = height(x+1, z), c = height(x, z+1), d = height(x+1, z+1);
		const glm::vec2 rise = glm::vec2{b - a + d - c, c - a + d - b} / 2.0f / self.scale;
		const auto [lowest, highest] = std::minmax({a, b, c, d});
		return std::min(shape::GULLY_DEPTH * glm::length(rise) * shape.wave, 0.3f * (highest - lowest));
	};
	const auto refined = [&](int x, int z) { return has(x, z) && is_refined[z*width + x]; };
	for (int z = 0; z <= depth; z++) {
		for (int x = 0; x <= width; x++) {
			auto& node = shape.nodes[z*row + x];
			node = {height(x, z), 0, 0, 0};
			const bool is_in_sea = sinks[z*row + x] == COAST;
			if (!is_in_sea && !(refined(x, z) && refined(x-1, z) && refined(x, z-1) && refined(x-1, z-1))) {
				continue; // its edges stay straight, something else begins there
			}
			// The surface doesn't rise above higher neighbours: https://en.wikipedia.org/wiki/Monotone_cubic_interpolation
			// Below the sea it goes on as it comes.
			const auto rise = [&](bool has_before, bool has_after, int step, float size) {
				const float* here = &heights[z*row + x];
				if (!has_before && !has_after) {
					return std::pair{0.0f, 0.0f};
				}
				const float a = has_before ? (*here - *(here - step)) / size : (*(here + step) - *here) / size;
				const float b = has_after ? (*(here + step) - *here) / size : a;
				return std::pair{a * b > 0 ? 2 * a * b / (a + b) : 0.0f, (a*a + b*b) / 2};
			};
			const auto [along_x, steep_x] = rise(refined(x-1, z) || refined(x-1, z-1), refined(x, z) || refined(x, z-1), 1, self.scale.x);
			const auto [along_z, steep_z] = rise(refined(x, z-1) || refined(x-1, z-1), refined(x, z) || refined(x-1, z), row, self.scale.y);
			const float deep = std::max(shape::GULLY_DEPTH * std::sqrt(steep_x + steep_z) * shape.wave, 0.01f);
			// the gullies pass exactly through the height of the file
			node = {node.x - deep * shape::gullies(glm::vec2(x, z) * self.scale / shape.wave, {along_x, along_z}), along_x, along_z, is_in_sea ? -deep : deep};
			any = true;
		}
	}
	shape.edges.resize(shape.nodes.size());
	for (int z = 0; z <= depth; z++) {
		for (int x = 0; x <= width; x++) {
			const auto* node = &shape.nodes[z*row + x];
			auto& edge = shape.edges[z*row + x];
			const float here = deep_in(x, z), below = deep_in(x, z-1), left = deep_in(x-1, z);
			// between two cells that are both refined
			edge.x = here > 0 && below > 0 ? std::max((here + below) / 2 - (std::abs(node[0].w) + std::abs(node[1].w)) / 2, 0.0f) : 0;
			edge.y = here > 0 && left > 0 ? std::max((here + left) / 2 - (std::abs(node[0].w) + std::abs(node[row].w)) / 2, 0.0f) : 0;
			any |= here > 0;
		}
	}
	if (!any) {
		shape = {};
		return;
	}
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			const auto cell = _cell(self, x, z);
			const float around = (std::abs(cell.n00.w) + std::abs(cell.n10.w) + std::abs(cell.n01.w) + std::abs(cell.n11.w)) / 4 + (cell.edges.x + cell.edges.y + cell.edges.z + cell.edges.w) / 2;
			shape.edges[z*row + x].z = std::max(deep_in(x, z) - around, 0.0f);
		}
	}
	// 16 for the width of the first gullies, the last ones are 8 times as narrow
	shape.quads = std::bit_ceil((unsigned) std::clamp(longest * 16 / shape.wave, 4.0f, 128.0f));
	while (shape.quads > 1 && std::max(width, depth) * shape.quads >= TEXTURE_MAX) {
		shape.quads /= 2;
	}

	shape.cell_heights.resize(width * depth);
	const size_t block_row = (width - 1) / shape.BLOCK + 1;
	shape.block_heights.resize(block_row * ((depth - 1) / shape.BLOCK + 1), {INFINITY, -INFINITY});
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			const auto cell = _cell(self, x, z);
			const auto nodes = {cell.n00, cell.n10, cell.n01, cell.n11};
			glm::vec2 heights {INFINITY, -INFINITY};
			float deep = 0;
			for (const auto& node : nodes) {
				heights = {std::min(heights.x, node.x), std::max(heights.y, node.x)};
				deep = std::max(deep, std::abs(node.w));
			}
			deep += std::max(cell.edges.x, cell.edges.y) + std::max(cell.edges.z, cell.edges.w) + cell.middle;
			heights += glm::vec2{-1.8f, 1.8f} * deep;
			shape.cell_heights[z*width + x] = heights;
			if (is_refined[z*width + x]) {
				auto& block = shape.block_heights[z / shape.BLOCK * block_row + x / shape.BLOCK];
				block = {std::min(block.x, heights.x), std::max(block.y, heights.y)};
			}
		}
	}
}

bool terrain_is_refined(const TerrMesh& self, size_t x, size_t z) {
	return !self.shape.is_refined.empty() && self.shape.is_refined[z * _blocks_x(self) + x];
}

void terrain_surface_at(const TerrMesh& self, size_t x, size_t z, glm::vec2 in_cell, float& height, glm::vec3& normal) {
	// the triangles of the picture, see _grid_indices()
	const auto cell = _cell(self, x, z);
	const float quads = self.shape.quads;
	const auto corner = glm::min(glm::floor(in_cell * quads), glm::vec2{quads - 1});
	const auto in_quad = in_cell * quads - corner;
	const auto size = self.scale / quads;
	const auto at = [&](float dx, float dz) { return shape::terrain_height(cell, (corner + glm::vec2{dx, dz}) / quads); };

	const float near = at(0, 0), far = at(1, 1);
	float along_x, along_z;
	if (in_quad.y >= in_quad.x) {
		const float side = at(0, 1);
		along_x = far - side;
		along_z = side - near;
	} else {
		const float side = at(1, 0);
		along_x = side - near;
		along_z = far - side;
	}
	height = near + along_x * in_quad.x + along_z * in_quad.y;
	normal = glm::normalize(glm::vec3{-along_x / size.x, -1, -along_z / size.y});
}

float terrain_height_at(const TerrMesh& self, size_t x, size_t z, glm::vec2 in_cell) {
	return shape::terrain_height(_cell(self, x, z), in_cell);
}

glm::vec2 terrain_coast_bend(glm::vec2 at) {
	return shape::coast_bend(at);
}

float terrain_is_water(const glm::vec3& color) {
	return shape::is_water(color);
}

bool terrain_is_fertile(const glm::vec3& color) {
	return shape::is_fertile(color) > 0.5f && shape::is_water(color) <= 0.5f; // turquoise is both
}

bool terrain_is_green(const glm::vec3& color) {
	return color.g > 0.1f && terrain_is_fertile(color);
}

mu::Vec<glm::vec4> terrain_node_colors(const TerrMesh& self) {
	const size_t width = _blocks_x(self), depth = self.blocks.size();
	mu::Vec<glm::vec4> colors((width+1) * (depth+1), glm::vec4{0, 0, 0, 0});
	for (size_t z = 0; z < depth; z++) {
		for (size_t x = 0; x < width; x++) {
			for (const auto& color : self.blocks[z][x].faces_color) {
				if (color.a != 0) {
					for (const size_t node : {z*(width+1) + x, z*(width+1) + x+1, (z+1)*(width+1) + x, (z+1)*(width+1) + x+1}) {
						colors[node] += glm::vec4(glm::vec3(color), 1);
					}
				}
			}
		}
	}
	for (auto& color : colors) {
		color /= std::max(color.a, 1.0f);
	}
	return colors;
}

///////////////////////////// drawing /////////////////////////////

void terrain_textures_make(TerrMesh& self) {
	auto& shape = self.shape;
	const glm::ivec2 blocks(_blocks_x(self), self.blocks.size()), nodes_size = blocks + 1;

	mu::Vec<uint8_t> colors(mu::memory::tmp());
	for (const auto& color : terrain_node_colors(self)) {
		for (int i = 0; i < 4; i++) {
			colors.push_back(std::clamp(color[i], 0.0f, 1.0f) * 255 + 0.5f);
		}
	}
	shape.colors = gpu_texture_new({ .size = nodes_size, .repeats_x = false, .repeats_y = false }, colors.data());

	const GpuTextureInfo floats { .format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, .size = nodes_size, .filter = GpuFilter::NEAREST };
	auto nodes = gpu_texture_new(floats, shape.nodes.data()), edges = gpu_texture_new(floats, shape.edges.data());
	mu_defer(gpu_texture_free(nodes));
	mu_defer(gpu_texture_free(edges));

	const auto size = blocks * shape.quads + 1;
	shape.heights = gpu_texture_new({ .format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT, .size = size, .filter = GpuFilter::NEAREST, .is_target = true });
	shape.normals = gpu_texture_new({ .size = size, .filter = GpuFilter::MIPMAPS, .repeats_x = false, .repeats_y = false, .is_target = true });
	const uniforms::TerrainLook look { .cell_size = self.scale, .quads = (float) shape.quads, .wave = shape.wave };

	gpu_pass_begin({ .color = shape.heights.handle, .color_format = SDL_GPU_TEXTUREFORMAT_R32_FLOAT, .clears_color = true });
	gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::TERRAIN_HEIGHTS_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
	gpu_uniforms_set(GpuStage::FRAGMENT, 0, look);
	gpu_textures_use({nodes, edges});
	gpu_draw_nothing(3);
	gpu_pass_end();

	gpu_pass_begin({ .color = shape.normals.handle, .clears_color = true });
	gpu_pipeline_use({ .vertex = &shaders::PICTURE_VERT, .fragment = &shaders::TERRAIN_NORMALS_FRAG, .blend = GpuBlend::NONE, .depth = GpuDepth::NONE });
	gpu_uniforms_set(GpuStage::FRAGMENT, 0, look);
	gpu_textures_use({shape.heights});
	gpu_draw_nothing(3);
	gpu_pass_end();
	gpu_mipmaps_make(shape.normals);
}

void terrain_textures_free(TerrMesh& self) {
	for (auto* texture : {&self.shape.heights, &self.shape.normals, &self.shape.colors}) {
		gpu_texture_free(*texture);
	}
}

void terrain_prepare_render(World& world, const Field& field, TerrMesh& self, const glm::mat4& around_camera) {
	const auto& shape = self.shape;
	if (shape.quads == 0) {
		return;
	}
	canvas::Terrain out {
		.mesh = &self,
		.model = around_camera,
		.chunks = mu::Vec<canvas::Terrain::Chunk>(&world.canvas.arena),
	};
	if (const auto it = field.textures.find(self.tex_name); it != field.textures.end() && !self.gradient.enabled) {
		out.picture = it->second;
	}

	// How wide a quad may be a metre away: some pixels of a picture that is 1080 pixels high, or more on slow computers.
	// shortcut: a cell jumps from one size of quads to the next, let vertices glide if somebody sees that
	constexpr float PIXELS[] {24, 14, 9};
	const float width_max = PIXELS[world.settings.rendering.detail] / 540 / std::max(world.mats.projection[1][1], 0.1f);
	const auto camera = -glm::vec3(glm::transpose(glm::mat3(around_camera)) * glm::vec3(around_camera[3])); // in the mesh
	const size_t width = _blocks_x(self);
	const float longest = std::max(self.scale.x, self.scale.y);

	const auto box_of = [&](size_t x, size_t z, size_t end_x, size_t end_z, const glm::vec2& heights) {
		return AABB { {x * self.scale.x, -heights.y, z * self.scale.y}, {end_x * self.scale.x, -heights.x, end_z * self.scale.y} };
	};

	// of a big map most is out of sight, and to ask that for each cell takes milliseconds
	const auto* block_heights = shape.block_heights.data();
	for (size_t first_z = 0; first_z < self.blocks.size(); first_z += shape.BLOCK) {
		for (size_t first_x = 0; first_x < width; first_x += shape.BLOCK) {
			const size_t end_x = std::min(first_x + shape.BLOCK, width), end_z = std::min(first_z + shape.BLOCK, self.blocks.size());
			const auto block = box_of(first_x, first_z, end_x, end_z, *block_heights++);
			if (canvas_size_on_screen(world, around_camera, block) < TINY_MODEL_SIZE && canvas_shadow_cascades(world, around_camera, block) == 0) {
				continue;
			}
			for (size_t z = first_z; z < end_z; z++) {
				for (size_t x = first_x; x < end_x; x++) {
					if (!shape.is_refined[z*width + x]) {
						continue;
					}
					const auto box = box_of(x, z, x+1, z+1, shape.cell_heights[z*width + x]);
					const bool is_visible = canvas_size_on_screen(world, around_camera, box) >= TINY_MODEL_SIZE;
					const int cascades = canvas_shadow_cascades(world, around_camera, box);
					if (!is_visible && cascades == 0) {
						continue;
					}
					const float distance = glm::distance(camera, glm::clamp(camera, box.min, box.max));
					int quads = shape.quads;
					while (quads > 2 && longest / quads * 2 < distance * width_max) {
						quads /= 2;
					}
					out.chunks.push_back(canvas::Terrain::Chunk {
						.cell = {x, z}, .distance = distance, .quads = (float) quads, .skirt = longest / quads * 0.5f, .is_visible = is_visible, .cascades = cascades,
					});
				}
			}
		}
	}
	std::stable_sort(out.chunks.begin(), out.chunks.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; }); // it hides the others
	if (!out.chunks.empty()) {
		world.canvas.list_terrains.push_back(std::move(out));
	}
}
