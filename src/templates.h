#pragma once

#include <mu/utils.h>

// What to start with: the preferred one, or the first by name if the user doesn't have it, nullptr if there is none.
template<typename T>
const T* templates_default(const mu::Map<mu::Str, T>& templates, const mu::Str& preferred) {
	if (const auto it = templates.find(preferred); it != templates.end()) {
		return &it->second;
	}
	const auto first = std::min_element(templates.begin(), templates.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	return first == templates.end() ? nullptr : &first->second;
}

// paths of files of one single aircraft
struct AircraftTemplate {
	mu::Str short_name; // a4.dat -> a4
	mu::Str dat, dnm;
	mu::Str collision, cockpit, coarse; // optional, may be empty
};

void _aircraft_templates_from_lst_file(mu::StrView lst_file_path, mu::Map<mu::Str, AircraftTemplate>& aircraft_templates);

mu::Map<mu::Str, AircraftTemplate> aircraft_templates_from_dir(mu::StrView dir_abs_path);

// paths of files of one single scenery
struct SceneryTemplate {
	mu::Str name;
	mu::Str fld, stp;
	mu::Str yfs; // optional, may be empty
	bool is_airrace;
};

void _scenery_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, SceneryTemplate>& map);

mu::Map<mu::Str, SceneryTemplate> scenery_templates_from_dir(mu::StrView dir_abs_path);

// paths of files of one single ground object
struct GroundObjTemplate {
	mu::Str short_name; // ground/castle.dat -> castle
	mu::Str dat;
	mu::Str main; // either .srf or .dnm for model
	mu::Str coll_srf, cockpit_srf, coarse_srf; // optional, may be empty
};

void _ground_obj_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, GroundObjTemplate>& map);

mu::Map<mu::Str, GroundObjTemplate> ground_obj_templates_from_dir(mu::StrView dir_abs_path);
