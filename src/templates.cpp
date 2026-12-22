#include "templates.h"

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

void _aircraft_templates_from_lst_file(mu::StrView lst_file_path, mu::Map<mu::Str, AircraftTemplate>& aircraft_templates) {
	auto parser = parser_from_file(lst_file_path);

	while (!parser_finished(parser)) {
		AircraftTemplate aircraft {};

		aircraft.dat = assets_path(parser_token_str(parser, mu::memory::tmp()));
		parser_expect(parser, ' ');

		aircraft.dnm = assets_path(parser_token_str(parser, mu::memory::tmp()));
		parser_expect(parser, ' ');

		aircraft.collision = assets_path(parser_token_str(parser, mu::memory::tmp()));
		parser_expect(parser, ' ');

		aircraft.cockpit = assets_path(parser_token_str(parser, mu::memory::tmp()));

		if (parser_accept(parser, ' ')) {
			aircraft.coarse = assets_path(parser_token_str(parser, mu::memory::tmp()));
		}
		parser_expect(parser, '\n');

		while (parser_accept(parser, '\n')) { }

		// get short_name from dat IDENTIFY
		if (_short_name_from_dat_file(aircraft.dat, aircraft.short_name)) {
			aircraft_templates[aircraft.short_name] = aircraft;
		}
	}
}

mu::Map<mu::Str, AircraftTemplate> aircraft_templates_from_dir(mu::StrView dir_abs_path) {
	auto sce_lst_files = mu::dir_list_files_with(dir_abs_path, [](const auto& filename) {
		return filename.starts_with("air") && filename.ends_with(".lst");
	}, mu::memory::tmp());

	mu::Map<mu::Str, AircraftTemplate> aircraft_templates;
	for (const auto& file : sce_lst_files) {
		parser_try(file, [&] { _aircraft_templates_from_lst_file(file, aircraft_templates); });
	}
	return aircraft_templates;
}

void _scenery_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, SceneryTemplate>& map) {
	auto parser = parser_from_file(file_abs_path, mu::memory::tmp());

	while (!parser_finished(parser)) {
		if (parser_accept(parser, ' ')) {
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, '\n')) {
		} else {
			SceneryTemplate tmpl{};

			tmpl.name = parser_token_str(parser);
			while (parser_accept(parser, ' ')) { }

			tmpl.fld = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(tmpl.fld);
			tmpl.fld = assets_path(tmpl.fld);
			while (parser_accept(parser, ' ')) { }

			tmpl.stp = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(tmpl.stp);
			tmpl.stp = assets_path(tmpl.stp);
			while (parser_accept(parser, ' ')) { }

			if (!parser_accept(parser, '\n')) {
				tmpl.yfs = parser_token_str(parser, mu::memory::tmp());
				_str_unquote(tmpl.yfs);
				if (tmpl.yfs.size() > 0) {
					tmpl.yfs = assets_path(tmpl.yfs);
				}
				while (parser_accept(parser, ' ')) { }

				tmpl.is_airrace = parser_accept(parser, "AIRRACE");
				while (parser_accept(parser, ' ')) { }

				parser_expect(parser, '\n');
			}

			map[tmpl.name] = std::move(tmpl);
		}
	}
}

mu::Map<mu::Str, SceneryTemplate> scenery_templates_from_dir(mu::StrView dir_abs_path) {
	auto sce_lst_files = mu::dir_list_files_with(dir_abs_path, [](const auto& filename) {
		return filename.starts_with("sce") && filename.ends_with(".lst");
	}, mu::memory::tmp());

	mu::Map<mu::Str, SceneryTemplate> scenery_templates;
	for (const auto& file : sce_lst_files) {
		parser_try(file, [&] { _scenery_templates_from_lst_file(file, scenery_templates); });
	}
	return scenery_templates;
}

void _ground_obj_templates_from_lst_file(mu::StrView file_abs_path, mu::Map<mu::Str, GroundObjTemplate>& map) {
	auto parser = parser_from_file(file_abs_path, mu::memory::tmp());

	while (!parser_finished(parser)) {
		if (parser_accept(parser, ' ')) {
			parser_skip_after(parser, '\n');
		} else if (parser_accept(parser, '\n')) {
		} else {
			GroundObjTemplate tmpl{};

			tmpl.dat = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(tmpl.dat);
			tmpl.dat = assets_path(tmpl.dat);
			while (parser_accept(parser, ' ')) { }

			tmpl.main = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(tmpl.main);
			tmpl.main = assets_path(tmpl.main);
			while (parser_accept(parser, ' ')) { }

			tmpl.coll_srf = parser_token_str(parser, mu::memory::tmp());
			_str_unquote(tmpl.coll_srf);
			tmpl.coll_srf = assets_path(tmpl.coll_srf);
			while (parser_accept(parser, ' ')) { }

			if (!parser_accept(parser, '\n')) {
				tmpl.cockpit_srf = parser_token_str(parser, mu::memory::tmp());
				_str_unquote(tmpl.cockpit_srf);
				if (tmpl.cockpit_srf.size() > 0) {
					tmpl.cockpit_srf = assets_path(tmpl.cockpit_srf);
				}
				while (parser_accept(parser, ' ')) { }

				if (!parser_accept(parser, '\n')) {
					tmpl.coarse_srf = parser_token_str(parser, mu::memory::tmp());
					_str_unquote(tmpl.coarse_srf);
					if (tmpl.coarse_srf.size() > 0) {
						tmpl.coarse_srf = assets_path(tmpl.coarse_srf);
					}
					while (parser_accept(parser, ' ')) { }

					parser_expect(parser, '\n');
				}
			}

			// get short_name from dat IDENTIFY
			if (_short_name_from_dat_file(tmpl.dat, tmpl.short_name)) {
				map[tmpl.short_name] = std::move(tmpl);
			}
		}
	}
}

mu::Map<mu::Str, GroundObjTemplate> ground_obj_templates_from_dir(mu::StrView dir_abs_path) {
	auto sce_lst_files = mu::dir_list_files_with(dir_abs_path, [](const auto& filename) {
		return filename.starts_with("gro") && filename.ends_with(".lst");
	}, mu::memory::tmp());

	mu::Map<mu::Str, GroundObjTemplate> scenery_templates;
	for (const auto& file : sce_lst_files) {
		parser_try(file, [&] { _ground_obj_templates_from_lst_file(file, scenery_templates); });
	}
	return scenery_templates;
}
