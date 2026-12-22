#pragma once

#include <mu/utils.h>

// paths of files of one single aircraft
struct AircraftTemplate {
	mu::Str short_name; // a4.dat -> a4
	mu::Str dat, dnm, collision, cockpit;
	mu::Str coarse; // optional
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

// paths of files of one single scenery
struct GroundObjTemplate {
	mu::Str short_name; // ground/castle.dat -> castle
	mu::Str dat;
	mu::Str main; // either .srf or .dnm for model
	mu::Str coll_srf, cockpit_srf, coarse_srf; // optional
};

void _ground_obj_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, GroundObjTemplate>& map);

mu::Map<mu::Str, GroundObjTemplate> ground_obj_templates_from_dir(mu::StrView dir_abs_path);
