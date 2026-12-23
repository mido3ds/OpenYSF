#include <algorithm>

#include "world.h"

// Where the numbers come from:
// - Community measurements of YSFLIGHT, forum.ysfhq.com t=5798: mass, damage, radius, range, turns and seekers of all weapons.
// - Speeds of missiles are the Mach numbers of the same page.
// shortcut: drag areas, accelerations, terminal speeds and repeat times are typical ones of the real weapons, nobody measured
// them in YSFLIGHT. Replace them when somebody does.
constexpr float MACH = 340.29f;
constexpr float DEGREE = RADIANS_MAX / 360;

static const WeaponSpec SPECS[] = {
	{.name = "GUN", .label = "GUN", .damage = 1, .speed = 1700, .range = 3000,
		.seeker_angle = 30 * DEGREE, .lock_range = 3000, .repeat_secs = 0.075f, .seeker = WeaponSeeker::AIRCRAFT},
	{.name = "AIM9", .label = "AAM", .mass = 90, .drag_area = 0.02f, .damage = 12, .fuse_radius = 18,
		.speed = 3 * MACH, .accel = 300, .range = 5000, .turn_rate = 90 * DEGREE,
		.seeker_angle = 30 * DEGREE, .lock_range = 5000, .seeker = WeaponSeeker::AIRCRAFT},
	{.name = "AIM9X", .label = "A-AAM", .mass = 90, .drag_area = 0.02f, .damage = 12, .fuse_radius = 23,
		.speed = 3 * MACH, .accel = 300, .range = 5000, .turn_rate = 80 * DEGREE,
		.seeker_angle = 30 * DEGREE, .lock_range = 5000, .reacquires = true, .seeker = WeaponSeeker::AIRCRAFT},
	{.name = "AIM120", .label = "AAM(Mid)", .mass = 150, .drag_area = 0.025f, .damage = 12, .fuse_radius = 25,
		.speed = 4 * MACH, .accel = 250, .range = 30000, .turn_rate = 55 * DEGREE,
		.seeker_angle = 30 * DEGREE, .lock_range = 30000, .reacquires = true, .seeker = WeaponSeeker::AIRCRAFT},
	// It only explodes by a hit. Models may have holes, so what comes that close counts as one.
	{.name = "AGM65", .label = "AGM", .mass = 300, .drag_area = 0.06f, .damage = 12, .fuse_radius = 2,
		.speed = MACH, .accel = 100, .range = 5000, .turn_rate = 90 * DEGREE,
		.seeker_angle = 20 * DEGREE, .lock_range = 20000, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "RKT", .label = "RKT", .mass = 10, .drag_area = 0.08f, .damage = 10,
		.speed = 800, .accel = 400, .range = 10000, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "B500", .label = "BOM(500lb)", .mass = 249.5f, .drag_area = 0.04f, .damage = 50, .blast_radius = 122,
		.terminal_speed = 300, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "B250", .label = "BOM(250lb)", .mass = 120, .drag_area = 0.025f, .damage = 35, .blast_radius = 79.5f,
		.terminal_speed = 280, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "B500HD", .label = "BOM(500lb-HD)", .mass = 249.5f, .drag_area = 0.04f, .damage = 35, .blast_radius = 79.5f,
		.terminal_speed = 80, .repeat_secs = 0.2f, .seeker = WeaponSeeker::GROUND_OBJECT},
	{.name = "FLR", .label = "FLR", .drag_area = 0.05f, .terminal_speed = 40, .repeat_secs = 0.5f},
	{.name = "SMOKE", .label = "SMOKE"},
	{.name = "FUEL", .label = "FUEL", .mass = 150, .drag_area = 0.1f, .terminal_speed = 150},
};
static_assert(std::size(SPECS) == WEAPON_KINDS);

const WeaponSpec& weapon_spec(WeaponKind kind) {
	mu_assert(kind != WeaponKind::NONE);
	return SPECS[(int) kind];
}

WeaponKind weapon_kind_find(mu::StrView name) {
	for (int i = 0; i < WEAPON_KINDS; i++) {
		if (name == SPECS[i].name) {
			return (WeaponKind) i;
		}
	}
	return WeaponKind::NONE;
}

///////////////////////////// find /////////////////////////////

template<typename T>
static int _find(const mu::Vec<T>& all, ObjectId id) {
	for (int i = 0; id != 0 && i < (int) all.size(); i++) {
		if (all[i].id == id) {
			return i;
		}
	}
	return -1;
}

int world_find_aircraft(const World& world, ObjectId id)   { return _find(world.aircrafts, id); }
int world_find_ground_obj(const World& world, ObjectId id) { return _find(world.ground_objs, id); }
int world_find_projectile(const World& world, ObjectId id) { return _find(world.projectiles, id); }
