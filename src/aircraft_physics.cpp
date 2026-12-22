#include "world.h"

float aircraft_angle_of_attack(const Aircraft& self) {
	auto ang = aircraft_angles(self);
	bool other_side = glm::acos(-ang.up.y) > 1.5708f;
	auto a = 90 + (other_side ? +1 : -1) * glm::acos(-ang.front.y) / RADIANS_MAX * DEGREES_MAX;
	if (a > 180) {
		return a - 360;
	}
	return a;
}

float aircraft_calc_drag_coeff(const Aircraft& self, float angle_of_attack) {
	return quad_func_eval(self.cd_consts, angle_of_attack);
}

float aircraft_calc_lift_coeff(const Aircraft& self, float angle_of_attack) {
	if (angle_of_attack < self.cl_consts.aoa_crit_neg) {
		return quad_func_eval(self.cl_consts.quad_neg, angle_of_attack);
	}
	if (angle_of_attack > self.cl_consts.aoa_crit_pos) {
		return quad_func_eval(self.cl_consts.quad_pos, angle_of_attack);
	}
	return linear_func_eval(self.cl_consts.linear, angle_of_attack);
}

bool aircraft_on_ground(const Aircraft& self, float ground_y) {
	return self.translation.y >= ground_y - AIRCRAFT_STAND_HEIGHT;
}

float aircraft_mass_total(const Aircraft& self) {
	return (self.mass.clean + self.mass.fuel + self.mass.load) * 1e6;
}

float aircraft_load_factor(const Aircraft& self, float ground_y) {
	// forces.weight can't be used, it's 0 near the ground
	const float lift_g = self.forces.airlift / (aircraft_mass_total(self) * 9.86f);
	return aircraft_on_ground(self, ground_y) ? std::max(lift_g, 1.0f) : lift_g;
}

glm::vec3 aircraft_forces_total(const Aircraft& self) {
	return aircraft_weight(self)+ aircraft_airlift(self) + aircraft_drag(self) + aircraft_thrust(self);
}

namespace sys {

	void _aircrafts_apply_physics(World& world) {
		DEF_SYSTEM

		for (int i = 0; i < world.aircrafts.size(); i++) {
			Aircraft& aircraft = world.aircrafts[i];

			if (!aircraft.visible) {
				continue;
			}

			aircraft_controls_advance(aircraft.controls, SIM_DT);

			// engine
			aircraft.controls.throttle = clamp(aircraft.controls.throttle, 0.0f, 1.0f);
			if (aircraft.controls.throttle < AFTERBURNER_THROTTLE_THRESHOLD) {
				aircraft.controls.afterburner = false;
			}

			if (!aircraft.engine.cutoff) {
				if (aircraft.engine.speed_percent < aircraft.controls.throttle) {
					aircraft.engine.speed_percent += SIM_DT / ENGINE_PROPELLERS_RESISTENCE;
					aircraft.engine.speed_percent = clamp(aircraft.engine.speed_percent, 0.0f, aircraft.controls.throttle);
				} else if (aircraft.engine.speed_percent > aircraft.controls.throttle) {
					aircraft.engine.speed_percent -= SIM_DT / ENGINE_PROPELLERS_RESISTENCE;
					aircraft.engine.speed_percent = clamp(aircraft.engine.speed_percent, aircraft.controls.throttle, 1.0f);
				}
			}

			// reset cutoff if fuel was replenished (e.g. via debug UI)
			if (aircraft.mass.fuel > 0.0f && aircraft.engine.cutoff) {
				aircraft.engine.cutoff = false;
			}

			// fuel consumption: burn proportional to engine speed
			if (aircraft.mass.fuel > 0.0f) {
				float effective_rate = aircraft.engine.fuel_mili + (aircraft.controls.afterburner ? aircraft.engine.fuel_abrn : 0);
				float fuel_burn_tons = effective_rate * aircraft.engine.speed_percent
										* (float)SIM_DT / 1000.0f;
				aircraft.mass.fuel = std::max(aircraft.mass.fuel - fuel_burn_tons, 0.0f);
			}

			// engine cutoff when fuel is empty
			if (aircraft.mass.fuel <= 1e-6f) {
				aircraft.mass.fuel = 0.0f;
				aircraft.engine.cutoff = true;
			}

			// decay engine speed when cutoff
			if (aircraft.engine.cutoff && aircraft.engine.speed_percent > 0) {
				aircraft.engine.speed_percent -= (float)SIM_DT / ENGINE_PROPELLERS_RESISTENCE;
				aircraft.engine.speed_percent = std::max(aircraft.engine.speed_percent, 0.0f);
			}

			// air density, https://en.wikipedia.org/wiki/Density_of_air#Dry_air, https://www.mide.com/air-pressure-at-altitude-calculator
			double air_density = 0; {
				constexpr double BOT_PRESSURE = 101325.00; // Pa
				constexpr double TOP_PRESSURE = 12044.57;  // Pa
				constexpr double TOP_ALT = 15000.0; // m
				constexpr double AIR_TEMP = 15.0 + 273.15; // kelvin

				double altitude_meters = std::abs(aircraft.translation.y);
				double alt_percent = altitude_meters/TOP_ALT;
				double air_pressure = alt_percent * TOP_PRESSURE + (1-alt_percent) * BOT_PRESSURE;
				air_density =  air_pressure / (287.0 * AIR_TEMP);
			}

			// front v
			float vel_sq = pow(glm::length(aircraft.velocity), 2);

			// forces
			{
				auto engine_power_hp = aircraft.engine.cutoff ? 0.0f
					: aircraft.engine.speed_percent * aircraft.engine.max_power + (1-aircraft.engine.speed_percent) * aircraft.engine.idle_power;
				auto engine_power_j_s = engine_power_hp * 745.69;
				aircraft.forces.thrust = engine_power_j_s * aircraft.thrust_multiplier;
			}

			aircraft.forces.weight = aircraft_mass_total(aircraft) * 9.86f;

			float aoa = aircraft_angle_of_attack(aircraft);

			// https://www.grc.nasa.gov/www/k-12/VirtualAero/BottleRocket/airplane/drageq.html
			aircraft.forces.drag =
				aircraft_calc_drag_coeff(aircraft, aoa) *
				air_density *
				vel_sq *
				(0.05 * aircraft.wing_area);

			// https://www.grc.nasa.gov/www/k-12/VirtualAero/BottleRocket/airplane/lifteq.html
			aircraft.forces.airlift =
				aircraft_calc_lift_coeff(aircraft, aoa) *
				air_density *
				vel_sq *
				aircraft.wing_area;

			// elevator deflection → lift contribution (tail downforce)
			aircraft.forces.airlift += aircraft.controls.elevator * ELEVATOR_LIFT_SCALE
				* (float)air_density * vel_sq;

			// ground proximity factor: 1 when standing on the ground, 0 at 1m above that
			const float ground_y = scenery_surface_at(world.scenery, aircraft.translation.x, aircraft.translation.z).y;
			float ground_factor = glm::clamp(aircraft.translation.y - (ground_y - AIRCRAFT_STAND_HEIGHT - 1.0f), 0.0f, 1.0f);

			if (ground_factor > 0.0f) {
				aircraft.forces.weight = 0;
			}

			// rotation — proportional tracking controller through SI-corrected torque pipeline
			{
				// SI-corrected inverse inertia (code stores in g·m² — ×1000 for kg·m²)
				glm::mat3 I_inv_kg(0.0f);
				bool has_inertia = !glm::all(glm::equal(aircraft.inertia_tensor_inv[0], glm::vec3(0.0f)));
				if (has_inertia) I_inv_kg = aircraft.inertia_tensor_inv * 1000.0f;

				float vel = glm::length(aircraft.velocity);
				float v_ratio = glm::clamp((vel * vel) / (aircraft.max_velocity * aircraft.max_velocity), 0.0f, 1.0f);
				float dt = (float)SIM_DT;

				// desired angular velocity from control surfaces (old kinematic formula, preserved feel)
				glm::vec3 desired_omega{0.0f};
				desired_omega.x = -aircraft.controls.elevator * ELEVATOR_EFFICIENCY * v_ratio;
				desired_omega.y =  aircraft.controls.rudder * RUDDER_EFFICIENCY * v_ratio;
				desired_omega.z =  aircraft.controls.aileron * ROLL_EFFICIENCY * v_ratio;
				desired_omega.y += aircraft.controls.aileron * ADVERSE_YAW_COEFF * v_ratio;

				// Proportional controller: torque = I · K · (ω_desired - ω)
				// → α = I⁻¹ · torque = K · error (inertia cancels, pure first-order response)
				constexpr float CTRL_BANDWIDTH = 6.0f;   // ~0.17s time constant, matches previous lag
				glm::vec3 omega_err = desired_omega - aircraft.angular_velocity;

				aircraft.torque = glm::vec3{0.0f};
				if (has_inertia) {
					if (I_inv_kg[0][0] > 0) aircraft.torque.x = omega_err.x * CTRL_BANDWIDTH / I_inv_kg[0][0];
					if (I_inv_kg[1][1] > 0) aircraft.torque.y = omega_err.y * CTRL_BANDWIDTH / I_inv_kg[1][1];
					if (I_inv_kg[2][2] > 0) aircraft.torque.z = omega_err.z * CTRL_BANDWIDTH / I_inv_kg[2][2];
				}

				// External torques (SI N·m with thrust-fudge compensation)
				if (!glm::all(glm::equal(aircraft.thrust_offset, glm::vec3(0.0f)))) {
					// ponytail: thrust_multiplier=500 fudges thrust ~5700×; scale by 1e-4 for real N·m
					aircraft.torque += glm::cross(aircraft.thrust_offset,
						glm::vec3{0.0f, 0.0f, aircraft.forces.thrust}) * 1e-4f;
				}

				// integrate angular velocity through corrected inertia
				if (has_inertia) {
					aircraft.angular_velocity += (I_inv_kg * aircraft.torque) * dt;
				}

				// GROUND OVERRIDE (direct ω control, before quaternion integration)
				if (aircraft_on_ground(aircraft, ground_y)) {
					aircraft.angular_velocity.x = 0.0f;
					aircraft.angular_velocity.z = 0.0f;
					float wheel_angle = aircraft.controls.rudder * MAX_WHEEL_STEER_ANGLE;
					aircraft.angular_velocity.y = +(vel * std::tan(wheel_angle)) / aircraft.wheelbase;
				}

				// integrate orientation from local angular velocity (post-multiply)
				float omega_mag = glm::length(aircraft.angular_velocity);
				if (omega_mag > 0.0001f) {
					glm::vec3 omega_axis = aircraft.angular_velocity / omega_mag;
					float angle = omega_mag * dt;
					aircraft.orientation = glm::normalize(aircraft.orientation * glm::angleAxis(angle, omega_axis));
				}
			}

			// translation
			{
				aircraft.acceleration = aircraft_forces_total(aircraft) / aircraft_mass_total(aircraft);

				glm::vec3 accel_dir = glm::normalize(aircraft.acceleration);
				float accel_mag = glm::length(aircraft.acceleration);
				aircraft.velocity += accel_mag * accel_dir;

				glm::vec3 vel_dir = glm::normalize(aircraft.velocity);
				float vel_mag = glm::length(aircraft.velocity);
				aircraft.velocity = std::min(vel_mag, aircraft.max_velocity) * vel_dir;

				// GROUND EFFECTS: friction + brake as velocity damping
				if (ground_factor > 0.0f && vel_mag > 0.01f) {
					float mass = aircraft_mass_total(aircraft);
					// airlift is in Newtons; weight is zeroed on ground, so recompute full weight here
					float normal_force = std::max(mass * 9.86f - aircraft.forces.airlift, 0.0f);

					// rolling friction opposes horizontal velocity
					float hor_vel_sq = aircraft.velocity.x * aircraft.velocity.x + aircraft.velocity.z * aircraft.velocity.z;
					if (hor_vel_sq > 0.0001f) {
						float hor_vel = std::sqrt(hor_vel_sq);
						// ponytail: no dt — physics velocity integration doesn't multiply other forces by dt
						float friction_decel = aircraft.friction_coeff * normal_force / mass * ground_factor;
						float friction_dv = std::min(friction_decel, hor_vel);
						glm::vec2 hor_dir = glm::normalize(glm::vec2(aircraft.velocity.x, aircraft.velocity.z));
						aircraft.velocity.x -= hor_dir.x * friction_dv;
						aircraft.velocity.z -= hor_dir.y * friction_dv;
					}

					// brake opposes total velocity
					if (aircraft.controls.wheel_brake) {
						// ponytail: no dt — matches thrust/everything else
						float brake_decel = world.settings.brake_coeff * normal_force / mass * ground_factor;
						float brake_dv = std::min(brake_decel, vel_mag);
						aircraft.velocity -= glm::normalize(aircraft.velocity) * brake_dv;
					}
				}
			}

			aircraft.translation += (float)SIM_DT * aircraft.velocity;

			// the ground may have another height at the new position
			const float stand_y = scenery_surface_at(world.scenery, aircraft.translation.x, aircraft.translation.z).y - AIRCRAFT_STAND_HEIGHT;

			// soft push toward ground when proximity active
			if (ground_factor > 0.0f) {
				aircraft.translation.y += (stand_y - aircraft.translation.y)
										* ground_factor * (float)SIM_DT * 5.0f;
			}
			aircraft.translation.y = std::min(aircraft.translation.y, stand_y);

			// transform AABB (estimate new AABB after rotation)
			const auto model_transformation = local_euler_angles_matrix(aircraft_angles(aircraft), aircraft.translation);
			{
				// translate AABB
				aircraft.current_aabb.min = aircraft.translation;
				aircraft.current_aabb.max = aircraft.translation;

				// new rotated AABB (no translation)
				const auto model_rotation = glm::mat3(model_transformation);
				const auto rotated_min = model_rotation * aircraft.initial_aabb.min;
				const auto rotated_max = model_rotation * aircraft.initial_aabb.max;
				const AABB rotated_aabb {
					.min = glm::min(rotated_min, rotated_max),
					.max = glm::max(rotated_min, rotated_max),
				};

				// for all three axes
				for (int i = 0; i < 3; i++) {
					// form extent by summing smaller and larger terms respectively
					for (int j = 0; j < 3; j++) {
						const float e = model_rotation[j][i] * rotated_aabb.min[j];
						const float f = model_rotation[j][i] * rotated_aabb.max[j];
						if (e < f) {
							aircraft.current_aabb.min[i] += e;
							aircraft.current_aabb.max[i] += f;
						} else {
							aircraft.current_aabb.min[i] += f;
							aircraft.current_aabb.max[i] += e;
						}
					}
				}
			}
		}
	}

} // namespace sys
