#include "world.h"

Scenery scenery_new(const SceneryTemplate& scenery_template) {
	return Scenery {
		.scenery_template = scenery_template,
		.should_be_loaded = true
	};
}

void scenery_load(Scenery& self) {
	self.root_fld = field_from_fld_file(self.scenery_template.fld);
	field_load_to_gpu(self.root_fld);

	self.start_infos = start_info_from_stp_file(self.scenery_template.stp);
	self.should_be_loaded = false;
}

void scenery_unload(Scenery& self) {
	field_unload_from_gpu(self.root_fld);
}

GroundSurface scenery_surface_at(const Scenery& self, float, float) {
	// shortcut: flat ground at y=0 of the default area everywhere, read terr_meshes, pictures
	// and regions of the fields when terrain has to be solid
	return GroundSurface {
		.y = 0,
		.normal = {0, -1, 0},
		.area = self.root_fld.default_area,
	};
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
				if (fld->visible == false) {
					continue;
				}

				fld->transformation *= transformation_matrix(fld->translation, fld->rotation);

				for (auto& subfield : fld->subfields) {
					subfield.transformation = fld->transformation;
				}

				meshes_transform(fld->meshes, fld->transformation);
			}

			// collect tower viewpoints from VIEW_POINT regions
			world.camera.tower_viewpoints.clear();
			for (const Field* fld : all_fields) {
				if (fld->visible == false) {
					continue;
				}
				for (const auto& region : fld->regions) {
					if (region.id == FieldID::TOWER) {
						auto pos = glm::vec3(fld->transformation * region.transformation * glm::vec4{0, 0, 0, 1});
						world.camera.tower_viewpoints.push_back(pos);
					}
				}
			}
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

			// pictures
			for (const auto& picture : fld->pictures) {
				if (picture.visible == false) {
					continue;
				}

				const auto model_transformation = fld->transformation * transformation_matrix(picture.translation, picture.rotation);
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
					if (primitive.max_distance > 0
						&& glm::distance(camera_pos, glm::clamp(camera_pos, primitive.bounds.min, primitive.bounds.max)) > primitive.max_distance) {
						continue;
					}

					GLenum gl_primitive_type;
					switch (primitive.kind) {
					case Primitive2D::Kind::POINTS:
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

					if (primitive.tex_name.size() > 0 && fld->textures.contains(primitive.tex_name)) {
						cp.texture_id = fld->textures.at(primitive.tex_name);
					}

					gnd_pic.list_primitives.push_back(std::move(cp));
				}

				canvas_add(world.canvas, std::move(gnd_pic));
			}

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
				canvas_add_mesh(world, mesh, canvas_around_camera(world, mesh.transformation), { .kind = CanvasMeshOptions::Kind::SCENERY });
				return true;
			});
		}
	}

} // namespace sys
