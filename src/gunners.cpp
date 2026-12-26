#include "world.h"

// Who turns the guns, cannon and launchers that no pilot has: of ground objects, ships and bombers.

constexpr float LOOK_PERIOD = 1; // seconds between two looks for a target

// Nobody holds a gun still in the wind. A gunner only shoots while it points near the target, so it's in bursts that spread, and
// a fighter can get through a formation of bombers. The same in each flight, and different for each turret.
// shortcut: guessed, so that a fighter survives some attacks, change it when somebody measures it in YSFLIGHT
static glm::vec2 _sway(double time, int aircraft, int turret) {
	constexpr float ANGLE = 1.2f; // degrees
	const float phase = std::fmod(time, 1000.0) + aircraft * 7.3f + turret * 2.9f;
	return glm::radians(ANGLE) * glm::vec2{std::sin(1.3f * phase), std::sin(2.1f * phase)};
}

static bool _is_flying(const World& world, const Aircraft& self) {
	constexpr float HEIGHT = 15; // metres, lower ones are in the shadow of the ground
	return !aircraft_on_ground(self) && aircraft_altitude(self, scenery_surface_at(world.scenery, self.translation.x, self.translation.z).y) > HEIGHT;
}

// The nearest enemy that the weapon may shoot at, 0 if there is none in range.
// from: of the world, owner: id of what has the weapon, only_combatants: see GroundObj::is_combatant
static ObjectId _find_target(const World& world, const TurretWeapon& weapon, const glm::vec3& from, ObjectId owner, int iff, bool only_combatants) {
	float best = weapon.range;
	ObjectId found = 0;
	for (const auto& other : world.aircrafts) {
		const float distance = glm::distance(other.translation, from);
		if (distance < best && other.id != owner && other.iff != iff && other.visible && !other.damage.destroyed
			&& (_is_flying(world, other) ? weapon.anti_air : weapon.anti_ground)
			// a seeker needs to see it, a gunner has eyes
			&& (weapon.kind == WeaponKind::GUN || aircraft_on_radar(world, from, other)) && !scenery_hides(world.scenery, from, other.translation)) {
			best = distance;
			found = other.id;
		}
	}
	if (weapon.anti_ground) {
		for (const auto& other : world.ground_objs) {
			const float distance = glm::distance(other.translation, from);
			if (distance < best && other.id != owner && other.spawn.iff != iff && other.visible && !other.damage.destroyed && other.can_be_target
				&& (other.is_combatant || !only_combatants) && !scenery_hides(world.scenery, from, other.translation)) {
				best = distance;
				found = other.id;
			}
		}
	}
	return found;
}

// looks: it's time to look for a better one. The target of the last step is in the weapon.
static bool _is_in_range(const World& world, const TurretWeapon& weapon, const glm::vec3& from) {
	glm::vec3 pos, velocity;
	return weapon.target != 0 && world_target_at(world, weapon.target, pos, velocity) && glm::distance(pos, from) < weapon.range;
}

namespace sys {

	void gunners_update(World& world) {
		DEF_SYSTEM

		// not all of them in the same step
		constexpr int STEPS = LOOK_PERIOD / SIM_DT;
		const int step = (int) std::llround(world.sim.time / SIM_DT);
		const auto looks_now = [step](int index) { return (step + index) % STEPS == 0; };

		for (int i = 0; i < (int) world.aircrafts.size(); i++) {
			auto& self = world.aircrafts[i];
			if (self.damage.destroyed || !self.visible || self.is_remote) {
				continue;
			}
			for (int t = 0; t < (int) self.turrets.size(); t++) {
				auto& turret = self.turrets[t];
				if (turret.by_pilot || turret.weapon.rounds <= 0) {
					continue;
				}
				if (looks_now(i)) {
					turret.weapon.target = _find_target(world, turret.weapon, self.translation, self.id, self.iff, false);
				}
				if (_is_in_range(world, turret.weapon, self.translation)) {
					aircraft_turret_aim(world, i, t, turret.weapon.target);
					turret.command = glm::clamp(turret.command + _sway(world.sim.time, i, t), turret.min, turret.max);
				} else {
					turret.command = turret.neutral;
				}
			}
		}

		const bool is_quiet = world.mission.is_running && !world.mission.data.ground_fire;
		for (int i = 0; i < (int) world.ground_objs.size(); i++) {
			auto& self = world.ground_objs[i];
			if (self.turrets.empty() || self.damage.destroyed || !self.visible || is_quiet || self.id == world.vehicle.id) {
				continue;
			}
			for (int t = 0; t < (int) self.turrets.size(); t++) {
				auto& turret = self.turrets[t];
				if (turret.weapon.rounds <= 0) {
					continue;
				}
				if (looks_now(i)) {
					turret.weapon.target = _find_target(world, turret.weapon, self.translation, self.id, self.spawn.iff,
						!(self.spawn.flags & GROUND_OBJ_TARGETS_ANY));
				}
				if (_is_in_range(world, turret.weapon, self.translation)) {
					ground_obj_turret_aim(world, i, t, turret.weapon.target);
				} else {
					turret.command = turret.neutral;
				}
				turret.weapon.trigger = turret.weapon.trigger && !net_is_client(world.network); // the server fires, here it only turns
			}
		}
	}

} // namespace sys
