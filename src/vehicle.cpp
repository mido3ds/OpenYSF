#include "vehicle.h"

#include <algorithm>

#include "hud_pen.h"
#include "world.h"

// shortcut: guessed, the weapon helps to aim at what is so near to its cross. Nobody hits aircraft with keys otherwise.
constexpr float AIM_HELP = 10 * RADIANS_MAX / DEGREES_MAX;
constexpr float AIM_SPEED = 0.7f, AIM_BY_MOUSE = 0.002f; // radians/s at the end of the stick, radians for each pixel
constexpr float STEER_SPEED = 3; // of the whole wheel in a second, by keys

bool vehicle_is_controllable(const GroundObj& ground_obj) {
	return !datmap_get_str(ground_obj.dat, "USERCTRL").empty();
}

bool vehicle_can_shoot(const DATMap& dat) {
	const auto can = datmap_get_str(dat, "USERCTRL");
	return can.find("GUN") != mu::Str::npos || can.find("SAM") != mu::Str::npos;
}

bool vehicle_can_drive(const DATMap& dat) {
	return datmap_get_str(dat, "USERCTRL").find("DRIVE") != mu::Str::npos;
}

int vehicle_index(const World& world) {
	return world.vehicle.id == 0 ? -1 : world_find_ground_obj(world, world.vehicle.id);
}

static bool _is_gun(WeaponKind kind) { return kind == WeaponKind::GUN; }

// does the selected weapon come out of it?
static bool _is_selected(const Vehicle& self, const Turret& turret) {
	return self.selected != WeaponKind::NONE && _is_gun(self.selected) == _is_gun(turret.weapon.kind);
}

bool vehicle_enter(World& world, int ground_obj) {
	const auto& target = world.ground_objs[ground_obj];
	const auto& dat = target.dat;
	// USERCTRL DRIVE GUN SAM
	const auto can = datmap_get_str(dat, "USERCTRL");
	if (can.empty() || target.damage.destroyed) {
		return false;
	}
	const auto get = [&dat](const char* key, float fallback) {
		datmap_get_floats(dat, key, {&fallback});
		return fallback;
	};
	const auto get_pos = [&dat](const char* key, glm::vec3 fallback) {
		if (dat.map.contains(key) && datmap_get_floats(dat, key, {&fallback.x, &fallback.y, &fallback.z})) {
			fallback.y = -fallback.y; // files have +y up
		}
		return fallback;
	};

	Vehicle self { .id = target.id, .brake = true };
	self.drives = can.find("DRIVE") != mu::Str::npos && target.motion.speed_max > 0;
	// MAXSPDRV 10km/h  # Max reverse speed
	self.reverse_speed_max = get("MAXSPDRV", 0);
	// MAXACCEL 8km/h
	// MAXAXLRV 8km/h
	// MAXBRAKE 20km/h                each second
	self.accel = std::max(target.motion.accel, 0.1f);
	self.reverse_accel = std::max(get("MAXAXLRV", self.accel), 0.1f);
	self.brake_accel = std::max(get("MAXBRAKE", 5), self.accel);
	// MANESPD1 1km/h
	// MANESPD2 25km/h  # Vehicle drifts with max steering input
	// MANESPD3 45km/h  # Vehicle drifts with minimum steering input
	const float speed_max = target.motion.speed_max;
	self.drift_speeds = {get("MANESPD1", 0), get("MANESPD2", speed_max), get("MANESPD3", speed_max + 1)};

	const float height = std::max(-target.initial_aabb.min.y, 0.0f); // the box of an empty model isn't finite
	const glm::vec3 roof {0, -(std::isfinite(height) ? height : 0) - 0.5f, 0};
	// COCKPITP 0m 1.72m 2.66m
	self.seat = get_pos("COCKPITP", roof);
	// AAAGUNNR 0m 2.9m 0.73m         where the gunner sits
	self.gunner = get_pos("AAAGUNNR", get_pos("SAMGUNNR", roof));

	for (const auto& turret : target.turrets) {
		const auto kind = turret.weapon.kind;
		const bool allowed = can.find(_is_gun(kind) ? "GUN" : "SAM") != mu::Str::npos;
		if (allowed && std::find(self.weapons.begin(), self.weapons.end(), kind) == self.weapons.end()) {
			self.weapons.push_back(kind);
		}
	}
	if (!self.drives && !self.weapons.empty()) {
		self.selected = self.weapons[0];
	}
	world.vehicle = self;
	world.camera.aircraft = nullptr;
	return true;
}

bool vehicle_place(World& world, const mu::Str& name, const glm::vec3& near) {
	const auto it = world.ground_obj_templates.find(name);
	if (it == world.ground_obj_templates.end()) {
		return false;
	}
	sys::collisions_begin_step(world); // whatever has just been loaded is where it is

	constexpr float BESIDE = 120, FAR = 3000; // m, the first one is beside a runway
	constexpr int DIRECTIONS = 12;
	for (float distance = BESIDE; distance < FAR; distance += BESIDE) {
		for (int i = 0; i < DIRECTIONS; i++) {
			constexpr float SKY = -10000, ROOF = 30, LEVEL = -0.95f; // m, and the cosine of a slope
			const auto beside = near + distance * heading_dir(RADIANS_MAX * (0.25f + (float) i / DIRECTIONS));
			const auto ground = world_surface_at(world, {beside.x, SKY, beside.z});
			const glm::vec3 pos {beside.x, ground.y, beside.z};
			const bool sails = ground.deck != -1 && !world.ground_objs[ground.deck].motion.path.empty();
			SegmentHit hit;
			if (ground.area == AreaKind::WATER || ground.normal.y > LEVEL || sails
				|| world_segment_hit(world, pos - glm::vec3{0, ROOF, 0}, pos - glm::vec3{0, 1, 0}, -1, hit)) {
				continue;
			}
			auto& vehicle = world.ground_objs.emplace_back(ground_obj_new(it->second, transformation_matrix(pos, {})));
			ground_obj_load(vehicle);
			if (vehicle_enter(world, world.ground_objs.size() - 1)) {
				return true;
			}
			ground_obj_unload(vehicle);
			world.ground_objs.pop_back();
			return false;
		}
	}
	return false;
}

void vehicle_leave(World& world) {
	if (const int index = vehicle_index(world); index != -1) {
		world.ground_objs[index].speed = 0; // nobody would stop it
	}
	world.vehicle = {};
}

///////////////////////////// drive /////////////////////////////

void vehicle_advance(World& world, GroundObj& self) {
	constexpr float DT = SIM_DT;
	const auto& vehicle = world.vehicle;
	auto& motion = self.motion;
	motion.turn_rate = 0;
	if (!vehicle.drives) {
		self.speed = 0;
		return;
	}

	const float wanted = vehicle.brake ? 0 : vehicle.reverse ? -vehicle.throttle * vehicle.reverse_speed_max : vehicle.throttle * motion.speed_max;
	const bool gets_faster = std::abs(wanted) > std::abs(self.speed) && wanted * self.speed >= 0;
	const float accel = gets_faster ? (vehicle.reverse ? vehicle.reverse_accel : vehicle.accel)
		: vehicle.brake || wanted * self.speed < 0 ? vehicle.brake_accel : vehicle.accel;
	self.speed += clamp(wanted - self.speed, -accel * DT, accel * DT);
	if (self.speed == 0) {
		return;
	}

	// shortcut: it turns less where the file says that it drifts
	const float speed = std::abs(self.speed);
	const auto& drift = vehicle.drift_speeds;
	const float rolls = clamp((speed - drift[0]) / 2, 0.0f, 1.0f);
	const float grips = 1 - 0.8f * clamp((speed - drift[1]) / std::max(drift[2] - drift[1], 0.1f), 0.0f, 1.0f);
	motion.turn_rate = clamp(vehicle.steering, -1.0f, 1.0f) * motion.turn_rate_max * rolls * grips * (self.speed < 0 ? -1 : 1);

	const auto front = glm::angleAxis(motion.turn_rate * DT, glm::vec3{0, 1, 0}) * self.angles.front;
	const auto to = self.translation + DT * self.speed * front;

	// houses, others and the sea stop it
	const auto direction = front * (self.speed < 0 ? -1.0f : 1.0f);
	const auto bumper = glm::vec3{0, -1, 0} + direction * std::min(self.collision_model.radius, 5.0f);
	const auto ground = world_surface_at(world, to);
	const int index = &self - world.ground_objs.data();
	SegmentHit hit;
	if (ground.area == AreaKind::WATER || world_segment_hit(world, self.translation + glm::vec3{0, -1, 0}, to + bumper, -1, hit, index)) {
		self.speed = 0;
		motion.turn_rate = 0;
		return;
	}
	self.translation = {to.x, ground.y, to.z};
	const auto level_front = normalize_or_zero(front - glm::dot(front, ground.normal) * ground.normal);
	self.angles = LocalEulerAngles { .up = ground.normal, .front = level_front };
}

///////////////////////////// aim /////////////////////////////

// unit, in the world
static glm::vec3 _aim_of(const GroundObj& self, const Turret& turret, glm::vec2 aim) {
	const auto turned = transformation_matrix({}, turret.weapon.angles) * transformation_matrix({}, {aim, 0});
	return glm::mat3(local_euler_angles_matrix(self.angles, {})) * glm::mat3(turned) * glm::vec3{0, 0, 1};
}

glm::vec3 vehicle_aim(const World& world) {
	const int index = vehicle_index(world);
	if (index == -1) {
		return {0, 0, 1};
	}
	const auto& self = world.ground_objs[index];
	for (const auto& turret : self.turrets) {
		if (_is_selected(world.vehicle, turret)) {
			return _aim_of(self, turret, world.vehicle.aim);
		}
	}
	return self.angles.front;
}

// the enemy that is nearest to the cross, 0 if there is none that the weapon reaches
static ObjectId _find_target(const World& world, const GroundObj& self, const Turret& turret) {
	const auto aim = _aim_of(self, turret, world.vehicle.aim);
	float best = std::cos(AIM_HELP);
	ObjectId found = 0;
	const auto look_at = [&](ObjectId id, int iff, const glm::vec3& pos) {
		const auto way = pos - self.translation;
		const float near = glm::dot(normalize_or_zero(way), aim);
		if (iff != self.spawn.iff && near > best && glm::length(way) < turret.weapon.range && !scenery_hides(world.scenery, self.translation, pos)) {
			best = near;
			found = id;
		}
	};
	for (const auto& other : world.aircrafts) {
		if (other.visible && !other.damage.destroyed) {
			look_at(other.id, other.iff, other.translation);
		}
	}
	for (const auto& other : world.ground_objs) {
		if (_is_gun(turret.weapon.kind) && other.visible && !other.damage.destroyed && other.can_be_target) {
			look_at(other.id, other.spawn.iff, other.translation);
		}
	}
	return found;
}

static void _aim_and_fire(World& world, int index, bool trigger, glm::vec2 turn) {
	auto& self = world.ground_objs[index];
	for (int i = 0; i < (int) self.turrets.size(); i++) {
		auto& turret = self.turrets[i];
		// SAMRLOAD 12 60, a player doesn't wait longer than the shortest time
		turret.weapon.reload_secs = std::min(turret.weapon.reload_secs, turret.weapon.interval);
		if (!_is_selected(world.vehicle, turret)) {
			continue;
		}
		auto aim = world.vehicle.aim + turn;
		if (turret.max.x - turret.min.x >= RADIANS_MAX - 0.001f) { // it turns around
			aim.x = std::remainder(aim.x, RADIANS_MAX);
		}
		world.vehicle.aim = glm::clamp(aim, turret.min, turret.max);
		turn = {}; // not again for the next one
		turret.command = world.vehicle.aim;
		turret.weapon.target = _find_target(world, self, turret);
		if (!trigger) {
			continue;
		}
		if (turret.weapon.target != 0) {
			ground_obj_turret_aim(world, index, i, turret.weapon.target); // it leads, and fires when it points there
		} else {
			turret.weapon.trigger = true;
		}
	}
}

///////////////////////////// the user /////////////////////////////

bool vehicle_view(const World& world, bool inside, glm::vec3& eye, glm::vec3& target) {
	const int index = vehicle_index(world);
	if (index == -1) {
		return false;
	}
	const auto& self = world.ground_objs[index];
	const auto pos = glm::mix(self.step_start.translation, self.translation, sim_step_shown(world));
	const auto aim = vehicle_aim(world);
	if (inside) {
		eye = glm::vec3(local_euler_angles_matrix(self.angles, pos) * glm::vec4(world.vehicle.selected == WeaponKind::NONE ? world.vehicle.seat : world.vehicle.gunner, 1));
	} else {
		constexpr float BEHIND = 18, ABOVE = 6; // m
		eye = pos - BEHIND * normalize_or_zero({aim.x, 0, aim.z}) + glm::vec3{0, -ABOVE, 0};
	}
	target = eye + aim * 100.0f;
	return true;
}

void vehicle_hud_draw(const HudPen& pen, const World& world) {
	const int index = vehicle_index(world);
	if (index == -1) {
		return;
	}
	constexpr float TEXT = 0.05f;
	const auto& vehicle = world.vehicle;
	const auto& self = world.ground_objs[index];
	int rounds = 0;
	ObjectId target = 0;
	float reload_secs = 0;
	for (const auto& turret : self.turrets) {
		if (_is_selected(vehicle, turret)) {
			rounds += turret.weapon.rounds;
			target = turret.weapon.target;
			reload_secs = turret.weapon.kind == WeaponKind::GUN ? 0 : turret.weapon.reload_secs;
		}
	}
	const auto text = [&](mu::StrView str, float y) { pen_text(pen, str, {-1.2f, y}, TEXT); };
	text(mu::str_tmpf("{:.0f} KM/H{}{}", std::abs(self.speed) * 3.6f, vehicle.reverse ? " REVERSE" : "", vehicle.brake ? " BRAKE" : ""), -0.80f);
	text(mu::str_tmpf("THROTTLE {:.0f}%", vehicle.throttle * 100), -0.88f);

	// where the picture looks to, and on the other side the way to the nearest enemy that flies
	const float heading = heading_of(world.camera.front);
	pen_text(pen, mu::str_tmpf("HEADING {:03}", nav_compass_degrees(world, heading)), {0, -0.96f}, TEXT, PenAlign::CENTER);
	const Aircraft* enemy = nullptr;
	const auto distance = [&self](const Aircraft& other) { return glm::distance(other.translation, self.translation); };
	for (const auto& other : world.aircrafts) {
		if (other.iff != self.spawn.iff && other.visible && !other.damage.destroyed && (!enemy || distance(other) < distance(*enemy))) {
			enemy = &other;
		}
	}
	if (enemy) {
		pen_pointer(pen, {1.1f, -0.80f}, 0.07f, heading_of(enemy->translation - self.translation) - heading);
		pen_text(pen, mu::str_tmpf("{:.1f} KM", distance(*enemy) / 1000), {1.1f, -0.96f}, TEXT, PenAlign::CENTER);
	}
	if (self.damage.taken > 0) {
		text(mu::str_tmpf("DMG {:.0f}%", std::min(100 * self.damage.taken / self.damage.strength, 100.0f)), -0.72f);
	}
	if (vehicle.selected == WeaponKind::NONE) {
		return;
	}
	const auto state = reload_secs > 0.5f ? mu::str_tmpf(" RELOAD {:.0f}", reload_secs) : mu::Str(target ? " LOCK" : "", mu::memory::tmp());
	text(mu::str_tmpf("{} {}{}", weapon_spec(vehicle.selected).label, rounds, state), -0.96f);
	constexpr float INNER = 0.02f, OUTER = 0.07f;
	for (const auto dir : {glm::vec2{1, 0}, glm::vec2{-1, 0}, glm::vec2{0, 1}, glm::vec2{0, -1}}) {
		pen_line(pen, INNER * dir, OUTER * dir);
	}
	if (target) {
		pen_arc(pen, {0, 0}, OUTER);
	}
}

namespace sys {

	void vehicle_update(World& world) {
		DEF_SYSTEM

		auto& self = world.vehicle;
		const int index = vehicle_index(world);
		if (index == -1) {
			self = {};
			return;
		}
		if (world.ground_objs[index].damage.destroyed) {
			return;
		}

		const auto& events = world.events;
		self.throttle = events.throttle_lever.value_or(self.throttle);
		self.throttle += (events.throttle_increase - events.throttle_decrease) * THROTTLE_SPEED * (float) SIM_DT;
		self.throttle = clamp(events.throttle_to_idle ? 0 : events.throttle_to_max ? 1 : self.throttle, 0.0f, 1.0f);
		if (events.reverser_toggle)                     { self.reverse = !self.reverse; }
		if (events.brake || events.wheel_brake_toggle)  { self.brake = !self.brake; }
		if (events.wheel_brake_on)                      { self.brake = true; }
		if (events.wheel_brake_off)                     { self.brake = false; }

		const bool trigger = events.fire_weapon || events.fire_gun;
		if (trigger && self.selected == WeaponKind::NONE && !self.weapons.empty()) {
			self.selected = self.weapons[0]; // else nothing would tell him why it doesn't shoot
		} else if (events.select_weapon && !self.weapons.empty()) { // each of them, then the wheel again
			const auto next = std::find(self.weapons.begin(), self.weapons.end(), self.selected);
			self.selected = next == self.weapons.end() ? self.weapons[0]
				: next + 1 != self.weapons.end() ? next[1] : self.drives ? WeaponKind::NONE : self.weapons[0];
		}

		const glm::vec2 stick { // right, back
			events.aileron_axis.value_or(events.stick_right - events.stick_left),
			events.elevator_axis.value_or(events.stick_back - events.stick_front),
		};
		const float wheel = self.selected == WeaponKind::NONE ? stick.x : events.rudder_axis.value_or(events.rudder_right - events.rudder_left);
		self.steering += clamp(wheel - self.steering, -STEER_SPEED * (float) SIM_DT, STEER_SPEED * (float) SIM_DT);
		if (self.selected != WeaponKind::NONE) {
			// headings of turrets are +ve to the left
			const auto turn = glm::vec2{-stick.x, stick.y} * AIM_SPEED * (float) SIM_DT - glm::vec2{events.mouse_dx, events.mouse_dy} * AIM_BY_MOUSE;
			_aim_and_fire(world, index, trigger, turn);
		}
	}

} // namespace sys
