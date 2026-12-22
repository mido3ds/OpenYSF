#include "world.h"

Aircraft aircraft_new(AircraftTemplate aircraft_template) {
	return Aircraft {
		.aircraft_template = aircraft_template,
		.should_be_loaded = true,
	};
}

// "ClZero,CdZero is fixed by Cruising condition" and "ClSlope,CdConst is fixed by Landing condition" say the files.
// At both, lift is the weight and drag is the thrust.
// shortcut: a full tank, and swept wings at cruise, and wings, flaps and gear out at landing, change when compared to YSFLIGHT
static void _aircraft_fit_coeffs(Aircraft& self, float mass) {
	auto& cl = self.cl_consts;
	auto& cd = self.cd_consts;
	const float weight = mass * GRAVITY;

	// REFVCRUS 470km/h              #CRUISING SPEED
	// REFACRUS 18000ft              #CRUISING ALTITUDE
	// REFTCRUS 0.85                 #CRUISING THROTTLE SETTING
	float cruise_speed = 0, cruise_altitude = 0, cruise_throttle = 0;
	cl.zero = 0.2f;
	cd.zero = 0.03f;
	const bool has_cruise = datmap_get_floats(self.dat, "REFVCRUS", {&cruise_speed}) && cruise_speed > 0
		&& datmap_get_floats(self.dat, "REFACRUS", {&cruise_altitude})
		&& datmap_get_floats(self.dat, "REFTCRUS", {&cruise_throttle}) && cruise_throttle > 0;
	if (has_cruise) {
		const float air_density = air_density_at(cruise_altitude);
		const float dynamic_force = 0.5f * air_density * cruise_speed * cruise_speed * self.wing_area;
		cl.zero = weight / dynamic_force;
		cd.zero = aircraft_calc_thrust(self, cruise_throttle, false, cruise_speed, air_density) / dynamic_force;
	}

	// REFVLAND 100kt                #LANDING SPEED
	// REFAOALD 5deg                 #LANDING AOA
	// REFTHRLD 0.8                  #LANDING THROTTLE SETTING
	float landing_speed = 0, landing_aoa = 0, landing_throttle = 0;
	cl.slope = 0.08f;
	cd.induced = 0.0004f;
	if (datmap_get_floats(self.dat, "REFVLAND", {&landing_speed})
		&& datmap_get_floats(self.dat, "REFAOALD", {&landing_aoa})
		&& datmap_get_floats(self.dat, "REFTHRLD", {&landing_throttle})) {
		if (landing_speed <= 0 || landing_aoa <= 0) {
			// a helicopter, its thrust carries it
			// shortcut: PROPELLR at PROPVMIN is too weak for that in half of them, so take what carries it at cruise
			// throttle, model the rotor when helicopters are compared to YSFLIGHT
			cl.zero = cl.slope = cd.induced = 0;
			if (has_cruise) {
				self.engine.propeller_power = 0;
				self.engine.thrust_mili = weight / cruise_throttle;
			}
			return;
		}
		const float air_density = air_density_at(0);
		const float dynamic_force = 0.5f * air_density * landing_speed * landing_speed * self.wing_area;
		const float landing_cl = weight / dynamic_force / (1 + cl.by_flap + cl.by_variable_wing);
		const float landing_cd = aircraft_calc_thrust(self, landing_throttle, false, landing_speed, air_density)
			/ dynamic_force / (1 + cd.by_flap + cd.by_gear + cd.by_variable_wing);
		cl.slope = std::max((landing_cl - cl.zero) / landing_aoa, 0.0f);
		cd.induced = std::max((landing_cd - cd.zero) / (landing_aoa * landing_aoa), 0.0f);
	}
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

	if (!self.aircraft_template.coarse.empty()) {
		const auto& coarse = self.aircraft_template.coarse;
		self.coarse_model = coarse.ends_with(".srf") ? model_from_srf_file(coarse) : model_from_dnm_file(coarse);
		for (auto& mesh : self.coarse_model.meshes) {
			mesh_load_to_gpu(mesh);
		}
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

	const auto get = [&self](const char* key, float fallback) {
		datmap_get_floats(self.dat, key, {&fallback});
		return fallback;
	};

	// mass
	// WEIGHCLN 19.0t                #WEIGHT CLEAN
	self.mass.clean = std::max(get("WEIGHCLN", 15000), 1.0f);
	// WEIGFUEL  5.0t                #WEIGHT OF FUEL
	// INITFUEL 75%                  #INITIAL FUEL
	const float fuel_max = get("WEIGFUEL", 5000);
	self.mass.fuel = fuel_max * get("INITFUEL", 1);
	// INITLOAD 0.0t                 #INITIAL PAYLOAD
	self.mass.load = get("INITLOAD", 0);

	// engine
	// THRMILIT  7.4t                #THRUST AT MILITARY POWER
	self.engine.thrust_mili = get("THRMILIT", 5000) * GRAVITY;
	// AFTBURNR TRUE                 #HAVE AFTERBURNER?
	// THRAFTBN  12.0t               #THRUST WITH AFTERBURNER
	self.engine.thrust_abrn = datmap_get_str(self.dat, "AFTBURNR") == "TRUE" ? get("THRAFTBN", 0) * GRAVITY : 0;
	// PROPELLR 6120HP               #PROPELLER ENGINE
	// PROPEFCY 0.65
	self.engine.propeller_power = get("PROPELLR", 0) * get("PROPEFCY", 1);
	// PROPVMIN 20m/s                #Minimum speed that T=P/V becomes valid
	self.engine.propeller_min_speed = std::max(get("PROPVMIN", 60), 1.0f);
	// THRSTREV 0.2                  #EFFICIENCY OF THRUST REVERSER
	self.engine.reverser_efficiency = get("THRSTREV", 0);
	// TRSTDIR0 0.0m 0.0m 1.0m       #Thrust vector 0
	// TRSTDIR1 0.0m 1.0m 0.0m       #Thrust vector 1
	for (int i = 0; i < 2; i++) {
		auto& dir = self.engine.nozzle_dirs[i] = {0, 0, 1};
		datmap_get_floats(self.dat, i == 0 ? "TRSTDIR0" : "TRSTDIR1", {&dir.x, &dir.y, &dir.z});
		dir.y = -dir.y; // files have +y up
	}

	// FUELMILI  0.45kg               # FUEL CONSUMPTION at military power
	self.engine.fuel_mili = get("FUELMILI", 0.45f);
	// FUELABRN  6.5kg                # FUEL CONSUMPTION additional with afterburner
	self.engine.fuel_abrn = get("FUELABRN", 0);

	// MAXSPEED 480km/h              #MAXIMUM SPEED
	self.max_velocity = get("MAXSPEED", 133);

	// WINGAREA 91m^2                #WING AREA
	self.wing_area = std::max(get("WINGAREA", 91), 0.1f);

	// CRITAOAP  20deg               #CRITICAL AOA POSITIVE
	self.cl_consts.aoa_crit_pos = get("CRITAOAP", 20);
	// CRITAOAM -15deg               #CRITICAL AOA NEGATIVE
	self.cl_consts.aoa_crit_neg = get("CRITAOAM", -15);
	// CLVARGEO 0.0                  #EFFECT OF VARIABLE GEOMETRY WING FOR Cl
	self.cl_consts.by_variable_wing = get("CLVARGEO", 0);
	// CDVARGEO 0.0                  #EFFECT OF VARIABLE GEOMETRY WING FOR Cd
	self.cd_consts.by_variable_wing = get("CDVARGEO", 0);
	// CLBYFLAP 0.1                  #EFFECT OF FLAP FOR Cl
	self.cl_consts.by_flap = get("CLBYFLAP", 0);
	// CDBYFLAP 0.2                  #EFFECT OF FLAP FOR Cd
	self.cd_consts.by_flap = get("CDBYFLAP", 0);
	// CDBYGEAR 0.5                  #EFFECT OF GEAR FOR Cd
	self.cd_consts.by_gear = get("CDBYGEAR", 0);
	// CDSPOILR 2.0                  #EFFECT OF SPOILER FOR Cd
	self.cd_consts.by_spoiler = get("CDSPOILR", 0);
	_aircraft_fit_coeffs(self, self.mass.clean + fuel_max);

	// CTLINVGW 1.0                  #CONTROL VARIABLE GEOMETRY WING
	self.controls.variable_wing.command = self.controls.variable_wing.actual = get("CTLINVGW", 0);
	// CTLATVGW TRUE                 #CONTROL AUTO VARIABLE GEOMETRY WING
	self.auto_variable_wing = datmap_get_str(self.dat, "CTLATVGW") == "TRUE";
	// VGWSPED1 40kt
	// VGWSPED2 150kt
	// shortcut: guessed speeds, only 4 files have them, change when compared to YSFLIGHT
	self.variable_wing_speeds = {get("VGWSPED1", 150), get("VGWSPED2", 250)};

	// MXIPTAOA 20.0deg              #MAX INPUT AOA
	self.maneuver.pitch_input_max = get("MXIPTAOA", 20);
	// MXIPTSSA 5.0deg               #MAX INPUT SSA
	self.maneuver.yaw_input_max = get("MXIPTSSA", 5);
	// MXIPTROL 60.0deg              #MAX INPUT ROLL
	self.maneuver.roll_input_max = get("MXIPTROL", 60);
	// MANESPD1 40kt                 #MINIMUM MANEUVABLE SPEED
	self.maneuver.speed_min = get("MANESPD1", 30);
	// MANESPD2 80kt                 #FULLY MANEUVABLE SPEED
	self.maneuver.speed_full = get("MANESPD2", 40);
	// CPITMANE 4.0                  #PITCH MANEUVERBILITY CONSTANT
	self.maneuver.pitch_spring = std::max(get("CPITMANE", 5), 0.0f);
	// CPITSTAB 12.0                 #PITCH STABILITY CONSTANT
	self.maneuver.pitch_damper = get("CPITSTAB", 3);
	// CYAWMANE 5.0                  #YAW MANEUVABILITY CONSTANT
	self.maneuver.yaw_spring = std::max(get("CYAWMANE", 5), 0.0f);
	// CYAWSTAB 3.0                  #YAW STABILITY CONSTANT
	self.maneuver.yaw_damper = get("CYAWSTAB", 3);
	// CROLLMAN 1.5                  #ROLL MANEUVABILITY CONSTANT
	self.maneuver.roll_damper = get("CROLLMAN", 3);
	// PSTMPTCH 40deg                #Post-Stall Maneuver VPitch
	// PSTMYAW_ 30deg                #Post-Stall Maneuver VYaw
	// PSTMROLL 80deg                #Post-Stall Maneuver VRoll
	self.maneuver.hover_omega = glm::radians(glm::vec3{get("PSTMPTCH", 0), get("PSTMYAW_", 0), get("PSTMROLL", 0)});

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

	// COCKPITA 0deg -3deg 0deg    #COCKPIT NEUTRAL VIEW DIRECTION
	self.cockpit_angles = {0, 0, 0};
	datmap_get_floats(self.dat, "COCKPITA", {&self.cockpit_angles.x, &self.cockpit_angles.y, &self.cockpit_angles.z});
	self.cockpit_angles = glm::radians(self.cockpit_angles);

	// SCRNCNTR 0.0 0.3, only aircraft with much to see below the horizon have it
	self.screen_center = {0, 0};
	datmap_get_floats(self.dat, "SCRNCNTR", {&self.screen_center.x, &self.screen_center.y});
	self.screen_center = glm::clamp(self.screen_center, -1.0f, 1.0f);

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
	for (auto& mesh : self.coarse_model.meshes) {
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
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		if (world.camera.aircraft == &world.aircrafts[i]) {
			return i;
		}
	}
	return -1;
}

namespace sys {

	void _aircrafts_reload(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			if (world.aircrafts[i].should_be_loaded) {
				aircraft_unload(world.aircrafts[i]);
				aircraft_load(world.aircrafts[i]);
				mu::log_debug("loaded '{}'", world.aircrafts[i].aircraft_template.short_name);
			}
		}
	}

	void _aircrafts_remove(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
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
			for (int i = 0; i < (int) world.aircrafts.size(); i++) {
				if (i < (int) world.scenery.start_infos.size()) {
					aircraft_set_start(world.aircrafts[i], world.scenery.start_infos[i]);
				} else {
					mu::log_warning("'{}' has no start position for aircraft {}, leave it where it is", world.scenery.scenery_template.name, i);
				}
			}
		}

		_aircrafts_reload(world);
		_aircrafts_remove(world);
	}

	void aircrafts_update(World& world) {
		DEF_SYSTEM

		_aircrafts_apply_user_controls(world);
		_aircrafts_apply_physics(world);
		_aircrafts_animate(world);
	}

} // namespace sys
