// Stand-ins for the functions of weapons.h that the pilots call, until src/weapons.cpp has them.
// shortcut: rounds, missiles and bombs hit at once, and nothing is loaded. Delete this file and the call of
// weapons_stub_update() when the branch of the weapons is merged: the linker reports every function twice until then.

#include "world.h"

#include <algorithm>

bool aircraft_select_weapon(Aircraft& self, WeaponKind kind) {
	self.weapons.selected = kind;
	return self.weapons.counts[(int) kind] > 0;
}

// shortcut: up to 4 of each, nobody asks where they hang
constexpr int STUB_COUNT_MAX = 4;

void aircraft_unload_weapons(Aircraft& self) {
	self.weapons.hardpoints.clear();
	self.weapons.flares = 0;
	for (int kind = 1; kind < WEAPON_KINDS; kind++) {
		self.weapons.counts[kind] = 0;
	}
}

int aircraft_load_weapon(Aircraft& self, mu::StrView name, int count) {
	auto& weapons = self.weapons;
	const auto kind = name == "IFLR" ? WeaponKind::FLR : weapon_kind_find(name);
	if (kind == WeaponKind::NONE || count <= 0) {
		return 0;
	}
	auto& there = weapons.counts[(int) kind];
	if (name == "IFLR") {
		weapons.flares += count;
	} else {
		count = std::min(count, STUB_COUNT_MAX - there);
		if (count <= 0) {
			return 0;
		}
		weapons.hardpoints.push_back(Hardpoint { .kind = kind, .count = count });
	}
	there += count;
	return count;
}

bool world_target_at(const World& world, ObjectId target, glm::vec3& position, glm::vec3& velocity) {
	if (const int i = world_find_aircraft(world, target); i != -1 && !world.aircrafts[i].damage.destroyed) {
		position = world.aircrafts[i].translation;
		velocity = world.aircrafts[i].velocity;
		return true;
	}
	if (const int i = world_find_ground_obj(world, target); i != -1 && !world.ground_objs[i].damage.destroyed) {
		position = world.ground_objs[i].translation;
		velocity = world.ground_objs[i].angles.front * world.ground_objs[i].speed;
		return true;
	}
	return false;
}

bool intercept_point(const glm::vec3& from, float speed, const glm::vec3& target, const glm::vec3& target_velocity, glm::vec3& point) {
	point = target;
	for (int i = 0; i < 4; i++) {
		point = target + target_velocity * (glm::distance(point, from) / speed);
	}
	return true;
}

bool aircraft_gun_lead(const World& world, const Aircraft& self, ObjectId target, glm::vec3& point) {
	const auto& spec = weapon_spec(WeaponKind::GUN);
	glm::vec3 position, velocity;
	return world_target_at(world, target, position, velocity) && glm::distance(position, self.translation) < spec.range
		&& intercept_point(self.translation, spec.speed, position, velocity - self.velocity, point);
}

bool aircraft_bomb_impact(const World& world, const Aircraft& self, WeaponKind, glm::vec3& point) {
	auto velocity = self.velocity;
	point = self.translation;
	constexpr float STEP = 0.1f;
	for (int i = 0; i < 600; i++) {
		velocity.y += GRAVITY * STEP;
		point += velocity * STEP;
		if (const float ground = scenery_surface_at(world.scenery, point.x, point.z).y; point.y > ground) {
			point.y = ground;
			return true;
		}
	}
	return false;
}

int aircraft_missile_incoming(const World&, const Aircraft&) {
	return -1;
}

bool aircraft_on_radar(const World&, const glm::vec3&, const Aircraft&) {
	return true;
}

bool aircraft_fire_weapon(World& world, int index, WeaponKind kind) {
	auto& weapons = world.aircrafts[index].weapons;
	if (weapons.counts[(int) kind] <= 0 || weapons.reload_secs[(int) kind] > 0) {
		return false;
	}
	weapons.counts[(int) kind]--;
	weapons.reload_secs[(int) kind] = std::max(weapon_spec(kind).repeat_secs, 0.2f);

	const auto& spec = weapon_spec(kind);
	glm::vec3 target, velocity;
	if (glm::vec3 point; weapon_is_bomb(kind) && aircraft_bomb_impact(world, world.aircrafts[index], kind, point)) {
		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			if (glm::distance(world.ground_objs[i].translation, point) < spec.blast_radius) {
				ground_obj_damage(world, i, spec.damage, DamageCause::WEAPON, point, world.aircrafts[index].id);
			}
		}
	} else if (world_target_at(world, weapons.wanted_target, target, velocity)) {
		if (const int i = world_find_aircraft(world, weapons.wanted_target); i != -1) {
			aircraft_damage(world, i, spec.damage, DamageCause::WEAPON, target, world.aircrafts[index].id);
		} else {
			ground_obj_damage(world, world_find_ground_obj(world, weapons.wanted_target), spec.damage, DamageCause::WEAPON, target, world.aircrafts[index].id);
		}
	}
	return true;
}

// points there at once
static bool _aim(const World& world, Turret& turret, ObjectId target) {
	glm::vec3 position, velocity;
	turret.weapon.trigger = world_target_at(world, target, position, velocity);
	return turret.weapon.trigger;
}

bool aircraft_turret_aim(World& world, int aircraft, int turret, ObjectId target) {
	return _aim(world, world.aircrafts[aircraft].turrets[turret], target);
}

bool ground_obj_turret_aim(World& world, int ground_obj, int turret, ObjectId target) {
	return _aim(world, world.ground_objs[ground_obj].turrets[turret], target);
}

void weapons_stub_update(World& world) {
	for (int i = 0; i < (int) world.aircrafts.size(); i++) {
		auto& self = world.aircrafts[i];
		auto& weapons = self.weapons;
		weapons.locked_target = weapons.wanted_target;
		for (auto& secs : weapons.reload_secs) {
			secs -= (float) SIM_DT;
		}
		if (weapons.trigger_gun && weapons.gun_rounds > 0 && weapons.reload_secs[0] <= 0) {
			weapons.gun_rounds--;
			weapons.reload_secs[0] = weapon_spec(WeaponKind::GUN).repeat_secs;
			glm::vec3 lead, position, velocity;
			if (aircraft_gun_lead(world, self, weapons.wanted_target, lead)) {
				const auto way = lead - self.translation, nose = self.orientation * weapons.gun_dir;
				constexpr float SIZE = 3;
				if (glm::dot(way, nose) > 0 && glm::length(way - nose * glm::dot(way, nose)) < SIZE && world_target_at(world, weapons.wanted_target, position, velocity)) {
					const auto id = self.id;
					if (const int target = world_find_aircraft(world, weapons.wanted_target); target != -1) {
						aircraft_damage(world, target, 1, DamageCause::WEAPON, position, id);
					} else {
						ground_obj_damage(world, world_find_ground_obj(world, weapons.wanted_target), 1, DamageCause::WEAPON, position, id);
					}
				}
			}
		}
		weapons.trigger = weapons.trigger_gun = false;
	}
}
