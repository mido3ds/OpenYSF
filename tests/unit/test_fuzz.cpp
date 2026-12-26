#include "tests/test.h"

#include <filesystem>
#include <fstream>
#include <random>

#include "src/config.h"
#include "src/facade.h"
#include "src/mission.h"
#include "src/parser.h"
#include "src/realism.h"
#include "src/world.h"

// Files of users are full of mistakes. These load, fly and draw the fixtures with random ones, see test_fuzz_factor().
// OPENYSF_FUZZ_DIR=<dir> takes another directory with the layout of YSFLIGHT, which is only read.

namespace fs = std::filesystem;

struct Fuzz {
	std::mt19937 random {(uint32_t) test_fuzz_seed()};
	fs::path source, dir; // what is right, and the copy with mistakes
	std::vector<fs::path> files; // relative to both
	mu::ILogger* logger_before = mu::log_global_logger;
	struct Quiet : mu::ILogger {
		void log_debug(mu::StrView) override {}
		void log_info(mu::StrView) override {}
		void log_warning(mu::StrView) override {}
		void log_error(mu::StrView) override {}
	} quiet;

	Fuzz() {
		const char* other = getenv("OPENYSF_FUZZ_DIR");
		source = other ? other : OPENYSF_FIXTURES_DIR;
		dir = fs::temp_directory_path() / mu::str_tmpf("openysf-test-fuzz-{}", test_unique_number()).c_str();
		for (const auto& entry : fs::recursive_directory_iterator(source)) {
			const auto file = fs::relative(entry.path(), source);
			if (entry.is_directory()) {
				fs::create_directories(dir / file);
			} else if (entry.is_regular_file() && entry.file_size() < 3'000'000) {
				fs::copy_file(entry.path(), dir / file);
				fs::permissions(dir / file, fs::perms::owner_all);
				files.push_back(file);
			}
		}
		std::sort(files.begin(), files.end());
		assets_dir_set(dir.string());
		fmt::print(stderr, "after a crash what was read is in {}\n", dir.string());
		mu::log_global_logger = &quiet;
	}

	~Fuzz() {
		mu::log_global_logger = logger_before;
		fs::remove_all(dir);
	}

	size_t below(size_t n) { return n ? random() % n : 0; }

	std::vector<fs::path> files_with(std::initializer_list<const char*> extensions) const {
		std::vector<fs::path> out;
		for (const auto& file : files) {
			for (const auto* extension : extensions) {
				if (file.extension() == extension) {
					out.push_back(file);
				}
			}
		}
		return out;
	}

	static std::string read(const fs::path& path) {
		std::ifstream file(path, std::ios::binary);
		return {std::istreambuf_iterator<char>(file), {}};
	}

	void write(const fs::path& file, const std::string& content) const {
		std::ofstream(dir / file, std::ios::binary) << content;
	}

	std::string mutated(std::string str) {
		static const char* const NONSENSE[] = {
			"0", "-1", "1", "255", "256", "4294967296", "-9223372036854775809", "1e30", "-1e30", "1e-30", "3.4e38", "1e999", "nan", "-inf",
			"0m", "100000000", "-0", "", " ", "\t", "\n", "\"", "TRUE", "END", "\xff\x80", "2147483648deg", "50MACH", "{}", "%s",
		};
		for (int changes = 1 + below(4); changes > 0; changes--) {
			const size_t pos = below(str.size() + 1);
			const size_t line = pos == 0 ? 0 : str.rfind('\n', pos - 1) + 1; // npos + 1 is 0
			const size_t line_end = std::min(str.find('\n', pos), str.size());
			switch (below(8)) {
			case 0: str.resize(pos); break;
			case 1: str.erase(line, line_end + 1 - line); break;
			case 2: str.insert(line, str.substr(line, line_end + 1 - line)); break;
			case 3: { // two lines change places
				const auto moved = str.substr(line, line_end + 1 - line);
				str.erase(line, moved.size());
				const size_t other = str.find('\n', below(str.size() + 1));
				str.insert(other == std::string::npos ? 0 : other + 1, moved);
				break;
			}
			case 4:
				if (pos < str.size()) {
					str[pos] = random();
				}
				break;
			default: { // a word or a number becomes another one
				const size_t begin = str.find_first_not_of(" \n\r\t", pos);
				if (begin != std::string::npos) {
					str.replace(begin, str.find_first_of(" \n\r\t", begin) - begin, NONSENSE[below(std::size(NONSENSE))]);
				}
			}
			}
		}
		return str;
	}
};

static bool _is_finite(const glm::vec3& v) {
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

static void _load(const fs::path& file, const mu::Str& path) {
	const auto extension = file.extension();
	if (extension == ".fld") {
		field_from_fld_file(path);
	} else if (extension == ".dnm" || extension == ".srf") {
		auto model = extension == ".dnm" ? model_from_dnm_file(path) : model_from_srf_file(path);
		meshes_foreach(model.meshes, [](Mesh& mesh) {
			mesh_vertices(mesh);
			mesh_animate(mesh, 0, 1, 0.5f);
			return true;
		});
		if (facade_is_building(model, {})) {
			facade_vertices(model.meshes[0]);
		}
		collision_model_from_file(path);
	} else if (extension == ".stp") {
		start_info_from_stp_file(path);
	} else if (extension == ".dat") {
		const auto dat = datmap_from_dat_file(path);
		datmap_get_excameras(dat);
		turrets_from_dat(dat);
		if (file.parent_path() == fs::path("realism") / "aircraft") { // one of our own, laid over itself
			realism_dir_set(fs::path(path).parent_path().parent_path().string());
			aircraft_dat({.dat = path}, true);
		}
	} else if (extension == ".yfs") {
		Mission mission;
		if (mission_from_yfs_file(path, mission)) {
			if (!mission_save(mission, path) || !mission_from_yfs_file(path, mission)) {
				mu::panic("a mission can't be saved");
			}
		}
	} else if (extension == ".ist") {
		instrument_panel_from_str(file_read(path), path);
	} else if (extension == ".cfg") {
		Settings settings;
		settings_from_str(settings, file_read(path), path);
		settings_from_ysflight_cfg(settings, file_read(path), path);
		control_assignment_from_str(file_read(path), path);
	} else if (extension == ".lst") {
		const auto parent = fs::path(path).parent_path().string();
		aircraft_templates_from_dir(parent);
		scenery_templates_from_dir(parent);
		ground_obj_templates_from_dir(parent);
	}
}

TEST_SUITE(test_fuzz_files) {
	Fuzz fuzz;
	for (const auto& file : fuzz.files_with({".fld", ".dnm", ".srf", ".stp", ".dat", ".yfs", ".ist", ".cfg", ".lst"})) {
		const auto right = fuzz.read(fuzz.source / file);
		const auto path = mu::Str((fuzz.dir / file).string());
		for (int i = 0; i < 20 * test_fuzz_factor(); i++) {
			fuzz.write(file, fuzz.mutated(right));
			_load(file, path);
			memory_reset_tmp();
		}
		fuzz.write(file, right);
	}
}

// all aircraft, sceneries and ground objects of the files
struct FuzzTemplates {
	mu::Map<mu::Str, AircraftTemplate> aircrafts;
	mu::Map<mu::Str, SceneryTemplate> sceneries;
	mu::Map<mu::Str, GroundObjTemplate> ground_objs;

	explicit FuzzTemplates(const Fuzz& fuzz) {
		// fixtures for one topic have lists of their own that the game doesn't find
		for (const auto& file : fuzz.files_with({".lst"})) {
			const auto name = file.filename().string();
			const char* to = name.starts_with("air") ? "aircraft" : name.starts_with("sce") ? "scenery" : "ground";
			fs::copy_file(fuzz.source / file, fuzz.dir / to / name, fs::copy_options::overwrite_existing);
		}
		aircrafts = aircraft_templates_from_dir(assets_path("aircraft"));
		sceneries = scenery_templates_from_dir(assets_path("scenery"));
		ground_objs = ground_obj_templates_from_dir(assets_path("ground"));
		mu_test(!aircrafts.empty() && !sceneries.empty() && !ground_objs.empty());
	}

	void world_init(World& world) const {
		world.headless = true;
		world.settings.realistic_flight = test_is_realistic;
		world.projection.aspect = 4 / 3.0f;
		signal_listen(world.signals.scenery_loaded); // aircrafts
		signal_listen(world.signals.scenery_loaded); // ground objects
		world.aircraft_templates = aircrafts;
		world.scenery_templates = sceneries;
		world.ground_obj_templates = ground_objs;
	}
};

static bool _is_somewhere(const World& world) {
	return std::all_of(world.aircrafts.begin(), world.aircrafts.end(), [](const Aircraft& self) {
		return _is_finite(self.translation) && _is_finite(self.velocity);
	});
}

// everything of a flight but the window: a player who does this and that, a computer who fights him, a tank, and a frame
TEST_SUITE_TWICE(test_fuzz_flights) {
	Fuzz fuzz;
	const FuzzTemplates templates(fuzz);
	const auto others = fuzz.files_with({".acp", ".ist"});
	const auto one_of = [&](const auto& map) { return std::next(map.begin(), fuzz.below(map.size()))->second; };

	for (int i = 0; i < 60 * test_fuzz_factor(); i++) {
		const auto plane = one_of(templates.aircrafts), enemy = one_of(templates.aircrafts);
		const auto scenery = one_of(templates.sceneries);
		const auto thing = one_of(templates.ground_objs);

		std::vector<fs::path> broken;
		for (int n = 1 + fuzz.below(2); n > 0; n--) {
			const mu::Str candidates[] = {plane.dat, plane.dat, plane.dat, plane.dnm, plane.collision, plane.cockpit, plane.coarse,
				enemy.dat, scenery.fld, scenery.fld, scenery.stp, scenery.yfs, thing.dat, thing.dat, thing.main, thing.coll_srf,
				mu::Str((fuzz.dir / others[fuzz.below(others.size())]).string())};
			std::error_code err;
			const auto file = fs::relative(fs::path(candidates[fuzz.below(std::size(candidates))]), fuzz.dir, err);
			if (fs::is_regular_file(fuzz.dir / file, err)) {
				fuzz.write(file, fuzz.mutated(fuzz.read(fuzz.dir / file)));
				broken.push_back(file);
			}
		}

		World world {};
		templates.world_init(world);
		world.scenery = scenery_new(scenery);
		world.camera.aircraft = &aircraft_add(world, plane);
		world.environment.turbulence = fuzz.below(2);
		world.wind = fuzz.below(2) ? glm::vec3{10, 0, -5} : glm::vec3{};
		world.environment.clouds = {CloudLayer { .coverage = 0.3f, .bottom = 500, .top = 900 }};
		sim_load(world);
		aircraft_add(world, enemy).iff = 1;
		sim_load(world);
		pilot_command(world.aircrafts[1], {.task = PilotTask::DOGFIGHT, .target = world.aircrafts[0].id});
		if (fuzz.below(3) == 0) {
			vehicle_place(world, thing.short_name, world.aircrafts[0].translation);
		}
		for (int step = 0; step < 90; step++) {
			auto& events = world.events;
			events.throttle_increase = true;
			events.stick_back = step > 40;
			events.stick_left = step % 7 == 0;
			events.fire_weapon = events.fire_gun = events.select_weapon = step % 10 == 0;
			events.landing_gear_toggle = events.flap_toggle = events.afterburner_toggle = step == 50;
			events.cockpit_cycle = step % 20 == 0;
			sim_advance(world, SIM_DT);
			if (step % 20 == 0) {
				world.camera.mode = (CameraMode) fuzz.below((int) CameraMode::Observer + 1);
				sys::camera_update(world);
				sys::cached_matrices_recalc(world);
				world.canvas.atmosphere = canvas_atmosphere(world);
				sys::scenery_prepare_render(world);
				sys::aircrafts_prepare_render(world);
				sys::ground_objs_prepare_render(world);
				sys::weapons_prepare_render(world);
				sys::carriers_prepare_render(world);
				sys::effects_prepare_render(world);
				sys::hud_prepare_render(world);
				sys::bomb_sight_prepare_render(world);
				sys::canvas_lists_clear(world);
				world.text_overlay_list = mu::Vec<mu::Str>(mu::memory::tmp());
				memory_reset_tmp();
			}
		}
		if (!_is_somewhere(world)) {
			for (const auto& file : broken) {
				fmt::print(stderr, "{}, broken: {}\n{}\n", i, file.string(), fuzz.read(fuzz.dir / file));
			}
			mu::panic("an aircraft is nowhere");
		}
		for (const auto& file : broken) {
			fuzz.write(file, fuzz.read(fuzz.source / file));
		}
	}
}

TEST_SUITE_TWICE(test_fuzz_missions) {
	Fuzz fuzz;
	const FuzzTemplates templates(fuzz);
	for (const auto& file : fuzz.files_with({".yfs"})) {
		const auto right = fuzz.read(fuzz.source / file);
		const auto path = mu::Str((fuzz.dir / file).string());
		for (int i = 0; i < 20 * test_fuzz_factor(); i++) {
			fuzz.write(file, fuzz.mutated(right));
			World world {};
			templates.world_init(world);
			Mission mission;
			if (mission_from_yfs_file(path, mission) && mission_start(world, mission)) {
				for (int step = 0; step < 60; step++) {
					sim_advance(world, SIM_DT);
				}
				if (!world.aircrafts.empty()) {
					mission_supply(world, 0);
				}
				mission_end(world);
				if (!_is_somewhere(world)) {
					fmt::print(stderr, "{}, broken: {}\n{}\n", i, file.string(), fuzz.read(fuzz.dir / file));
					mu::panic("an aircraft is nowhere");
				}
			}
			memory_reset_tmp();
		}
		fuzz.write(file, right);
	}
}
