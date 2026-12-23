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
namespace shape {
	using namespace glm;
	#include "shaders/terrain.h"
}

///////////////////////////// shape /////////////////////////////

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

void terrain_shape_make(TerrMesh& self, const mu::Vec<glm::vec2>& keep) {
	auto& shape = self.shape;
	shape = {};
	const int width = _blocks_x(self), depth = self.blocks.size(), row = width + 1;
	const float shortest = std::min(self.scale.x, self.scale.y), longest = std::max(self.scale.x, self.scale.y);
	if (width == 0 || !(shortest >= TERRAIN_CELL_MIN) || !std::isfinite(longest)) {
		return;
	}

	const auto height = [&](int x, int z) { return self.nodes_height[z][x]; };
	auto& is_refined = shape.is_refined;
	is_refined.resize(width * depth);
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			const auto& faces = self.blocks[z][x].faces_color;
			const float a = height(x, z), b = height(x+1, z), c = height(x, z+1), d = height(x+1, z+1);
			is_refined[z*width + x] = faces[0].a != 0 && faces[1].a != 0 && !(a == b && a == c && a == d) && std::isfinite(a + b + c + d);
		}
	}
	for (const auto& place : keep) {
		const auto cell = place / self.scale;
		if (cell.x >= 0 && cell.y >= 0 && cell.x < width && cell.y < depth) {
			is_refined[(int) cell.y * width + (int) cell.x] = false;
		}
	}

	shape.wave = std::clamp(shortest * 0.6f, 1.0f, 900.0f);
	shape.nodes.resize(row * (depth+1));
	bool any = false;

	// how deep gullies should be in a cell
	const auto deep_in = [&](int x, int z) {
		if (x < 0 || z < 0 || x >= width || z >= depth || !is_refined[z*width + x]) {
			return 0.0f;
		}
		const float a = height(x, z), b = height(x+1, z), c = height(x, z+1), d = height(x+1, z+1);
		const glm::vec2 rise = glm::vec2{b - a + d - c, c - a + d - b} / 2.0f / self.scale;
		const auto [lowest, highest] = std::minmax({a, b, c, d});
		return std::min(shape::GULLY_DEPTH * glm::length(rise) * shape.wave, 0.3f * (highest - lowest));
	};
	for (int z = 0; z <= depth; z++) {
		for (int x = 0; x <= width; x++) {
			auto& node = shape.nodes[z*row + x];
			node = {height(x, z), 0, 0, 0};
			if (x == 0 || z == 0 || x == width || z == depth || !is_refined[z*width + x] || !is_refined[z*width + x-1]
				|| !is_refined[(z-1)*width + x] || !is_refined[(z-1)*width + x-1]) {
				continue; // its edges stay straight, something else begins there
			}
			// The surface doesn't rise above higher neighbours: https://en.wikipedia.org/wiki/Monotone_cubic_interpolation
			const auto rise = [&](float before, float after, float size) {
				const float a = (node.x - before) / size, b = (after - node.x) / size;
				return std::pair{a * b > 0 ? 2 * a * b / (a + b) : 0.0f, (a*a + b*b) / 2};
			};
			const auto [along_x, steep_x] = rise(height(x-1, z), height(x+1, z), self.scale.x);
			const auto [along_z, steep_z] = rise(height(x, z-1), height(x, z+1), self.scale.y);
			const float deep = std::max(shape::GULLY_DEPTH * std::sqrt(steep_x + steep_z) * shape.wave, 0.01f);
			// the gullies pass exactly through the height of the file
			node = {node.x - deep * shape::gullies(glm::vec2(x, z) * self.scale / shape.wave, {along_x, along_z}), along_x, along_z, deep};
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
			edge.x = here > 0 && below > 0 ? std::max((here + below) / 2 - (node[0].w + node[1].w) / 2, 0.0f) : 0;
			edge.y = here > 0 && left > 0 ? std::max((here + left) / 2 - (node[0].w + node[row].w) / 2, 0.0f) : 0;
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
			const float around = (cell.n00.w + cell.n10.w + cell.n01.w + cell.n11.w) / 4 + (cell.edges.x + cell.edges.y + cell.edges.z + cell.edges.w) / 2;
			shape.edges[z*row + x].z = std::max(deep_in(x, z) - around, 0.0f);
		}
	}
	// 16 for the width of the first gullies, the last ones are 8 times as narrow
	shape.quads = std::bit_ceil((unsigned) std::clamp(longest * 16 / shape.wave, 4.0f, 128.0f));
	constexpr int TEXTURE_MAX = 8192;
	while (shape.quads > 1 && std::max(width, depth) * shape.quads >= TEXTURE_MAX) {
		shape.quads /= 2;
	}

	shape.cell_heights.resize(width * depth);
	for (int z = 0; z < depth; z++) {
		for (int x = 0; x < width; x++) {
			const auto cell = _cell(self, x, z);
			const auto nodes = {cell.n00, cell.n10, cell.n01, cell.n11};
			glm::vec2 heights {INFINITY, -INFINITY};
			float deep = 0;
			for (const auto& node : nodes) {
				heights = {std::min(heights.x, node.x), std::max(heights.y, node.x)};
				deep = std::max(deep, node.w);
			}
			deep += std::max(cell.edges.x, cell.edges.y) + std::max(cell.edges.z, cell.edges.w) + cell.middle;
			shape.cell_heights[z*width + x] = heights + glm::vec2{-1.8f, 1.8f} * deep;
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

	for (size_t z = 0; z < self.blocks.size(); z++) {
		for (size_t x = 0; x < width; x++) {
			if (!shape.is_refined[z*width + x]) {
				continue;
			}
			const auto heights = shape.cell_heights[z*width + x];
			const AABB box {
				{x * self.scale.x, -heights.y, z * self.scale.y},
				{(x+1) * self.scale.x, -heights.x, (z+1) * self.scale.y},
			};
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
				.cell = {x, z}, .quads = (float) quads, .skirt = longest / quads * 0.5f, .is_visible = is_visible, .cascades = cascades,
			});
		}
	}
	if (!out.chunks.empty()) {
		world.canvas.list_terrains.push_back(std::move(out));
	}
}
