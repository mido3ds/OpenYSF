#include "model.h"

#include <float.h>

#include "parser.h"

void mesh_load_to_gpu(Mesh& self) {
	struct Stride {
		glm::vec3 vertex;
		glm::vec4 color;
		glm::vec3 normal;
	};
	mu::Vec<Stride> buffer(mu::memory::tmp());
	for (const auto& face : self.faces) {
		auto face_normal = face.normal;
		// compute from first 3 vertices when SRF file has zero normal
		if (glm::length(face_normal) < 0.0001f && face.vertices_ids.size() >= 3) {
			auto& v0 = self.vertices[face.vertices_ids[0]];
			auto& v1 = self.vertices[face.vertices_ids[1]];
			auto& v2 = self.vertices[face.vertices_ids[2]];
			face_normal = glm::normalize(glm::cross(v1 - v0, v2 - v0));
		}
		for (size_t i = 0; i < face.vertices_ids.size(); i++) {
			buffer.push_back(Stride {
				.vertex=self.vertices[face.vertices_ids[i]],
				.color=face.color,
				.normal=face_normal,
			});
		}
	}
	self.gl_buf = gl_buf_new<glm::vec3, glm::vec4, glm::vec3>(buffer);

	for (auto& child : self.children) {
		mesh_load_to_gpu(child);
	}
}

void mesh_unload_from_gpu(Mesh& self) {
	gl_buf_free(self.gl_buf);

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

	// V {x} {y} {z}[ R]\n
	while (parser_accept(parser, "V ")) {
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
	mu::Vec<bool> faces_unshaded_light_source(mu::memory::tmp());
	while (parser_accept(parser, "F\n")) {
		Face face {};
		bool parsed_color = false,
			parsed_normal = false,
			parsed_vertices = false,
			is_light_source = false;

		while (!parser_accept(parser, "E\n")) {
			if (parser_accept(parser, "C ")) {
				if (parsed_color) {
					mu::panic("'{}': found more than one color", name);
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
					union {
						uint32_t as_long;
						struct { uint8_t r, b, g, padding; } as_struct;
					} packed_color;
					static_assert(sizeof(packed_color) == sizeof(uint32_t));
					packed_color.as_long = num;

					face.color.r = packed_color.as_struct.r / 255.0f;
					face.color.g = packed_color.as_struct.g / 255.0f;
					face.color.b = packed_color.as_struct.b / 255.0f;
					mu_assert(packed_color.as_struct.padding == 0);
				}

				parser_expect(parser, '\n');
			} else if (parser_accept(parser, "N ")) {
				if (parsed_normal) {
					mu::panic("'{}': found more than one normal", name);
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
			} else if (parser_accept(parser, 'V')) {
				// V {x}...
				mu::Vec<uint32_t> polygon_vertices_ids(mu::memory::tmp());
				while (parser_accept(parser, ' ')) {
					auto id = parser_token_u64(parser);
					if (id >= mesh.vertices.size()) {
						mu::panic("'{}': id={} out of bounds={}", name, id, mesh.vertices.size());
					}
					polygon_vertices_ids.push_back((uint32_t) id);
				}
				parser_expect(parser, '\n');

				if (parsed_vertices) {
					mu::log_error("'{}': found more than one vertices line, ignore others", name);
				} else {
					parsed_vertices = true;

					if (polygon_vertices_ids.size() < 3) {
						mu::log_error("'{}': face has count of ids={}, it should be >= 3", name, polygon_vertices_ids.size());
					}

					face.vertices_ids = polygons_to_triangles(mesh.vertices, polygon_vertices_ids, face.center);
					if (face.vertices_ids.size() % 3 != 0) {
						mu::Vec<glm::vec3> orig_vertices(mu::memory::tmp());
						for (auto id : polygon_vertices_ids) {
							orig_vertices.push_back(mesh.vertices[id]);
						}
						mu::Vec<glm::vec3> new_vertices(mu::memory::tmp());
						for (auto id : face.vertices_ids) {
							new_vertices.push_back(mesh.vertices[id]);
						}
						mu::log_error("{}:{}: num of vertices_ids must have been divisble by 3 to be triangles, but found {}, original vertices={}, new vertices={}", name, parser.curr_line+1,
							face.vertices_ids.size(), orig_vertices, new_vertices);
					}
				}
			} else if (parser_accept(parser, "B\n")) {
				if (is_light_source) {
					mu::log_error("'{}': found more than 1 B for same face", name);
				}
				is_light_source = true;
			} else {
				parser_panic(parser, "'{}': unexpected line", name);
			}
		}

		if (!parsed_color) {
			mu::log_error("'{}': face has no color", name);
		}
		if (!parsed_normal) {
			mu::log_error("'{}': face has no normal", name);
		}
		if (!parsed_vertices) {
			mu::log_error("'{}': face has no vertices", name);
		}

		faces_unshaded_light_source.push_back(is_light_source);
		mesh.faces.push_back(face);
	}

	size_t zz_count = 0;
	while (true) {
		if (parser_accept(parser, '\n')) {
			// nothing
		} else if (parser_accept(parser, "GE") || parser_accept(parser, "ZE") || parser_accept(parser, "GL")) {
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, "GF")) { // [GF< {u64}>+\n]+
			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					mu::panic("'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
				}
				mesh.gfs.push_back(id);
			}
			parser_expect(parser, '\n');
		} else if (parser_accept(parser, "ZA")) { // [ZA< {u64} {u8}>+\n]+
			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					mu::panic("'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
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
					mu::panic("'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
				}
				mesh.zls.push_back(id);
			}
			parser_expect(parser, '\n');
		} else if  (parser_accept(parser, "ZZ")) { // [ZZ< {u64}>+\n]
			zz_count++;
			if (zz_count > 1) {
				mu::panic("'{}': found {} > 1 ZZs", name, zz_count);
			}

			while (parser_accept(parser, ' ')) {
				auto id = parser_token_u64(parser);
				if (id >= mesh.faces.size()) {
					mu::panic("'{}': out of range faceid={}, range={}", name, id, mesh.faces.size());
				}
				mesh.zzs.push_back(id);
			}
			parser_expect(parser, '\n');
		} else {
			break;
		}
	}

	size_t unshaded_count = 0;
	for (auto unshaded : faces_unshaded_light_source) {
		if (unshaded) {
			unshaded_count++;
		}
	}
	mesh.is_light_source = (unshaded_count == faces_unshaded_light_source.size());

	return mesh;
}

void _model_adjust_after_loading(Model& self) {
	for (auto& mesh : self.meshes) {
		mesh.transformation = glm::identity<glm::mat4>();
	}

	// for each mesh: vertex -= mesh.CNT, mesh.children.each.cnt += mesh.cnt
	meshes_foreach(self.meshes, [](Mesh& mesh) {
		mesh.transformation = glm::translate(mesh.transformation, mesh.translation);
		mesh.transformation = glm::rotate(mesh.transformation, mesh.rotation[2], glm::vec3{0, 0, 1});
		mesh.transformation = glm::rotate(mesh.transformation, mesh.rotation[1], glm::vec3{1, 0, 0});
		mesh.transformation = glm::rotate(mesh.transformation, mesh.rotation[0], glm::vec3{0, 1, 0});

		for (auto& v : mesh.vertices) {
			v -= mesh.cnt;
		}

		for (auto& child : mesh.children) {
			child.cnt += mesh.cnt;
			child.transformation = mesh.transformation;
		}

		return true;
	});
}

Model model_from_dnm_file(mu::StrView dnm_file_abs_path) {
	auto parser = parser_from_file(dnm_file_abs_path, mu::memory::tmp());
	Model model {};

	parser_expect(parser, "DYNAMODEL\nDNMVER ");
	const uint8_t dnm_version = parser_token_u8(parser);
	if (dnm_version > 2) {
		mu::panic("unsupported version {}", dnm_version);
	}
	parser_expect(parser, '\n');

	mu::Map<mu::Str, Mesh> meshes {};
	while (parser_accept(parser, "PCK ")) {
		auto name = parser_token_str(parser, mu::memory::tmp());
		parser_expect(parser, ' ');
		const auto pck_expected_no_lines = parser_token_u64(parser);
		parser_expect(parser, '\n');

		const auto pck_first_lineno = parser.curr_line;

		auto subparser = parser_fork(parser, pck_expected_no_lines);
		const auto mesh = _mesh_from_srf_str(subparser, name);
		while (parser_accept(parser, "\n")) {}

		const auto current_lineno = parser.curr_line;
		const auto pck_found_linenos = current_lineno - pck_first_lineno - 1;
		if (pck_found_linenos != pck_expected_no_lines) {
			mu::log_error("'{}':{} expected {} lines in PCK, found {}", name, current_lineno, pck_expected_no_lines, pck_found_linenos);
		}

		meshes[name] = mesh;
	}

	mu::Map<mu::Str, mu::Vec<mu::Str>> mesh_name_to_children_names(mu::memory::tmp());
	while (parser_accept(parser, "SRF ")) {
		auto name = parser_token_str(parser);
		if (!(name.starts_with("\"") && name.ends_with("\""))) {
			mu::panic("name must be in \"\" found={}", name);
		}
		_str_unquote(name);
		parser_expect(parser, '\n');

		parser_expect(parser, "FIL ");
		auto fil = parser_token_str(parser, mu::memory::tmp());
		parser_expect(parser, '\n');
		auto it = meshes.find(fil);
		if (it == meshes.end()) {
			mu::panic("'{}': line referenced undeclared surf={}", name, fil);
		}
		auto& [_k, surf] = *it;

		surf.name = name;

		parser_expect(parser, "CLA ");
		surf.animation_type = (AnimationClass) parser_token_u8(parser);
		parser_expect(parser, '\n');

		parser_expect(parser, "NST ");
		auto num_stas = parser_token_u64(parser);
		surf.animation_states.reserve(num_stas);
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
			sta.rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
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

		bool read_pos = false, read_cnt = false, read_rel_dep = false, read_nch = false;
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
				surf.rotation.x = -parser_token_float(parser) / YS_MAX * RADIANS_MAX;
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
				parser_skip_after(parser, '\n');
			} else if (parser_accept(parser, "REL DEP\n")) {
				read_rel_dep = true;
			} else if (parser_accept(parser, "NCH ")) {
				read_nch = true;

				const auto num_children = parser_token_u64(parser);
				parser_expect(parser, '\n');
				children_names.reserve(num_children);

				for (size_t i = 0; i < num_children; i++) {
					parser_expect(parser, "CLD ");
					auto child_name = parser_token_str(parser);
					if (!(child_name.starts_with("\"") && child_name.ends_with("\""))) {
						mu::panic("'{}': child_name must be in \"\" found={}", name, child_name);
					}
					_str_unquote(child_name);
					children_names.push_back(child_name);
					parser_expect(parser, '\n');
				}
			} else {
				break;
			}
		}
		mesh_name_to_children_names[name] = children_names;

		if (read_pos == false) {
			parser_panic(parser, "failed to find POS");
		}
		if (read_cnt == false) {
			parser_panic(parser, "failed to find CNT");
		}
		if (read_rel_dep == false) {
			// aircraft/cessna172r.dnm doesn't have REL DEP
			mu::log_error("'{}':{} failed to find REL DEP", name, parser.curr_line+1);
		}
		if (read_nch == false) {
			parser_panic(parser, "failed to find NCH");
		}

		// reinsert with name instead of FIL
		meshes[name] = std::move(surf);
		if (meshes.erase(fil) == 0) {
			parser_panic(parser, "must be able to remove {} from meshes", name, fil);
		}

		parser_expect(parser, "END\n");
	}
	// aircraft/cessna172r.dnm doesn't have final END
	if (parser_finished(parser) == false) {
		parser_expect(parser, "END\n");
	}

	// add children to their parents
	for (auto& [name, parent] : meshes) {
		for (auto& child_name : mesh_name_to_children_names.at(name)) {
			auto& child = meshes.at(child_name);

			if (child.name == parent.name) {
				mu::log_warning("SURF {} references itself", child_name);
			} else {
				parent.children.push_back(std::move(child));
			}

			meshes.erase(child_name);
		}
	}

	// top level nodes = nodes without parents
	for (auto& [_, mesh] : meshes) {
		model.meshes.push_back(std::move(mesh));
	}

	_model_adjust_after_loading(model);

	return model;
}

Model model_from_srf_file(mu::StrView srf_file_abs_path) {
	auto main_srf_parser = parser_from_file(srf_file_abs_path, mu::memory::tmp());

	auto i = srf_file_abs_path.find_last_of('/') + 1;
	auto j = srf_file_abs_path.size() - 4;
	auto name = srf_file_abs_path.substr(i, j-i);

	Model model {
		.meshes = { _mesh_from_srf_str(main_srf_parser, name) }
	};

	_model_adjust_after_loading(model);

	return model;
}
