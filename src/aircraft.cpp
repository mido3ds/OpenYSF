#include "world.h"

Aircraft aircraft_new(AircraftTemplate aircraft_template) {
	return Aircraft {
		.aircraft_template = aircraft_template,
		.should_be_loaded = true,
	};
}

void aircraft_load(Aircraft& self) {
	self.model = model_from_dnm_file(self.aircraft_template.dnm);

	for (auto& mesh : self.model.meshes) {
		mesh_load_to_gpu(mesh);
	}

	self.cockpit_model = model_from_srf_file(self.aircraft_template.cockpit);
	for (auto& mesh : self.cockpit_model.meshes) {
		mesh_load_to_gpu(mesh);
	}

	self.has_propellers = self.has_afterburner = self.has_high_throttle_mesh = false;
	meshes_foreach(self.model.meshes, [&self](Mesh& mesh) {
		switch (mesh.animation_type) {
		case AnimationClass::AIRCRAFT_SPINNER_PROPELLER:
		case AnimationClass::AIRCRAFT_SPINNER_PROPELLER_Z:
			self.has_propellers = true;
			break;
		case AnimationClass::AIRCRAFT_AFTERBURNER_REHEAT:
			self.has_afterburner = true;
			break;
		case AnimationClass::AIRCRAFT_HIGH_THROTTLE:
			self.has_high_throttle_mesh = true;
			break;
		default:
			break;
		}

		return true;
	});

	self.current_aabb = self.initial_aabb = aabb_from_meshes(self.model.meshes);

	self.dat = datmap_from_dat_file(self.aircraft_template.dat);

	// mass
	// WEIGHCLN 19.0t                #WEIGHT CLEAN
	self.mass.clean = 15.0f;
	if (datmap_get_floats(self.dat, "WEIGHCLN", {&self.mass.clean})) { self.mass.clean /= 1e6; }
	// WEIGFUEL  5.0t                #WEIGHT OF FUEL
	self.mass.fuel = 5.0f;
	if (datmap_get_floats(self.dat, "WEIGFUEL", {&self.mass.fuel}))  { self.mass.fuel /= 1e6; }
	// WEIGLOAD  4.5t                #WEIGHT OF PAYLOAD
	self.mass.load = 4.5f;
	if (datmap_get_floats(self.dat, "WEIGLOAD", {&self.mass.load}))  { self.mass.load /= 1e6; }

	// engine power, assume engines are equal
	// REALPROP 0 MAXPOWER       3060HP      # 1 argument.  Maximum horse power or J/s
	self.engine.max_power = 3060;
	datmap_get_floats(self.dat, "REALPROP 0 MAXPOWER", {&self.engine.max_power});

	// REALPROP 0 IDLEPOWER      30HP        # 1 argument.  Idling horse power or J/s
	self.engine.idle_power = 30;
	datmap_get_floats(self.dat, "REALPROP 0 IDLEPOWER", {&self.engine.idle_power});

	// FUELMILI  0.45kg               # FUEL CONSUMPTION at military power
	self.engine.fuel_mili = 0.45f;
	if (datmap_get_floats(self.dat, "FUELMILI", {&self.engine.fuel_mili})) { self.engine.fuel_mili /= 1000; }
	// FUELABRN  6.5kg                # FUEL CONSUMPTION additional with afterburner
	self.engine.fuel_abrn = 0.0f;
	if (datmap_get_floats(self.dat, "FUELABRN", {&self.engine.fuel_abrn})) { self.engine.fuel_abrn /= 1000; }

	// MAXSPEED 480km/h              #MAXIMUM SPEED
	self.max_velocity = 133;
	datmap_get_floats(self.dat, "MAXSPEED", {&self.max_velocity});

	// WINGAREA 91m^2                #WING AREA
	self.wing_area = 91;
	datmap_get_floats(self.dat, "WINGAREA", {&self.wing_area});

	// Cl
	// REALPROP 0 CL 0deg 0.2 15deg 1.2      # 4 argument.  AOA1 cl1 AOA2 cl2   (Approximated by a linear function)
	{
		float aoa1 = 0, cl1 = 0.2, aoa2 = 15, cl2 = 1.2;
		datmap_get_floats(self.dat, "REALPROP 0 CL", {&aoa1, &cl1, &aoa2, &cl2});
		self.cl_consts.linear = linear_func_new({aoa1, cl1}, {aoa2, cl2});
		self.cl_consts.quad_funcs_dirty = true;
	}

	// CRITAOAP  20deg               #CRITICAL AOA POSITIVE
	self.cl_consts.aoa_crit_pos = 20;
	datmap_get_floats(self.dat, "CRITAOAP", {&self.cl_consts.aoa_crit_pos});

	// CRITAOAM -15deg               #CRITICAL AOA NEGATIVE
	self.cl_consts.aoa_crit_neg = -15;
	datmap_get_floats(self.dat, "CRITAOAM", {&self.cl_consts.aoa_crit_neg});

	// Cd
	// REALPROP 0 CD -5deg 0.006 20deg 0.4   # 4 argument.  AOAminCd minCd AOA1 cd1 (Approximated by a quadratic function)
	{
		float aoa_min = -5, cd_min = 0.006f, aoa1 = 20, cl1 = 0.4f;
		datmap_get_floats(self.dat, "REALPROP 0 CD", {&aoa_min, &cd_min, &aoa1, &cl1});
		self.cd_consts = quad_func_new({aoa_min, cd_min}, {aoa1, cl1});
	}

	// MXIPTAOA 20.0deg              #MAX INPUT AOA
	self.pitch_input_max = 20;
	datmap_get_floats(self.dat, "MXIPTAOA", {&self.pitch_input_max});

	// MXIPTSSA 5.0deg               #MAX INPUT SSA
	self.yaw_input_max = 5;
	datmap_get_floats(self.dat, "MXIPTSSA", {&self.yaw_input_max});

	// MXIPTROL 60.0deg              #MAX INPUT ROLL
	self.roll_input_max = 60;
	datmap_get_floats(self.dat, "MXIPTROL", {&self.roll_input_max});

	float mass_kg = (self.mass.clean + self.mass.fuel + self.mass.load) * 1e6f;
	glm::vec3 size = self.initial_aabb.max - self.initial_aabb.min;
	float ix = (1.0f/12.0f) * mass_kg * (size.y*size.y + size.z*size.z);
	float iy = (1.0f/12.0f) * mass_kg * (size.x*size.x + size.z*size.z);
	float iz = (1.0f/12.0f) * mass_kg * (size.x*size.x + size.y*size.y);
	self.inertia_tensor_inv = glm::inverse(glm::mat3(
		ix, 0, 0,
		0, iy, 0,
		0, 0, iz
	));

	// wheelbase from DAT gear positions (Z-distance: nose→main gear midpoint)
	{
		glm::vec3 nose{0}, left{0}, right{0};
		bool has_nose  = datmap_get_floats(self.dat, "WHELGEAR",  {&nose.x, &nose.y, &nose.z});
		bool has_left  = datmap_get_floats(self.dat, "LEFTGEAR",  {&left.x, &left.y, &left.z});
		bool has_right = datmap_get_floats(self.dat, "RIGHGEAR",  {&right.x, &right.y, &right.z});
		if (has_nose && has_left && has_right) {
			float main_z = (left.z + right.z) * 0.5f;
			self.wheelbase = std::abs(nose.z - main_z);
		}
	}

	// COCKPITP  0.0m  1.15m  3.80m  #COCKPIT POSITION
	self.cockpit_pos = {0, 1, 1};
	datmap_get_floats(self.dat, "COCKPITP", {&self.cockpit_pos.x, &self.cockpit_pos.y, &self.cockpit_pos.z});
	self.cockpit_pos.y = -self.cockpit_pos.y; // files have +y up

	self.excameras = datmap_get_excameras(self.dat);

	self.should_be_loaded = false;
}

LocalEulerAngles aircraft_angles(const Aircraft& self) {
	return local_euler_angles_from_quat(self.orientation);
}

void aircraft_unload(Aircraft& self) {
	for (auto& mesh : self.model.meshes) {
		mesh_unload_from_gpu(mesh);
	}
	for (auto& mesh : self.cockpit_model.meshes) {
		mesh_unload_from_gpu(mesh);
	}
}

void aircraft_set_start(Aircraft& self, const StartInfo& start_info) {
	self.translation = start_info.position;
	self.orientation = glm::quat_cast(transformation_matrix({}, start_info.attitude));
	self.controls.gear.command = self.controls.gear.actual = start_info.landing_gear_is_out? 1.0f : 0.0f;
	self.controls.throttle = start_info.throttle;
	self.engine.speed_percent = start_info.throttle;
	self.velocity = aircraft_angles(self).front * start_info.speed;
	self.angular_velocity = {};
}

Aircraft& aircraft_add(World& world, const AircraftTemplate& aircraft_template) {
	const int tracked_index = player_index(world);
	world.aircrafts.push_back(aircraft_new(aircraft_template)); // may move all of them
	if (tracked_index != -1) {
		world.camera.aircraft = &world.aircrafts[tracked_index];
	}
	return world.aircrafts.back();
}

int player_index(const World& world) {
	for (int i = 0; i < world.aircrafts.size(); i++) {
		if (world.camera.aircraft == &world.aircrafts[i]) {
			return i;
		}
	}
	return -1;
}

namespace sys {

	void _aircrafts_reload(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < world.aircrafts.size(); i++) {
			if (world.aircrafts[i].should_be_loaded) {
				aircraft_unload(world.aircrafts[i]);
				aircraft_load(world.aircrafts[i]);
				mu::log_debug("loaded '{}'", world.aircrafts[i].aircraft_template.short_name);
			}
		}
	}

	void _aircrafts_remove(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < world.aircrafts.size(); i++) {
			if (world.aircrafts[i].should_be_removed) {
				if (world.aircrafts[i].audio_playback_id != 0) {
					audio_device_stop_by_id(world.audio_device, world.aircrafts[i].audio_playback_id);
					world.aircrafts[i].audio_playback_id = 0;
				}

				const int tracked_model_index = player_index(world);

				aircraft_unload(world.aircrafts[i]);
				world.aircrafts.erase(world.aircrafts.begin()+i);

				if (tracked_model_index > 0 && tracked_model_index >= i) {
					world.camera.aircraft = &world.aircrafts[tracked_model_index-1];
				} else if (tracked_model_index == 0 && i == 0) {
					world.camera.aircraft = world.aircrafts.empty()? nullptr : &world.aircrafts[0];
				}

				i--;
			}
		}
	}

	void _aircrafts_update_cl_function(World& world) {
		DEF_SYSTEM

		for (auto& aircraft : world.aircrafts) {
			if (aircraft.cl_consts.quad_funcs_dirty) {
				aircraft.cl_consts.quad_funcs_dirty = false;
				aircraft.cl_consts.quad_neg = quad_func_new(
					{aircraft.cl_consts.aoa_crit_neg, linear_func_eval(aircraft.cl_consts.linear, aircraft.cl_consts.aoa_crit_neg)},
					{-100, 2}
				);
				aircraft.cl_consts.quad_pos = quad_func_new(
					{aircraft.cl_consts.aoa_crit_pos, linear_func_eval(aircraft.cl_consts.linear, aircraft.cl_consts.aoa_crit_pos)},
					{100, -2}
				);
			}
		}
	}

	void aircrafts_init(World& world) {
		DEF_SYSTEM

		signal_listen(world.signals.scenery_loaded);

		world.aircraft_templates = aircraft_templates_from_dir(assets_path("aircraft"));

		if (const auto* aircraft_template = templates_default(world.aircraft_templates, "YS-11")) {
			world.camera.aircraft = &aircraft_add(world, *aircraft_template);
		} else {
			mu::log_error("no aircraft in '{}'", assets_path("aircraft"));
		}
	}

	void aircrafts_free(World& world) {
		DEF_SYSTEM

		for (auto& aircraft : world.aircrafts) {
			if (aircraft.audio_playback_id != 0) {
				audio_device_stop_by_id(world.audio_device, aircraft.audio_playback_id);
				aircraft.audio_playback_id = 0;
			}
			aircraft_unload(aircraft);
		}
	}

	void aircrafts_load(World& world) {
		DEF_SYSTEM

		if (signal_handle(world.signals.scenery_loaded)) {
			for (int i = 0; i < world.aircrafts.size(); i++) {
				if (i < world.scenery.start_infos.size()) {
					aircraft_set_start(world.aircrafts[i], world.scenery.start_infos[i]);
				} else {
					mu::log_warning("'{}' has no start position for aircraft {}, leave it where it is", world.scenery.scenery_template.name, i);
				}
			}
		}

		_aircrafts_reload(world);
		_aircrafts_remove(world);
		_aircrafts_update_cl_function(world);
	}

	void aircrafts_update(World& world) {
		DEF_SYSTEM

		_aircrafts_apply_user_controls(world);
		_aircrafts_apply_physics(world);
		_aircrafts_animate(world);
	}

} // namespace sys
