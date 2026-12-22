#include "field.h"

#include <limits>

#include <SDL_image.h>

#include "parser.h"

void terr_mesh_load_to_gpu(TerrMesh& self) {
	struct Stride {
		glm::vec3 vertex;
		glm::vec4 color;
		glm::vec3 normal;
		glm::vec2 uv;
	};
	mu::Vec<Stride> buffer(mu::memory::tmp());

	// main triangles
	for (size_t z = 0; z < self.blocks.size(); z++) {
		for (size_t x = 0; x < self.blocks[z].size(); x++) {
			if (self.blocks[z][x].orientation == Block::RIGHT) {
				// face 1
				buffer.push_back(Stride {
					.vertex=glm::vec3{x, -self.nodes_height[z][x], z},
					.color=self.blocks[z][x].faces_color[0],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x+1, -self.nodes_height[z+1][x+1], z+1},
					.color=self.blocks[z][x].faces_color[0],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x, -self.nodes_height[z+1][x], z+1},
					.color=self.blocks[z][x].faces_color[0],
				});

				// face 2
				buffer.push_back(Stride {
					.vertex=glm::vec3{x, -self.nodes_height[z][x], z},
					.color=self.blocks[z][x].faces_color[1],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x+1, -self.nodes_height[z][x+1], z},
					.color=self.blocks[z][x].faces_color[1],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x+1, -self.nodes_height[z+1][x+1], z+1},
					.color=self.blocks[z][x].faces_color[1],
				});
			} else {
				// face 1
				buffer.push_back(Stride {
					.vertex=glm::vec3{x+1, -self.nodes_height[z][x+1], z},
					.color=self.blocks[z][x].faces_color[0],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x+1, -self.nodes_height[z+1][x+1], z+1},
					.color=self.blocks[z][x].faces_color[0],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x, -self.nodes_height[z+1][x], z+1},
					.color=self.blocks[z][x].faces_color[0],
				});

				// face 2
				buffer.push_back(Stride {
					.vertex=glm::vec3{x+1, -self.nodes_height[z][x+1], z},
					.color=self.blocks[z][x].faces_color[1],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x, -self.nodes_height[z+1][x], z+1},
					.color=self.blocks[z][x].faces_color[1],
				});
				buffer.push_back(Stride {
					.vertex=glm::vec3{x, -self.nodes_height[z][x], z},
					.color=self.blocks[z][x].faces_color[1],
				});
			}
		}
	}

	// scale
	for (auto& stride : buffer) {
		stride.vertex.x *= self.scale.x;
		stride.vertex.z *= self.scale.y;
	}

	// compute face normals and XZ-projected UVs from the scaled geometry
	float min_x = std::numeric_limits<float>::max(), max_x = std::numeric_limits<float>::lowest();
	float min_z = std::numeric_limits<float>::max(), max_z = std::numeric_limits<float>::lowest();
	for (const auto& s : buffer) {
		min_x = std::min(min_x, s.vertex.x);
		max_x = std::max(max_x, s.vertex.x);
		min_z = std::min(min_z, s.vertex.z);
		max_z = std::max(max_z, s.vertex.z);
	}
	float range_x = max_x - min_x;
	float range_z = max_z - min_z;

	for (size_t i = 0; i < buffer.size(); i += 3) {
		glm::vec3 v0 = buffer[i+0].vertex;
		glm::vec3 v1 = buffer[i+1].vertex;
		glm::vec3 v2 = buffer[i+2].vertex;
		glm::vec3 normal = glm::normalize(glm::cross(v1 - v0, v2 - v0));
		buffer[i+0].normal = normal;
		buffer[i+1].normal = normal;
		buffer[i+2].normal = normal;

		for (int j = 0; j < 3; j++) {
			auto& s = buffer[i+j];
			s.uv = glm::vec2(
				range_x > 0 ? (s.vertex.x - min_x) / range_x : 0.0f,
				range_z > 0 ? (s.vertex.z - min_z) / range_z : 0.0f
			);
		}
	}

	self.gl_buf = gl_buf_new<glm::vec3, glm::vec4, glm::vec3, glm::vec2>(buffer);
}

void terr_mesh_unload_from_gpu(TerrMesh& self) {
	gl_buf_free(self.gl_buf);
}

void primitive2d_load_to_gpu(Primitive2D& self) {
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
	self.gl_buf = gl_buf_new<glm::vec2, glm::vec2>(buffer);
}

void primitive2d_unload_from_gpu(Primitive2D& self) {
	gl_buf_free(self.gl_buf);
}

void picture2d_load_to_gpu(Picture2D& self) {
	for (auto& primitive : self.primitives) {
		primitive2d_load_to_gpu(primitive);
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

Field _field_from_fld_str(Parser& parser) {
	parser_expect(parser, "FIELD\n");

	Field field {};

	while (true) {
		if (parser_accept(parser, "FLDVERSION ")) {
			// TODO
			mu::log_warning("{}: found FLDVERSION, doesn't support it, skip for now", parser.curr_line+1);
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, "FLDNAME ")) {
			mu::log_warning("{}: found FLDNAME, doesn't support it, skip for now", parser.curr_line+1);
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, "TEXMAN")) {
			parser_expect(parser, " TEXTURE \"");
			auto tex_name = parser_token_str_with(parser, [](char c){ return c != '"'; });
			parser_expect(parser, "\"\n");

			mu::Str tex_format, tex_file;
			GLenum filter_min = GL_LINEAR, filter_mag = GL_LINEAR;

			parser_expect(parser, "TEXMAN TEXTUREFORMAT ");
			tex_format = parser_token_str(parser);
			parser_expect(parser, "\n");

			if (parser_peek(parser, "TEXMAN TEXTUREFILE ")) {
				parser_accept(parser, "TEXMAN TEXTUREFILE \"");
				tex_file = parser_token_str_with(parser, [](char c){ return c != '"'; });
				parser_expect(parser, "\"\n");
			}

			parser_expect(parser, "TEXMAN TEXTUREFILTER ");
			if (parser_accept(parser, "NEAREST")) {
				filter_min = GL_NEAREST;
				filter_mag = GL_NEAREST;
			} else {
				parser_expect(parser, "LINEAR");
			}
			parser_expect(parser, "\n");

			parser_expect(parser, "TEXMAN TEXTUREDATA ");
			auto data_len = parser_token_u64(parser);
			parser_expect(parser, "\n");

			mu::Str b64_str;
			b64_str.reserve(data_len * 4 / 3 + 64);
			while (parser_accept(parser, "TEXMAN ")) {
				if (parser_peek(parser, "ENDTEXTURE\n")) {
					parser_accept(parser, "ENDTEXTURE\n");
					break;
				}
				auto line = parser_token_str_with(parser, [](char c){ return c != '\n'; });
				b64_str += line;
				parser_accept(parser, "\n");
			}

			auto png_data = base64_decode(b64_str);
			if (!png_data.empty()) {
				field.pending_textures.push_back(Field::PendingTexture {
					.name = std::move(tex_name),
					.png_data = std::move(png_data),
					.filter_min = filter_min,
					.filter_mag = filter_mag,
				});
			} else {
				mu::log_warning("{}: empty base64 data for texture '{}'", parser.curr_line+1, tex_name);
			}
		} else {
			break;
		}
	}

	parser_expect(parser, "GND ");
	field.ground_color.r = parser_token_u8(parser) / 255.0f;
	parser_expect(parser, ' ');
	field.ground_color.g = parser_token_u8(parser) / 255.0f;
	parser_expect(parser, ' ');
	field.ground_color.b = parser_token_u8(parser) / 255.0f;
	parser_expect(parser, '\n');

	parser_expect(parser, "SKY ");
	field.sky_color.r = parser_token_u8(parser) / 255.0f;
	parser_expect(parser, ' ');
	field.sky_color.g = parser_token_u8(parser) / 255.0f;
	parser_expect(parser, ' ');
	field.sky_color.b = parser_token_u8(parser) / 255.0f;
	parser_expect(parser, '\n');

	if (parser_accept(parser, "GNDSPECULAR ")) {
		field.ground_specular = parser_token_any(parser, {"TRUE", "FALSE"}) == "TRUE";
		parser_expect(parser, '\n');
	}

	field.default_area = AreaKind::NOAREA;
	if (parser_accept(parser, "DEFAREA ")) {
		const auto default_area_str = parser_token_str(parser, mu::memory::tmp());
		parser_expect(parser, '\n');
		if (default_area_str == "NOAREA") {
			field.default_area = AreaKind::NOAREA;
		} else if (default_area_str == "LAND") {
			field.default_area = AreaKind::LAND;
		} else if (default_area_str == "WATER") {
			field.default_area = AreaKind::WATER;
		} else {
			parser_panic(parser, "unrecognized area '{}'", default_area_str);
		}
	}

	if (parser_accept(parser, "BASEELV ")) {
		// TODO
		mu::log_warning("{}: found BASEELV, doesn't understand it, skip for now", parser.curr_line+1);
		parser_skip_after(parser, '\n');
	}

	if (parser_accept(parser, "MAGVAR ")) {
		// TODO
		mu::log_warning("{}: found MAGVAR, doesn't understand it, skip for now", parser.curr_line+1);
		parser_skip_after(parser, '\n');
	}

	if (parser_accept(parser, "CANRESUME TRUE\n") || parser_accept(parser, "CANRESUME FALSE\n")) {
		// TODO
		mu::log_warning("{}: found CANRESUME, doesn't understand it, skip for now", parser.curr_line+1);
	}

	while (parser_accept(parser, "AIRROUTE\n")) {
		// TODO
		mu::log_warning("{}: found AIRROUTE, doesn't understand it, skip for now", parser.curr_line+1);
		parser_skip_after(parser, "ENDAIRROUTE\n");
	}

	while (parser_accept(parser, "PCK ")) {
		auto name = parser_token_str(parser);
		_str_unquote(name);
		parser_expect(parser, ' ');

		const auto total_lines_count = parser_token_u64(parser);
		parser_expect(parser, '\n');

		const size_t first_line_no = parser.curr_line+1;
		if (parser_peek(parser, "FIELD\n")) {
			auto subparser = parser_fork(parser, total_lines_count);
			auto subfield = _field_from_fld_str(subparser);
			subfield.name = name;

			field.subfields.push_back(subfield);
		} else if (parser_accept(parser, "TerrMesh\n")) {
			TerrMesh terr_mesh { .name=name };

			if (parser_accept(parser, "SPEC TRUE\n") || parser_accept(parser, "SPEC FALSE\n")) {
				// TODO
				mu::log_warning("{}: found SPEC, doesn't understand it, skip for now", parser.curr_line+1);
			}

			if (parser_accept(parser, "TEX MAIN \"")) {
				terr_mesh.tex_name = parser_token_str_with(parser, [](char c){ return c != '"'; });
				parser_expect(parser, "\"\n");
			}

			parser_expect(parser, "NBL ");
			const auto num_blocks_x = parser_token_u64(parser);
			parser_expect(parser, ' ');
			const auto num_blocks_z = parser_token_u64(parser);
			parser_expect(parser, '\n');

			parser_expect(parser, "TMS ");
			terr_mesh.scale.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			terr_mesh.scale.y = parser_token_float(parser);
			parser_expect(parser, '\n');

			if (parser_accept(parser, "CBE ")) {
				terr_mesh.gradient.enabled = true;

				terr_mesh.gradient.top_y = parser_token_float(parser);
				parser_expect(parser, ' ');
				terr_mesh.gradient.bottom_y = -parser_token_float(parser);
				parser_expect(parser, ' ');

				terr_mesh.gradient.top_color.r = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');
				terr_mesh.gradient.top_color.g = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');
				terr_mesh.gradient.top_color.b = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');

				terr_mesh.gradient.bottom_color.r = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');
				terr_mesh.gradient.bottom_color.g = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');
				terr_mesh.gradient.bottom_color.b = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, '\n');
			}

			// NOTE: assumed order in file
			for (auto [side_str, side] : {
				std::pair{"BOT ", &terr_mesh.bottom_side_color},
				std::pair{"RIG ", &terr_mesh.right_side_color},
				std::pair{"TOP ", &terr_mesh.top_side_color},
				std::pair{"LEF ", &terr_mesh.left_side_color},
			}) {
				if (parser_accept(parser, side_str)) {
					side->a = 1;
					side->r = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					side->g = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					side->b = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, '\n');
				}
			}

			// create blocks
			terr_mesh.blocks.resize(num_blocks_z);
			for (auto& row : terr_mesh.blocks) {
				row.resize(num_blocks_x);
			}

			// create nodes
			terr_mesh.nodes_height.resize(num_blocks_z+1);
			for (auto& row : terr_mesh.nodes_height) {
				row.resize(num_blocks_x+1);
			}

			// parse blocks and nodes
			for (size_t z = 0; z < terr_mesh.nodes_height.size(); z++) {
				for (size_t x = 0; x < terr_mesh.nodes_height[z].size(); x++) {
					parser_expect(parser, "BLO ");
					terr_mesh.nodes_height[z][x] = parser_token_float(parser);

					// don't read rest of block if node is on edge/wedge
					if (z == terr_mesh.nodes_height.size()-1 || x == terr_mesh.nodes_height[z].size()-1) {
						parser_skip_after(parser, '\n');
						continue;
					}

					// from here the node has a block
					if (parser_accept(parser, '\n')) {
						continue;
					} else if (parser_accept(parser, " R ")) {
						terr_mesh.blocks[z][x].orientation = Block::RIGHT;
					} else if (parser_accept(parser, " L ")) {
						terr_mesh.blocks[z][x].orientation = Block::LEFT;
					} else {
						parser_panic(parser, "expected either a new line or L or R");
					}

					// face 0
					if (parser_accept(parser, "OFF ") || parser_accept(parser, "0 ")) {
						terr_mesh.blocks[z][x].faces_color[0].a = 0;
					} else if (parser_accept(parser, "ON ") || parser_accept(parser, "1 ")) {
						terr_mesh.blocks[z][x].faces_color[0].a = 1;
					} else {
						parser_skip_after(parser, ' ');
						terr_mesh.blocks[z][x].faces_color[0].a = 1;
					}

					terr_mesh.blocks[z][x].faces_color[0].r = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					terr_mesh.blocks[z][x].faces_color[0].g = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					terr_mesh.blocks[z][x].faces_color[0].b = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');

					// face 1
					if (parser_accept(parser, "OFF ") || parser_accept(parser, "0 ")) {
						terr_mesh.blocks[z][x].faces_color[1].a = 0;
					} else if (parser_accept(parser, "ON ") || parser_accept(parser, "1 ")) {
						terr_mesh.blocks[z][x].faces_color[1].a = 1;
					} else {
						parser_skip_after(parser, ' ');
						terr_mesh.blocks[z][x].faces_color[1].a = 1;
					}

					terr_mesh.blocks[z][x].faces_color[1].r = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					terr_mesh.blocks[z][x].faces_color[1].g = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					terr_mesh.blocks[z][x].faces_color[1].b = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, '\n');
				}
			}

			parser_expect(parser, "END\n");

			field.terr_meshes.push_back(terr_mesh);
		} else if (parser_accept(parser, "Pict2\n")) {
			Picture2D picture { .name=name };

			while (parser_accept(parser, "ENDPICT\n") == false) {
				Primitive2D primitive {};

				auto kind_str = parser_token_str(parser, mu::memory::tmp());
				parser_expect(parser, '\n');

				if (kind_str == "LSQ") {
					primitive.kind = Primitive2D::Kind::LINES;
				} else if (kind_str == "PLG") {
					primitive.kind = Primitive2D::Kind::POLYGON;
				} else if (kind_str == "PLL") {
					primitive.kind = Primitive2D::Kind::LINE_SEGMENTS;
				} else if (kind_str == "PST") {
					primitive.kind = Primitive2D::Kind::POINTS;
				} else if (kind_str == "QDR") {
					primitive.kind = Primitive2D::Kind::QUADRILATERAL;
				} else if (kind_str == "GQS") {
					primitive.kind = Primitive2D::Kind::GRADATION_QUAD_STRIPS;
				} else if (kind_str == "QST") {
					primitive.kind = Primitive2D::Kind::QUAD_STRIPS;
				} else if (kind_str == "TRI") {
					primitive.kind = Primitive2D::Kind::TRIANGLES;
				} else {
					mu::log_warning("{}: invalid pict2 kind={}, skip for now", parser.curr_line+1, kind_str);
					parser_skip_after(parser, "ENDO\n");
					continue;
				}

				if (parser_accept(parser, "DST ")) {
					// TODO
					mu::log_warning("{}: found DST, doesn't understand it, skip for now", parser.curr_line+1);
					parser_skip_after(parser, '\n');
				}

				parser_expect(parser, "COL ");
				primitive.color.r = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');
				primitive.color.g = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, ' ');
				primitive.color.b = parser_token_u8(parser) / 255.0f;
				parser_expect(parser, '\n');

				if (primitive.kind == Primitive2D::Kind::GRADATION_QUAD_STRIPS) {
					parser_expect(parser, "CL2 ");
					primitive.gradient_color2.r = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					primitive.gradient_color2.g = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, ' ');
					primitive.gradient_color2.b = parser_token_u8(parser) / 255.0f;
					parser_expect(parser, '\n');
				}

				mu::Vec<glm::vec2> tmp_verts;
				mu::Vec<glm::vec2> tmp_tex_coords;
				while (parser_accept(parser, "ENDO\n") == false) {
					if (parser_accept(parser, "TXL \"")) {
						primitive.tex_name = parser_token_str_with(parser, [](char c){ return c != '"'; });
						parser_expect(parser, "\"\n");

						while (parser_accept(parser, "TXC ")) {
							glm::vec2 uv {};
							uv.x = parser_token_float(parser);
							parser_expect(parser, ' ');
							uv.y = parser_token_float(parser);
							parser_expect(parser, '\n');

							tmp_tex_coords.push_back(uv);
						}
					} else if (parser_accept(parser, "SPEC TRUE\n") || parser_accept(parser, "SPEC FALSE\n")) {
						// TODO
						mu::log_warning("{}: found SPEC, doesn't understand it, skip for now", parser.curr_line+1);
					} else {
						glm::vec2 vertex {};
						parser_expect(parser, "VER ");
						vertex.x = parser_token_float(parser);
						parser_expect(parser, ' ');
						vertex.y = parser_token_float(parser);
						parser_expect(parser, '\n');

						tmp_verts.push_back(vertex);
					}
				}

				if (tmp_verts.size() == 0) {
					parser_panic(parser, "{}: no vertices", parser.curr_line+1);
				} else if (primitive.kind == Primitive2D::Kind::TRIANGLES && tmp_verts.size() % 3 != 0) {
					parser_panic(parser, "{}: kind is triangle but num of vertices ({}) isn't divisible by 3", parser.curr_line+1, tmp_verts.size());
				} else if (primitive.kind == Primitive2D::Kind::LINES && tmp_verts.size() % 2 != 0) {
					mu::log_error("{}: kind is line but num of vertices ({}) isn't divisible by 2, ignoring last vertex", parser.curr_line+1, tmp_verts.size());
					tmp_verts.pop_back();
					if (tmp_tex_coords.size() > tmp_verts.size()) {
						tmp_tex_coords.pop_back();
					}
				} else if (primitive.kind == Primitive2D::Kind::LINE_SEGMENTS && tmp_verts.size() == 1) {
					parser_panic(parser, "{}: kind is line but has one point", parser.curr_line+1);
				} else if (primitive.kind == Primitive2D::Kind::QUADRILATERAL && tmp_verts.size() % 4 != 0) {
					parser_panic(parser, "{}: kind is quadrilateral but num of vertices ({}) isn't divisible by 4", parser.curr_line+1, tmp_verts.size());
				} else if (primitive.kind == Primitive2D::Kind::QUAD_STRIPS && (tmp_verts.size() >= 4 && tmp_verts.size() % 2 == 0) == false) {
					parser_panic(parser, "{}: kind is quad_strip but num of vertices ({}) isn't in (4,6,8,10,...)", parser.curr_line+1, tmp_verts.size());
				}

				// fill default tex_coords if none provided
				if (tmp_tex_coords.empty()) {
					tmp_tex_coords.resize(tmp_verts.size(), glm::vec2(0, 0));
				}

				// build final vertices (and tex_coords)
				auto push_vert = [&](size_t i) {
					primitive.vertices.push_back(tmp_verts[i]);
					if (i < tmp_tex_coords.size()) {
						primitive.tex_coords.push_back(tmp_tex_coords[i]);
					} else {
						primitive.tex_coords.push_back(glm::vec2(0, 0));
					}
				};

				switch (primitive.kind) {
				case Primitive2D::Kind::QUADRILATERAL:
				{
					for (int i = 0; i < (int)tmp_verts.size() - 3; i += 4) {
						push_vert(i);
						push_vert(i+3);
						push_vert(i+2);

						push_vert(i);
						push_vert(i+2);
						push_vert(i+1);
					}
					break;
				}
				case Primitive2D::Kind::GRADATION_QUAD_STRIPS: // same as QUAD_STRIPS but with extra color
				case Primitive2D::Kind::QUAD_STRIPS:
				{
					for (int i = 0; i < (int)tmp_verts.size() - 2; i += 2) {
						push_vert(i);
						push_vert(i+1);
						push_vert(i+3);

						push_vert(i);
						push_vert(i+2);
						push_vert(i+3);
					}
					break;
				}
				case Primitive2D::Kind::POLYGON:
				{
					auto indices = polygons2d_to_triangles(tmp_verts, mu::memory::tmp());
					for (auto& index : indices) {
						push_vert(index);
					}
					break;
				}
				default:
					for (size_t i = 0; i < tmp_verts.size(); i++) {
						push_vert(i);
					}
					break;
				}

				picture.primitives.push_back(primitive);
			}

			field.pictures.push_back(picture);
		} else if (parser_peek(parser, "Surf\n")) {
			auto subparser = parser_fork(parser, total_lines_count);
			auto mesh = _mesh_from_srf_str(subparser, name);
			field.meshes.push_back(mesh);
		} else {
			parser_panic(parser, "{}: invalid type '{}'", parser.curr_line+1, parser_token_str(parser, mu::memory::tmp()));
		}

		const size_t last_line_no = parser.curr_line+1;
		const size_t curr_lines_count = last_line_no - first_line_no;
		if (curr_lines_count != total_lines_count) {
			mu::log_error("{}: expected {} lines, found {}", last_line_no, total_lines_count, curr_lines_count);
		}

		parser_expect(parser, "\n\n");

		// aomori.fld contains more than 2 empty lines
		while (parser_accept(parser, '\n')) {}
	}

	while (parser_finished(parser) == false) {
		if (parser_accept(parser, "FLD\n")) {
			parser_expect(parser, "FIL ");
			auto name = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(name);
			parser_expect(parser, '\n');

			Field* subfield = nullptr;
			for (auto& sf : field.subfields) {
				if (sf.name == name) {
					subfield = &sf;
					break;
				}
			}
			if (subfield == nullptr) {
				parser_panic(parser, "{}: didn't find FLD with name='{}'", parser.curr_line+1, name);
			}

			parser_expect(parser, "POS ");
			subfield->translation.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			subfield->translation.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			subfield->translation.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			subfield->rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			subfield->rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			subfield->rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');

			parser_expect(parser, "ID ");
			subfield->id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, "\nEND\n");
		} else if (parser_accept(parser, "TER\n")) {
			parser_expect(parser, "FIL ");
			auto name = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(name);
			parser_expect(parser, '\n');

			TerrMesh* terr_mesh = nullptr;
			for (auto& terr : field.terr_meshes) {
				if (terr.name == name) {
					terr_mesh = &terr;
					break;
				}
			}
			if (terr_mesh == nullptr) {
				parser_panic(parser, "{}: didn't find TER with name='{}'", parser.curr_line+1, name);
			}

			parser_expect(parser, "POS ");
			terr_mesh->translation.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			terr_mesh->translation.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			terr_mesh->translation.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			terr_mesh->rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			terr_mesh->rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			terr_mesh->rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');

			parser_expect(parser, "ID ");
			terr_mesh->id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, '\n');

			if (parser_accept(parser, "TAG ")) {
				terr_mesh->tag = parser_token_str(parser);
				_str_unquote(terr_mesh->tag);
				parser_expect(parser, '\n');
			}

			parser_expect(parser, "END\n");
		} else if (parser_accept(parser, "PC2\n") || parser_accept(parser, "PLT\n")) {
			parser_expect(parser, "FIL ");
			auto name = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(name);
			parser_expect(parser, '\n');

			Picture2D* picture = nullptr;
			for (auto& pict : field.pictures) {
				if (pict.name == name) {
					picture = &pict;
					break;
				}
			}
			if (picture == nullptr) {
				parser_panic(parser, "{}: didn't find TER with name='{}'", parser.curr_line+1, name);
			}

			parser_expect(parser, "POS ");
			picture->translation.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			picture->translation.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			picture->translation.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			picture->rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			picture->rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			picture->rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');

			parser_expect(parser, "ID ");
			picture->id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, "\nEND\n");
		} else if (parser_accept(parser, "RGN\n")) {
			FieldRegion region {};

			parser_expect(parser, "ARE ");
			while (parser_accept(parser, ' ')) {}
			region.min.x = parser_token_float(parser);
			while (parser_accept(parser, ' ')) {}
			region.min.y = parser_token_float(parser);
			while (parser_accept(parser, ' ')) {}
			region.max.x = parser_token_float(parser);
			while (parser_accept(parser, ' ')) {}
			region.max.y = parser_token_float(parser);
			parser_expect(parser, '\n');

			if (parser_accept(parser, "SUB DEADLOCKFREEAP\n")) {
				// TODO
				mu::log_warning("{}: found SUB DEADLOCKFREEAP, doesn't understand it, skip for now", parser.curr_line+1);
			}

			parser_expect(parser, "POS ");
			glm::vec3 translation {};
			translation.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			translation.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			translation.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			glm::vec3 rotation {};
			rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');

			region.transformation = glm::identity<glm::mat4>();
			region.transformation = glm::translate(region.transformation, translation);
			region.transformation = glm::rotate(region.transformation, rotation[2], glm::vec3{0, 0, 1});
			region.transformation = glm::rotate(region.transformation, rotation[1], glm::vec3{1, 0, 0});
			region.transformation = glm::rotate(region.transformation, rotation[0], glm::vec3{0, 1, 0});

			parser_expect(parser, "ID ");
			region.id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, '\n');

			if (parser_accept(parser, "TAG ")) {
				region.tag = parser_token_str(parser);
				_str_unquote(region.tag);
				parser_expect(parser, '\n');
			}

			parser_expect(parser, "END\n");

			field.regions.push_back(region);
		} else if (parser_accept(parser, "PST\n")) {
			FieldGroundPath path {};

			parser_expect(parser, "ISLOOP ");
			path.is_loop = parser_token_any(parser, {"TRUE", "FALSE"}) == "TRUE";
			parser_expect(parser, '\n');

			if (parser_accept(parser, "AREA ")) {
				const auto area_str = parser_token_str(parser, mu::memory::tmp());
				parser_expect(parser, '\n');
				if (area_str == "LAND") {
					path.area = AreaKind::LAND;
				} else if (area_str == "WATER") {
					path.area = AreaKind::WATER;
				} else {
					parser_panic(parser, "{}: unrecognized area '{}' in PST", parser.curr_line+1, area_str);
				}
			}

			mu::Vec<glm::vec3> tmp_pts(mu::memory::tmp());
			while (parser_accept(parser, "FIL ") == false) {
				parser_expect(parser, "PNT ");
				glm::vec3 pt {};
				pt.x = parser_token_float(parser);
				parser_expect(parser, ' ');
				pt.y = parser_token_float(parser);
				parser_expect(parser, ' ');
				pt.z = parser_token_float(parser);
				parser_expect(parser, '\n');
				tmp_pts.push_back(pt);
			}

			path.fil = parser_token_str(parser);
			parser_expect(parser, '\n');
			path.points = std::move(tmp_pts);

			if (path.points.size() == 0) {
				parser_panic(parser, "{}: PST has no points", parser.curr_line+1);
			}

			parser_expect(parser, "POS ");
			path.pos.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			path.pos.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			path.pos.z = parser_token_float(parser);
			parser_expect(parser, ' ');
			path.rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			path.rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			path.rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');

			parser_expect(parser, "ID ");
			path.id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, '\n');

			if (parser_accept(parser, "TAG ")) {
				path.tag = parser_token_str(parser);
				_str_unquote(path.tag);
				parser_expect(parser, '\n');
			}

			parser_expect(parser, "END\n");

			field.ground_paths.push_back(std::move(path));
		} else if (parser_accept(parser, "GOB\n")) {
			GroundObjSpawn gob {};

			parser_expect(parser, "POS ");
			gob.pos.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			gob.pos.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			gob.pos.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			gob.rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			gob.rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			gob.rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');

			parser_expect(parser, "ID ");
			gob.id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, '\n');

			if (parser_accept(parser, "TAG")) {
				// TODO don't understand yet TAG, skip it
				parser_skip_after(parser, '\n');

			}

			parser_expect(parser, "NAM ");
			gob.name = parser_token_str(parser);

			// TODO don't understand yet IFF and FLG, skip them
			parser_skip_after(parser, "END\n");

			field.gobs.push_back(std::move(gob));
		} else if (parser_accept(parser, "AOB\n")) {
			// TODO
			mu::log_warning("{}: found AOB, doesn't understand it, skip for now", parser.curr_line+1);
			parser_skip_after(parser, "END\n");
		} else if (parser_accept(parser, "SRF\n")) {
			parser_expect(parser, "FIL ");
			auto name = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(name);
			parser_expect(parser, '\n');

			Mesh* mesh = nullptr;
			for (auto& m : field.meshes) {
				if (m.name == name) {
					mesh = &m;
					break;
				}
			}
			if (mesh == nullptr) {
				parser_panic(parser, "{}: didn't find TER with name='{}'", parser.curr_line+1, name);
			}

			parser_expect(parser, "POS ");
			mesh->translation.x = parser_token_float(parser);
			parser_expect(parser, ' ');
			mesh->translation.y = parser_token_float(parser);
			parser_expect(parser, ' ');
			mesh->translation.z = parser_token_float(parser);
			parser_expect(parser, ' ');

			mesh->rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			mesh->rotation.y = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, ' ');
			mesh->rotation.z = parser_token_float(parser) / YS_MAX * RADIANS_MAX;
			parser_expect(parser, '\n');
			mesh->visible = true;

			parser_expect(parser, "ID ");
			mesh->id = (FieldID) parser_token_u8(parser);
			parser_expect(parser, '\n');

			parser_expect(parser, "END\n");
		} else if (parser_accept(parser, '\n')) {
			// aomori.fld adds extra spaces
		} else {
			parser_panic(parser, "{}: found invalid type = '{}'", parser.curr_line+1, parser_token_str(parser, mu::memory::tmp()));
		}
	}

	return field;
}

Field field_from_fld_file(mu::StrView fld_file_abs_path) {
	auto parser = parser_from_file(fld_file_abs_path, mu::memory::tmp());

	auto field = _field_from_fld_str(parser);
	if (field.name.size() == 0) {
		field.name += mu::file_get_base_name(fld_file_abs_path);
	}

	return field;
}

void pending_texture_load_to_gpu(Field& self, Field::PendingTexture& ptex) {
	if (glGenTextures == nullptr) {
		return; // same as gl_buf_new
	}

	auto rw = SDL_RWFromMem(ptex.png_data.data(), (int)ptex.png_data.size());
	if (auto surface = IMG_Load_RW(rw, 1)) {
		mu_defer(SDL_FreeSurface(surface));

		GLuint tex_id {};
		GLenum fmt = surface->format->BytesPerPixel == 3 ? GL_RGB : GL_RGBA;

		glGenTextures(1, &tex_id);
		glBindTexture(GL_TEXTURE_2D, tex_id);
			glTexImage2D(GL_TEXTURE_2D, 0, fmt, surface->w, surface->h, 0, fmt, GL_UNSIGNED_BYTE, surface->pixels);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, ptex.filter_min);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, ptex.filter_mag);
		glBindTexture(GL_TEXTURE_2D, 0);

		self.textures[ptex.name] = tex_id;
		mu::log_debug("loaded texture {}", ptex.name);
	} else {
		mu::log_warning("failed to decode texture '{}': {}", ptex.name, IMG_GetError());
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

	for (auto& [_, tex_id] : self.textures) {
		glDeleteTextures(1, &tex_id);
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
