#include "realism.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>

// What a number is, which decides about its unit. parser_accept_unit() takes "8.6" and "8.6 t" for 8.6 kg, and nobody would notice.
enum class Quantity { NONE, PLAIN, PERCENT, MASS, POWER, SPEED, LENGTH, AREA, ANGLE };
using enum Quantity;

constexpr struct { Quantity quantity; mu::StrView unit; } UNITS[] {
	{PLAIN, ""}, {PLAIN, "%"},
	{PERCENT, "%"},
	{MASS, "kg"}, {MASS, "t"}, {MASS, "lb"},
	{POWER, "HP"},
	{SPEED, "m/s"}, {SPEED, "kt"}, {SPEED, "km/h"}, {SPEED, "MACH"},
	{LENGTH, "m"}, {LENGTH, "ft"}, {LENGTH, "km"}, {LENGTH, "SM"},
	{AREA, "m^2"},
	{ANGLE, "deg"}, {ANGLE, "rad"},
};

// What our files may correct: mass, engine, fuel, wings, speeds, turning and landing, as far as the game reads it.
struct RealismKey {
	mu::StrView name;    // "REALPROP CD" is for all engines, "REALPROP 0 CD" and so on
	Quantity numbers[4]; // that come after it, none of them for TRUE or FALSE
};
constexpr RealismKey KEYS[] {
	{"WEIGHCLN", {MASS}}, {"WEIGFUEL", {MASS}},
	{"INITFUEL", {PERCENT}}, {"FUELMILI", {MASS}}, {"FUELABRN", {MASS}},

	{"AFTBURNR", {}}, {"THRMILIT", {MASS}}, {"THRAFTBN", {MASS}}, {"THRSTREV", {PLAIN}},
	{"PROPELLR", {POWER}}, {"PROPEFCY", {PLAIN}}, {"PROPVMIN", {SPEED}}, {"NREALPRP", {PLAIN}},
	{"REALPROP NBLADE", {PLAIN}}, {"REALPROP AREAPERBLADE", {AREA}}, {"REALPROP LIFTCENTER", {LENGTH}},
	{"REALPROP CL", {ANGLE, PLAIN, ANGLE, PLAIN}}, {"REALPROP CD", {ANGLE, PLAIN, ANGLE, PLAIN}},
	{"REALPROP MINPITCH", {ANGLE}}, {"REALPROP MAXPITCH", {ANGLE}},
	{"REALPROP IDLEPOWER", {POWER}}, {"REALPROP MAXPOWER", {POWER}}, {"REALPROP RPMCTLRANGE", {PLAIN, PLAIN}},

	{"WINGAREA", {AREA}}, {"CRITAOAP", {ANGLE}}, {"CRITAOAM", {ANGLE}},
	{"FLATCLR1", {ANGLE}}, {"FLATCLR2", {ANGLE}}, {"CLDECAY1", {ANGLE}}, {"CLDECAY2", {ANGLE}}, {"MAXCDAOA", {ANGLE}},
	{"CLBYFLAP", {PLAIN}}, {"CDBYFLAP", {PLAIN}}, {"CDBYGEAR", {PLAIN}}, {"CDSPOILR", {PLAIN}},
	{"CLVARGEO", {PLAIN}}, {"CDVARGEO", {PLAIN}}, {"VGWSPED1", {SPEED}}, {"VGWSPED2", {SPEED}},

	{"REFVCRUS", {SPEED}}, {"REFACRUS", {LENGTH}}, {"REFTCRUS", {PLAIN}},
	{"REFVLAND", {SPEED}}, {"REFAOALD", {ANGLE}}, {"REFTHRLD", {PLAIN}},
	{"CRITSPED", {SPEED}}, {"MAXSPEED", {SPEED}},

	{"MXIPTAOA", {ANGLE}}, {"MXIPTSSA", {ANGLE}}, {"MXIPTROL", {ANGLE}}, {"MANESPD1", {SPEED}}, {"MANESPD2", {SPEED}},
	{"CPITMANE", {PLAIN}}, {"CPITSTAB", {PLAIN}}, {"CYAWMANE", {PLAIN}}, {"CYAWSTAB", {PLAIN}}, {"CROLLMAN", {PLAIN}},
	{"PSTMPTCH", {ANGLE}}, {"PSTMYAW_", {ANGLE}}, {"PSTMROLL", {ANGLE}},
	{"PSTMSPD1", {SPEED}}, {"PSTMSPD2", {SPEED}}, {"PSTMPWR1", {PLAIN}}, {"PSTMPWR2", {PLAIN}},

	{"REFLNRWY", {LENGTH}}, {"TIREFRIC", {PLAIN}},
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

// Exactly the numbers of the key, each with a unit of its kind and spaces between them.
static void _numbers_check(const DATMap::Line& line, const RealismKey& key) {
	auto parser = parser_from_str(line.value, mu::memory::tmp());
	parser.file_path = line.key; // for its messages
	for (const auto quantity : key.numbers) {
		if (quantity == NONE) {
			break;
		}
		const float number = parser_token_float(parser);
		const auto rest = mu::StrView(parser.str).substr(parser.pos);
		const auto unit = rest.substr(0, rest.find(' '));
		if (std::none_of(std::begin(UNITS), std::end(UNITS), [&](const auto& it) { return it.quantity == quantity && it.unit == unit; })) {
			parser_panic(parser, "a unit is missing or wrong");
		}
		if (!std::isfinite(number * (float) parser_accept_unit(parser))) {
			parser_panic(parser, "the number is too big");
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
		if (key->numbers[0] != NONE) {
			_numbers_check(line, *key);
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
