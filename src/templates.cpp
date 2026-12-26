#include "templates.h"

#include <filesystem>

#include "assets_dir.h"
#include "parser.h"

static bool _short_name_from_dat_file(mu::StrView dat_file_path, mu::Str& short_name) {
	return parser_try(dat_file_path, [&] {
		auto parser = parser_from_file(dat_file_path, mu::memory::tmp());
		parser_skip_after(parser, "IDENTIFY ");
		short_name = parser_token_str(parser);
		_str_unquote(short_name);
	});
}

// f(words) for each line. A malformed one is skipped, everybody may write these files.
template<typename Function>
static void _foreach_line(mu::StrView lst_file_path, size_t min_words, Function f) {
	auto parser = parser_from_file(lst_file_path, mu::memory::tmp());
	while (!parser_finished(parser)) {
		const auto line = parser_token_str_with(parser, [](char c) { return c != '\n'; }, mu::memory::tmp());
		const auto words = words_of_line(line);
		if (words.size() >= min_words) {
			f(words);
		} else if (!words.empty()) {
			mu::log_warning("{}:{}: '{}' is too short, skip it", lst_file_path, parser.curr_line+1, line);
		}
		parser_accept(parser, '\n');
	}
}

// all of dir/{prefix}*.lst, everybody may add some
template<typename T>
static mu::Map<mu::Str, T> _from_dir(mu::StrView dir, mu::StrView prefix, void (*from_lst_file)(mu::StrView, mu::Map<mu::Str, T>&)) {
	mu::Map<mu::Str, T> templates;
	for (const auto& file : dir_files(dir, prefix, ".lst")) {
		parser_try(file, [&] { from_lst_file(file, templates); });
	}
	return templates;
}

// empty if the line hasn't got that many, or if it has "" there
static mu::Str _path(const mu::Vec<mu::Str>& words, size_t index) {
	return index < words.size() && !words[index].empty() ? assets_path(words[index]) : mu::Str();
}

void _aircraft_templates_from_lst_file(mu::StrView lst_file_path, mu::Map<mu::Str, AircraftTemplate>& aircraft_templates) {
	_foreach_line(lst_file_path, 2, [&](const auto& words) {
		AircraftTemplate aircraft {
			.dat = _path(words, 0),
			.dnm = _path(words, 1),
			.collision = _path(words, 2),
			.cockpit = _path(words, 3),
			.coarse = _path(words, 4),
		};
		if (_short_name_from_dat_file(aircraft.dat, aircraft.short_name)) {
			aircraft_templates[aircraft.short_name] = aircraft;
		}
	});
}

mu::Map<mu::Str, AircraftTemplate> aircraft_templates_from_dir(mu::StrView dir_abs_path) {
	return _from_dir(dir_abs_path, "air", _aircraft_templates_from_lst_file);
}

void _scenery_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, SceneryTemplate>& map) {
	// begins with scenery/, in the directory of the user or in maps/
	const auto path = [root = std::filesystem::path(file_abs_path).parent_path().parent_path()](const mu::Vec<mu::Str>& words, size_t index) {
		return index < words.size() && !words[index].empty() ? mu::Str((root / words[index]).generic_string()) : mu::Str();
	};
	_foreach_line(file_abs_path, 3, [&](const auto& words) {
		map[words[0]] = SceneryTemplate {
			.name = words[0],
			.fld = path(words, 1),
			.stp = path(words, 2),
			.yfs = path(words, 3),
			.is_airrace = words.size() > 4 && words[4] == "AIRRACE",
		};
	});
}

mu::Map<mu::Str, SceneryTemplate> scenery_templates_from_dir(mu::StrView dir_abs_path) {
	return _from_dir(dir_abs_path, "sce", _scenery_templates_from_lst_file);
}

void _ground_obj_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, GroundObjTemplate>& map) {
	_foreach_line(file_abs_path, 2, [&](const auto& words) {
		GroundObjTemplate ground_obj {
			.dat = _path(words, 0),
			.main = _path(words, 1),
			.coll_srf = _path(words, 2),
			.cockpit_srf = _path(words, 3),
			.coarse_srf = _path(words, 4),
		};
		if (_short_name_from_dat_file(ground_obj.dat, ground_obj.short_name)) {
			map[ground_obj.short_name] = ground_obj;
		}
	});
}

mu::Map<mu::Str, GroundObjTemplate> ground_obj_templates_from_dir(mu::StrView dir_abs_path) {
	return _from_dir(dir_abs_path, "gro", _ground_obj_templates_from_lst_file);
}
