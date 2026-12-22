#include "world.h"

#include "parser.h"

Scenery scenery_new(const SceneryTemplate& scenery_template) {
	return Scenery {
		.scenery_template = scenery_template,
		.should_be_loaded = true
	};
}

static glm::vec3 _parse_vec3(Parser& parser) {
	glm::vec3 out;
	for (int i = 0; i < 3; i++) {
		while (parser_accept(parser, ' ')) {}
		out[i] = parser_token_float(parser);
		out[i] *= parser_accept_unit(parser);
	}
	return out;
}

// .yfs is a flight, the one that comes with a scenery only has ground objects
static mu::Vec<GroundObjSpawn> _ground_objs_from_yfs_file(mu::StrView path) {
	mu::Vec<GroundObjSpawn> out;
	parser_try(path, [&] {
		auto parser = parser_from_file(path);
		bool has_unknown = false;
		while (!parser_finished(parser)) {
			if (parser_accept(parser, "GROUNDOB ")) {
				out.push_back(GroundObjSpawn { .name = parser_token_str(parser) });
			} else if (!out.empty() && parser_accept(parser, "GNDPOSIT ")) {
				out.back().pos = _parse_vec3(parser);
				out.back().pos.y = -out.back().pos.y; // files have +y up
			} else if (!out.empty() && parser_accept(parser, "GNDATTIT ")) {
				out.back().rotation = glm::radians(_parse_vec3(parser));
			} else if (!out.empty() && parser_accept(parser, "IDENTIFY ")) {
				out.back().iff = parser_token_u8(parser);
			} else if (!out.empty() && parser_accept(parser, "PRTARGET")) {
				out.back().is_primary_target = true;
			} else if (!parser_peek(parser, '\n') && !has_unknown) {
				has_unknown = true;
				mu::log_warning("{}:{}: skip '{}', only ground objects are read", path, parser.curr_line+1, parser_token_str(parser));
			}
			parser_skip_after(parser, '\n');
		}
	});
	return out;
}

void scenery_load(Scenery& self) {
	self.ground = {}; // points into the old fields
	self.root_fld = field_from_fld_file(self.scenery_template.fld);
	field_load_to_gpu(self.root_fld);
	if (!self.scenery_template.yfs.empty()) {
		for (auto& gob : _ground_objs_from_yfs_file(self.scenery_template.yfs)) {
			self.root_fld.gobs.push_back(std::move(gob));
		}
	}

	self.start_infos = start_info_from_stp_file(self.scenery_template.stp);
	self.should_be_loaded = false;
}

void scenery_unload(Scenery& self) {
	field_unload_from_gpu(self.root_fld);
}

static bool _box_has(glm::vec2 min, glm::vec2 max, glm::vec2 point) {
	return point.x >= min.x && point.x <= max.x && point.y >= min.y && point.y <= max.y;
}

// https://en.wikipedia.org/wiki/Even-odd_rule
static bool _polygon_has(const mu::Vec<glm::vec2>& polygon, glm::vec2 point) {
	bool inside = false;
	for (size_t i = 0; i < polygon.size(); i++) {
		const auto a = polygon[i], b = polygon[i == 0 ? polygon.size()-1 : i-1];
		if ((a.y > point.y) != (b.y > point.y) && point.x < a.x + (b.x - a.x) * (point.y - a.y) / (b.y - a.y)) {
			inside = !inside;
		}
	}
	return inside;
}

static void _ground_add(SceneryGround& self, const Field& field) {
	for (const auto& mesh : field.terr_meshes) {
		if (mesh.visible) {
			const auto m = field.transformation * transformation_matrix(mesh.translation, mesh.rotation);
			self.terrains.push_back(SceneryGround::Terrain { .mesh = &mesh, .transformation = m, .inverse = glm::inverse(m) });
		}
	}

	for (const auto& region : field.regions) {
		if (region.id == FieldID::RUNWAY || region.id == FieldID::TAXIWAY) {
			self.regions.push_back(SceneryGround::Region {
				.id = region.id,
				.min = glm::min(region.min, region.max),
				.max = glm::max(region.min, region.max),
				.inverse = glm::inverse(field.transformation * region.transformation),
			});
		}
	}

	for (const auto& path : field.ground_paths) {
		if (path.area == AreaKind::NOAREA || !path.is_loop) {
			continue;
		}
		const auto m = field.transformation * transformation_matrix(path.pos, path.rotation);
		SceneryGround::Area area { .kind = path.area, .min = glm::vec2{INFINITY}, .max = glm::vec2{-INFINITY} };
		for (const auto& point : path.points) {
			const auto p = m * glm::vec4(point, 1);
			area.polygon.push_back({p.x, p.z});
			area.min = glm::min(area.min, area.polygon.back());
			area.max = glm::max(area.max, area.polygon.back());
		}
		self.areas.push_back(std::move(area));
	}
}

GroundSurface scenery_surface_at(const Scenery& self, float x, float z) {
	GroundSurface out {
		.y = 0,
		.normal = {0, -1, 0},
		.area = self.root_fld.default_area,
		.region = FieldID::NONE,
	};

	// lakes come after the land that they are in
	for (const auto& area : self.ground.areas) {
		if (_box_has(area.min, area.max, {x, z}) && _polygon_has(area.polygon, {x, z})) {
			out.area = area.kind;
		}
	}

	// slapstick.fld has runways that float on water
	for (const auto& region : self.ground.regions) {
		const auto p = region.inverse * glm::vec4{x, 0, z, 1};
		if (out.region != FieldID::RUNWAY && _box_has(region.min, region.max, {p.x, p.z})) {
			out.region = region.id;
			out.area = AreaKind::LAND;
		}
	}

	// the highest one, they may overlap
	// shortcut: a terrain that has a pitch or a bank is solid as if it was level, intersect its triangles with
	// the vertical line when a field has one, no original does
	for (const auto& terrain : self.ground.terrains) {
		const auto p = terrain.inverse * glm::vec4{x, 0, z, 1};
		float y;
		glm::vec3 normal;
		if (terr_mesh_surface_at(*terrain.mesh, {p.x, p.z}, y, normal)) {
			y += terrain.transformation[3].y;
			if (y <= out.y) {
				out.y = y;
				out.normal = glm::mat3(terrain.transformation) * normal;
				out.area = AreaKind::LAND;
			}
		}
	}

	return out;
}

namespace sys {

	void scenery_init(World& world) {
		DEF_SYSTEM

		world.scenery_templates = scenery_templates_from_dir(assets_path("scenery"));
		if (const auto* scenery_template = templates_default(world.scenery_templates, "SMALL_MAP")) {
			world.scenery = scenery_new(*scenery_template);
		} else {
			mu::log_error("no scenery in '{}'", assets_path("scenery"));
		}
	}

	void scenery_free(World& world) {
		DEF_SYSTEM

		field_unload_from_gpu(world.scenery.root_fld);
	}

	void scenery_update(World& world) {
		DEF_SYSTEM

		auto& self = world.scenery;

		if (self.should_be_loaded) {
			scenery_unload(self);
			scenery_load(self);
			signal_fire(world.signals.scenery_loaded);
		}

		if (self.root_fld.should_be_transformed) {
			self.root_fld.should_be_transformed = false;

			// after loading, which replaces all the fields
			const auto all_fields = field_list_recursively(self.root_fld, mu::memory::tmp());

			// transform fields
			self.root_fld.transformation = glm::identity<glm::mat4>();
			for (Field* fld : all_fields) {
				fld->transformation *= transformation_matrix(fld->translation, fld->rotation);

				for (auto& subfield : fld->subfields) {
					subfield.transformation = fld->transformation;
				}

				meshes_transform(fld->meshes, fld->transformation);
			}

			// collect tower viewpoints from VIEW_POINT regions, and what is solid
			world.camera.tower_viewpoints.clear();
			self.ground = {};
			for (const Field* fld : all_fields) {
				if (fld->visible == false) {
					continue;
				}
				_ground_add(self.ground, *fld);
				for (const auto& region : fld->regions) {
					if (region.id == FieldID::TOWER) {
						auto pos = glm::vec3(fld->transformation * region.transformation * glm::vec4{0, 0, 0, 1});
						world.camera.tower_viewpoints.push_back(pos);
					}
				}
			}
		}
	}

	static void _pictures_prepare_render(World& world, const Field& fld, bool elevated) {
		for (const auto& picture : fld.pictures) {
			const auto model_transformation = fld.transformation * transformation_matrix(picture.translation, picture.rotation);
			const bool is_elevated = model_transformation[3].y < -0.01f;
			if (picture.visible == false || is_elevated != elevated) {
				continue;
			}

			auto projection_view_model = world.mats.projection_view * model_transformation;
			if (is_elevated) {
				// The terrain under it has the same height. Rounding moves them by up to a few centimetres when they are near,
				// because their coordinates are big, and by a few of the smallest steps of the depth buffer when they are far.
				constexpr float LIFT = 0.05f; // metres
				constexpr float DEPTH_BIAS = 5e-7f;
				projection_view_model = world.mats.projection_view
					* glm::translate(glm::identity<glm::mat4>(), glm::vec3(0, -LIFT, 0)) * model_transformation;
				for (int i = 0; i < 4; i++) {
					projection_view_model[i].z -= DEPTH_BIAS * projection_view_model[i].w;
				}
			}

			auto gnd_pic = canvas::GndPic {
				.projection_view_model = projection_view_model,
				.list_primitives = mu::Vec<canvas::GndPic::Primitive>(&world.canvas.arena),
				.is_elevated = is_elevated,
			};

			for (const auto& primitive : picture.primitives) {
				if (primitive.gl_buf.len == 0) {
					continue;
				}
				if (primitive.max_distance > 0) {
					const auto center = glm::vec3(model_transformation * glm::vec4(primitive.center.x, 0, primitive.center.y, 1));
					if (glm::distance(world.camera.position, center) - primitive.radius > primitive.max_distance) {
						continue;
					}
				}

				GLenum gl_primitive_type;
				switch (primitive.kind) {
				case Primitive2D::Kind::POINTS:
				case Primitive2D::Kind::APPROACH_LIGHTS:
					gl_primitive_type = GL_POINTS;
					break;
				case Primitive2D::Kind::LINES:
					gl_primitive_type = GL_LINES;
					break;
				case Primitive2D::Kind::LINE_SEGMENTS:
					gl_primitive_type = GL_LINE_STRIP;
					break;
				case Primitive2D::Kind::TRIANGLES:
				case Primitive2D::Kind::QUAD_STRIPS:
				case Primitive2D::Kind::QUADRILATERAL:
				case Primitive2D::Kind::POLYGON:
				case Primitive2D::Kind::GRADATION_QUAD_STRIPS:
					gl_primitive_type = GL_TRIANGLES;
					break;
				default: mu_unreachable();
				}

				canvas::GndPic::Primitive cp {
					.vao = primitive.gl_buf.vao,
					.buf_len = primitive.gl_buf.len,
					.gl_primitive_type = gl_primitive_type,

					.color = primitive.color,
					.gradient_enabled = primitive.kind == Primitive2D::Kind::GRADATION_QUAD_STRIPS,
					.gradient_color2 = primitive.gradient_color2,
				};

				if (primitive.tex_name.size() > 0 && fld.textures.contains(primitive.tex_name)) {
					cp.tex_enabled = true;
					cp.texture_id = fld.textures.at(primitive.tex_name);
				}

				gnd_pic.list_primitives.push_back(std::move(cp));
			}

			canvas_add(world.canvas, std::move(gnd_pic));
		}
	}

	void scenery_prepare_render(World& world) {
		DEF_SYSTEM

		const auto all_fields = field_list_recursively(world.scenery.root_fld, mu::memory::tmp());

		// endless, so the ones of subfields don't count
		canvas_add(world.canvas, canvas::Ground {
			.color = world.scenery.root_fld.ground_color,
		});

		// the ones on the ground first, the others may cover them
		for (const bool elevated : {false, true}) {
			for (const Field* fld : all_fields) {
				if (fld->visible) {
					_pictures_prepare_render(world, *fld, elevated);
				}
			}
		}

		for (const Field* fld : all_fields) {
			if (fld->visible == false) {
				continue;
			}

			// terrains
			for (const auto& terr_mesh : fld->terr_meshes) {
				if (terr_mesh.visible == false) {
					continue;
				}

				const auto model_transformation = fld->transformation * transformation_matrix(terr_mesh.translation, terr_mesh.rotation);

				if (terr_mesh.gradient.enabled) {
					canvas_add(world.canvas, canvas::GradientMesh {
						.vao = terr_mesh.gl_buf.vao,
						.buf_len = terr_mesh.gl_buf.len,
						.projection_view_model = world.mats.projection_view * model_transformation,
						.model_normal = glm::transpose(glm::inverse(glm::mat3(model_transformation))),

						.gradient_bottom_y = terr_mesh.gradient.bottom_y,
						.gradient_top_y = terr_mesh.gradient.top_y,
						.gradient_bottom_color = terr_mesh.gradient.bottom_color,
						.gradient_top_color = terr_mesh.gradient.top_color,
					});
				} else {
					auto mesh = canvas::Mesh {
						.vao = terr_mesh.gl_buf.vao,
						.buf_len = terr_mesh.gl_buf.len,
						.projection_view_model = world.mats.projection_view * model_transformation,
						.model_normal = glm::transpose(glm::inverse(glm::mat3(model_transformation)))
					};

					if (!terr_mesh.tex_name.empty()) {
						auto it = fld->textures.find(terr_mesh.tex_name);
						if (it != fld->textures.end()) {
							mesh.texture_id = it->second;
							mesh.tex_enabled = true;
						}
					}

					canvas_add(world.canvas, std::move(mesh));
				}
			}

			// meshes
			meshes_foreach(fld->meshes, [&](const Mesh& mesh) {
				if (mesh.visible == false) {
					return false;
				}

				if (mesh.render_cnt_axis) {
					canvas_add(world.canvas, canvas::Axis { glm::translate(glm::identity<glm::mat4>(), mesh.cnt) });
				}

				if (mesh.render_pos_axis) {
					canvas_add(world.canvas, canvas::Axis { mesh.transformation });
				}

				canvas_add(world.canvas, canvas::Mesh {
					.vao = mesh.gl_buf.vao,
					.buf_len = mesh.gl_buf.len,
					// mesh.transformation has the one of its field already
					.projection_view_model = world.mats.projection_view * mesh.transformation,
					.model_normal = glm::transpose(glm::inverse(glm::mat3(mesh.transformation)))
				});

				return true;
			});
		}
	}

} // namespace sys
