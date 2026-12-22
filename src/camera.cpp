#include "world.h"
#include "hud.h"

// Where the pilot looks, {heading, pitch} as in transformation_matrix(). Two directions at once are the one between them.
static glm::vec3 _pilot_head_rotation(const Events& events) {
	const glm::vec3 direction { // right, up, front
		events.look_right - events.look_left, events.look_up - events.look_down, events.look_forward - events.look_back,
	};
	glm::vec3 rotation {};
	if (direction != glm::vec3{}) {
		rotation = {-std::atan2(direction.x, direction.z), std::atan2(direction.y, glm::length(glm::vec2(direction.x, direction.z))), 0};
	}
	constexpr float QUARTER = RADIANS_MAX / 4;
	rotation[0] -= events.look_x_axis.value_or(0) * QUARTER + events.look_x_180_axis.value_or(0) * 2 * QUARTER;
	rotation[1] = clamp(rotation[1] - events.look_y_axis.value_or(0) * QUARTER, -QUARTER, QUARTER); // the front of the axis is up
	return rotation;
}

namespace sys {

	void projection_init(World& world) {
		DEF_SYSTEM

		signal_listen(world.signals.wnd_configs_changed);
	}

	void _camera_update_model_tracking_mode(World& world) {
		DEF_SYSTEM

		auto& self = world.camera;
		auto& events = world.events;

		const float velocity = 0.40f * world.loop_timer.delta_time;
		if (events.camera_tracking_up) {
			self.yaw += velocity;
		}
		if (events.camera_tracking_down) {
			self.yaw -= velocity;
		}
		if (events.camera_tracking_right) {
			self.pitch += velocity;
		}
		if (events.camera_tracking_left) {
			self.pitch -= velocity;
		}

		if (self.enable_rotating_around) {
			self.pitch += (7 * world.loop_timer.delta_time) / DEGREES_MAX * RADIANS_MAX;
		}

		constexpr float CAMERA_ANGLES_MAX = 89.0f / DEGREES_MAX * RADIANS_MAX;
		self.yaw = clamp(self.yaw, -CAMERA_ANGLES_MAX, CAMERA_ANGLES_MAX);

		// calc camera distance based on how large model is
		auto dy = self.aircraft->initial_aabb.max.y - self.aircraft->initial_aabb.min.y;
		auto dist_from_model = self.zoom_multiplier * dy;

		// chase stays level behind the aircraft, orbit turns with it
		const auto pose = aircraft_pose_shown(world, *self.aircraft);
		const auto angles = local_euler_angles_from_quat(pose.orientation);
		const bool chase = self.mode == CameraMode::Chase;
		auto model_transformation = chase
			? transformation_matrix(pose.translation, {-std::atan2(angles.front.x, angles.front.z), 0, 0})
			: local_euler_angles_matrix(angles, pose.translation);
		model_transformation = glm::rotate(model_transformation, self.pitch, glm::vec3{0, -1, 0});
		model_transformation = glm::rotate(model_transformation, self.yaw, glm::vec3{-1, 0, 0});
		self.position = model_transformation * glm::vec4{0, 0, -dist_from_model, 1};

		// never under the ground or the deck that the aircraft is above
		constexpr float ABOVE_GROUND = 0.5f;
		const auto ground = world_surface_at(world, {self.position.x, pose.translation.y, self.position.z});
		self.position.y = std::min(self.position.y, ground.y - ABOVE_GROUND);

		self.target_pos = pose.translation;
		self.up = chase ? self.world_up : angles.up;
	}

	void _camera_update_excamera_mode(World& world) {
		DEF_SYSTEM

		auto& self = world.camera;
		auto& ac = *self.aircraft;
		auto& excamera = ac.excameras[self.camera_index];
		const auto pose = aircraft_pose_shown(world, ac);

		auto ang = local_euler_angles_from_mat(glm::mat4_cast(pose.orientation) * transformation_matrix({}, excamera.angles));
		self.position = pose.translation + pose.orientation * excamera.pos;
		self.front = ang.front;
		self.target_pos = self.position + self.front;
		self.up = ang.up;
	}

	void _camera_update_cockpit_mode(World& world) {
		DEF_SYSTEM

		auto& ac = *world.camera.aircraft;
		const auto pose = aircraft_pose_shown(world, ac);
		auto ang = local_euler_angles_from_mat(glm::mat4_cast(pose.orientation) * transformation_matrix({}, ac.cockpit_angles)
			* transformation_matrix({}, _pilot_head_rotation(world.events)));

		world.camera.position = pose.translation + pose.orientation * ac.cockpit_pos;
		world.camera.front = ang.front;
		world.camera.target_pos = world.camera.position + world.camera.front;
		world.camera.up = ang.up;
	}

	void _camera_update_tower_mode(World& world) {
		DEF_SYSTEM

		auto& self = world.camera;
		const auto pose = aircraft_pose_shown(world, *self.aircraft);
		auto& pos = self.tower_viewpoints[self.camera_index];

		self.position = pos;
		self.front = glm::normalize(pose.translation - pos);
		self.target_pos = pose.translation;
		self.up = self.world_up;
	}

	void _camera_update_flying_mode(World& world) {
		DEF_SYSTEM

		auto& self = world.camera;
		auto& events = world.events;

		// move with keyboard
		const float velocity = self.movement_speed * world.loop_timer.delta_time;
		if (events.camera_flying_up) {
			self.position += self.front * velocity;
		}
		if (events.camera_flying_down) {
			self.position -= self.front * velocity;
		}
		if (events.camera_flying_right) {
			self.position += self.right * velocity;
		}
		if (events.camera_flying_left) {
			self.position -= self.right * velocity;
		}

		// roate with mouse
		if (events.camera_flying_rotate_enabled) {
			self.yaw   += (events.mouse_pos.x - self.last_mouse_pos.x) * self.mouse_sensitivity / 1000;
			self.pitch -= (events.mouse_pos.y - self.last_mouse_pos.y) * self.mouse_sensitivity / 1000;

			// make sure that when pitch is out of bounds, screen doesn't get flipped
			constexpr float CAMERA_PITCH_MAX = 89.0f / DEGREES_MAX * RADIANS_MAX;
			self.pitch = clamp(self.pitch, -CAMERA_PITCH_MAX, CAMERA_PITCH_MAX);
		}
		self.last_mouse_pos = events.mouse_pos;

		// update front, right and up Vectors using the updated Euler angles
		self.front = glm::normalize(glm::vec3 {
			glm::cos(self.yaw) * glm::cos(self.pitch),
			glm::sin(self.pitch),
			glm::sin(self.yaw) * glm::cos(self.pitch),
		});

		// normalize the vectors, because their length gets closer to 0 the more you look up or down which results in slower movement.
		self.right = glm::normalize(glm::cross(self.front, self.world_up));
		self.up    = glm::normalize(glm::cross(self.right, self.front));

		self.target_pos = self.position + self.front;
	}

	void camera_update(World& world) {
		DEF_SYSTEM

		if (world.events.cockpit_cycle && world.camera.aircraft) {
			auto& cam = world.camera;
			const int excameras = cam.aircraft->excameras.size();
			cam.camera_index = cam.mode == CameraMode::EXCAMERA ? cam.camera_index + 1 : 0;
			if (cam.mode != CameraMode::Orbit && cam.mode != CameraMode::Chase && cam.mode != CameraMode::Tower && cam.camera_index < excameras) {
				cam.mode = CameraMode::EXCAMERA;
			} else {
				cam.mode = CameraMode::Cockpit;
				cam.camera_index = -1;
			}
		}

		if (world.events.outside_cycle && world.camera.aircraft) {
			world.camera.mode = world.camera.mode == CameraMode::Orbit ? CameraMode::Chase : CameraMode::Orbit;
			world.camera.camera_index = -1;
		}

		if (world.events.tower_cycle && world.camera.aircraft && !world.camera.tower_viewpoints.empty()) {
			auto& cam = world.camera;
			const int step = world.events.cycle_backward ? -1 : 1, last = cam.tower_viewpoints.size() - 1;
			if (cam.mode == CameraMode::Tower) {
				cam.camera_index += step;
				if (cam.camera_index < 0 || cam.camera_index > last) {
					cam.camera_index = -1;
					cam.mode = CameraMode::Orbit;
				}
			} else {
				cam.camera_index = step == 1 ? 0 : last;
				cam.mode = CameraMode::Tower;
			}
		}

		if (world.camera.aircraft) {
			auto& cam = world.camera;

			// another aircraft or scenery may have fewer places to look from
			const int places = cam.mode == CameraMode::EXCAMERA ? cam.aircraft->excameras.size() : cam.tower_viewpoints.size();
			if ((cam.mode == CameraMode::EXCAMERA || cam.mode == CameraMode::Tower) && cam.camera_index >= places) {
				cam.camera_index = -1;
				cam.mode = CameraMode::Orbit;
			}

			if (world.events.zoom_in != world.events.zoom_out) {
				constexpr float STEP = 1.1f;
				if (cam.mode == CameraMode::Orbit || cam.mode == CameraMode::Chase) {
					cam.zoom_multiplier = clamp(cam.zoom_multiplier * (world.events.zoom_in ? 1 / STEP : STEP), 0.5f, 200.0f);
				} else {
					auto& magnification = cam.magnifications[(int) cam.mode];
					magnification = clamp(magnification * (world.events.zoom_in ? STEP : 1 / STEP), 0.5f, 50.0f);
				}
			}

			if (cam.mode == CameraMode::Cockpit) {
				_camera_update_cockpit_mode(world);
			} else if (cam.mode == CameraMode::EXCAMERA) {
				_camera_update_excamera_mode(world);
			} else if (cam.mode == CameraMode::Tower) {
				_camera_update_tower_mode(world);
			} else {
				_camera_update_model_tracking_mode(world);
			}
		} else {
			_camera_update_flying_mode(world);
		}

		events_clear_once_camera(world.events);
	}

	void projection_update(World& world) {
		DEF_SYSTEM

		auto& self = world.projection;

		if (signal_handle(world.signals.wnd_configs_changed) && !world.settings.custom_aspect_ratio) {
			const auto size = window_drawable_size(world);
			self.aspect = (float) size.x / size.y;
		}
	}

	void cached_matrices_recalc(World& world) {
		DEF_SYSTEM

		auto& self = world.mats;
		auto& camera = world.camera;
		auto& proj = world.projection;

		proj.center = camera.aircraft && camera.mode == CameraMode::Cockpit ? camera.aircraft->screen_center : glm::vec2{0, 0};
		proj.magnification = camera.aircraft ? camera.magnifications[(int) camera.mode] : 1;

		self.view = camera_calc_view(camera);
		self.view_inverse = glm::inverse(self.view);

		auto lens = proj;
		lens.fovy = hud_panel_in_view(world) ? hud_panel_fovy(world) : proj.fovy;
		self.projection = projection_calc_mat(lens);
		self.projection_inverse = glm::inverse(self.projection);

		self.projection_view = self.projection * self.view;
		self.projection_rotation = self.projection * glm::mat4(glm::mat3(self.view));
	}

}
