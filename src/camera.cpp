#include "world.h"
#include "hud.h"

// m, of all cameras above the ground
constexpr float ABOVE_GROUND = 0.5f;
constexpr float EYE_ABOVE_GROUND = 0.1f; // of the pilot, a small aircraft that lies on its back is low

constexpr float OBSERVER_TURN_SPEED = RADIANS_MAX / 6; // radians/s, with the stick at its end
constexpr float OBSERVER_SPEED_MIN = 20, OBSERVER_ACCELERATION = 100; // m/s and m/s^2, as long as the trigger is pressed

///////////////////////////// what is seen /////////////////////////////

// index of the aircraft that is chosen by F9, or of the player
static int _target_index(const World& world, const Camera& self) {
	return self.view_target >= 0 && self.view_target < (int) world.aircrafts.size() ? self.view_target : player_index(world);
}

const Aircraft* camera_viewed_aircraft(const World& world, const Camera& self) {
	switch (self.mode) {
	case CameraMode::Orbit: case CameraMode::FixedAngle: case CameraMode::Tower: case CameraMode::ILS:
		if (const int index = _target_index(world, self); index != -1) {
			return &world.aircrafts[index];
		}
		return nullptr;
	default:
		return self.aircraft;
	}
}

const glm::vec3* camera_eye_in_cockpit(const Camera& self) {
	if (self.aircraft == nullptr) {
		return nullptr;
	}
	if (self.mode == CameraMode::Cockpit) {
		return &self.aircraft->cockpit_pos;
	}
	const auto& excameras = self.aircraft->excameras;
	const bool is_inside = self.mode == CameraMode::EXCAMERA && self.camera_index >= 0 && self.camera_index < (int) excameras.size() && excameras[self.camera_index].inside;
	return is_inside ? &excameras[self.camera_index].pos : nullptr;
}

bool camera_shows_hud(const Camera& self) {
	switch (self.mode) {
	case CameraMode::Cockpit: case CameraMode::Chase:
		return true;
	case CameraMode::Orbit: case CameraMode::FixedAngle:
		return self.view_target == -1;
	case CameraMode::EXCAMERA:
		return self.aircraft && self.camera_index >= 0 && self.camera_index < (int) self.aircraft->excameras.size() && self.aircraft->excameras[self.camera_index].has_hud;
	default:
		return false;
	}
}

float camera_magnification(const Camera& self) {
	return std::pow(1.1f, (float) self.zoom_steps[(int) self.mode]) * (camera_eye_in_cockpit(self) ? self.aircraft->initial_zoom : 1);
}

static bool _is_ils(const GroundObj& self) {
	return self.ground_obj_template.short_name == "ILS"; // IDENTIFY of ground/ils.dat
}

int camera_ils_count(const World& world) {
	return std::count_if(world.ground_objs.begin(), world.ground_objs.end(), _is_ils);
}

void camera_aircraft_removed(World& world, int index) {
	for (int* target : {&world.camera.view_target, &world.sub_window.camera.view_target}) {
		*target = index_after_removal(*target, index);
	}
}

// index in World::projectiles of the last thing that the player fired or dropped, -1 if none is on its way
static int _last_weapon(const World& world, const Camera& self) {
	int last = -1;
	for (int i = 0; i < (int) world.projectiles.size(); i++) {
		const auto& projectile = world.projectiles[i];
		const auto kind = projectile.kind;
		const bool is_seen = weapon_is_aam(kind) || weapon_is_bomb(kind) || kind == WeaponKind::AGM65 || kind == WeaponKind::RKT;
		if (is_seen && projectile.shooter == self.aircraft->id && (last == -1 || projectile.id > world.projectiles[last].id)) {
			last = i;
		}
	}
	return last;
}

///////////////////////////// keys /////////////////////////////

static void _mode_set(Camera& self, CameraMode mode, int index = -1) {
	const auto goes_around = [](CameraMode mode) { return mode == CameraMode::Orbit || mode == CameraMode::FixedAngle; };
	if (mode != self.mode && !(goes_around(mode) && goes_around(self.mode))) { // F7 changes between these two in place
		self.pitch = 0; // behind the tail
		self.yaw = CAMERA_ABOVE_TAIL;
	}
	self.mode = mode;
	self.camera_index = index;
}

// Where a bomb would hit the ground if it was dropped now. False if there is none, or it falls for more than a minute.
// "There is no bomb-sight for a high-drag bomb."
static bool _bomb_impact(const World& world, const Aircraft& self, glm::vec3& point) {
	const auto& counts = self.weapons.counts;
	const auto kind = counts[(int) WeaponKind::B500] > 0 ? WeaponKind::B500 : WeaponKind::B250;
	return counts[(int) kind] > 0 && aircraft_bomb_impact(world, self, kind, point);
}

static void _cockpit_cycle(const World& world, Camera& self) {
	glm::vec3 impact;
	const int next = self.mode == CameraMode::EXCAMERA ? self.camera_index + 1 : 0;
	if (self.mode == CameraMode::Cockpit || self.mode == CameraMode::EXCAMERA) {
		if (next < (int) self.aircraft->excameras.size()) {
			return _mode_set(self, CameraMode::EXCAMERA, next);
		}
		if (_bomb_impact(world, *self.aircraft, impact)) {
			return _mode_set(self, CameraMode::BombingAim);
		}
	}
	_mode_set(self, CameraMode::Cockpit);
}

// the camera stays where it is, what changes is if it turns with the aircraft
static void _outside_angle_toggle(const World& world, Camera& self) {
	const auto* aircraft = camera_viewed_aircraft(world, self);
	const float heading = heading_of(aircraft_angles(aircraft ? *aircraft : *self.aircraft).front);
	if (self.mode == CameraMode::Orbit) {
		self.fixed_heading = heading;
		_mode_set(self, CameraMode::FixedAngle);
	} else {
		self.pitch += self.mode == CameraMode::FixedAngle ? heading - self.fixed_heading : 0;
		_mode_set(self, CameraMode::Orbit);
	}
}

// the next aircraft that isn't a wreck
static void _view_target_cycle(const World& world, Camera& self, int step, bool player_too) {
	const int count = world.aircrafts.size(), player = player_index(world);
	int index = _target_index(world, self);
	for (int i = 0; i < count; i++) {
		index = mod(index + step, count);
		const auto& aircraft = world.aircrafts[index];
		if (index == player ? player_too : aircraft.visible && !aircraft.damage.destroyed) {
			self.view_target = index == player ? -1 : index;
			return;
		}
	}
}

static void _computer_cycle(const World& world, Camera& self, int step) {
	const int player = player_index(world);
	if (self.mode == CameraMode::Computer || _target_index(world, self) == player) {
		_view_target_cycle(world, self, step, false);
	}
	if (_target_index(world, self) != player) { // there is another one
		_mode_set(self, CameraMode::Computer);
	}
}

// All the towers and then all the ILS from `first` on, and then around the aircraft.
static void _tower_cycle(const World& world, Camera& self, int step, int first) {
	const int towers = self.tower_viewpoints.size(), count = towers + camera_ils_count(world);
	if (first >= count) {
		return; // there is none
	}
	int place = step == 1 ? first : count - 1;
	if (self.mode == CameraMode::Tower && first == 0) {
		place = self.camera_index + step;
	} else if (self.mode == CameraMode::ILS) {
		place = towers + self.camera_index + step;
	}
	if (place < first || place >= count) {
		_mode_set(self, CameraMode::Orbit);
	} else if (place < towers) {
		_mode_set(self, CameraMode::Tower, place);
	} else {
		_mode_set(self, CameraMode::ILS, place - towers);
	}
}

static void _apply_keys(const World& world, Camera& self, const Events& events) {
	const int step = events.cycle_backward ? -1 : 1;
	if (events.cockpit_cycle) {
		_cockpit_cycle(world, self);
	}
	if (events.outside_cycle && events.cycle_backward) {
		_mode_set(self, self.mode == CameraMode::FixedPoint ? CameraMode::VariablePoint : CameraMode::FixedPoint);
	} else if (events.outside_cycle) {
		_mode_set(self, CameraMode::Chase);
		self.pitch = 0; // also when the user has turned it
		self.yaw = CAMERA_ABOVE_TAIL;
	}
	if (events.outside_angle_toggle) {
		_outside_angle_toggle(world, self);
	}
	if (events.outside_relative) {
		_mode_set(self, CameraMode::Orbit);
	}
	if (events.computer_cycle) {
		_computer_cycle(world, self, step);
	}
	if (events.tower_cycle) {
		_tower_cycle(world, self, step, 0);
	}
	if (events.ils_cycle) {
		_tower_cycle(world, self, step, self.tower_viewpoints.size());
	}
	if (events.view_target_cycle) {
		_view_target_cycle(world, self, step, self.mode != CameraMode::Computer);
	}
	if (events.weapon_view) {
		const int last = _last_weapon(world, self);
		self.weapon = last != -1 ? world.projectiles[last].id : 0;
		_mode_set(self, CameraMode::Weapon);
	}
	if (events.observer_view) {
		_mode_set(self, CameraMode::Observer);
	}
	if (events.zoom_in != events.zoom_out) {
		if (self.mode == CameraMode::Orbit || self.mode == CameraMode::Chase || self.mode == CameraMode::FixedAngle) {
			constexpr float STEP = 1.1f;
			self.zoom_multiplier = clamp(self.zoom_multiplier * (events.zoom_in ? 1 / STEP : STEP), 0.5f, 200.0f);
		} else {
			auto& steps = self.zoom_steps[(int) self.mode];
			steps = clamp(steps + (events.zoom_in ? 1 : -1), -7, 41); // about 1/2 to 50 times
		}
	}
}

// another aircraft or scenery may have fewer places to look from
static void _leave_missing_place(const World& world, Camera& self) {
	const int index = self.camera_index;
	const auto missing = [&](size_t count) { return index < 0 || index >= (int) count; };
	glm::vec3 impact;
	if ((self.mode == CameraMode::EXCAMERA && missing(self.aircraft->excameras.size()))
		|| (self.mode == CameraMode::Tower && missing(self.tower_viewpoints.size()))
		|| (self.mode == CameraMode::ILS && missing(camera_ils_count(world)))
		|| (self.mode == CameraMode::Computer && _target_index(world, self) == player_index(world))) {
		_mode_set(self, CameraMode::Orbit);
	} else if (self.mode == CameraMode::BombingAim && !_bomb_impact(world, *self.aircraft, impact)) {
		_mode_set(self, CameraMode::Cockpit);
	}
}

// When the player crashes it goes around what is left of the aircraft, and back to the view before when he begins again. Whoever
// chooses another view meanwhile keeps that one.
static void _crash_view_update(Camera& self) {
	constexpr float ABOVE = 25.0f / DEGREES_MAX * RADIANS_MAX; // to look into the water
	if (self.aircraft == nullptr || aircraft_has_crashed(*self.aircraft) == self.sees_crash) {
		return;
	}
	self.sees_crash = !self.sees_crash;
	if (self.sees_crash) {
		self.mode_before_crash = self.mode;
		self.index_before_crash = self.camera_index;
		self.view_target = -1;
		_mode_set(self, CameraMode::FixedAngle);
		self.yaw = ABOVE;
	} else if (self.mode == CameraMode::FixedAngle) {
		// these two would stay at the crash
		const bool was_there = self.mode_before_crash == CameraMode::Observer || self.mode_before_crash == CameraMode::Weapon;
		_mode_set(self, was_there ? CameraMode::Orbit : self.mode_before_crash, self.index_before_crash);
		self.yaw = CAMERA_ABOVE_TAIL;
	} else {
		return;
	}
	self.pitch = 0;
	self.fixed_heading = heading_of(aircraft_angles(*self.aircraft).front);
}

///////////////////////////// places /////////////////////////////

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

// what the pilot sees shakes when the air does that to the wings
static glm::vec3 _buffet_rotation(const World& world, const Aircraft& self) {
	if (!world.settings.buffet_shake || self.forces.buffet <= 0) {
		return {};
	}
	// shortcut: the angle and how often it swings are guessed
	constexpr float ANGLE = 0.3f; // degrees
	const double time = world.sim.time - (1 - sim_step_shown(world)) * SIM_DT;
	const auto swing = [&](double hertz) { return (float) std::sin(std::fmod(time * hertz, 1.0) * RADIANS_MAX); };
	return self.forces.buffet * glm::radians(ANGLE) * glm::vec3{0, 0.6f * swing(11) + 0.4f * swing(17), swing(7)};
}

// pos: in the aircraft
static void _place_in_aircraft(const World& world, Camera& self, const Events& events, const glm::vec3& pos, const glm::vec3& angles, const glm::vec3& shake = {}) {
	const auto pose = aircraft_pose_shown(world, *self.aircraft);
	const auto ang = local_euler_angles_from_mat(glm::mat4_cast(pose.orientation) * transformation_matrix({}, angles)
		* transformation_matrix({}, _pilot_head_rotation(events) + shake));
	self.position = pose.translation + pose.orientation * pos;
	self.target_pos = self.position + ang.front;
	self.up = ang.up;
	self.velocity = self.aircraft->velocity;
}

static void _place_around(const World& world, Camera& self, const Events& events, const Aircraft& aircraft, bool is_new) {
	const float velocity = 0.40f * world.loop_timer.delta_time;
	self.yaw   += (events.camera_tracking_up - events.camera_tracking_down) * velocity;
	self.pitch += (events.camera_tracking_right - events.camera_tracking_left) * velocity;
	if (self.enable_rotating_around || (self.sees_crash && self.mode == CameraMode::FixedAngle)) {
		self.pitch += (7 * world.loop_timer.delta_time) / DEGREES_MAX * RADIANS_MAX;
	}

	constexpr float CAMERA_ANGLES_MAX = 89.0f / DEGREES_MAX * RADIANS_MAX;
	self.yaw = clamp(self.yaw, -CAMERA_ANGLES_MAX, CAMERA_ANGLES_MAX);

	// calc camera distance based on how large model is
	const float distance = self.zoom_multiplier * (aircraft.initial_aabb.max.y - aircraft.initial_aabb.min.y);

	const auto pose = aircraft_pose_shown(world, aircraft);
	// behind the tail it turns a moment later than the aircraft, else a roll would only be seen by the horizon
	constexpr float DELAY = 0.16f; // seconds
	self._tail_orientation = is_new || self.mode == CameraMode::Orbit ? pose.orientation
		: glm::slerp(self._tail_orientation, pose.orientation, 1 - (float) std::exp(-world.loop_timer.delta_time / DELAY));
	const auto angles = local_euler_angles_from_quat(self._tail_orientation);
	const bool turns_with_aircraft = self.mode != CameraMode::FixedAngle;
	auto transformation = turns_with_aircraft ? local_euler_angles_matrix(angles, pose.translation)
		: transformation_matrix(pose.translation, {-self.fixed_heading, 0, 0});
	transformation = glm::rotate(transformation, self.pitch, glm::vec3{0, -1, 0});
	transformation = glm::rotate(transformation, self.yaw, glm::vec3{-1, 0, 0});
	self.position = transformation * glm::vec4{0, 0, -distance, 1};
	self.target_pos = pose.translation;
	self.up = turns_with_aircraft ? angles.up : self.world_up;
	self.velocity = aircraft.velocity;
}

static float _radius(const Aircraft& self) {
	return std::max(glm::length(self.initial_aabb.max - self.initial_aabb.min) / 2, 1.0f);
}

// the aircraft flies by, and at VariablePoint it does again and again
static void _place_at_fixed_point(const World& world, Camera& self, bool is_new) {
	constexpr float SECONDS_AHEAD = 4, MIN_AHEAD = 60; // m
	const auto& aircraft = *self.aircraft;
	const auto pose = aircraft_pose_shown(world, aircraft);
	const float ahead = std::max(glm::length(aircraft.velocity) * SECONDS_AHEAD, MIN_AHEAD);

	const auto way = pose.translation - self._fixed_point;
	const bool has_passed = glm::length(way) > 1.5f * ahead && glm::dot(way, aircraft.velocity) >= 0;
	if (is_new || (self.mode == CameraMode::VariablePoint && has_passed)) {
		const auto front = pose.orientation * glm::vec3{0, 0, 1};
		const auto direction = glm::length(aircraft.velocity) > 1 ? glm::normalize(aircraft.velocity) : front;
		const glm::vec3 to_the_right {direction.z, 0, -direction.x};
		self._fixed_point = pose.translation + direction * ahead + to_the_right * 3.0f * _radius(aircraft);

		constexpr float EYE_HEIGHT = 2; // of somebody who stands there
		const auto ground = world_surface_at(world, self._fixed_point);
		self._fixed_point.y = std::min(self._fixed_point.y, ground.y - EYE_HEIGHT);
	}
	self.position = self._fixed_point;
	self.target_pos = pose.translation;
}

// behind and above the other aircraft, so that both are in the picture
static void _place_at_computer(const World& world, Camera& self) {
	const auto& computer = world.aircrafts[_target_index(world, self)];
	const auto pose = aircraft_pose_shown(world, computer);
	const float distance = 3 * _radius(computer);
	self.target_pos = aircraft_pose_shown(world, *self.aircraft).translation;
	self.position = pose.translation - normalize_or_zero(self.target_pos - pose.translation) * distance + self.world_up * 0.3f * distance;
	self.velocity = computer.velocity;
}

// it stays where the weapon hit something, until there is another one
static void _place_at_weapon(const World& world, Camera& self) {
	int index = world_find_projectile(world, self.weapon);
	if (index == -1) {
		index = _last_weapon(world, self);
		if (index == -1) {
			const auto back = self.position - self.target_pos;
			self.position = self.target_pos + normalize_or_zero(back) * std::max(glm::length(back), self.weapon_explosion);
			return;
		}
		self.weapon = world.projectiles[index].id;
	}

	constexpr float BEHIND = 12, ABOVE = 2; // m
	const auto& projectile = world.projectiles[index];
	const auto direction = glm::length(projectile.velocity) > 1 ? glm::normalize(projectile.velocity) : projectile.orientation * glm::vec3{0, 0, 1};
	self.target_pos = glm::mix(projectile.step_start, projectile.position, sim_step_shown(world));
	self.position = self.target_pos - direction * BEHIND + self.world_up * ABOVE;
	self.velocity = projectile.velocity;
	self.weapon_explosion = weapon_is_bomb(projectile.kind) ? 0.5f * projectile.blast_radius : 0;
}

// from the belly to where the bomb falls, the way of the aircraft is up
static void _place_at_bomb_sight(const World& world, Camera& self) {
	const auto& aircraft = *self.aircraft;
	const auto pose = aircraft_pose_shown(world, aircraft);
	const float belly = std::max(aircraft.initial_aabb.max.y, 0.0f);
	self.position = pose.translation + pose.orientation * glm::vec3{0, belly, 0};
	_bomb_impact(world, aircraft, self.target_pos);
	self.up = pose.orientation * glm::normalize(glm::vec3{0, -1, 1});
	self.velocity = aircraft.velocity;
}

static void _place_at_ils(const World& world, Camera& self, const Aircraft& aircraft) {
	constexpr float ABOVE = 1; // m, the antenna
	int index = self.camera_index;
	const auto ils = std::find_if(world.ground_objs.begin(), world.ground_objs.end(), [&](const auto& obj) { return _is_ils(obj) && index-- == 0; });
	const float height = std::max(-ils->initial_aabb.min.y, 0.0f); // the box of an empty model isn't finite
	self.position = ils->translation + self.world_up * (height + ABOVE);
	self.target_pos = aircraft_pose_shown(world, aircraft).translation;
}

// the stick turns it, the trigger moves it to the front and the button that chooses weapons back
static void _place_observer(const World& world, Camera& self, const Events& events) {
	const float dt = world.loop_timer.delta_time;
	const glm::vec2 stick { // right, back
		events.aileron_axis.value_or(events.stick_right - events.stick_left),
		events.elevator_axis.value_or(events.stick_back - events.stick_front),
	};
	const auto turn = stick * OBSERVER_TURN_SPEED * dt + glm::vec2{events.observer_mouse_dx, events.observer_mouse_dy} * self.mouse_sensitivity / 1000.0f;

	constexpr float PITCH_MAX = 89.0f / DEGREES_MAX * RADIANS_MAX;
	const float heading = heading_of(self.front) + turn.x;
	const float pitch = clamp(std::asin(clamp(-self.front.y, -1.0f, 1.0f)) + turn.y, -PITCH_MAX, PITCH_MAX);
	self.front = {std::sin(heading) * std::cos(pitch), -std::sin(pitch), std::cos(heading) * std::cos(pitch)};

	const int direction = events.observer_forward - events.observer_back;
	self._observer_speed = direction == 0 ? OBSERVER_SPEED_MIN : std::min(self._observer_speed + OBSERVER_ACCELERATION * dt, self.movement_speed);
	self.velocity = self.front * (direction * self._observer_speed);
	self.position += self.velocity * dt;
	self.target_pos = self.position + self.front;
}

// without a player
static void _place_flying(const World& world, Camera& self, const Events& events) {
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

// is_new: the camera was somewhere else in the last frame
static void _place(const World& world, Camera& self, const Events& events, bool is_new) {
	self.up = self.world_up;
	self.velocity = {};
	float height = NAN; // y of what must not be below a deck
	const auto* aircraft = camera_viewed_aircraft(world, self);
	if (self.aircraft == nullptr) {
		if (!vehicle_view(world, self.mode == CameraMode::Cockpit, self.position, self.target_pos)) {
			_place_flying(world, self, events);
		}
	} else if (self.mode == CameraMode::Cockpit) {
		_place_in_aircraft(world, self, events, self.aircraft->cockpit_pos, self.aircraft->cockpit_angles, _buffet_rotation(world, *self.aircraft));
	} else if (self.mode == CameraMode::EXCAMERA) {
		const auto& excamera = self.aircraft->excameras[self.camera_index];
		_place_in_aircraft(world, self, events, excamera.pos, excamera.angles);
	} else if (self.mode == CameraMode::Tower) {
		self.position = self.tower_viewpoints[self.camera_index];
		self.target_pos = aircraft_pose_shown(world, *aircraft).translation;
	} else if (self.mode == CameraMode::ILS) {
		_place_at_ils(world, self, *aircraft);
	} else if (self.mode == CameraMode::FixedPoint || self.mode == CameraMode::VariablePoint) {
		_place_at_fixed_point(world, self, is_new);
	} else if (self.mode == CameraMode::Computer) {
		_place_at_computer(world, self);
	} else if (self.mode == CameraMode::Weapon && (self.weapon != 0 || _last_weapon(world, self) != -1)) {
		_place_at_weapon(world, self);
	} else if (self.mode == CameraMode::BombingAim) {
		_place_at_bomb_sight(world, self);
	} else if (self.mode == CameraMode::Observer) {
		_place_observer(world, self, events);
	} else {
		_place_around(world, self, events, *aircraft, is_new);
		height = self.target_pos.y;
	}

	// never under the ground, or the deck that the aircraft is above
	const auto ground = world_surface_at(world, {self.position.x, std::isnan(height) ? self.position.y : height, self.position.z});
	const float moved = std::min(self.position.y, ground.y - (camera_eye_in_cockpit(self) ? EYE_ABOVE_GROUND : ABOVE_GROUND)) - self.position.y;
	self.position.y += moved;
	if (self.aircraft == nullptr || self.mode == CameraMode::Cockpit || self.mode == CameraMode::EXCAMERA || self.mode == CameraMode::Observer) {
		self.target_pos.y += moved; // it's a direction
	}
	self.front = normalize_or_zero(self.target_pos - self.position);
	if (self.front == glm::vec3{0, 0, 0}) {
		self.front = {0, 0, 1};
		self.target_pos = self.position + self.front;
	}
	if (std::abs(glm::dot(self.front, self.up)) > 0.9999f) { // straight up or down
		self.up = {0, 0, 1};
	}
}

static void _move(const World& world, Camera& self, Events& events) {
	if (self.aircraft) {
		_apply_keys(world, self, events);
		_leave_missing_place(world, self);
	} else if (world.vehicle.id != 0 && (events.cockpit_cycle || events.outside_cycle || events.outside_angle_toggle)) {
		_mode_set(self, events.cockpit_cycle ? CameraMode::Cockpit : CameraMode::Chase);
	}
	_place(world, self, events, self.mode != self._placed_mode);
	self._placed_mode = self.mode;
	events_clear_once_camera(events);
}

namespace sys {

	void projection_init(World& world) {
		DEF_SYSTEM

		signal_listen(world.signals.wnd_configs_changed);
	}

	void camera_update(World& world) {
		DEF_SYSTEM

		if (world.events.sub_window_menu) {
			const bool is_open = world.sub_window.menu_is_open;
			menus_close(world);
			world.sub_window.menu_is_open = !is_open;
		}
		_crash_view_update(world.camera);
		_move(world, world.camera, world.events);

		if (auto& self = world.sub_window; self.is_open) {
			self.camera.aircraft = world.camera.aircraft;
			self.camera.tower_viewpoints = world.camera.tower_viewpoints;
			_move(world, self.camera, self.events);
		}
	}

	// where the bomb falls is always in the middle
	void bomb_sight_prepare_render(World& world) {
		DEF_SYSTEM

		if (world.camera.aircraft == nullptr || world.camera.mode != CameraMode::BombingAim) {
			return;
		}
		const float aspect = world.projection.aspect;
		constexpr glm::vec4 COLOR {0, 1, 0, 0.8f};
		for (const float side : {-1.0f, 1.0f}) {
			for (const glm::vec2 direction : {glm::vec2{side, 0}, glm::vec2{0, side * aspect}}) {
				canvas_add(world.canvas, canvas::hud::Line {
					.p0 = glm::vec2{0.5f, 0.5f} + 0.01f * direction, .p1 = glm::vec2{0.5f, 0.5f} + 0.1f * direction, .color = COLOR,
				});
			}
		}
		canvas_add(world.canvas, canvas::hud::Circle { .center = {0.5f, 0.5f}, .radius = 0.05f, .color = COLOR });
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

		proj.center = camera.aircraft && camera.mode == CameraMode::Cockpit ? camera.aircraft->screen_center : shell_picture_center(world);
		proj.magnification = camera.aircraft ? camera_magnification(camera) : 1;

		self.view = camera_calc_view(camera);
		self.view_inverse = glm::inverse(self.view);

		auto lens = proj;
		if (hud_panel_in_view(world)) {
			lens.fovy = hud_panel_fovy(world);
			proj.magnification /= camera.aircraft->initial_zoom; // INITZOOM would cut the gauges off, that fit in now
			lens.magnification = proj.magnification;
		}
		self.projection = projection_calc_mat(lens);
		self.projection_inverse = glm::inverse(self.projection);

		self.projection_view = self.projection * self.view;
		self.projection_rotation = self.projection * glm::mat4(glm::mat3(self.view));
	}

}
