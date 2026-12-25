// What aircraft and ground objects carry to shoot with, from their .dat files and from missions.

#include <algorithm>

#include "world.h"

constexpr int ROCKETS_IN_POD = 19; // MAXNMRKT is 38 for two pods
constexpr float FLARE_POD_MASS = 150; // kg, see weapons.cpp

// shortcut: guessed, nobody says how many flares are in a pod, or in aircraft without MAXNMFLR. The manual only shows 60.
constexpr int FLARES_IN_POD = 30;
constexpr int FLARES_IN_AIRCRAFT = 60;

constexpr float FUEL_TANK_MAX = 800; // kg, of a FUEL without &

///////////////////////////// hardpoints /////////////////////////////

static mu::Vec<mu::Str> _words(mu::StrView str) {
	mu::Vec<mu::Str> words;
	for (size_t i = 0; i < str.size();) {
		const size_t end = std::min(str.find(' ', i), str.size());
		if (end > i) {
			words.emplace_back(str.substr(i, end - i));
		}
		i = end + 1;
	}
	return words;
}

static Hardpoint::Option _option_new(WeaponKind kind) {
	return Hardpoint::Option {
		.kind = kind,
		.max = kind == WeaponKind::RKT ? ROCKETS_IN_POD : kind == WeaponKind::FLR ? FLARES_IN_POD : 1,
		.fuel_max = kind == WeaponKind::FUEL ? FUEL_TANK_MAX : 0,
	};
}

static bool _position_parse(mu::StrView value, mu::StrView context, glm::vec3& pos) {
	const bool ok = dat_parse_floats(value, context, {&pos.x, &pos.y, &pos.z});
	pos.y = -pos.y; // files have +y up
	if (!ok) {
		mu::log_warning("ignore '{} {}'", context, value);
	}
	return ok;
}

// HRDPOINT 1.44m -1.7m 0.0m $INTERNAL B500*3 B250*5 FUEL&1000
static void _hardpoint_parse(AircraftWeapons& self, mu::StrView value) {
	Hardpoint hardpoint {};
	if (!_position_parse(value, "HRDPOINT", hardpoint.pos)) {
		return;
	}
	const auto words = _words(value);
	for (size_t i = 3; i < words.size(); i++) {
		const auto& word = words[i];
		if (word == "$INTERNAL") {
			hardpoint.internal = true;
			continue;
		}
		const auto name_end = word.find_first_of("*&");
		const auto kind = weapon_kind_find(word.substr(0, name_end));
		if (kind == WeaponKind::NONE) {
			mu::log_warning("ignore unknown weapon '{}' of a HRDPOINT", word);
			continue;
		}
		auto option = _option_new(kind);
		if (name_end != mu::Str::npos) {
			const float number = strtof(word.c_str() + name_end + 1, nullptr);
			if (!(number > 0 && number < 100000)) {
				mu::log_warning("ignore '{}' of a HRDPOINT", word);
				continue;
			}
			if (word[name_end] == '&') {
				option.fuel_max = number;
			} else {
				option.max *= std::max((int) number, 1);
			}
		}
		hardpoint.options.push_back(option);
	}
	self.hardpoints.push_back(std::move(hardpoint));
}

static const Hardpoint::Option* _option_of(const Hardpoint& self, WeaponKind kind) {
	for (const auto& option : self.options) {
		if (option.kind == kind) {
			return &option;
		}
	}
	return nullptr;
}

// one with place for another weapon of that kind, or null
static Hardpoint* _hardpoint_for(AircraftWeapons& self, WeaponKind kind) {
	for (auto& hardpoint : self.hardpoints) {
		const auto* option = _option_of(hardpoint, kind);
		if (option && hardpoint.kind == kind && hardpoint.count < option->max) {
			return &hardpoint;
		}
	}
	const auto free_for = [&](WeaponKind wanted, int count) -> Hardpoint* {
		for (auto& hardpoint : self.hardpoints) {
			const auto* option = _option_of(hardpoint, wanted);
			if (option && hardpoint.kind == WeaponKind::NONE && count <= option->max) {
				return &hardpoint;
			}
		}
		return nullptr;
	};
	if (auto* hardpoint = free_for(kind, 1)) {
		return hardpoint;
	}
	// what hangs there may as well hang somewhere else: MIG-29 has 4 AIM9X and 4 AIM120, that fit in one way only
	for (auto& hardpoint : self.hardpoints) {
		if (hardpoint.kind != kind && _option_of(hardpoint, kind)) {
			if (auto* other = free_for(hardpoint.kind, hardpoint.count); other && hardpoint.kind != WeaponKind::FUEL) {
				other->kind = hardpoint.kind;
				other->count = hardpoint.count;
				hardpoint.kind = WeaponKind::NONE;
				hardpoint.count = 0;
				return &hardpoint;
			}
		}
	}
	return nullptr;
}

///////////////////////////// count /////////////////////////////

float hardpoint_mass(const Hardpoint& self) {
	if (self.kind == WeaponKind::NONE) {
		return 0;
	}
	return self.count * weapon_spec(self.kind).mass + self.fuel + (self.kind == WeaponKind::FLR ? FLARE_POD_MASS : 0);
}

void aircraft_count_weapons(Aircraft& self) {
	auto& weapons = self.weapons;
	std::fill(std::begin(weapons.counts), std::end(weapons.counts), 0);
	const auto count_of = [&weapons](WeaponKind kind) -> int& { return weapons.counts[(int) kind]; };

	self.mass.load = weapons.payload;
	weapons.drag_area = 0;
	for (auto& hardpoint : weapons.hardpoints) {
		if (hardpoint.kind == WeaponKind::NONE) {
			continue;
		}
		const bool is_pod = hardpoint.kind == WeaponKind::RKT || hardpoint.kind == WeaponKind::FLR;
		if (hardpoint.count == 0 && !is_pod) {
			hardpoint.kind = WeaponKind::NONE;
			continue;
		}
		const auto& spec = weapon_spec(hardpoint.kind);
		self.mass.load += hardpoint_mass(hardpoint);
		if (self.is_realistic && self.rotor.exists && hardpoint.kind == WeaponKind::AGM65) {
			// No helicopter carries that one, those of an AH-64 are AGM-114: 99.9 lb each, TM 1-1520-238-10 page 6-13 (pdf page 386)
			constexpr float AGM114_MASS = 45.3f;
			self.mass.load -= hardpoint.count * (spec.mass - AGM114_MASS);
		}
		if (!hardpoint.internal) {
			weapons.drag_area += spec.drag_area * (is_pod ? 1 : hardpoint.count);
		}
		count_of(hardpoint.kind) += hardpoint.kind == WeaponKind::FUEL ? (int) std::ceil(hardpoint.fuel) : hardpoint.count;
	}

	count_of(WeaponKind::GUN) = weapons.gun_rounds;
	for (const auto& turret : self.turrets) {
		if (turret.by_pilot && turret.weapon.kind == WeaponKind::GUN) {
			count_of(WeaponKind::GUN) += turret.weapon.rounds;
		}
	}
	count_of(WeaponKind::FLR) += weapons.flares;
	count_of(WeaponKind::SMOKE) = (int) std::ceil(weapons.smoke_oil);
}

float aircraft_take_tank_fuel(Aircraft& self, float fuel) {
	for (auto& hardpoint : self.weapons.hardpoints) {
		if (hardpoint.fuel > 0) {
			fuel = std::min(fuel, hardpoint.fuel);
			hardpoint.fuel -= fuel;
			aircraft_count_weapons(self);
			return fuel;
		}
	}
	return 0;
}

///////////////////////////// load /////////////////////////////

void aircraft_unload_weapons(Aircraft& self) {
	for (auto& hardpoint : self.weapons.hardpoints) {
		hardpoint.kind = WeaponKind::NONE;
		hardpoint.count = 0;
		hardpoint.fuel = 0;
	}
	self.weapons.flares = 0;
	aircraft_count_weapons(self);
}

// MAXNMAAM 999, no limit without it
static int _count_max(const DATMap& dat, WeaponKind kind) {
	const char* key = nullptr;
	switch (kind) {
	case WeaponKind::AIM9:   key = "MAXNMAAM"; break;
	case WeaponKind::AIM120: key = "MAXNAAMM"; break;
	case WeaponKind::AGM65:  key = "MAXNMAGM"; break;
	case WeaponKind::B500:   key = "MAXNBOMB"; break;
	case WeaponKind::RKT:    key = "MAXNMRKT"; break;
	default: break;
	}
	constexpr float MAX = 1000; // each one is drawn, files may ask for a million
	float max = MAX;
	if (key) {
		datmap_get_floats(dat, key, {&max});
	}
	return clamp(max, 0.0f, MAX);
}

int aircraft_load_weapon(Aircraft& self, mu::StrView name, int count) {
	auto& weapons = self.weapons;
	count = clamp(count, 0, 1000000);

	if (name == "IFLR") {
		weapons.flares += count;
		aircraft_count_weapons(self);
		return count;
	}

	const auto kind = weapon_kind_find(name);
	if (kind == WeaponKind::NONE || kind == WeaponKind::GUN || kind == WeaponKind::SMOKE) {
		mu::log_warning("'{}' can't load '{}', ignore it", self.aircraft_template.short_name, name);
		return 0;
	}

	if (kind == WeaponKind::FUEL) {
		auto* hardpoint = _hardpoint_for(weapons, kind);
		if (hardpoint == nullptr) {
			return 0;
		}
		hardpoint->kind = kind;
		hardpoint->count = 1;
		hardpoint->fuel = std::min((float) count, _option_of(*hardpoint, kind)->fuel_max);
		aircraft_count_weapons(self);
		return hardpoint->fuel;
	}

	count = clamp(_count_max(self.dat, kind) - weapons.counts[(int) kind], 0, count);
	int left = count;
	while (left > 0) {
		auto* hardpoint = _hardpoint_for(weapons, kind);
		if (hardpoint == nullptr) {
			break;
		}
		const int added = std::min(left, _option_of(*hardpoint, kind)->max - hardpoint->count);
		hardpoint->kind = kind;
		hardpoint->count += added;
		left -= added;
	}

	if (left > 0 && kind == WeaponKind::FLR) {
		weapons.flares += left; // C-130 has 100 and no place for a pod
		left = 0;
	}
	// Older files only say where some of them are, like one AGMSLOT_ for 6 AGM of F-117A. And some of these have no place at all.
	if (left > 0 && !weapons.limited_by_hardpoints) {
		const auto carries = [&](const Hardpoint& hardpoint) { return hardpoint.kind == kind; };
		if (std::none_of(weapons.hardpoints.begin(), weapons.hardpoints.end(), carries)) {
			weapons.hardpoints.push_back(Hardpoint { .internal = true, .options = {_option_new(kind)}, .kind = kind });
		}
		for (; left > 0; left--) {
			Hardpoint* least = nullptr;
			for (auto& hardpoint : weapons.hardpoints) {
				if (carries(hardpoint) && (least == nullptr || hardpoint.count < least->count)) {
					least = &hardpoint;
				}
			}
			least->count++;
		}
	}

	aircraft_count_weapons(self);
	return count - left;
}

void aircraft_load_weapons(Aircraft& self) {
	const auto& dat = self.dat;
	const auto get = [&dat](const char* key, float fallback) {
		datmap_get_floats(dat, key, {&fallback});
		return fallback;
	};
	// numbers in files may be anything
	const auto get_count = [&get](const char* key, float fallback) { return (int) clamp(get(key, fallback), 0.0f, 1e6f); };

	auto& weapons = self.weapons;
	const auto kills = weapons.kills;
	weapons = {};
	weapons.kills = kills;

	// INITLOAD 0.0t                 #INITIAL PAYLOAD
	weapons.payload = get("INITLOAD", 0);
	// RADARCRS 0.1                  #RADAR CROSS SECTION
	weapons.radar_cross_section = std::max(get("RADARCRS", 1), 0.0f);
	// BMBAYRCS 1.0                  what an open bay adds to it
	weapons.bay_cross_section = std::max(get("BMBAYRCS", 0), 0.0f);

	// MACHNGUN  0.1m -0.40m  6.80m  #MACHINE GUN POSITION
	// MACHNGN2 ... to MACHNGN8
	for (const auto& line : dat.lines) {
		glm::vec3 pos;
		if ((line.key == "MACHNGUN" || line.key.starts_with("MACHNGN")) && _position_parse(line.value, line.key, pos)) {
			weapons.guns.push_back(pos);
		}
	}
	// GUNDIREC  0.0m 0.0m -1.0m     #MACHINE GUN DIRECTION
	if (glm::vec3 dir; dat.map.contains("GUNDIREC") && _position_parse(datmap_get_str(dat, "GUNDIREC"), "GUNDIREC", dir)
		&& glm::length(dir) > 0.001f) {
		weapons.gun_dir = glm::normalize(dir);
	}
	// INITIGUN 3000                 #INITIAL GUN
	weapons.gun_rounds = weapons.guns.empty() ? 0 : get_count("INITIGUN", 0);
	// GUNINTVL 0.04                 seconds between two rounds. Few files have 0, and no rounds
	const float interval = get("GUNINTVL", weapon_spec(WeaponKind::GUN).repeat_secs);
	weapons.gun_interval = interval > 0 ? interval : weapon_spec(WeaponKind::GUN).repeat_secs;
	// GUNPOWER 5
	weapons.gun_power = std::max(get("GUNPOWER", weapon_spec(WeaponKind::GUN).damage), 0.0f);

	// AAMSLOT_ 1.97m 0.78m -0.65m
	// AAMVISIB FALSE                they are in the aircraft
	struct Slot { mu::StrView key; const char* visible_key; std::initializer_list<WeaponKind> kinds; };
	static const Slot SLOTS[] {
		{"AAMSLOT_", "AAMVISIB", {WeaponKind::AIM9, WeaponKind::AIM9X, WeaponKind::AIM120}},
		{"AGMSLOT_", "AGMVISIB", {WeaponKind::AGM65}},
		{"BOMBSLOT", "BOMVISIB", {WeaponKind::B500, WeaponKind::B250, WeaponKind::B500HD}},
		{"RKTSLOT_", nullptr,    {WeaponKind::RKT}},
	};
	for (const auto& line : dat.lines) {
		if (line.key == "HRDPOINT") {
			_hardpoint_parse(weapons, line.value);
		}
		for (const auto& slot : SLOTS) {
			Hardpoint hardpoint {};
			if (line.key != slot.key || !_position_parse(line.value, line.key, hardpoint.pos)) {
				continue;
			}
			hardpoint.internal = slot.visible_key && !datmap_get_bool(dat, slot.visible_key, true);
			for (const auto kind : slot.kinds) {
				hardpoint.options.push_back(_option_new(kind));
			}
			weapons.hardpoints.push_back(std::move(hardpoint));
		}
	}
	// LMTBYHDP TRUE                 #Limit Max Num Weapon by Hardpoint
	weapons.limited_by_hardpoints = datmap_get_bool(dat, "LMTBYHDP", false);

	// WPNSHAPE FUEL STATIC aircraft/f22_fueltank.srf
	// shortcut: only for tanks and the same one after it falls, no file has another
	for (const auto& value : datmap_get_all(dat, "WPNSHAPE")) {
		if (const auto words = _words(value); words.size() == 3 && words[0] == "FUEL") {
			weapons.tank_shape = assets_path(words[2]);
		} else {
			mu::log_warning("ignore 'WPNSHAPE {}'", value);
		}
	}

	// FLAREPOS 2.75m -0.86m -2.87m 20.0m 0.0m 0.0m  # FLARE DISPENSER POSITION AND VELOCITY
	for (const auto& value : datmap_get_all(dat, "FLAREPOS")) {
		glm::vec3 pos, velocity;
		if (dat_parse_floats(value, "FLAREPOS", {&pos.x, &pos.y, &pos.z, &velocity.x, &velocity.y, &velocity.z})) {
			weapons.flare_dispensers.push_back({{pos.x, -pos.y, pos.z}, {velocity.x, -velocity.y, velocity.z}});
		} else {
			mu::log_warning("ignore 'FLAREPOS {}'", value);
		}
	}

	// SMOKEOIL 100.0kg
	weapons.smoke_oil = clamp(get("SMOKEOIL", 0), 0.0f, 1e6f);

	// INITIAAM 6                    #INITIAL AAM
	// LOADWEPN AIM9X 4
	constexpr struct { mu::StrView key; const char* name; } INITS[] {
		{"INITIAAM", "AIM9"}, {"INITAAMM", "AIM120"}, {"INITIAGM", "AGM65"}, {"INITBOMB", "B500"}, {"INITRCKT", "RKT"},
	};
	bool has_flares = false;
	const auto load = [&](mu::StrView name, mu::StrView context, mu::StrView value) {
		float count;
		if (!dat_parse_floats(value, context, {&count})) {
			mu::log_warning("ignore '{} {}'", context, value);
			return;
		}
		const int wanted = clamp(count, 0.0f, 1e6f), loaded = aircraft_load_weapon(self, name, wanted);
		if (loaded < wanted) {
			mu::log_warning("'{}' has place for {} of {} {}", self.aircraft_template.short_name, loaded, wanted, name);
		}
	};
	for (const auto& line : dat.lines) {
		for (const auto& init : INITS) {
			if (line.key == init.key) {
				load(init.name, line.key, line.value);
			}
		}
		if (line.key == "LOADWEPN") {
			const auto words = _words(line.value);
			if (words.size() != 2) {
				mu::log_warning("ignore 'LOADWEPN {}'", line.value);
				continue;
			}
			has_flares = has_flares || words[0] == "IFLR" || words[0] == "FLR";
			load(words[0], line.key, words[1]);
		}
	}
	aircraft_count_weapons(self); // not done yet if it has no weapons

	// MAXNMFLR 60
	// Whoever goes to war has some, the others don't.
	const auto has_any = [&] {
		return weapons.gun_rounds > 0 || !self.turrets.empty() || std::any_of(weapons.hardpoints.begin(), weapons.hardpoints.end(),
			[](const Hardpoint& hardpoint) { return hardpoint.count > 0; });
	};
	if (!has_flares && has_any()) {
		weapons.flares = get_count("MAXNMFLR", FLARES_IN_AIRCRAFT);
		aircraft_count_weapons(self);
	}

	// WEAPONCH AGM                  what is selected in the beginning
	constexpr struct { mu::StrView value; WeaponKind kind; } CHOICES[] {
		{"SMK", WeaponKind::SMOKE}, {"GUN", WeaponKind::GUN}, {"AGM", WeaponKind::AGM65}, {"BOM", WeaponKind::B500}, {"B25", WeaponKind::B250},
	};
	const auto choice = datmap_get_str(dat, "WEAPONCH");
	for (const auto& c : CHOICES) {
		if (choice == c.value) {
			aircraft_select_weapon(self, c.kind);
		}
	}
	if (weapons.selected == WeaponKind::NONE) {
		aircraft_select_next_weapon(self);
	}
}

///////////////////////////// turrets and ground objects /////////////////////////////

// shortcut: guessed, nobody says how well gunners shoot. Only gepard.dat does, with GUNPRECI 0.1deg.
constexpr float GUN_SPREAD = 0.5f; // degrees

void turret_weapon_parse(TurretWeapon& self, mu::StrView key, const char* value) {
	const auto parse = [&](std::initializer_list<float*> out) {
		if (!dat_parse_floats(value, key, mu::Vec<float*>(out))) {
			mu::log_warning("ignore '{} {}' of a turret", key, value);
			return false;
		}
		return true;
	};

	if (self.speed == 0) { // nothing is set yet
		const auto& gun = weapon_spec(WeaponKind::GUN);
		self.interval = gun.repeat_secs;
		self.power = gun.damage;
		self.range = gun.range;
		self.speed = gun.speed;
		self.spread = glm::radians(GUN_SPREAD);
	}
	if (key == "TURRETPO") {
		glm::vec3 pos, angles;
		if (parse({&pos.x, &pos.y, &pos.z, &angles.x, &angles.y, &angles.z})) {
			self.pos = {pos.x, -pos.y, pos.z}; // files have +y up
			self.angles = glm::radians(angles);
		}
	} else if (key == "TURRETAM") {
		float rounds = 0;
		parse({&rounds});
		self.rounds = clamp(rounds, 0.0f, 1e6f);
	} else if (key == "TURRETIV") {
		parse({&self.interval});
	} else if (key == "TURRETPW") {
		parse({&self.power});
	} else if (key == "TURRETRG") {
		parse({&self.range});
	} else if (key == "TURRETAR") {
		self.anti_air = true;
	} else if (key == "TURRETGD") {
		self.anti_ground = true;
	} else if (key == "TURRETWP") {
		const auto kind = weapon_kind_find(value);
		if (!weapon_is_aam(kind)) {
			mu::log_warning("a turret can't fire '{}', ignore it", value);
			return;
		}
		// a missile of a turret isn't as good as the same of an aircraft, see weapons.cpp
		self.kind = kind;
		self.speed = 800;
		self.turn_rate = glm::radians(90.0f);
		self.seeker_angle = glm::radians(45.0f);
	}
}

void ground_obj_load_weapons(GroundObj& self) {
	const auto& dat = self.dat;
	const auto get = [&dat](const char* key, float fallback) {
		datmap_get_floats(dat, key, {&fallback});
		return fallback;
	};

	// GAMEOBJE FALSE, of trees
	self.can_be_target = datmap_get_bool(dat, "GAMEOBJE", true);
	// USEAIMAT 0m 5m 0m, of ships and others that aren't where their middle is
	const auto& box = self.initial_aabb;
	self.aim_at = glm::all(glm::lessThanEqual(box.min, box.max)) ? (box.min + box.max) * 0.5f : glm::vec3{};
	if (dat.map.contains("USEAIMAT")) {
		_position_parse(datmap_get_str(dat, "USEAIMAT"), "USEAIMAT", self.aim_at);
	}

	self.turrets = turrets_from_dat(dat);

	// INITIGUN 5000
	// GUNRANGE 800m
	// AAAMINPI -3deg                MINAIMPI is for all that don't have their own
	// AAAMAXPI 80deg
	// AAAMOUNT 0m 19.6m 25.4m       where its mesh is without it
	// AAAPOSIT 0.867m 0.782m 3.257m where rounds come out, seen from there
	struct Mount {
		const char *rounds, *range, *pitch_min, *pitch_max, *pos;
		const char* muzzle;
		int heading_class, pitch_class; // see AnimationClass
	};
	constexpr Mount GUN    {"INITIGUN", "GUNRANGE", "AAAMINPI", "AAAMAXPI", "AAAMOUNT", "AAAPOSIT", 1, 2};
	constexpr Mount SAM    {"INITISAM", "SAMRANGE", "SAMMINPI", "SAMMAXPI", "SAMMOUNT", "SAMPOSIT", 3, 4};
	constexpr Mount CANNON {"INITCANO", "CANRANGE", "CANMINPI", "CANMAXPI", "CANMOUNT", "",         5, 6};
	bool meshes_are_placed = false;
	const auto mount_add = [&](const Mount& mount) -> TurretWeapon* {
		const float rounds = get(mount.rounds, 0), range = get(mount.range, 0);
		if (!(rounds >= 1 && range > 0)) {
			return nullptr;
		}
		auto& turret = self.turrets.emplace_back();
		auto& weapon = turret.weapon;
		weapon.rounds = std::min(rounds, 1e6f);
		weapon.range = range;
		weapon.speed = weapon_spec(WeaponKind::GUN).speed;

		// AIMROTAT 240deg               each second
		// AIMPITCH 240deg
		turret.speed = glm::radians(glm::vec2{get("AIMROTAT", 90), get("AIMPITCH", 90)});
		turret.min = {-RADIANS_MAX / 2, glm::radians(get(mount.pitch_min, get("MINAIMPI", 0)))};
		turret.max = {RADIANS_MAX / 2, glm::radians(std::min(get(mount.pitch_max, get("MAXAIMPI", 90)), 90.0f))};
		turret.max.y = std::max(turret.min.y, turret.max.y);
		turret.neutral = turret.command = turret.actual = glm::clamp(glm::vec2{0, 0}, turret.min, turret.max);

		if (!meshes_are_placed) {
			meshes_transform(self.model.meshes, glm::identity<glm::mat4>());
			meshes_are_placed = true;
		}
		meshes_foreach(self.model.meshes, [&](const Mesh& mesh) {
			if ((int) mesh.animation_type == mount.heading_class) {
				turret.heading_mesh = mesh.name;
				weapon.pos = glm::vec3(mesh.transformation[3]);
			} else if ((int) mesh.animation_type == mount.pitch_class) {
				turret.pitch_mesh = mesh.name;
			}
			return true;
		});
		if (dat.map.contains(mount.pos)) {
			_position_parse(datmap_get_str(dat, mount.pos), mount.pos, weapon.pos);
		}
		for (const auto& value : datmap_get_all(dat, mount.muzzle)) {
			if (glm::vec3 pos; _position_parse(value, mount.muzzle, pos)) {
				weapon.muzzles.push_back(pos);
			}
		}
		return &weapon;
	};

	// ANTIGRND TRUE                 it shoots at ground objects too
	const bool anti_ground = datmap_get_bool(dat, "ANTIGRND", false);

	if (auto* gun = mount_add(GUN)) {
		gun->anti_air = true;
		gun->anti_ground = anti_ground;
		gun->power = weapon_spec(WeaponKind::GUN).damage;
		// AAAINTVL 0.03sec
		gun->interval = get("AAAINTVL", weapon_spec(WeaponKind::GUN).repeat_secs);
		// GUNPRECI 0.1deg
		gun->spread = glm::radians(get("GUNPRECI", GUN_SPREAD));
	}
	if (auto* sam = mount_add(SAM)) {
		sam->anti_air = true;
		// MSSLTYPE AIM9X
		const auto kind = weapon_kind_find(datmap_get_str(dat, "MSSLTYPE"));
		sam->kind = weapon_is_aam(kind) ? kind : WeaponKind::AIM9;
		// better than the same of an aircraft, see weapons.cpp
		sam->speed = 1020;
		sam->turn_rate = glm::radians(180.0f);
		sam->seeker_angle = glm::radians(30.0f);
		// SAMRLOAD 12 60                seconds, the least and the most
		// shortcut: the ones without it take the same as sam.dat
		sam->interval = 8;
		sam->interval_max = 90;
		datmap_get_floats(dat, "SAMRLOAD", {&sam->interval, &sam->interval_max});
	}
	if (auto* cannon = mount_add(CANNON)) {
		cannon->anti_ground = anti_ground;
		// shortcut: no key says how a cannon shoots, these are the cannons of udaloy.dat which are turrets
		cannon->power = 2;
		cannon->interval = 2;
		cannon->spread = glm::radians(0.2f);
	}
}
