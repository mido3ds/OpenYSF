#include "realism.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>

// What our files may correct: mass, engine, fuel, wings, speeds, turning and landing, as far as the game reads it.
struct RealismKey {
	mu::StrView name; // "REALPROP CD" is for all engines, "REALPROP 0 CD" and so on
	int numbers;      // that come after it, 0 for TRUE or FALSE
};
constexpr RealismKey KEYS[] {
	{"WEIGHCLN", 1}, {"WEIGFUEL", 1},
	{"INITFUEL", 1}, {"FUELMILI", 1}, {"FUELABRN", 1},

	{"AFTBURNR", 0}, {"THRMILIT", 1}, {"THRAFTBN", 1}, {"THRSTREV", 1},
	{"PROPELLR", 1}, {"PROPEFCY", 1}, {"PROPVMIN", 1}, {"NREALPRP", 1},
	{"REALPROP NBLADE", 1}, {"REALPROP AREAPERBLADE", 1}, {"REALPROP LIFTCENTER", 1}, {"REALPROP CL", 4}, {"REALPROP CD", 4},
	{"REALPROP MINPITCH", 1}, {"REALPROP MAXPITCH", 1}, {"REALPROP IDLEPOWER", 1}, {"REALPROP MAXPOWER", 1}, {"REALPROP RPMCTLRANGE", 2},

	{"WINGAREA", 1}, {"CRITAOAP", 1}, {"CRITAOAM", 1}, {"FLATCLR1", 1}, {"FLATCLR2", 1}, {"CLDECAY1", 1}, {"CLDECAY2", 1}, {"MAXCDAOA", 1},
	{"CLBYFLAP", 1}, {"CDBYFLAP", 1}, {"CDBYGEAR", 1}, {"CDSPOILR", 1}, {"CLVARGEO", 1}, {"CDVARGEO", 1}, {"VGWSPED1", 1}, {"VGWSPED2", 1},

	{"REFVCRUS", 1}, {"REFACRUS", 1}, {"REFTCRUS", 1}, {"REFVLAND", 1}, {"REFAOALD", 1}, {"REFTHRLD", 1}, {"CRITSPED", 1}, {"MAXSPEED", 1},

	{"MXIPTAOA", 1}, {"MXIPTSSA", 1}, {"MXIPTROL", 1}, {"MANESPD1", 1}, {"MANESPD2", 1},
	{"CPITMANE", 1}, {"CPITSTAB", 1}, {"CYAWMANE", 1}, {"CYAWSTAB", 1}, {"CROLLMAN", 1},
	{"PSTMPTCH", 1}, {"PSTMYAW_", 1}, {"PSTMROLL", 1}, {"PSTMSPD1", 1}, {"PSTMSPD2", 1}, {"PSTMPWR1", 1}, {"PSTMPWR2", 1},

	{"REFLNRWY", 1}, {"TIREFRIC", 1},
};

// The wings are made of these together, see _aircraft_fit_coeffs(). Half of them real and half not would make some that nothing has.
constexpr mu::StrView WING_KEYS[] {
	"REFVCRUS", "REFACRUS", "REFTCRUS", "REFVLAND", "REFAOALD", "REFTHRLD", "WINGAREA", "WEIGHCLN",
};

struct Realism {
	mu::Str dir = OPENYSF_REALISM_DIR;
	std::optional<mu::Map<mu::Str, DATMap>> aircraft; // by their IDENTIFY, empty until somebody needs it
};

static Realism& _realism() {
	static Realism self;
	return self;
}

void realism_dir_set(mu::StrView dir) {
	_realism() = {.dir = mu::Str(dir)};
}

mu::Str realism_dir() {
	return _realism().dir;
}

template<typename... Args>
[[noreturn]] static void _refuse(mu::StrView what, const Args&... args) {
	throw ParserError(mu::str_tmpf(what, args...).c_str());
}

// Exactly so many numbers, with their units and spaces between them. Whoever reads them later takes "8.6 t" for 8.6 kg.
static void _numbers_check(const DATMap::Line& line, int count) {
	auto parser = parser_from_str(line.value, mu::memory::tmp());
	parser.file_path = line.key; // for its messages
	for (int i = 0; i < count; i++) {
		const float number = parser_token_float(parser) * parser_accept_unit(parser);
		if (!std::isfinite(number)) {
			parser_panic(parser, "the number is too big");
		}
		if (!parser_finished(parser)) {
			parser_expect(parser, ' ');
		}
		while (parser_accept(parser, ' ')) { }
	}
	if (!parser_finished(parser)) {
		parser_panic(parser, "nothing should come after the number");
	}
}

// names: all aircraft that the file is for. Throws ParserError if anything of it is wrong, because half of a file is worse than none.
static DATMap _file_read(mu::StrView path, mu::Vec<mu::Str>& names) {
	bool is_whole;
	const auto file = datmap_from_dat_file(path, &is_whole);
	if (!is_whole) {
		_refuse("it's malformed");
	}
	DATMap out {};
	for (const auto& line : file.lines) {
		if (line.key.starts_with('#')) {
			continue; // a comment
		}
		if (line.key == "IDENTIFY") {
			_str_unquote(names.emplace_back(line.value));
			if (names.back().empty()) {
				_refuse("IDENTIFY without a name");
			}
			continue;
		}
		const bool of_engine = line.key.starts_with("REALPROP ");
		const auto name = of_engine ? mu::str_tmpf("REALPROP {}", line.key.substr(line.key.rfind(' ') + 1)) : mu::Str(line.key);
		const auto key = std::find_if(std::begin(KEYS), std::end(KEYS), [&](const auto& key) { return key.name == name; });
		if (key == std::end(KEYS)) {
			_refuse("'{}' isn't a key for these files", line.key);
		}
		if (out.map.contains(line.key)) {
			_refuse("{} is there twice", line.key);
		}
		if (key->numbers > 0) {
			_numbers_check(line, key->numbers);
		} else if (line.value != "TRUE" && line.value != "FALSE") {
			_refuse("{} should be TRUE or FALSE, not '{}'", line.key, line.value);
		}
		out.map[line.key] = line.value;
		out.lines.push_back(line);
	}
	if (names.empty()) {
		_refuse("no IDENTIFY says which aircraft it's for");
	}
	return out;
}

static mu::Map<mu::Str, DATMap> _files_read(const mu::Str& dir) {
	mu::Map<mu::Str, DATMap> out;
	std::error_code err;
	if (!std::filesystem::is_directory(dir.c_str(), err)) {
		mu::log_warning("there is no directory '{}', all aircraft have their original numbers", dir);
	}
	for (const auto& path : dir_files(dir, "", ".dat")) {
		try {
			mu::Vec<mu::Str> names;
			const auto dat = _file_read(path, names);
			for (const auto& name : names) {
				if (out.contains(name)) {
					_refuse("another file is for '{}' too", name);
				}
			}
			for (const auto& name : names) {
				out[name] = dat;
			}
		} catch (const ParserError& e) {
			mu::log_warning("{}: {}. Its aircraft have their original numbers", path, e.what());
		}
	}
	return out;
}

DATMap aircraft_dat(const AircraftTemplate& self, bool is_realistic) {
	auto dat = datmap_from_dat_file(self.dat);
	if (!is_realistic) {
		return dat;
	}
	auto& files = _realism().aircraft;
	if (!files) {
		files = _files_read(realism_dir() + "/aircraft");
	}
	auto name = datmap_get_str(dat, "IDENTIFY");
	_str_unquote(name);
	const auto file = files->find(name);
	if (file == files->end()) {
		return dat;
	}
	const auto& ours = file->second;

	const auto count = std::count_if(std::begin(WING_KEYS), std::end(WING_KEYS), [&](auto key) { return ours.map.contains(mu::Str(key)); });
	if (count > 0 && count < (int) std::size(WING_KEYS) && datmap_get_str(dat, "AIRCLASS") != "HELICOPTER") {
		mu::log_warning("our file for '{}' has only some of {}, take the original numbers", name, fmt::join(WING_KEYS, ", "));
		return dat;
	}

	std::erase_if(dat.lines, [&](const auto& line) { return ours.map.contains(line.key); });
	for (const auto& line : ours.lines) {
		dat.lines.push_back(line);
		dat.map[line.key] = line.value;
	}
	return dat;
}
