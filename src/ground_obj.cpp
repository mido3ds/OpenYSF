#include "facade.h"
#include "world.h"

GroundObj ground_obj_new(GroundObjTemplate ground_obj_template, const glm::mat4& transformation) {
	return GroundObj {
		.id = object_id_next(),
		.ground_obj_template = ground_obj_template,
		.translation = glm::vec3(transformation[3]),
		.angles = local_euler_angles_from_mat(transformation),
		.first_heading = heading_of(glm::vec3(transformation[2])),
		.should_be_loaded = true,
	};
}

// Hills with a tunnel or a cave, and hangars under the grass, are nothing but big green faces.
static bool _is_hill(const Model& model) {
	constexpr float AREA_MIN = 10e3f, SHARE_MIN = 0.7f; // m^2. The rest are the black holes. The tower of ATSUGI_AIRBASE is green too, but small
	float green = 0, all = 0;
	meshes_foreach(model.meshes, [&](const Mesh& mesh) {
		for (const auto& face : mesh.faces) {
			glm::vec3 normal {};
			for (size_t i = 2; i < face.vertices_ids.size(); i++) {
				const auto& first = mesh.vertices[face.vertices_ids[0]];
				normal += glm::cross(mesh.vertices[face.vertices_ids[i-1]] - first, mesh.vertices[face.vertices_ids[i]] - first);
			}
			all += glm::length(normal) / 2;
			green += terrain_is_green(face.color) ? glm::length(normal) / 2 : 0;
		}
		return true;
	});
	return green > AREA_MIN && green > SHARE_MIN * all;
}

static Model _model_load(const mu::Str& path, bool is_tree) {
	auto model = path.ends_with(".srf") ? model_from_srf_file(path) : model_from_dnm_file(path);
	if (is_tree) { // files have them in the brightest green, next to ours they would shine
		constexpr glm::vec3 LEAVES {0.22f, 0.30f, 0.15f};
		meshes_foreach(model.meshes, [&](Mesh& mesh) {
			for (auto& face : mesh.faces) {
				face.color = terrain_is_green(face.color) ? glm::vec4(LEAVES, face.color.a) : face.color;
			}
			return true;
		});
	}
	for (auto& mesh : model.meshes) {
		mesh_load_to_gpu(mesh);
	}
	return model;
}

static void _motion_load(GroundObj& self) {
	auto& motion = self.motion;
	const auto get = [&self](const char* key, float fallback) {
		datmap_get_floats(self.dat, key, {&fallback});
		return fallback;
	};
	// MAXSPEED 40km/h
	motion.speed_max = self.spawn.speed_max.value_or(get("MAXSPEED", 0));
	// MAXROTAT 45deg
	motion.turn_rate_max = self.spawn.turn_rate_max.value_or(glm::radians(get("MAXROTAT", 0)));
	// MAXACCEL 8km/h                 each second. Ships take minutes to get fast.
	const auto type = datmap_get_str(self.dat, "GRNDTYPE");
	const bool is_ship = type == "NAVYSHIP";
	self.is_combatant = is_ship || type == "TANK";
	self.is_painted = get("MAXSPEED", 0) > 0;
	motion.accel = get("MAXACCEL", is_ship ? 0.1f : 2.2f);
	// HUGROUND TRUE
	motion.hugs_ground = datmap_get_bool(self.dat, "HUGROUND", false);
}

void ground_obj_load(GroundObj& self) {
	const auto& paths = self.ground_obj_template;
	self.dat = datmap_from_dat_file(self.ground_obj_template.dat);
	const bool is_tree = !datmap_get_bool(self.dat, "GAMEOBJE", true); // nothing else has it
	self.model = _model_load(paths.main, is_tree);
	self.is_hill = !is_tree && _is_hill(self.model);
	if (gpu_exists() && !self.is_hill && facade_is_building(self.model, self.dat)) {
		facade_load_to_gpu(self.model.meshes[0]);
	}
	self.coarse_model = {}; // it may have been another object with it
	if (!paths.coarse_srf.empty() && paths.coarse_srf != paths.main) {
		self.coarse_model = _model_load(paths.coarse_srf, is_tree);
	}

	self.current_aabb = self.initial_aabb = aabb_from_meshes(self.model.meshes);

	ground_obj_load_crash(self);
	ground_obj_load_weapons(self);
	// RACECHKP TRUE                 of a gate, HTRADIUS is its size
	self.race_gate_radius = 0;
	if (datmap_get_bool(self.dat, "RACECHKP", false)) {
		datmap_get_floats(self.dat, "HTRADIUS", {&self.race_gate_radius});
		self.collision_model = {};
	}
	self.nav_aid = nav_aid_from_dat(self.dat);
	self.burning = 0;
	// NOSHADOW TRUE
	self.has_shadow = !datmap_get_bool(self.dat, "NOSHADOW", false);
	self.glide_slope = glide_slope_from_nav_aid(self.nav_aid, self.deck);
	self.carrier = carrier_gear_from_dat(self.dat);
	// SPLYFUEL TRUE
	// SPLYAMMO TRUE
	self.supplies = {datmap_get_bool(self.dat, "SPLYFUEL", false), datmap_get_bool(self.dat, "SPLYAMMO", false)};
	_motion_load(self);

	self.should_be_loaded = false;
}

void ground_obj_unload(GroundObj& self) {
	for (auto* model : {&self.model, &self.coarse_model}) {
		for (auto& mesh : model->meshes) {
			mesh_unload_from_gpu(mesh);
		}
	}
}

// "MPN" of the scenery. With MPS it goes along a path that is moved to where it stands, so tanks and fleets keep their
// formation. Without it it goes to the path itself: sceneries put each of these on a point of the path.
static void _motion_set_path(GroundObj& self, Scenery& scenery) {
	auto& motion = self.motion;
	motion.path.clear();
	motion.path_next = 0;
	motion.height = scenery_surface_at(scenery, self.translation.x, self.translation.z).y - self.translation.y;
	motion.path = self.spawn.path_points;
	motion.path_is_loop = self.spawn.path_is_loop;
	if (motion.path.empty() && self.spawn.path_tag.empty()) {
		return;
	}
	for (const Field* field : field_list_recursively(scenery.root_fld, mu::memory::tmp())) {
		if (!motion.path.empty()) {
			break;
		}
		for (const auto& path : field->ground_paths) {
			if (path.tag != self.spawn.path_tag || path.points.size() < 2) {
				continue;
			}
			const auto m = field->transformation * transformation_matrix(path.pos, path.rotation);
			for (const auto& point : path.points) {
				motion.path.push_back(glm::vec3(m * glm::vec4(point, 1)));
			}
			motion.path_is_loop = path.is_loop;
		}
	}
	const int count = motion.path.size();
	if (count == 0) {
		mu::log_warning("'{}' has no path '{}' to move along", self.ground_obj_template.short_name, self.spawn.path_tag);
		return;
	}

	if (self.spawn.mps) {
		const auto offset = self.translation - motion.path[0];
		for (auto& point : motion.path) {
			point += offset;
		}
		motion.path_next = 1;
		return;
	}
	float nearest = INFINITY;
	for (int i = 0; i < (motion.path_is_loop ? count : count - 1); i++) {
		const auto a = motion.path[i], way = motion.path[(i+1) % count] - a;
		const float t = clamp(glm::dot(self.translation - a, way) / std::max(glm::length2(way), 1e-6f), 0.0f, 1.0f);
		const float distance = glm::distance(self.translation, a + t * way);
		if (distance < nearest - 0.01f) {
			nearest = distance;
			motion.path_next = (i+1) % count;
		}
	}
}

void ground_obj_advance(GroundObj& self, const Scenery& scenery) {
	constexpr float DT = SIM_DT;
	auto& motion = self.motion;
	const int count = motion.path.size();
	motion.turn_rate = 0;

	float speed = self.speed;
	if (count > 0) {
		speed = 0;
		if (motion.path_next < count) {
			speed = motion.speed_max;
			const auto way = motion.path[motion.path_next] - self.translation;
			const float distance = glm::length(glm::vec2(way.x, way.z));
			const float heading = heading_of(self.angles.front);
			const float turn = angle_between(heading, heading_of(way));
			motion.turn_rate = clamp(turn / DT, -motion.turn_rate_max, motion.turn_rate_max);

			// start to turn before the corner, with the radius that it can
			float reach = 2 * self.speed * DT + 1;
			const bool is_last = !motion.path_is_loop && motion.path_next == count - 1;
			if (!is_last && motion.turn_rate_max > 0) {
				const auto next = motion.path[(motion.path_next+1) % count] - motion.path[motion.path_next];
				const float corner = std::abs(angle_between(heading_of(way), heading_of(next)));
				reach = std::max(reach, self.speed / motion.turn_rate_max * std::tan(std::min(corner, 2.0f) / 2));
			}
			if (is_last) {
				speed = std::min(speed, std::sqrt(2 * motion.accel * distance));
			}
			if (distance <= reach) {
				motion.path_next = motion.path_is_loop ? (motion.path_next+1) % count : motion.path_next+1;
			}
		}
		self.speed += clamp(speed - self.speed, -motion.accel * DT, motion.accel * DT);
	}
	if (self.speed == 0) {
		motion.turn_rate = 0;
		return; // most of them, and the ground costs time
	}

	// turn around the vertical axis
	const glm::quat turned = glm::angleAxis(motion.turn_rate * DT, glm::vec3{0, 1, 0});
	auto front = turned * self.angles.front;
	auto up = turned * self.angles.up;
	self.translation += DT * self.speed * front;
	if (count > 0) {
		const auto ground = scenery_surface_at(scenery, self.translation.x, self.translation.z);
		self.translation.y = ground.y - motion.height;
		if (motion.hugs_ground) {
			up = ground.normal;
			front = normalize_or_zero(front - glm::dot(front, up) * up);
		}
	}
	// rounding errors of many steps would make them longer and longer, and move whoever stands on the deck to its edge
	self.angles = LocalEulerAngles { .up = normalize_or_zero(up), .front = normalize_or_zero(front) };
}

glm::vec3 ground_obj_velocity_at(const GroundObj& self, const glm::vec3& pos) {
	return self.angles.front * self.speed + glm::cross(glm::vec3{0, self.motion.turn_rate, 0}, pos - self.translation);
}

// Aircraft on a deck go where it goes. from: its pose before this step
static void _carry_aircraft(World& world, int index, const glm::mat4& from, const glm::mat4& to) {
	const auto& ground_obj = world.ground_objs[index];
	const auto turned = glm::mat3(to) * glm::transpose(glm::mat3(from));
	for (auto& aircraft : world.aircrafts) {
		if (aircraft.deck == index) {
			// by the difference, floats are too coarse for products of matrices far from the origin
			aircraft.translation = ground_obj.translation + turned * (aircraft.translation - glm::vec3(from[3]));
			aircraft.orientation = glm::normalize(glm::quat_cast(turned) * aircraft.orientation);
			const auto velocity = ground_obj_velocity_at(ground_obj, aircraft.translation);
			aircraft.velocity = turned * (aircraft.velocity - aircraft.deck_velocity) + velocity;
			aircraft.deck_velocity = velocity;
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
				for (auto& aircraft : world.aircrafts) {
					aircraft.deck = index_after_removal(aircraft.deck, i);
				}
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

			const auto from = local_euler_angles_matrix(gro.angles, gro.translation);
			if (!gro.damage.destroyed && gro.id == world.vehicle.id) {
				vehicle_advance(world, gro);
			} else if (!gro.damage.destroyed) {
				ground_obj_advance(gro, world.scenery);
			}

			const auto model_transformation = local_euler_angles_matrix(gro.angles, gro.translation);
			if (!gro.deck.vertices.empty() && model_transformation != from) {
				_carry_aircraft(world, i, from, model_transformation);
			}
			gro.current_aabb = aabb_transform(gro.initial_aabb, model_transformation);
			meshes_transform(gro.model.meshes, model_transformation);
		}
	}

	void ground_objs_load(World& world) {
		DEF_SYSTEM

		if (signal_handle(world.signals.scenery_loaded)) {
			world.airports.should_be_loaded = true;
			for (auto& gob : world.ground_objs) {
				gob.should_be_removed = true;
			}

			for (const Field* field : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
				for (const auto& gob : field->gobs) {
					auto tmpl_it = world.ground_obj_templates.find(gob.name);
					if (tmpl_it != world.ground_obj_templates.end()) {
						auto placed = field->transformation * transformation_matrix(gob.pos, gob.rotation);
						placed[3].y += scenery_raised_at(world.scenery, placed[3]);
						world.ground_objs.push_back(ground_obj_new(tmpl_it->second, placed));
						world.ground_objs.back().spawn = gob;
						world.ground_objs.back().scenery_index = gob.scenery_index;
						_motion_set_path(world.ground_objs.back(), world.scenery);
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

			if (!gro.visible || (gro.id == world.vehicle.id && world.camera.mode == CameraMode::Cockpit)) { // seen from the inside
				continue;
			}

			const auto translation = glm::mix(gro.step_start.translation, gro.translation, sim_step_shown(world));
			// shortcut: every wreck is the object itself, burnt and crushed. No file has a model of one.
			const auto shape = glm::scale(glm::vec3{1, gro.damage.destroyed ? 0.4f : 1, 1});
			const float brightness = gro.damage.destroyed ? BURNT_BRIGHTNESS : 1;
			const auto rotation = local_euler_angles_matrix(gro.angles, {});
			const auto placed = glm::translate(translation - world.camera.position) * rotation * shape;
			const float size = canvas_size_on_screen(world, placed, gro.initial_aabb);
			const int shadow = gro.has_shadow ? canvas_shadow_cascades(world, placed, gro.initial_aabb) : 0;
			if (size < TINY_MODEL_SIZE && shadow == 0) {
				continue;
			}

			const auto kind = gro.is_painted || !gro.turrets.empty() ? CanvasMeshKind::VEHICLE
				: gro.is_hill && !gro.damage.destroyed ? CanvasMeshKind::HILL : CanvasMeshKind::BUILDING;
			const int paint = kind == CanvasMeshKind::VEHICLE ? canvas_add(world.canvas, ground_obj_paint(world, gro)) : -1;
			// the coarse one isn't placed by the simulation
			const bool has_facade = world.settings.rendering.detail > 0 && !gro.model.meshes.empty() && gro.model.meshes[0].facade.len > 0; // the coarse one has no windows
			const bool coarse = canvas_model_is_coarse(world, size, shadow) && !gro.coarse_model.meshes.empty() && !has_facade;
			const auto moved = gro.damage.destroyed
				? placed * glm::inverse(rotation) * glm::translate(-gro.translation)
				: glm::translate(translation - gro.translation - world.camera.position);

			// the origin of some is in their middle
			const float ground_y = translation.y + std::max(gro.initial_aabb.max.y, 0.0f) - world.camera.position.y;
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
				if (size >= TINY_MODEL_SIZE) {
					canvas_add_mesh(world, mesh, mesh_placed, kind, brightness, ground_y, 1e6f, paint);
				}
				canvas_add(world.canvas, canvas::Shadow { mesh.gpu_buf.handle, mesh.num_opaque_vertices, mesh_placed, shadow });
				return true;
			});
		}
	}

} // namespace sys
