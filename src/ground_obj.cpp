#include "world.h"

GroundObj ground_obj_new(GroundObjTemplate ground_obj_template, const glm::mat4& transformation) {
	return GroundObj {
		.id = object_id_next(),
		.ground_obj_template = ground_obj_template,
		.translation = glm::vec3(transformation[3]),
		.angles = local_euler_angles_from_mat(transformation),
		.should_be_loaded = true,
	};
}

static Model _model_load(const mu::Str& path) {
	auto model = path.ends_with(".srf") ? model_from_srf_file(path) : model_from_dnm_file(path);
	for (auto& mesh : model.meshes) {
		mesh_load_to_gpu(mesh);
	}
	return model;
}

void ground_obj_load(GroundObj& self) {
	const auto& paths = self.ground_obj_template;
	self.model = _model_load(paths.main);
	self.coarse_model = {}; // it may have been another object with it
	if (!paths.coarse_srf.empty() && paths.coarse_srf != paths.main) {
		self.coarse_model = _model_load(paths.coarse_srf);
	}

	self.current_aabb = self.initial_aabb = aabb_from_meshes(self.model.meshes);

	self.dat = datmap_from_dat_file(self.ground_obj_template.dat);

	ground_obj_load_crash(self);
	self.nav_aid = nav_aid_from_dat(self.dat);
	self.burning = 0;
	// NOSHADOW TRUE
	self.has_shadow = !datmap_get_bool(self.dat, "NOSHADOW", false);

	self.should_be_loaded = false;
}

void ground_obj_unload(GroundObj& self) {
	for (auto* model : {&self.model, &self.coarse_model}) {
		for (auto& mesh : model->meshes) {
			mesh_unload_from_gpu(mesh);
		}
	}
}

namespace sys {

	void ground_objs_init(World& world) {
		DEF_SYSTEM

		signal_listen(world.signals.scenery_loaded);

		world.ground_obj_templates = ground_obj_templates_from_dir(assets_path("ground"));
	}

	void ground_objs_free(World& world) {
		DEF_SYSTEM

		for (auto& gro : world.ground_objs) {
			ground_obj_unload(gro);
		}
	}

	void _ground_objs_reload(World& world) {
		DEF_SYSTEM

		for (auto& gobj : world.ground_objs) {
			if (gobj.should_be_loaded) {
				ground_obj_unload(gobj);
				ground_obj_load(gobj);
				mu::log_debug("loaded '{}'", gobj.ground_obj_template.main);
			}
		}
	}

	void _ground_objs_autoremove(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			if (world.ground_objs[i].should_be_removed) {
				ground_obj_unload(world.ground_objs[i]);
				world.ground_objs.erase(world.ground_objs.begin()+i);
				instruments_ground_obj_removed(world.instruments, i);
				i--;
			}
		}
	}

	void _ground_objs_apply_physics(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			GroundObj& gro = world.ground_objs[i];

			if (!gro.visible) {
				continue;
			}

			if (!gro.damage.destroyed) {
				gro.translation += ((float)SIM_DT * gro.speed) * gro.angles.front;
			}

			const auto model_transformation = local_euler_angles_matrix(gro.angles, gro.translation);
			gro.current_aabb = aabb_transform(gro.initial_aabb, model_transformation);
			meshes_transform(gro.model.meshes, model_transformation);
		}
	}

	void ground_objs_load(World& world) {
		DEF_SYSTEM

		if (signal_handle(world.signals.scenery_loaded)) {
			for (auto& gob : world.ground_objs) {
				gob.should_be_removed = true;
			}

			for (const Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
				for (const auto& gob : field->gobs) {
					auto tmpl_it = world.ground_obj_templates.find(gob.name);
					if (tmpl_it != world.ground_obj_templates.end()) {
						world.ground_objs.push_back(ground_obj_new(
							tmpl_it->second, field->transformation * transformation_matrix(gob.pos, gob.rotation)));
						world.ground_objs.back().spawn = gob;
					} else {
						mu::log_error("tryed to load {} but didn't find it in ground_obj_templates, ignore it", gob.name);
					}
				}
			}
		}

		_ground_objs_reload(world);
		_ground_objs_autoremove(world);
	}

	void ground_objs_update(World& world) {
		DEF_SYSTEM

		_ground_objs_animate(world);
		_ground_objs_apply_physics(world);
	}

	void ground_objs_prepare_render(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			GroundObj& gro = world.ground_objs[i];

			if (!gro.visible) {
				continue;
			}

			const auto translation = glm::mix(gro.step_start.translation, gro.translation, sim_step_shown(world));
			// shortcut: every wreck is the object itself, burnt and crushed. No file has a model of one.
			const auto shape = glm::scale(glm::vec3{1, gro.damage.destroyed ? 0.4f : 1, 1});
			const float brightness = gro.damage.destroyed ? BURNT_BRIGHTNESS : 1;
			const auto rotation = local_euler_angles_matrix(gro.angles, {});
			const auto placed = glm::translate(translation - world.camera.position) * rotation * shape;
			const float size = canvas_size_on_screen(world, world.mats.projection_rotation * placed, gro.initial_aabb);
			if (size < TINY_MODEL_SIZE) {
				continue;
			}

			// the coarse one isn't placed by the simulation
			const bool coarse = size < COARSE_MODEL_SIZE && !gro.coarse_model.meshes.empty();
			const auto moved = gro.damage.destroyed
				? placed * glm::inverse(rotation) * glm::translate(-gro.translation)
				: glm::translate(translation - gro.translation - world.camera.position);

			// shortcut: the ground around the object is flat and as high as its origin, clip it by the terrain when shadows on
			// slopes look wrong
			glm::mat4 to_ground;
			const bool has_shadow = gro.has_shadow && size > SHADOW_MODEL_SIZE && world.settings.rendering.shadows
				&& world.canvas.atmosphere.shadow_strength > 0.01f
				&& canvas_shadow_matrix(world, translation, {0, -1, 0}, to_ground);
			if (has_shadow) {
				to_ground = world.mats.projection_rotation * to_ground;
			}

			meshes_foreach(coarse ? gro.coarse_model.meshes : gro.model.meshes, [&](const Mesh& mesh) {
				if (!mesh.visible) {
					return false;
				}

				if (mesh.render_cnt_axis) {
					canvas_add(world.canvas, canvas::Axis { glm::translate(glm::identity<glm::mat4>(), mesh.cnt) });
				}

				if (mesh.render_pos_axis) {
					canvas_add(world.canvas, canvas::Axis { mesh.transformation });
				}

				const auto mesh_placed = (coarse ? placed : moved) * mesh.transformation;
				canvas_add_mesh(world, mesh, mesh_placed, CanvasMeshKind::MODEL, brightness);
				if (has_shadow) {
					canvas_add(world.canvas, canvas::Shadow {
						.vao = mesh.gl_buf.vao,
						.buf_len = mesh.num_opaque_vertices,
						.projection_view_model = to_ground * mesh_placed,
						.strength = std::min(world.canvas.atmosphere.shadow_strength, 1.0f),
					});
				}
				return true;
			});
		}
	}

} // namespace sys
