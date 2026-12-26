#include "world.h"

#include "mission.h"

Scenery scenery_new(const SceneryTemplate& scenery_template) {
	return Scenery {
		.scenery_template = scenery_template,
		.should_be_loaded = true
	};
}

// Places in the world that the ground must stay below as it is in the files: what stands there was put on its triangles.
static void _collect_kept(mu::Vec<glm::vec3>& out, const Field& field, const glm::mat4& around) {
	const auto m = around * transformation_matrix(field.translation, field.rotation);
	const auto add = [&](const glm::mat4& of, const glm::vec3& p) { out.push_back(of * glm::vec4{p, 1}); };
	const auto add_box = [&](const glm::mat4& of, glm::vec2 min, glm::vec2 max) {
		const auto steps = glm::clamp(glm::ceil((max - min) / TERRAIN_CELL_MIN), 1.0f, 100.0f);
		for (float x = 0; x <= steps.x; x++) {
			for (float z = 0; z <= steps.y; z++) {
				const auto p = glm::mix(min, max, glm::vec2{x, z} / steps);
				add(of, {p.x, 0, p.y});
			}
		}
	};
	for (const auto& gob : field.gobs) {
		add(m, gob.pos);
	}
	for (const auto& region : field.regions) {
		add_box(m * region.transformation, glm::min(region.min, region.max), glm::max(region.min, region.max));
	}
	for (const auto& path : field.ground_paths) {
		for (const auto& point : path.points) {
			add(m * transformation_matrix(path.pos, path.rotation), point);
		}
	}
	for (const auto& picture : field.pictures) { // on a terrain, those at 0 are below all of them
		if (const auto of = m * transformation_matrix(picture.translation, picture.rotation); std::abs(of[3].y) > 0.01f) {
			for (const auto& primitive : picture.primitives) {
				glm::vec2 min {INFINITY}, max {-INFINITY};
				for (const auto& vertex : primitive.vertices) {
					min = glm::min(min, vertex);
					max = glm::max(max, vertex);
				}
				if (min.x <= max.x) {
					add_box(of, min, max);
				}
			}
		}
	}
	for (const auto& mesh : field.meshes) {
		add(m, mesh.translation);
	}
	for (const auto& subfield : field.subfields) {
		_collect_kept(out, subfield, m);
	}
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

static void _areas_add(mu::Vec<SceneryGround::Area>& out, const Field& field, const glm::mat4& transformation) {
	for (const auto& path : field.ground_paths) {
		if (path.area == AreaKind::NOAREA || !path.is_loop) {
			continue;
		}
		const auto m = transformation * transformation_matrix(path.pos, path.rotation);
		SceneryGround::Area area { .kind = path.area, .min = glm::vec2{INFINITY}, .max = glm::vec2{-INFINITY} };
		for (const auto& point : path.points) {
			const auto p = m * glm::vec4(point, 1);
			area.polygon.push_back({p.x, p.z});
			area.min = glm::min(area.min, area.polygon.back());
			area.max = glm::max(area.max, area.polygon.back());
		}
		out.push_back(std::move(area));
	}
}

// what the file has there
static AreaKind _area_at(const mu::Vec<SceneryGround::Area>& areas, AreaKind around, glm::vec2 at) {
	for (const auto& area : areas) { // lakes come after the land that they are in
		if (_box_has(area.min, area.max, at) && _polygon_has(area.polygon, at)) {
			around = area.kind;
		}
	}
	return around;
}

// all that _terrains_shape() wants to know about the other fields
struct Surroundings {
	mu::Vec<glm::vec3> kept; // see _collect_kept()
	mu::Vec<SceneryGround::Area> areas;
	AreaKind default_area;
	struct Terrain {
		const TerrMesh* mesh;
		glm::mat4 from_world;
	};
	mu::Vec<Terrain> terrains;
};

static void _surroundings_add(Surroundings& self, const Field& field, const glm::mat4& around) {
	const auto m = around * transformation_matrix(field.translation, field.rotation);
	_areas_add(self.areas, field, m);
	for (const auto& mesh : field.terr_meshes) {
		self.terrains.push_back({ &mesh, glm::inverse(m * transformation_matrix(mesh.translation, mesh.rotation)) });
	}
	for (const auto& subfield : field.subfields) {
		_surroundings_add(self, subfield, m);
	}
}

static void _terrains_shape(Field& field, const glm::mat4& around, const Surroundings& surroundings) {
	const auto m = around * transformation_matrix(field.translation, field.rotation);
	mu::Vec<glm::vec2> keep(mu::memory::tmp());
	for (auto& mesh : field.terr_meshes) {
		const auto from_mesh = m * transformation_matrix(mesh.translation, mesh.rotation);
		const auto to_mesh = glm::inverse(from_mesh);
		const auto is_sea = [&](glm::vec2 at) {
			const auto p = from_mesh * glm::vec4{at.x, 0, at.y, 1};
			if (_area_at(surroundings.areas, surroundings.default_area, {p.x, p.z}) != AreaKind::WATER) {
				return false;
			}
			return std::none_of(surroundings.terrains.begin(), surroundings.terrains.end(), [&](const Surroundings::Terrain& other) {
				const auto q = other.from_world * p;
				float y;
				glm::vec3 normal;
				return other.mesh != &mesh && terr_mesh_surface_at(*other.mesh, {q.x, q.z}, y, normal, false);
			});
		};
		keep.clear();
		for (const auto& place : surroundings.kept) {
			const auto p = to_mesh * glm::vec4{place, 1};
			keep.push_back({p.x, p.z});
		}
		const bool is_at_sea_level = std::abs(from_mesh[3].y) < 0.01f;
		terrain_shape_make(mesh, keep, is_at_sea_level ? is_sea : std::function<bool(glm::vec2)>());
	}
	for (auto& subfield : field.subfields) {
		_terrains_shape(subfield, m, surroundings);
	}
}

void scenery_load(Scenery& self) {
	self.ground = {}; // points into the old fields
	self.root_fld = field_from_fld_file(self.scenery_template.fld);
	if (!self.scenery_template.yfs.empty()) {
		Mission mission; // a flight, the one that comes with a scenery only has ground objects
		mission_from_yfs_file(self.scenery_template.yfs, mission);
		for (auto& gob : mission.ground_objs) {
			self.root_fld.gobs.push_back(std::move(gob));
		}
	}

	// https://en.wikipedia.org/wiki/Fowler-Noll-Vo_hash_function
	auto& hash = self.ground_objs_hash = 2166136261;
	self.num_ground_objs = 0;
	for (Field* field : field_list_recursively(self.root_fld, mu::memory::tmp())) {
		for (auto& gob : field->gobs) {
			field->gobs_of_scenery.push_back(gob.pos);
			gob.scenery_index = self.num_ground_objs++; // counts those without a template too, others may have it
			for (const char c : gob.name) {
				hash = (hash ^ (uint8_t) c) * 16777619;
			}
			hash = (hash ^ '\n') * 16777619;
		}
	}

	self.start_infos = start_info_from_stp_file(self.scenery_template.stp);

	// Before a mission adds something, because the ground has to be the same on all computers that load this scenery.
	Surroundings surroundings { .default_area = self.root_fld.default_area };
	_surroundings_add(surroundings, self.root_fld, glm::mat4(1));
	_collect_kept(surroundings.kept, self.root_fld, glm::mat4(1));
	for (const auto& start : self.start_infos) {
		surroundings.kept.push_back(start.position);
	}
	_terrains_shape(self.root_fld, glm::mat4(1), surroundings);
	field_load_to_gpu(self.root_fld);

	self.should_be_loaded = false;
	self.loads++;
}

void scenery_unload(Scenery& self) {
	land_map_free(self.land_map);
	nature_free(self.nature);
	field_unload_from_gpu(self.root_fld);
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
			for (const auto& heights : mesh.shape.cell_heights) {
				self.top = std::min(self.top, m[3].y - heights.y);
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

	_areas_add(self.areas, field, field.transformation);
}

float scenery_raised_at(const Scenery& self, const glm::vec3& pos) {
	const float refined = scenery_surface_at(self, pos.x, pos.z).y;
	float in_file = 0;
	for (const auto& terrain : self.ground.terrains) {
		if (_box_has(terrain.bounds.min, terrain.bounds.max, {pos.x, pos.z})) {
			const auto p = terrain.inverse * glm::vec4{pos.x, 0, pos.z, 1};
			float y;
			glm::vec3 normal;
			if (terr_mesh_surface_at(*terrain.mesh, {p.x, p.z}, y, normal, false)) {
				in_file = std::min(in_file, y + terrain.transformation[3].y);
			}
		}
	}
	return std::abs(pos.y - in_file) < std::abs(pos.y - refined) ? refined - in_file : 0;
}

// The highest terrain there, if it's not below y, they may overlap.
// shortcut: a terrain that has a pitch or a bank is solid as if it was level, intersect its triangles with
// the vertical line when a field has one, no original does
static bool _terrain_at(const SceneryGround& self, float x, float z, float& y, glm::vec3& normal, bool is_refined = true) {
	bool found = false;
	for (const auto& terrain : self.terrains) {
		if (!_box_has(terrain.bounds.min, terrain.bounds.max, {x, z})) {
			continue;
		}
		const auto p = terrain.inverse * glm::vec4{x, 0, z, 1};
		float height;
		glm::vec3 n;
		if (terr_mesh_surface_at(*terrain.mesh, {p.x, p.z}, height, n, is_refined) && height + terrain.transformation[3].y <= y) {
			y = height + terrain.transformation[3].y;
			normal = glm::mat3(terrain.transformation) * n;
			found = true;
		}
	}
	return found;
}

bool scenery_hides(const Scenery& self, const glm::vec3& from, const glm::vec3& to) {
	constexpr float STEP_MIN = 30;  // metres, also how far from both ends it begins, because they may stand on the ground
	constexpr float MARGIN = 5;     // metres, one sees over what is only a little higher
	constexpr float FARTHEST = 1e6; // metres, no weapon gets there, and much farther away a float doesn't grow by a step anymore
	const float length = glm::distance(from, to);
	if ((from.y < self.ground.top && to.y < self.ground.top) || !(length < FARTHEST)) {
		return false;
	}
	// shortcut: a rock that is steeper than 45 degrees and thin may be missed from high above, take smaller steps when somebody hides there
	for (float at = STEP_MIN; at < length - STEP_MIN;) {
		const auto p = glm::mix(from, to, at / length);
		float y = 0;
		glm::vec3 normal;
		_terrain_at(self.ground, p.x, p.z, y, normal);
		if (p.y > y + MARGIN) {
			return true;
		}
		at += std::max(y - p.y, STEP_MIN);
	}
	return false;
}

LandLook scenery_look_at(const Scenery& self, float x, float z) {
	auto out = land_map_look(self.land_map, land_map_in_file(self.land_map, {x, z}));
	if (out.is_built) {
		return out; // roads and runways lie on the mountains too
	}
	float top = 0;
	for (const auto& terrain : self.ground.terrains) {
		if (!_box_has(terrain.bounds.min, terrain.bounds.max, {x, z})) {
			continue;
		}
		const auto& mesh = *terrain.mesh;
		const auto p = terrain.inverse * glm::vec4{x, 0, z, 1};
		float height;
		glm::vec3 normal;
		if (terr_mesh_surface_at(mesh, {p.x, p.z}, height, normal, false) && height + terrain.transformation[3].y <= top) {
			top = height + terrain.transformation[3].y;
			const auto cell = glm::min(glm::vec2(p.x, p.z) / mesh.scale, glm::vec2(mesh.blocks[0].size(), mesh.blocks.size()) - 1.0f);
			const auto& colors = mesh.blocks[(size_t) cell.y][(size_t) cell.x].faces_color;
			out = {mesh.gradient.enabled ? 0.5f * (mesh.gradient.bottom_color + mesh.gradient.top_color)
				: glm::vec3(colors[colors[0].a != 0 ? 0 : 1]), false, true};
		}
	}
	return out;
}

GroundSurface scenery_surface_at(const Scenery& self, float x, float z, bool is_refined) {
	GroundSurface out {
		.y = 0,
		.normal = {0, -1, 0},
		.area = self.root_fld.default_area,
		.region = FieldID::NONE,
	};

	if (!self.ground.areas.empty()) {
		out.area = _area_at(self.ground.areas, out.area, land_map_in_file(self.land_map, {x, z}));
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

	// naha.fld, newta.fld and yamoto.fld have a sea and no word about it, and in others the land goes on where one sees water
	if (out.area != AreaKind::WATER && out.region == FieldID::NONE && land_map_shows_water(self.land_map, land_map_in_file(self.land_map, {x, z}))) {
		out.area = AreaKind::WATER;
	}

	if (_terrain_at(self.ground, x, z, out.y, out.normal, is_refined)) {
		out.area = AreaKind::LAND;
	}
	return out;
}

namespace sys {

	void scenery_init(World& world) {
		DEF_SYSTEM

		world.scenery_templates = scenery_templates_from_dir(assets_path("scenery"));
		for (const auto& [name, map] : scenery_templates_from_dir(maps_dir() + "/scenery")) {
			world.scenery_templates.try_emplace(name, map); // one of the user with the same name stays
		}
		if (const auto* scenery_template = templates_default(world.scenery_templates, world.settings.default_scenery)) {
			world.scenery = scenery_new(*scenery_template);
		} else {
			mu::log_error("no scenery in '{}'", assets_path("scenery"));
		}
	}

	void scenery_free(World& world) {
		DEF_SYSTEM

		scenery_unload(world.scenery);
	}

	void scenery_update(World& world) {
		DEF_SYSTEM

		auto& self = world.scenery;

		if (self.should_be_loaded) {
			if (!net_is_client(world.network)) { // else it came with WELCOME
				world.is_realistic = world.settings.realistic_flight;
			}
			scenery_unload(self);
			scenery_load(self);
			mission_change_scenery(world);
			replay_clear(world);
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
			land_map_make(self.land_map, all_fields, self.start_infos,
				[&](glm::vec2 in_file) { return _area_at(self.ground.areas, self.root_fld.default_area, in_file); });
			nature_make(self);
			land_map_cells_to_gpu(self.land_map);
		}
	}

	static void _pictures_prepare_render(World& world, const Field& fld) {
		for (const auto& picture : fld.pictures) {
			if (picture.visible == false) {
				continue;
			}

			const auto model_transformation = fld.transformation * transformation_matrix(picture.translation, picture.rotation);
			const auto around_camera = canvas_around_camera(world, model_transformation);
			if (canvas_size_on_screen(world, around_camera, picture.bounds) < TINY_MODEL_SIZE) {
				continue;
			}

			// where the camera is in the picture, matrices of fields only move and turn
			const auto camera_pos = glm::transpose(glm::mat3(model_transformation)) * (world.camera.position - glm::vec3(model_transformation[3]));

			auto gnd_pic = canvas::GndPic {
				.model = around_camera,
				.on_terrain = std::abs(model_transformation[3].y) > 0.01f || model_transformation[1].y < 0.9999f,
				.list_primitives = mu::Vec<canvas::GndPic::Primitive>(&world.canvas.arena),
			};

			for (const auto& primitive : picture.primitives) {
				if (primitive.gpu_buf.len == 0 || primitive.is_in_map) {
					continue;
				}
				if (primitive.max_distance > 0
					&& glm::distance(camera_pos, glm::clamp(camera_pos, primitive.bounds.min, primitive.bounds.max)) > primitive.max_distance) {
					continue;
				}

				SDL_GPUPrimitiveType type;
				switch (primitive.kind) {
				case Primitive2D::Kind::POINTS:
				case Primitive2D::Kind::APPROACH_LIGHTS:
					canvas_add(world.canvas, canvas::Lights {
						.buf = primitive.gpu_buf.handle,
						.buf_len = primitive.gpu_buf.len,
						.model = around_camera,
					});
					continue;
				case Primitive2D::Kind::LINES:
					type = SDL_GPU_PRIMITIVETYPE_LINELIST;
					break;
				case Primitive2D::Kind::LINE_SEGMENTS:
					type = SDL_GPU_PRIMITIVETYPE_LINESTRIP;
					break;
				case Primitive2D::Kind::TRIANGLES:
				case Primitive2D::Kind::QUAD_STRIPS:
				case Primitive2D::Kind::QUADRILATERAL:
				case Primitive2D::Kind::POLYGON:
				case Primitive2D::Kind::GRADATION_QUAD_STRIPS:
					type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
					break;
				default: mu_unreachable();
				}

				canvas::GndPic::Primitive cp {
					.buf = primitive.gpu_buf.handle,
					.buf_len = primitive.gpu_buf.len,
					.type = type,

					.color = primitive.color,
					.gradient_enabled = primitive.kind == Primitive2D::Kind::GRADATION_QUAD_STRIPS,
					.gradient_color2 = primitive.gradient_color2,
					.is_land = primitive.is_land,
				};

				if (primitive.tex_name.size() > 0 && fld.textures.contains(primitive.tex_name)) {
					cp.texture = fld.textures.at(primitive.tex_name);
				}

				gnd_pic.list_primitives.push_back(std::move(cp));
			}

			canvas_add(world.canvas, std::move(gnd_pic));
		}
	}

	// before anything asks what the camera of the big picture sees
	void terrain_windows_move(World& world) {
		DEF_SYSTEM

		for (Field* fld : field_list_recursively(world.scenery.root_fld, mu::memory::tmp())) {
			for (auto& mesh : fld->terr_meshes) {
				const auto place = glm::inverse(fld->transformation * transformation_matrix(mesh.translation, mesh.rotation)) * glm::vec4(world.camera.position, 1);
				terrain_window_move(mesh, {place.x, place.z}, world.settings.rendering.detail, !world.screenshot_path.empty());
			}
		}
	}

	void scenery_prepare_render(World& world) {
		DEF_SYSTEM

		const auto all_fields = field_list_recursively(world.scenery.root_fld, mu::memory::tmp());

		for (Field* fld : all_fields) {
			if (fld->visible == false) {
				continue;
			}

			_pictures_prepare_render(world, *fld);

			// terrains
			for (auto& terr_mesh : fld->terr_meshes) {
				if (terr_mesh.visible == false) {
					continue;
				}

				const auto model_transformation = fld->transformation * transformation_matrix(terr_mesh.translation, terr_mesh.rotation);
				const auto around_camera = canvas_around_camera(world, model_transformation);
				terrain_prepare_render(world, *fld, terr_mesh, around_camera);
				canvas_add(world.canvas, canvas::Shadow { terr_mesh.gpu_buf.handle, terr_mesh.gpu_buf.len, around_camera,
					canvas_shadow_cascades(world, around_camera, terr_mesh.bounds) });
				if (canvas_size_on_screen(world, around_camera, terr_mesh.bounds) < TINY_MODEL_SIZE) {
					continue;
				}

				auto mesh = canvas::Mesh {
					.buf = terr_mesh.gpu_buf.handle,
					.buf_len = terr_mesh.gpu_buf.len,
					.model = around_camera,
					.is_land = terr_mesh.is_land,
				};
				if (terr_mesh.gradient.enabled) {
					mesh.gradient_bottom_y = terr_mesh.gradient.bottom_y;
					mesh.gradient_top_y = terr_mesh.gradient.top_y;
					mesh.gradient_bottom_color = terr_mesh.gradient.bottom_color;
					mesh.gradient_top_color = terr_mesh.gradient.top_color;
				} else if (const auto it = fld->textures.find(terr_mesh.tex_name); it != fld->textures.end()) {
					mesh.texture = it->second;
				}
				world.canvas.meshes.list_land.push_back(std::move(mesh));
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
				const auto around_camera = canvas_around_camera(world, mesh.transformation);
				canvas_add_mesh(world, mesh, around_camera, CanvasMeshKind::SCENERY);
				canvas_add(world.canvas, canvas::Shadow { mesh.gpu_buf.handle, mesh.num_opaque_vertices, around_camera,
					canvas_shadow_cascades(world, around_camera, mesh.bounds) });
				return true;
			});
		}
	}

} // namespace sys
