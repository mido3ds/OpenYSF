#include "world.h"

#include "parser.h"

Scenery scenery_new(const SceneryTemplate& scenery_template) {
	return Scenery {
		.scenery_template = scenery_template,
		.should_be_loaded = true
	};
}

// .yfs is a flight, the one that comes with a scenery only has ground objects
static mu::Vec<GroundObjSpawn> _ground_objs_from_yfs_file(mu::StrView path) {
	mu::Vec<GroundObjSpawn> out;
	parser_try(path, [&] {
		auto parser = parser_from_file(path);
		bool has_unknown = false;
		bool in_object = false;
		while (!parser_finished(parser)) {
			const bool ok = parser_try(path, [&] {
				if (parser_accept(parser, "GROUNDOB ")) {
					in_object = false;
					out.push_back(GroundObjSpawn { .name = parser_token_str(parser) });
					in_object = true;
				} else if (in_object && parser_accept(parser, "GNDPOSIT")) {
					out.back().pos = parser_token_vec3(parser);
					out.back().pos.y = -out.back().pos.y; // files have +y up
				} else if (in_object && parser_accept(parser, "GNDATTIT")) {
					out.back().rotation = glm::radians(parser_token_vec3(parser));
				} else if (in_object && parser_accept(parser, "IDENTIFY")) {
					while (parser_accept(parser, ' ')) {}
					out.back().iff = parser_token_u8(parser);
				} else if (in_object && parser_accept(parser, "PRTARGET")) {
					out.back().is_primary_target = true;
				} else if (!parser_peek(parser, '\n') && !has_unknown) {
					has_unknown = true;
					mu::log_warning("{}:{}: skip '{}', only ground objects are read", path, parser.curr_line+1, parser_token_str(parser));
				}
			});
			if (!ok && in_object) { // nobody knows where it is, the others are fine
				out.pop_back();
				in_object = false;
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

static SceneryGround::Bounds _bounds_of(const glm::mat4& transformation, glm::vec2 min, glm::vec2 max) {
	SceneryGround::Bounds self { .min = glm::vec2{INFINITY}, .max = glm::vec2{-INFINITY} };
	if (transformation[1].y < 0.9999f) { // not level
		return {glm::vec2{-INFINITY}, glm::vec2{INFINITY}};
	}
	constexpr float MARGIN = 1; // m, for the rounding
	for (const auto corner : {min, max, glm::vec2{min.x, max.y}, glm::vec2{max.x, min.y}}) {
		const auto p = transformation * glm::vec4{corner.x, 0, corner.y, 1};
		self.min = glm::min(self.min, glm::vec2{p.x, p.z} - MARGIN);
		self.max = glm::max(self.max, glm::vec2{p.x, p.z} + MARGIN);
	}
	return self;
}

static void _ground_add(SceneryGround& self, const Field& field) {
	for (const auto& mesh : field.terr_meshes) {
		if (mesh.visible) {
			const auto m = field.transformation * transformation_matrix(mesh.translation, mesh.rotation);
			const auto size = mesh.scale * glm::vec2(mesh.blocks.empty() ? 0 : mesh.blocks[0].size(), mesh.blocks.size());
			self.terrains.push_back(SceneryGround::Terrain {
				.mesh = &mesh, .transformation = m, .inverse = glm::inverse(m), .bounds = _bounds_of(m, {0, 0}, size),
			});
			for (const auto& row : mesh.nodes_height) {
				for (const float height : row) {
					self.top = std::min(self.top, m[3].y - height);
				}
			}
		}
	}

	for (const auto& region : field.regions) {
		if (region.id == FieldID::RUNWAY || region.id == FieldID::TAXIWAY || region.id == FieldID::AIRPORT_AREA) {
			const auto m = field.transformation * region.transformation;
			const auto min = glm::min(region.min, region.max), max = glm::max(region.min, region.max);
			self.regions.push_back(SceneryGround::Region {
				.id = region.id, .min = min, .max = max, .inverse = glm::inverse(m), .bounds = _bounds_of(m, min, max),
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

	for (const auto& region : self.ground.regions) {
		const bool is_airport = region.id == FieldID::AIRPORT_AREA; // a runway or taxiway in it says more
		if (out.region == FieldID::RUNWAY || (is_airport && out.region != FieldID::NONE)) {
			continue;
		}
		if (!_box_has(region.bounds.min, region.bounds.max, {x, z})) {
			continue;
		}
		const auto p = region.inverse * glm::vec4{x, 0, z, 1};
		if (_box_has(region.min, region.max, {p.x, p.z})) {
			out.region = region.id;
			if (!is_airport) { // slapstick.fld has runways that float on water
				out.area = AreaKind::LAND;
			}
		}
	}

	// the highest one, they may overlap
	// shortcut: a terrain that has a pitch or a bank is solid as if it was level, intersect its triangles with
	// the vertical line when a field has one, no original does
	for (const auto& terrain : self.ground.terrains) {
		if (!_box_has(terrain.bounds.min, terrain.bounds.max, {x, z})) {
			continue;
		}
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
		if (const auto* scenery_template = templates_default(world.scenery_templates, world.settings.default_scenery)) {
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
			effects_clear(world);
			signal_fire(world.signals.scenery_loaded);
			world.projectiles.clear();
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

	static void _pictures_prepare_render(World& world, const Field& fld) {
		for (const auto& picture : fld.pictures) {
			if (picture.visible == false) {
				continue;
			}

			const auto model_transformation = fld.transformation * transformation_matrix(picture.translation, picture.rotation);
			const auto projection_view_model = canvas_projection_view_model(world, model_transformation);
			if (canvas_size_on_screen(world, projection_view_model, picture.bounds) < TINY_MODEL_SIZE) {
				continue;
			}

			// where the camera is in the picture, matrices of fields only move and turn
			const auto camera_pos = glm::transpose(glm::mat3(model_transformation)) * (world.camera.position - glm::vec3(model_transformation[3]));

			auto gnd_pic = canvas::GndPic {
				.projection_view_model = projection_view_model,
				.model = model_transformation,
				.on_terrain = std::abs(model_transformation[3].y) > 0.01f || model_transformation[1].y < 0.9999f,
				.list_primitives = mu::Vec<canvas::GndPic::Primitive>(&world.canvas.arena),
			};

			for (const auto& primitive : picture.primitives) {
				if (primitive.gl_buf.len == 0) {
					continue;
				}
				if (primitive.max_distance > 0
					&& glm::distance(camera_pos, glm::clamp(camera_pos, primitive.bounds.min, primitive.bounds.max)) > primitive.max_distance) {
					continue;
				}

				GLenum gl_primitive_type;
				switch (primitive.kind) {
				case Primitive2D::Kind::POINTS:
				case Primitive2D::Kind::APPROACH_LIGHTS:
					canvas_add(world.canvas, canvas::Lights {
						.vao = primitive.gl_buf.vao,
						.buf_len = primitive.gl_buf.len,
						.projection_view_model = projection_view_model,
					});
					continue;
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

		for (const Field* fld : all_fields) {
			if (fld->visible == false) {
				continue;
			}

			_pictures_prepare_render(world, *fld);

			// terrains
			for (const auto& terr_mesh : fld->terr_meshes) {
				if (terr_mesh.visible == false) {
					continue;
				}

				const auto model_transformation = fld->transformation * transformation_matrix(terr_mesh.translation, terr_mesh.rotation);
				const auto projection_view_model = canvas_projection_view_model(world, model_transformation);
				if (canvas_size_on_screen(world, projection_view_model, terr_mesh.bounds) < TINY_MODEL_SIZE) {
					continue;
				}

				if (terr_mesh.gradient.enabled) {
					canvas_add(world.canvas, canvas::GradientMesh {
						.vao = terr_mesh.gl_buf.vao,
						.buf_len = terr_mesh.gl_buf.len,
						.projection_view_model = projection_view_model,
						.model_normal = glm::mat3(model_transformation),

						.gradient_bottom_y = terr_mesh.gradient.bottom_y,
						.gradient_top_y = terr_mesh.gradient.top_y,
						.gradient_bottom_color = terr_mesh.gradient.bottom_color,
						.gradient_top_color = terr_mesh.gradient.top_color,
					});
				} else {
					auto mesh = canvas::Mesh {
						.vao = terr_mesh.gl_buf.vao,
						.buf_len = terr_mesh.gl_buf.len,
						.projection_view_model = projection_view_model,
						.model_normal = glm::mat3(model_transformation),
					};

					if (!terr_mesh.tex_name.empty()) {
						auto it = fld->textures.find(terr_mesh.tex_name);
						if (it != fld->textures.end()) {
							mesh.texture_id = it->second;
						}
					}

					world.canvas.meshes.list_scenery.push_back(std::move(mesh));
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

				// mesh.transformation has the one of its field already
				canvas_add_mesh(world, mesh, canvas_around_camera(world, mesh.transformation), CanvasMeshKind::SCENERY);
				return true;
			});
		}
	}

} // namespace sys
