#include "field.h"

#include <cfloat>

#include <SDL3/SDL.h>

#include "parser.h"

// corners of one of the two triangles of a block, in the coordinates of the mesh
static mu::Arr<glm::vec3, 3> _terr_mesh_triangle(const TerrMesh& self, size_t x, size_t z, int face) {
	constexpr size_t CORNERS[2][2][3][2] = { // [orientation][face], x and z from the corner of the block
		{{{0,0}, {1,1}, {0,1}}, {{0,0}, {1,0}, {1,1}}}, // RIGHT
		{{{1,0}, {1,1}, {0,1}}, {{1,0}, {0,1}, {0,0}}}, // LEFT
	};

	mu::Arr<glm::vec3, 3> out;
	for (int i = 0; i < 3; i++) {
		const auto [dx, dz] = CORNERS[self.blocks[z][x].orientation][face][i];
		out[i] = {(x+dx) * self.scale.x, -self.nodes_height[z+dz][x+dx], (z+dz) * self.scale.y};
	}
	return out;
}

bool terr_mesh_surface_at(const TerrMesh& self, glm::vec2 point, float& y, glm::vec3& normal, bool is_refined) {
	const auto pos = point / self.scale; // in blocks
	if (self.blocks.empty() || !(pos.x >= 0 && pos.y >= 0 && pos.x <= self.blocks[0].size() && pos.y <= self.blocks.size())) {
		return false;
	}
	const size_t x = std::min((size_t) pos.x, self.blocks[0].size()-1);
	const size_t z = std::min((size_t) pos.y, self.blocks.size()-1);
	const auto in_block = pos - glm::vec2(x, z);

	const auto& block = self.blocks[z][x];
	const bool is_first = block.orientation == Block::RIGHT ? in_block.y >= in_block.x : in_block.x + in_block.y >= 1;
	const int face = is_first ? 0 : 1;
	if (is_refined && terrain_is_refined(self, x, z)) { // its holes are below the sea
		float height;
		terrain_surface_at(self, x, z, in_block, height, normal);
		y = -height;
		return true;
	}
	if (block.faces_color[face].a == 0) {
		return false; // a hole
	}

	const auto [a, b, c] = _terr_mesh_triangle(self, x, z, face);
	normal = glm::normalize(glm::cross(b - a, c - a));
	y = a.y - (normal.x * (point.x - a.x) + normal.z * (point.y - a.z)) / normal.y;
	return true;
}

void terr_mesh_load_to_gpu(TerrMesh& self) {
	mu::Vec<MeshVertex> buffer(mu::memory::tmp());

	// the picture is as big as the whole mesh, also if some of it is hidden
	const glm::vec2 size {
		self.blocks.empty() ? 1 : self.blocks[0].size() * self.scale.x,
		self.blocks.empty() ? 1 : self.blocks.size() * self.scale.y,
	};
	// Colors of the land pass into each other from node to node, but not those of small cells, which somebody has built.
	const bool is_smooth = std::min(self.scale.x, self.scale.y) >= TERRAIN_CELL_MIN;
	const auto colors = is_smooth ? terrain_node_colors(self) : mu::Vec<glm::vec4>();
	self.is_land = is_smooth || (self.tex_name.empty() && !self.gradient.enabled);
	const size_t row = self.blocks.empty() ? 1 : self.blocks[0].size() + 1;
	// block: the one that it's a face of, or none
	const auto push_triangle = [&](const mu::Arr<glm::vec3, 3>& triangle, const glm::vec4& color, const glm::vec<2, size_t>* block = nullptr) {
		const auto normal = normalize_or_zero(glm::cross(triangle[1] - triangle[0], triangle[2] - triangle[0]));
		for (const auto& vertex : triangle) {
			const auto node = [&] {
				return (block->y + (vertex.z > block->y * self.scale.y)) * row + block->x + (vertex.x > block->x * self.scale.x);
			};
			buffer.push_back(MeshVertex {
				.position = vertex,
				.color = is_smooth && block ? colors[node()] : color,
				.normal = normal,
				.uv = glm::vec2{vertex.x, vertex.z} / size,
			});
		}
	};

	for (size_t z = 0; z < self.blocks.size(); z++) {
		for (size_t x = 0; x < self.blocks[z].size(); x++) {
			for (int face = 0; face < 2; face++) {
				const auto& color = self.blocks[z][x].faces_color[face];
				self.is_land = self.is_land && (is_smooth || color.a == 0 || terrain_is_green(color)); // a small hill of grass
				if (color.a != 0 && !terrain_is_refined(self, x, z)) {
					const glm::vec<2, size_t> block(x, z);
					push_triangle(_terr_mesh_triangle(self, x, z, face), color, &block);
				}
			}
		}
	}

	// Walls from the edges down to y=0. Whoever stands outside sees the nodes from right to left,
	// that makes the normals point to the outside.
	const auto push_side = [&](const glm::vec4& color, size_t nodes_count, auto&& node_at) {
		for (size_t i = 0; color.a != 0 && i+1 < nodes_count; i++) {
			const glm::vec3 a = node_at(i), b = node_at(i+1);
			const glm::vec3 a_foot {a.x, 0, a.z}, b_foot {b.x, 0, b.z};
			if (a != a_foot) {
				push_triangle({a, b, a_foot}, color);
			}
			if (b != b_foot) {
				push_triangle({a_foot, b, b_foot}, color);
			}
		}
	};
	const auto node = [&](size_t x, size_t z) {
		return glm::vec3{x * self.scale.x, -self.nodes_height[z][x], z * self.scale.y};
	};
	if (!self.blocks.empty()) {
		const size_t last_z = self.blocks.size(), last_x = self.blocks[0].size();
		push_side(self.bottom_side_color, last_x+1, [&](size_t i) { return node(last_x-i, 0); });
		push_side(self.top_side_color,    last_x+1, [&](size_t i) { return node(i, last_z); });
		push_side(self.left_side_color,   last_z+1, [&](size_t i) { return node(0, i); });
		push_side(self.right_side_color,  last_z+1, [&](size_t i) { return node(last_x, last_z-i); });
	}

	self.bounds = {glm::vec3{FLT_MAX}, glm::vec3{-FLT_MAX}};
	for (const auto& s : buffer) {
		self.bounds.min = glm::min(self.bounds.min, s.position);
		self.bounds.max = glm::max(self.bounds.max, s.position);
	}

	self.gpu_buf = gpu_buf_new(buffer);
}

void terr_mesh_unload_from_gpu(TerrMesh& self) {
	gpu_buf_free(self.gpu_buf);
	terrain_textures_free(self);
}

// Fields, woods, coasts, beaches and lakes: gray is a road or a runway, and what is small or very bright is paint
static bool _is_land(const Primitive2D& self) {
	constexpr float AREA_MIN = 2000; // m2
	if (!self.tex_name.empty() || self.kind == Primitive2D::Kind::LINES || self.kind == Primitive2D::Kind::LINE_SEGMENTS) {
		return false;
	}
	const auto [darkest, brightest] = std::minmax({self.color.r, self.color.g, self.color.b});
	if (brightest - darkest <= 0.05f * brightest || (brightest > 0.95f && self.color.b < brightest)) {
		return false;
	}
	float area = 0;
	for (size_t i = 0; i + 2 < self.vertices.size(); i += 3) {
		const auto a = self.vertices[i+1] - self.vertices[i], b = self.vertices[i+2] - self.vertices[i];
		area += std::abs(a.x * b.y - a.y * b.x) / 2;
	}
	return area > AREA_MIN;
}

void primitive2d_load_to_gpu(Primitive2D& self) {
	self.is_land = _is_land(self);
	self.bounds = {glm::vec3{FLT_MAX}, glm::vec3{-FLT_MAX}};
	for (const auto& vertex : self.vertices) {
		const glm::vec3 position {vertex.x, 0, vertex.y};
		self.bounds.min = glm::min(self.bounds.min, position);
		self.bounds.max = glm::max(self.bounds.max, position);
	}

	if (self.kind == Primitive2D::Kind::POINTS || self.kind == Primitive2D::Kind::APPROACH_LIGHTS) {
		struct Light {
			glm::vec3 position, color;
		};
		mu::Vec<Light> lights(mu::memory::tmp());
		for (const auto& vertex : self.vertices) {
			lights.push_back(Light { .position = {vertex.x, 0, vertex.y}, .color = self.color });
		}
		self.gpu_buf = gpu_buf_new(lights);
		return;
	}

	struct Stride {
		glm::vec2 position;
		glm::vec2 uv;
	};
	mu::Vec<Stride> buffer(mu::memory::tmp());
	for (size_t i = 0; i < self.vertices.size(); i++) {
		buffer.push_back(Stride {
			.position = self.vertices[i],
			.uv = i < self.tex_coords.size() ? self.tex_coords[i] : glm::vec2(0, 0),
		});
	}
	self.gpu_buf = gpu_buf_new(buffer);
}

void primitive2d_unload_from_gpu(Primitive2D& self) {
	gpu_buf_free(self.gpu_buf);
}

void picture2d_load_to_gpu(Picture2D& self) {
	self.bounds = {glm::vec3{FLT_MAX}, glm::vec3{-FLT_MAX}};
	for (auto& primitive : self.primitives) {
		primitive2d_load_to_gpu(primitive);
		self.bounds.min = glm::min(self.bounds.min, primitive.bounds.min);
		self.bounds.max = glm::max(self.bounds.max, primitive.bounds.max);
	}
}

void picture2d_unload_from_gpu(Picture2D& self) {
	for (auto& primitive : self.primitives) {
		primitive2d_unload_from_gpu(primitive);
	}
}

mu::Vec<uint8_t> base64_decode(mu::StrView input, mu::memory::Allocator* allocator) {
	static constexpr uint8_t T[128] = {
		64,64,64,64,64,64,64,64, 64,64,64,64,64,64,64,64,
		64,64,64,64,64,64,64,64, 64,64,64,64,64,64,64,64,
		64,64,64,64,64,64,64,64, 64,64,64,62,64,64,64,63,
		52,53,54,55,56,57,58,59, 60,61,64,64,64,64,64,64,
		64, 0, 1, 2, 3, 4, 5, 6,  7, 8, 9,10,11,12,13,14,
		15,16,17,18,19,20,21,22, 23,24,25,64,64,64,64,64,
		64,26,27,28,29,30,31,32, 33,34,35,36,37,38,39,40,
		41,42,43,44,45,46,47,48, 49,50,51,64,64,64,64,64,
	};
	mu::Vec<uint8_t> output(allocator);
	output.reserve(input.size() * 3 / 4);
	uint32_t buf = 0;
	int bits = 0;
	for (char c : input) {
		if (c == '=' || c == '\n' || c == '\r') continue;
		if ((uint8_t)c >= 128 || T[(uint8_t)c] == 64) continue;
		buf = (buf << 6) | T[(uint8_t)c];
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			output.push_back((uint8_t)(buf >> bits));
		}
	}
	return output;
}

///////////////////////////// lines /////////////////////////////

static void _parse_spaces(Parser& parser) {
	while (parser_accept(parser, ' ')) {}
}

static void _parse_line_end(Parser& parser) {
	_parse_spaces(parser);
	if (!parser_finished(parser)) {
		parser_expect(parser, '\n');
	}
}

// the rest of a line, which is the numbers separated by spaces
static void _parse_floats(Parser& parser, std::initializer_list<float*> numbers) {
	for (float* number : numbers) {
		_parse_spaces(parser);
		*number = parser_token_float(parser);
	}
	_parse_line_end(parser);
}

// converted to the units of the simulation, see parser_accept_unit()
static float _parse_quantity(Parser& parser) {
	const float number = parser_token_float(parser);
	return number * (float) parser_accept_unit(parser);
}

static glm::vec3 _parse_color(Parser& parser) {
	glm::vec3 color;
	for (int i = 0; i < 3; i++) {
		_parse_spaces(parser);
		color[i] = parser_token_u8(parser) / 255.0f;
	}
	return color;
}

// the rest of a line, maybe in quotes
static mu::Str _parse_name(Parser& parser) {
	auto name = parser_token_str_with(parser, [](char c) { return c != '\n'; });
	while (name.ends_with(' ')) {
		name.pop_back();
	}
	_str_unquote(name);
	_parse_line_end(parser);
	return name;
}

static bool _parse_bool(Parser& parser) {
	const bool is_true = parser_accept(parser, "TRUE");
	if (!is_true) {
		parser_expect(parser, "FALSE");
	}
	_parse_line_end(parser);
	return is_true;
}

static AreaKind _parse_area(Parser& parser) {
	const auto name = _parse_name(parser);
	if (name == "LAND")   { return AreaKind::LAND; }
	if (name == "WATER")  { return AreaKind::WATER; }
	if (name == "NOAREA") { return AreaKind::NOAREA; }
	parser_panic(parser, "unrecognized area '{}'", name);
}

// {x} {y} {z} {heading} {pitch} {bank}
static void _parse_pos(Parser& parser, glm::vec3& translation, glm::vec3& rotation) {
	_parse_floats(parser, {&translation.x, &translation.y, &translation.z, &rotation.x, &rotation.y, &rotation.z});
	translation.y = -translation.y; // files have +y up
	rotation *= RADIANS_MAX / YS_MAX;
}

static void _warn(const Parser& parser, mu::StrView msg) {
	mu::log_warning("{}:{}: {}", parser.file_path.empty() ? "%memory%" : parser.file_path, parser.curr_line+1, msg);
}

// Logs only the first one of many in a row. next_line: where the last unknown line ended
static void _skip_unknown_line(Parser& parser, size_t& next_line) {
	if (parser.curr_line != next_line) {
		_warn(parser, mu::str_tmpf("skip unknown '{}'", parser_token_str(parser, mu::memory::tmp())));
	}
	parser_skip_after(parser, '\n');
	next_line = parser.curr_line;
}

///////////////////////////// what is in PCK /////////////////////////////

// from after TerrMesh to before END
static TerrMesh _terr_mesh_from_lines(Parser& parser, const mu::Str& name) {
	TerrMesh self { .name = name };
	uint64_t num_blocks_x = 0, num_blocks_z = 0;
	size_t unknown_line = SIZE_MAX;

	while (!parser_peek(parser, "BLO ") && !parser_finished(parser)) {
		if (parser_accept(parser, "SPEC ")) {
			self.specular = _parse_bool(parser);
		} else if (parser_accept(parser, "TEX MAIN ")) {
			self.tex_name = _parse_name(parser);
		} else if (parser_accept(parser, "NBL ")) {
			num_blocks_x = parser_token_u64(parser);
			_parse_spaces(parser);
			num_blocks_z = parser_token_u64(parser);
			_parse_line_end(parser);
		} else if (parser_accept(parser, "TMS ")) {
			_parse_floats(parser, {&self.scale.x, &self.scale.y});
		} else if (parser_accept(parser, "CBE ")) {
			// {low y} {high y} {low color} {high color}
			auto& gradient = self.gradient;
			gradient.bottom_y = -parser_token_float(parser);
			_parse_spaces(parser);
			gradient.top_y = -parser_token_float(parser);
			gradient.bottom_color = _parse_color(parser);
			gradient.top_color = _parse_color(parser);
			_parse_line_end(parser);
			gradient.enabled = gradient.bottom_y != gradient.top_y;
		} else if (parser_accept(parser, "BOT ")) {
			self.bottom_side_color = {_parse_color(parser), 1};
			_parse_line_end(parser);
		} else if (parser_accept(parser, "RIG ")) {
			self.right_side_color = {_parse_color(parser), 1};
			_parse_line_end(parser);
		} else if (parser_accept(parser, "TOP ")) {
			self.top_side_color = {_parse_color(parser), 1};
			_parse_line_end(parser);
		} else if (parser_accept(parser, "LEF ")) {
			self.left_side_color = {_parse_color(parser), 1};
			_parse_line_end(parser);
		} else {
			_skip_unknown_line(parser, unknown_line);
		}
	}

	// every node has a line, so more of them than characters is nonsense that would eat all the memory
	if (num_blocks_x == 0 || num_blocks_z == 0 || num_blocks_x >= parser.str.size() || num_blocks_z >= parser.str.size()
		|| (num_blocks_x+1) * (num_blocks_z+1) > parser.str.size()) {
		parser_panic(parser, "NBL {} {} is too small or too big", num_blocks_x, num_blocks_z);
	}
	if (!(self.scale.x > 0 && self.scale.y > 0)) {
		parser_panic(parser, "TMS {} {} isn't positive", self.scale.x, self.scale.y);
	}

	self.blocks.resize(num_blocks_z);
	for (auto& row : self.blocks) {
		row.resize(num_blocks_x);
	}
	self.nodes_height.resize(num_blocks_z+1);
	for (auto& row : self.nodes_height) {
		row.resize(num_blocks_x+1);
	}

	// BLO {height}[ {L or R} {is face 0 visible} {color} {is face 1 visible} {color}]
	for (size_t z = 0; z <= num_blocks_z; z++) {
		for (size_t x = 0; x <= num_blocks_x; x++) {
			parser_expect(parser, "BLO ");
			self.nodes_height[z][x] = parser_token_float(parser);

			// the last nodes of a row and of a column have no block, some of them say something about it anyway
			if (z == num_blocks_z || x == num_blocks_x) {
				parser_skip_after(parser, '\n');
				continue;
			}
			// others may have none, that is a hole
			if (parser_accept(parser, '\n')) {
				continue;
			}

			auto& block = self.blocks[z][x];
			_parse_spaces(parser);
			if (parser_accept(parser, "L ")) {
				block.orientation = Block::LEFT;
			} else {
				parser_expect(parser, "R ");
				block.orientation = Block::RIGHT;
			}
			for (auto& color : block.faces_color) {
				_parse_spaces(parser);
				const bool hidden = parser_accept(parser, "0 ") || parser_accept(parser, "OFF ");
				if (!hidden) {
					parser_skip_after(parser, ' '); // 1 or ON
				}
				color = {_parse_color(parser), hidden ? 0 : 1};
			}
			_parse_line_end(parser);
		}
	}
	if (!parser_finished(parser)) {
		_skip_unknown_line(parser, unknown_line);
	}

	return self;
}

// from after the kind to before ENDO
static Primitive2D _primitive2d_from_lines(Parser& parser, Primitive2D::Kind kind) {
	using Kind = Primitive2D::Kind;

	Primitive2D self { .kind = kind };
	mu::Vec<glm::vec2> vertices(mu::memory::tmp());
	mu::Vec<glm::vec2> tex_coords(mu::memory::tmp());
	size_t unknown_line = SIZE_MAX;

	while (!parser_finished(parser)) {
		if (parser_accept(parser, "VER ")) {
			auto& vertex = vertices.emplace_back();
			_parse_floats(parser, {&vertex.x, &vertex.y});
		} else if (parser_accept(parser, "TXC ")) {
			auto& tex_coord = tex_coords.emplace_back();
			_parse_floats(parser, {&tex_coord.x, &tex_coord.y});
		} else if (parser_accept(parser, "TXL ")) {
			self.tex_name = _parse_name(parser);
		} else if (parser_accept(parser, "COL ")) {
			self.color = _parse_color(parser);
			_parse_line_end(parser);
		} else if (parser_accept(parser, "CL2 ")) {
			self.gradient_color2 = _parse_color(parser);
			_parse_line_end(parser);
		} else if (parser_accept(parser, "DST ")) {
			_parse_floats(parser, {&self.max_distance});
		} else if (parser_accept(parser, "SPEC ")) {
			self.specular = _parse_bool(parser);
		} else {
			_skip_unknown_line(parser, unknown_line);
		}
	}

	size_t count = vertices.size();
	switch (kind) {
	case Kind::LINES:                 count -= count % 2; break;
	case Kind::TRIANGLES:             count -= count % 3; break;
	case Kind::QUADRILATERAL:         count -= count % 4; break;
	case Kind::QUAD_STRIPS:
	case Kind::GRADATION_QUAD_STRIPS: count -= count % 2; break;
	default: break;
	}
	if (count == 0) {
		parser_panic(parser, "a shape without enough vertices");
	}
	if (count != vertices.size()) {
		_warn(parser, mu::str_tmpf("ignore the last {} vertices, they are too few", vertices.size() - count));
		vertices.resize(count);
	}
	tex_coords.resize(count);

	mu::Vec<uint32_t> indices(mu::memory::tmp());
	switch (kind) {
	case Kind::QUADRILATERAL:
		for (uint32_t i = 0; i < count; i += 4) {
			for (const uint32_t corner : {0, 3, 2, 0, 2, 1}) {
				indices.push_back(i + corner);
			}
		}
		break;
	case Kind::GRADATION_QUAD_STRIPS: // same as QUAD_STRIPS, the shader knows by this order which color a vertex has
	case Kind::QUAD_STRIPS:
		for (uint32_t i = 0; i + 3 < count; i += 2) {
			for (const uint32_t corner : {0, 1, 3, 0, 2, 3}) {
				indices.push_back(i + corner);
			}
		}
		break;
	case Kind::POLYGON:
		indices = polygons2d_to_triangles(vertices, mu::memory::tmp());
		break;
	default:
		for (uint32_t i = 0; i < count; i++) {
			indices.push_back(i);
		}
		break;
	}
	for (const auto index : indices) {
		self.vertices.push_back(vertices[index]);
		self.tex_coords.push_back(tex_coords[index]);
	}

	return self;
}

// from after Pict2 to before ENDPICT
static Picture2D _picture2d_from_lines(Parser& parser, const mu::Str& name) {
	constexpr std::pair<mu::StrView, Primitive2D::Kind> KINDS[] = {
		{"PST", Primitive2D::Kind::POINTS},
		{"LSQ", Primitive2D::Kind::LINES},
		{"PLL", Primitive2D::Kind::LINE_SEGMENTS},
		{"TRI", Primitive2D::Kind::TRIANGLES},
		{"QST", Primitive2D::Kind::QUAD_STRIPS},
		{"GQS", Primitive2D::Kind::GRADATION_QUAD_STRIPS},
		{"QDR", Primitive2D::Kind::QUADRILATERAL},
		{"PLG", Primitive2D::Kind::POLYGON},
		{"APL", Primitive2D::Kind::APPROACH_LIGHTS},
	};

	Picture2D self { .name = name };
	while (!parser_finished(parser)) {
		const auto kind_name = _parse_name(parser);
		if (kind_name.empty()) {
			continue;
		}

		auto lines = parser_fork_until(parser, "ENDO");
		const auto kind = std::find_if(std::begin(KINDS), std::end(KINDS), [&](const auto& k) { return k.first == kind_name; });
		if (kind == std::end(KINDS)) {
			_warn(lines, mu::str_tmpf("skip unknown shape '{}'", kind_name));
			continue;
		}
		parser_try(name, [&] { self.primitives.push_back(_primitive2d_from_lines(lines, kind->second)); });
	}
	return self;
}

///////////////////////////// what is before PCK /////////////////////////////

// from after TEXMAN TEXTURE to before TEXMAN ENDTEXTURE
static Field::PendingTexture _texture_from_lines(Parser& parser) {
	Field::PendingTexture self { .name = _parse_name(parser), .filter = GpuFilter::LINEAR };

	mu::Str base64;
	size_t unknown_line = SIZE_MAX;
	while (!parser_finished(parser)) {
		if (parser_accept(parser, "TEXMAN TEXTUREFORMAT ") || parser_accept(parser, "TEXMAN TEXTUREFILE ")
			|| parser_accept(parser, "TEXMAN TEXTUREDATA ")) {
			// The data says itself what format it has and where it ends. The file is where the author had it.
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, "TEXMAN TEXTUREFILTER ")) {
			const auto filter = _parse_name(parser);
			if (filter == "NEAREST") {
				self.filter = GpuFilter::NEAREST;
			} else if (filter != "LINEAR") {
				_warn(parser, mu::str_tmpf("unknown texture filter '{}'", filter));
			}
		} else if (parser_accept(parser, "TEXMAN RANDOMNOISE ")) {
			_parse_floats(parser, {&self.random_noise});
		} else if (parser_accept(parser, "TEXMAN ")) {
			base64 += _parse_name(parser);
		} else {
			_skip_unknown_line(parser, unknown_line);
		}
	}

	self.png_data = base64_decode(base64);
	if (self.png_data.empty()) {
		parser_panic(parser, "texture '{}' has no data", self.name);
	}
	return self;
}

// {kind} {key}:{value} {key}:{value}...
static AirRoute::Point _air_route_point_from_line(Parser& parser) {
	using Kind = AirRoute::Point::Kind;

	AirRoute::Point self {};
	if      (parser_accept(parser, "AIRPORT ")) { self.kind = Kind::AIRPORT; }
	else if (parser_accept(parser, "CARRIER ")) { self.kind = Kind::CARRIER; }
	else if (parser_accept(parser, "FIX "))     { self.kind = Kind::FIX; }
	else if (parser_accept(parser, "VOR "))     { self.kind = Kind::VOR; }
	else if (parser_accept(parser, "NDB "))     { self.kind = Kind::NDB; }
	else { parser_panic(parser, "unknown point of an air route"); }

	while (!parser_finished(parser) && !parser_accept(parser, '\n')) {
		if (parser_accept(parser, ' ')) {
		} else if (parser_accept(parser, "ILS:")) {
			self.ils.push_back(parser_token_str(parser));
		} else if (parser_accept(parser, "APPROACH:")) {
			self.approach_distance = _parse_quantity(parser);
		} else if (parser_accept(parser, "DEPTALT:")) {
			self.departure_altitude = _parse_quantity(parser);
		} else if (parser_accept(parser, "LABEL:")) {
			self.label = parser_token_str(parser);
		} else if (parser_accept(parser, "ALT:")) {
			self.altitude = _parse_quantity(parser);
		} else if (const auto word = parser_token_str(parser, mu::memory::tmp()); !word.empty()) {
			_warn(parser, mu::str_tmpf("skip unknown '{}'", word));
		} else {
			parser.pos++; // a tab
		}
	}
	return self;
}

// from after AIRROUTE to before ENDAIRROUTE
static AirRoute _air_route_from_lines(Parser& parser) {
	AirRoute self {};
	while (!parser_finished(parser)) {
		if (parser_accept(parser, "LABEL ")) {
			self.name = _parse_name(parser);
		} else {
			self.points.push_back(_air_route_point_from_line(parser));
		}
	}
	return self;
}

///////////////////////////// what is after PCK /////////////////////////////

// what the things between a line with their kind and END have in common
struct _Item {
	mu::Str fil, tag;
	glm::vec3 translation, rotation;
	FieldID id;
};

// parse_line(parser) returns false if it doesn't know the line either
template<typename Function>
static _Item _parse_item(Parser& parser, Function parse_line) {
	auto lines = parser_fork_until(parser, "END");
	_Item self {};
	size_t unknown_line = SIZE_MAX;
	while (!parser_finished(lines)) {
		if (parser_accept(lines, "POS ")) {
			_parse_pos(lines, self.translation, self.rotation);
		} else if (parser_accept(lines, "ID ")) {
			self.id = (FieldID) parser_token_u8(lines);
			_parse_line_end(lines);
		} else if (parser_accept(lines, "TAG ")) {
			self.tag = _parse_name(lines);
		} else if (parser_accept(lines, "FIL ")) {
			self.fil = _parse_name(lines);
		} else if (!parse_line(lines)) {
			_skip_unknown_line(lines, unknown_line);
		}
	}
	return self;
}

// copies the thing that the item wants from what PCK had, more than one item may want the same
template<typename T>
static T& _place(Parser& parser, const mu::Vec<T>& from, mu::Vec<T>& to) {
	const auto item = _parse_item(parser, [](Parser&) { return false; });
	const auto it = std::find_if(from.begin(), from.end(), [&](const T& thing) { return thing.name == item.fil; });
	if (it == from.end()) {
		parser_panic(parser, "no PCK for '{}'", item.fil);
	}
	auto& placed = to.emplace_back(*it);
	placed.translation = item.translation;
	placed.rotation = item.rotation;
	placed.id = item.id;
	if constexpr (std::is_same_v<T, TerrMesh>) {
		placed.tag = item.tag;
	}
	return placed;
}

template<typename T>
static void _warn_if_not_placed(const Parser& parser, const mu::Vec<T>& from, const mu::Vec<T>& to) {
	for (const auto& thing : from) {
		if (std::none_of(to.begin(), to.end(), [&](const T& placed) { return placed.name == thing.name; })) {
			_warn(parser, mu::str_tmpf("nothing places '{}', leave it out", thing.name));
		}
	}
}

static bool _parse_gob_or_aob_line(Parser& parser, mu::Str& name, int& iff, uint64_t& flags) {
	if (parser_accept(parser, "NAM ")) {
		name = _parse_name(parser);
	} else if (parser_accept(parser, "IFF ")) {
		iff = parser_token_u8(parser);
		_parse_line_end(parser);
	} else if (parser_accept(parser, "FLG ")) {
		flags = parser_token_u64(parser);
		_parse_line_end(parser);
	} else {
		return false;
	}
	return true;
}

static GroundObjSpawn _parse_gob(Parser& parser) {
	GroundObjSpawn self {};
	auto item = _parse_item(parser, [&](Parser& lines) {
		if (parser_accept(lines, "MPN ")) {
			self.path_tag = _parse_name(lines);
		} else if (parser_accept(lines, "MPS\n")) {
			self.mps = true;
		} else if (parser_accept(lines, "PMT\n")) {
			self.is_primary_target = true;
		} else {
			return _parse_gob_or_aob_line(lines, self.name, self.iff, self.flags);
		}
		return true;
	});
	self.pos = item.translation;
	self.rotation = item.rotation;
	self.id = item.id;
	self.tag = std::move(item.tag);
	return self;
}

static AircraftSpawn _parse_aob(Parser& parser) {
	AircraftSpawn self { .landing_gear_is_out = true };
	auto item = _parse_item(parser, [&](Parser& lines) {
		if (parser_accept(lines, "FUEL ")) {
			self.fuel = _parse_quantity(lines);
			_parse_line_end(lines);
		} else if (parser_accept(lines, "SPEED ")) {
			self.speed = _parse_quantity(lines);
			_parse_line_end(lines);
		} else if (parser_accept(lines, "LOWFUEL ")) {
			_parse_floats(lines, {&self.low_fuel});
		} else if (parser_accept(lines, "ACTION FLYAIRROUTE ")) {
			self.action = "FLYAIRROUTE";
			self.air_route = _parse_name(lines);
		} else if (parser_accept(lines, "ACTION CIRCLE\n")) {
			self.action = "CIRCLE";
		} else if (parser_accept(lines, "CMD CTLLDGEA ")) {
			self.landing_gear_is_out = _parse_bool(lines);
		} else {
			return _parse_gob_or_aob_line(lines, self.name, self.iff, self.flags);
		}
		return true;
	});
	self.pos = item.translation;
	self.rotation = item.rotation;
	self.id = item.id;
	self.tag = std::move(item.tag);
	return self;
}

static FieldRegion _parse_rgn(Parser& parser) {
	FieldRegion self {};
	auto item = _parse_item(parser, [&](Parser& lines) {
		if (parser_accept(lines, "ARE ")) {
			_parse_floats(lines, {&self.min.x, &self.min.y, &self.max.x, &self.max.y});
		} else if (parser_accept(lines, "SUB DEADLOCKFREEAP\n")) {
			self.deadlock_free_airport = true;
		} else {
			return false;
		}
		return true;
	});
	self.transformation = transformation_matrix(item.translation, item.rotation);
	self.id = item.id;
	self.tag = std::move(item.tag);
	return self;
}

static FieldGroundPath _parse_pst(Parser& parser) {
	FieldGroundPath self {};
	auto item = _parse_item(parser, [&](Parser& lines) {
		if (parser_accept(lines, "PNT ")) {
			auto& point = self.points.emplace_back();
			_parse_floats(lines, {&point.x, &point.y, &point.z});
			point.y = -point.y; // files have +y up
		} else if (parser_accept(lines, "ISLOOP ")) {
			self.is_loop = _parse_bool(lines);
		} else if (parser_accept(lines, "AREA ")) {
			self.area = _parse_area(lines);
		} else {
			return false;
		}
		return true;
	});
	if (self.points.empty()) {
		parser_panic(parser, "PST has no points");
	}
	self.pos = item.translation;
	self.rotation = item.rotation;
	self.fil = std::move(item.fil);
	self.id = item.id;
	self.tag = std::move(item.tag);
	return self;
}

///////////////////////////// field /////////////////////////////

static Field _field_from_lines(Parser& parser, int depth);

// what PCK had, items place them
struct _Packed {
	mu::Vec<Field> subfields;
	mu::Vec<TerrMesh> terr_meshes;
	mu::Vec<Picture2D> pictures;
	mu::Vec<Mesh> meshes;
};

// PCK "{name}" {number of lines}, and the lines
static void _parse_pck(Parser& parser, _Packed& packed, int depth) {
	mu::Str name;
	if (parser_accept(parser, '"')) {
		name = parser_token_str_with(parser, [](char c) { return c != '"' && c != '\n'; });
		parser_expect(parser, '"');
	} else {
		name = parser_token_str(parser);
	}
	_parse_spaces(parser);
	const auto lines_count = parser_token_u64(parser);
	_parse_line_end(parser);

	// The number is one too high in half of the original files, better look for the end where there is one.
	if (parser_accept(parser, "TerrMesh\n")) {
		auto lines = parser_fork_until(parser, "END");
		parser_try(name, [&] { packed.terr_meshes.push_back(_terr_mesh_from_lines(lines, name)); });
	} else if (parser_accept(parser, "Pict2\n")) {
		auto lines = parser_fork_until(parser, "ENDPICT");
		parser_try(name, [&] { packed.pictures.push_back(_picture2d_from_lines(lines, name)); });
	} else if (parser_peek(parser, "FIELD\n")) {
		auto lines = parser_fork(parser, lines_count);
		parser_try(name, [&] {
			constexpr int MAX_DEPTH = 32; // the originals have 3
			if (depth == MAX_DEPTH) {
				parser_panic(lines, "too many fields in fields");
			}
			parser_expect(lines, "FIELD\n");
			auto subfield = _field_from_lines(lines, depth+1);
			subfield.name = name;
			packed.subfields.push_back(std::move(subfield));
		});
	} else if (parser_peek(parser, "Surf\n") || parser_peek(parser, "SURF\n")) {
		auto lines = parser_fork(parser, lines_count);
		parser_try(name, [&] { packed.meshes.push_back(_mesh_from_srf_str(lines, name)); });
	} else {
		auto lines = parser_fork(parser, lines_count);
		_warn(lines, mu::str_tmpf("skip unknown kind of PCK '{}'", parser_token_str(lines, mu::memory::tmp())));
	}
}

static void _parse_statement(Parser& parser, Field& field, _Packed& packed, int depth, size_t& unknown_line) {
	if (parser_accept(parser, "GND ")) {
		field.ground_color = _parse_color(parser);
		_parse_line_end(parser);
	} else if (parser_accept(parser, "SKY ")) {
		field.sky_color = _parse_color(parser);
		_parse_line_end(parser);
	} else if (parser_accept(parser, "GNDSPECULAR ")) {
		field.ground_specular = _parse_bool(parser);
	} else if (parser_accept(parser, "DEFAREA ")) {
		field.default_area = _parse_area(parser);
	} else if (parser_accept(parser, "BASEELV ")) {
		field.base_elevation = _parse_quantity(parser);
		_parse_line_end(parser);
	} else if (parser_accept(parser, "MAGVAR ")) {
		field.magnetic_variation = glm::radians(_parse_quantity(parser));
		_parse_line_end(parser);
	} else if (parser_accept(parser, "CANRESUME ")) {
		field.can_resume = _parse_bool(parser);
	} else if (parser_accept(parser, "FLDVERSION ")) {
		field.version = parser_token_u64(parser);
		_parse_line_end(parser);
	} else if (parser_accept(parser, "FLDNAME ")) {
		field.title = _parse_name(parser);
	} else if (parser_accept(parser, "TEXMAN TEXTURE ")) {
		auto lines = parser_fork_until(parser, "TEXMAN ENDTEXTURE");
		field.pending_textures.push_back(_texture_from_lines(lines));
	} else if (parser_accept(parser, "AIRROUTE\n")) {
		auto lines = parser_fork_until(parser, "ENDAIRROUTE");
		field.air_routes.push_back(_air_route_from_lines(lines));

	} else if (parser_accept(parser, "PCK ")) {
		_parse_pck(parser, packed, depth);

	} else if (parser_accept(parser, "FLD\n")) {
		_place(parser, packed.subfields, field.subfields);
	} else if (parser_accept(parser, "TER\n")) {
		_place(parser, packed.terr_meshes, field.terr_meshes);
	} else if (parser_accept(parser, "PC2\n") || parser_accept(parser, "PLT\n")) {
		_place(parser, packed.pictures, field.pictures);
	} else if (parser_accept(parser, "SRF\n")) {
		_place(parser, packed.meshes, field.meshes).visible = true;
	} else if (parser_accept(parser, "RGN\n")) {
		field.regions.push_back(_parse_rgn(parser));
	} else if (parser_accept(parser, "PST\n")) {
		field.ground_paths.push_back(_parse_pst(parser));
	} else if (parser_accept(parser, "GOB\n")) {
		field.gobs.push_back(_parse_gob(parser));
	} else if (parser_accept(parser, "AOB\n")) {
		field.aircraft_spawns.push_back(_parse_aob(parser));

	} else if (parser_accept(parser, '\n') == false) {
		_skip_unknown_line(parser, unknown_line);
	}
}

// from after FIELD to the end
static Field _field_from_lines(Parser& parser, int depth) {
	Field field {};
	_Packed packed {};
	size_t unknown_line = SIZE_MAX;

	while (!parser_finished(parser)) {
		const size_t start = parser.pos;
		if (!parser_try(parser.file_path, [&] { _parse_statement(parser, field, packed, depth, unknown_line); })) {
			if (parser.pos == start || parser.str[parser.pos-1] != '\n') {
				parser_skip_after(parser, '\n'); // go on after the line that is wrong
			}
			unknown_line = parser.curr_line;
		}
	}

	_warn_if_not_placed(parser, packed.subfields, field.subfields);
	_warn_if_not_placed(parser, packed.terr_meshes, field.terr_meshes);
	_warn_if_not_placed(parser, packed.pictures, field.pictures);
	_warn_if_not_placed(parser, packed.meshes, field.meshes);
	return field;
}

Field _field_from_fld_str(Parser& parser) {
	parser_expect(parser, "FIELD\n");
	return _field_from_lines(parser, 0);
}

Field field_from_fld_file(mu::StrView fld_file_abs_path) {
	Field field {};
	parser_try(fld_file_abs_path, [&] {
		auto parser = parser_from_file(fld_file_abs_path, mu::memory::tmp());
		field = _field_from_fld_str(parser);
	});
	if (field.name.size() == 0) {
		field.name += mu::file_get_base_name(fld_file_abs_path);
	}

	return field;
}

void pending_texture_load_to_gpu(Field& self, Field::PendingTexture& ptex) {
	if (!gpu_exists()) {
		return;
	}

	auto loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(ptex.png_data.data(), ptex.png_data.size()), true);
	mu_defer(SDL_DestroySurface(loaded)); // also if it's null
	// they may have a palette, or rows with padding
	if (auto surface = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr) {
		mu_defer(SDL_DestroySurface(surface));

		auto& in_map = self.textures[ptex.name];
		if (in_map.handle != nullptr) {
			mu::log_warning("there is more than one texture '{}', take the last", ptex.name);
			gpu_texture_free(in_map);
		}
		in_map = gpu_texture_from_surface(*surface, ptex.filter);
		mu::log_debug("loaded texture {}", ptex.name);
	} else {
		mu::log_warning("failed to decode texture '{}': {}", ptex.name, SDL_GetError());
	}
}

void field_load_to_gpu(Field& self) {
	for (auto& ptex : self.pending_textures) {
		pending_texture_load_to_gpu(self, ptex);
	}
	self.pending_textures.clear();

	for (auto& terr_mesh : self.terr_meshes) {
		terr_mesh_load_to_gpu(terr_mesh);
	}
	for (auto& pict : self.pictures) {
		picture2d_load_to_gpu(pict);
	}
	meshes_find_twins(self.meshes);
	for (auto& mesh : self.meshes) {
		mesh_load_to_gpu(mesh);
	}

	// recurse
	for (auto& subfield : self.subfields) {
		field_load_to_gpu(subfield);
	}
}

void field_unload_from_gpu(Field& self) {
	for (auto& terr_mesh : self.terr_meshes) {
		terr_mesh_unload_from_gpu(terr_mesh);
	}
	for (auto& pict : self.pictures) {
		picture2d_unload_from_gpu(pict);
	}
	for (auto& mesh : self.meshes) {
		mesh_unload_from_gpu(mesh);
	}

	for (auto& [_, texture] : self.textures) {
		gpu_texture_free(texture);
	}
	self.textures.clear();

	// recurse
	for (auto& subfield : self.subfields) {
		field_unload_from_gpu(subfield);
	}
}

mu::Vec<Field*> field_list_recursively(Field& self, mu::memory::Allocator* allocator) {
	mu::Vec<Field*> buf(allocator);
	buf.push_back(&self);

	for (size_t i = 0; i < buf.size(); i++) {
		for (auto& f : buf[i]->subfields) {
			buf.push_back(&f);
		}
	}

	return buf;
}
