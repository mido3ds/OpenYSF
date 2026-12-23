// Read and write .yfs files. Every token of the shipped ones is known here, what they mean is in mission.h.

#include "world.h"
#include "mission.h"
#include "parser.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>

///////////////////////////// read /////////////////////////////

namespace {
	// a keyword and what follows it
	using Line = mu::Vec<mu::Str>;

	// what the next line may belong to
	struct Reader {
		Mission& out;
		mu::StrView path;
		int line;

		MissionAircraft* aircraft;    // the last AIRPLANE, or
		GroundObjSpawn* ground_obj;   // the last GROUNDOB
		bool reads_ground_obj;        // the line belongs to it
		MissionIntention* intention;  // INTENTIO to ENDINTEN
		bool intention_has_kind;
		MissionEvent* event;          // VISCHG or CLDCHG to ENDEVT
		MissionApproach* approach;    // APPROACH to ENDAPPROACH
		bool after_cloud_config;      // the next line is a number
	};
}

static Line _line_split(mu::StrView str) {
	Line line;
	for (size_t i = 0; i < str.size();) {
		if (isspace((unsigned char) str[i])) {
			i++;
		} else if (str[i] == '"') { // one of the shipped files forgets the closing quote
			const size_t end = std::min(str.find('"', i+1), str.size());
			line.push_back(mu::Str(str.substr(i+1, end - i - 1)));
			i = end + 1;
		} else {
			size_t end = i;
			while (end < str.size() && !isspace((unsigned char) str[end])) {
				end++;
			}
			line.push_back(mu::Str(str.substr(i, end - i)));
			i = end;
		}
	}
	return line;
}

static const mu::Str& _word(const Line& line, size_t i) {
	if (i >= line.size()) {
		throw ParserError("something is missing at the end of the line");
	}
	return line[i];
}

// SI units, but degrees
static float _num(const Line& line, size_t i) {
	auto parser = parser_from_str(_word(line, i), mu::memory::tmp());
	const float number = parser_token_float(parser);
	return number * (float) parser_accept_unit(parser);
}

static int _int(const Line& line, size_t i, int min = 0, int max = 1'000'000) {
	auto parser = parser_from_str(_word(line, i), mu::memory::tmp());
	const auto number = parser_token_i64(parser);
	if (number < min || number > max) {
		throw ParserError(mu::str_tmpf("{} isn't from {} to {}", number, min, max).c_str());
	}
	return number;
}

static bool _bool(const Line& line, size_t i) {
	const auto& word = _word(line, i);
	if (word != "TRUE" && word != "FALSE") {
		throw ParserError(mu::str_tmpf("'{}' isn't TRUE or FALSE", word).c_str());
	}
	return word == "TRUE";
}

static glm::vec3 _vec3(const Line& line, size_t i) {
	return {_num(line, i), _num(line, i+1), _num(line, i+2)};
}

static glm::vec3 _position(const Line& line, size_t i) {
	const auto pos = _vec3(line, i);
	return {pos.x, -pos.y, pos.z}; // files have +y up
}

static glm::vec3 _angles(const Line& line, size_t i) {
	return glm::radians(_vec3(line, i));
}

// INITIAAM and such set how many of a kind it has
static const char* const INIT_WEAPONS[][2] = {{"INITIAAM", "AIM9"}, {"INITIAGM", "AGM65"}, {"INITRCKT", "RKT"}, {"INITBOMB", "B500"}};

// AIRPCMND and RELDCMND, false if it's unknown
static bool _read_command(Reader& self, const Line& line, MissionLoadout& loadout) {
	auto& aircraft = *self.aircraft;
	const auto& name = _word(line, 1);
	if (name == "INITFUEL") {
		loadout.fuel = clamp(_num(line, 2), 0.0f, 1.0f); // % is a unit
	} else if (name == "UNLOADWP") {
		loadout.unloads = true;
		loadout.items.clear();
	} else if (name == "LOADWEPN") {
		loadout.items.push_back({.name = _word(line, 2), .count = _int(line, 3)});
	} else if (name == "SMOKEOIL") {
		loadout.smoke_oil = std::max(_num(line, 2), 0.0f);
	} else if (name == "POSITION") {
		aircraft.position = _position(line, 2);
	} else if (name == "ATTITUDE") {
		aircraft.attitude = _angles(line, 2);
	} else if (name == "INITSPED") {
		aircraft.speed = _num(line, 2);
	} else if (name == "CTLLDGEA") {
		aircraft.landing_gear_is_out = _bool(line, 2);
	} else {
		for (const auto& [keyword, weapon] : INIT_WEAPONS) {
			if (name == keyword) {
				loadout.items.push_back({.name = weapon, .count = _int(line, 2), .replaces = true});
				return true;
			}
		}
		return false;
	}
	return true;
}

static void _intention_end(Reader& self) {
	if (self.intention && !self.intention_has_kind) {
		mu::log_warning("{}:{}: this INTENTIO says nothing to do, ignore it", self.path, self.line);
		self.aircraft->intentions.pop_back();
	}
	self.intention = nullptr;
}

static bool _read_aircraft_line(Reader& self, const Line& line) {
	auto& aircraft = *self.aircraft;
	const auto& key = line[0];
	if (key == "STARTPOS") {
		aircraft.start = _word(line, 2);
		aircraft.start_iff = _word(line, 1) == "NA" ? -1 : _int(line, 1);
	} else if (key == "IDENTIFY") {
		aircraft.iff = _int(line, 1, 0, 255);
	} else if (key == "IDANDTAG") {
		aircraft.tag = _word(line, 2);
		aircraft.tag_id = _int(line, 1);
	} else if (key == "AIRFLAGS") {
		aircraft.ignores_radio = _int(line, 1) & 1;
	} else if (key == "LANDLWFL") {
		aircraft.landed = _num(line, 1);
	} else if (key == "HOMEBASE" && _word(line, 1) == "CARRIER") {
		aircraft.home = _word(line, 2);
	} else if (key == "AIRPCMND") {
		return _read_command(self, line, aircraft.loadout);
	} else if (key == "RELDCMND") {
		return _read_command(self, line, aircraft.supply);
	} else if (key == "INTENTIO") {
		_intention_end(self);
		self.intention = &aircraft.intentions.emplace_back();
		self.intention_has_kind = false;
	} else {
		return false;
	}
	return true;
}

static bool _read_ground_obj_line(Reader& self, const Line& line) {
	auto& ground_obj = *self.ground_obj;
	const auto& key = line[0];
	if (key == "IDENTIFY") {
		ground_obj.iff = _int(line, 1, 0, 255);
	} else if (key == "IDANDTAG") {
		ground_obj.tag = _word(line, 2);
		ground_obj.tag_id = _int(line, 1);
	} else if (key == "GNDPOSIT") {
		ground_obj.pos = _position(line, 1);
	} else if (key == "GNDATTIT") {
		ground_obj.rotation = _angles(line, 1);
	} else if (key == "PRTARGET") {
		ground_obj.is_primary_target = true;
	} else if (key == "GNDFLAGS") {
		ground_obj.flags = _int(line, 1);
	} else if (key == "MOTNPATH") {
		ground_obj.path_tag = _word(line, 1);
		ground_obj.mps = _bool(line, 2);
	} else if (key == "MPATHPNT") {
		ground_obj.path_points.push_back(_position(line, 1));
	} else if (key == "MPATHOFS") {
		ground_obj.mps = _bool(line, 1);
	} else if (key == "MPATHLOP") {
		ground_obj.path_is_loop = _bool(line, 1);
	} else if (key == "GRNDCMND" && _word(line, 1) == "MAXSPEED") {
		ground_obj.speed_max = std::max(_num(line, 2), 0.0f);
	} else if (key == "GRNDCMND" && _word(line, 1) == "MAXROTAT") {
		ground_obj.turn_rate_max = glm::radians(std::max(_num(line, 2), 0.0f));
	} else {
		return false;
	}
	return true;
}

static void _read_dogfight(const Line& line, MissionIntention& out) {
	auto& dogfight = out.dogfight;
	for (size_t i = 1; i < line.size(); i++) {
		auto parser = parser_from_str(line[i], mu::memory::tmp());
		const char option = line[i].empty() ? ' ' : line[i][0];
		parser.pos = 1;
		const float value = parser_token_float(parser) * (float) parser_accept_unit(parser);
		switch (option) {
		case 'G': dogfight.load_max = std::max(value, 0.0f); break;
		case 'B': dogfight.tail_radar = value; break;
		case 'W': dogfight.wait_secs = value; break;
		case 'S': dogfight.hold_until = value; break;
		case 'R': dogfight.wait_until = value; break;
		case 'F': dogfight.partner = clamp(value, -1.0f, 1e6f); break;
		default: throw ParserError(mu::str_tmpf("unknown option '{}'", line[i]).c_str());
		}
	}
}

// INTENTIO to ENDINTEN
static bool _read_intention_line(Reader& self, const Line& line) {
	auto& intention = *self.intention;
	auto& formation = intention.formation;
	auto& defender = intention.defender;
	const auto& key = line[0];
	const auto begin = [&](MissionIntentionKind kind) {
		intention.kind = kind;
		self.intention_has_kind = true;
	};

	if (key == "ENDINTEN") {
		_intention_end(self);
	} else if (key == "MINIALTI") {
		intention.altitude_min = _num(line, 1);
	} else if (key == "AIRTARGT" || key == "GNDTARGT") {
		intention.target = _word(line, 1);
	} else if (key == "AIRSPEED") {
		intention.speed = std::max(_num(line, 1), 0.0f);

	} else if (key == "DOGFIGHT") {
		begin(MissionIntentionKind::DOGFIGHT);
		_read_dogfight(line, intention);
	} else if (key == "GIVEUPDS") {
		intention.dogfight.give_up_distance = _num(line, 1);

	} else if (key == "FORMATIO") {
		formation.leader = _int(line, 1);
		formation.place = _position(line, 2);
		begin(MissionIntentionKind::FORMATION);
	} else if (key == "FOM_TRNS") {
		formation.transitions.push_back(_position(line, 1));
	} else if (key == "FOM_AFTR") {
		formation.followers.push_back({.aircraft = _int(line, 1), .place = _position(line, 2)});
	} else if (key == "FOM_SYNC") {
		formation.smoke_with_leader = _bool(line, 1);

	} else if (key == "GNDATACK") {
		begin(MissionIntentionKind::GROUND_ATTACK);
	} else if (key == "NOEVASIV") {
		intention.never_evades = true;
	} else if (key == "BOMBRALT") {
		intention.bomb_altitude = _num(line, 1);

	} else if (key == "GOTOPOSI") {
		intention.points.push_back(_position(line, 1));
		begin(MissionIntentionKind::GO_TO);
	} else if (key == "LANDING_") {
		begin(MissionIntentionKind::LAND);
		intention.landing[0] = _int(line, 1);
		intention.landing[1] = _int(line, 2);

	} else if (key == "DEFENDER") {
		begin(MissionIntentionKind::DEFEND);
	} else if (key == "TEAMLABEL") {
		defender.team.assign(line.begin() + 1, line.end());
	} else if (key == "READINESS") {
		defender.readiness = _word(line, 1);
	} else if (key == "NMUSTBEINTHEAIR") {
		defender.in_the_air = _int(line, 1);
	} else if (key == "NENGAGE") {
		defender.engage = _int(line, 1);
	} else if (key == "RTBFUELTHR") {
		defender.fuel_min = _num(line, 1);
	} else if (key == "RTBRUNOUTSAAM") {
		defender.returns_without_sam = _bool(line, 1);
	} else if (key == "RTBRUNOUTAAM") {
		defender.returns_without_aam = _bool(line, 1);
	} else if (key == "RTBRUNOUTAGM") {
		defender.returns_without_agm = _bool(line, 1);
	} else if (key == "RTBRUNOUTGUN") {
		defender.returns_without_gun = _bool(line, 1);
	} else if (key == "DFTIMELIMIT") {
		defender.fight_secs = _num(line, 1);
	} else if (key == "DEFENDBASE") {
		defender.defends_base = _bool(line, 1);
	} else if (key == "HOLDINGALT") {
		defender.altitude = _num(line, 1);
	} else if (key == "ENGRADIUS") {
		defender.engage_radius = _num(line, 1);
	} else if (key == "ADIZRADIUS") {
		defender.alarm_radius = _num(line, 1);
	} else {
		return false;
	}
	return true;
}

static bool _read_goal(Reader& self, const Line& line) {
	auto& out = self.out;
	const auto& name = _word(line, 1);
	const auto with_tag = [&](MissionGoalKind kind, size_t word) {
		out.goals.push_back({.kind = kind, .tag = _word(line, word)});
	};
	if (name == "TEXT") {
		out.texts.push_back({.text = _word(line, 2)});
	} else if (name == "ITEXT") {
		out.texts.push_back({.language = _word(line, 2), .text = _word(line, 3)});
	} else if (name == "BASE64PNG") {
		// a new one after each number that is new
		const size_t i = _int(line, 2, 0, 100);
		out.pictures.resize(std::max(out.pictures.size(), i + 1));
		out.pictures[i] += _word(line, 3);
	} else if (name == "DESTROYGND") {
		with_tag(MissionGoalKind::DESTROY_GROUND, 2);
	} else if (name == "DESTROYPRMGND") {
		out.goals.push_back({.kind = MissionGoalKind::DESTROY_PRIMARY, .count = _int(line, 2)});
	} else if (name == "DESTROYALLAIR") {
		out.goals.push_back({.kind = MissionGoalKind::DESTROY_ALL_AIR});
	} else if (name == "DEFGND") {
		with_tag(MissionGoalKind::DEFEND_GROUND, 2);
	} else if (name == "DEFPRMGND") {
		out.goals.push_back({.kind = MissionGoalKind::DEFEND_PRIMARY, .count = _int(line, 2)});
	} else if (name == "DEFAIR") {
		with_tag(MissionGoalKind::DEFEND_AIR, 2);
	} else if (name == "MUSTLAND") {
		with_tag(MissionGoalKind::OTHER_LANDS, 2);
	} else if (name == "LAND" && line.size() == 2) {
		out.goals.push_back({.kind = MissionGoalKind::LAND});
	} else if (name == "LAND" && line[2] == "RGN") {
		with_tag(MissionGoalKind::LAND_REGION, 3);
	} else if (name == "LAND" && line[2] == "CARRIER") {
		with_tag(MissionGoalKind::LAND_CARRIER, 3);
	} else {
		return false;
	}
	return true;
}

// FIELDNAM AOMORI 0 0 0 0 0 0 TRUE IFF:0 GNDFIRE:FALSE LOADAIR:FALSE
static void _read_field(Reader& self, const Line& line) {
	auto& out = self.out;
	out.scenery = _word(line, 1);
	out.has_scenery_traffic = false; // most don't mention it, and nobody wants airliners in a battle of 1945
	if (line.size() > 2) {
		out.scenery_position = _position(line, 2);
		out.scenery_attitude = _angles(line, 5);
		out.has_scenery_ground_objs = line.size() <= 8 || _bool(line, 8);
	}
	for (size_t i = 9; i < line.size(); i++) {
		const auto& word = line[i];
		if (word.starts_with("IFF:")) {
			out.scenery_iff = _int(Line{word.substr(4)}, 0);
		} else if (word == "GNDFIRE:TRUE" || word == "GNDFIRE:FALSE") {
			out.ground_fire = word == "GNDFIRE:TRUE";
		} else if (word == "LOADAIR:TRUE" || word == "LOADAIR:FALSE") {
			out.has_scenery_traffic = word == "LOADAIR:TRUE";
		} else {
			mu::log_warning("{}:{}: skip unknown '{}'", self.path, self.line, word);
		}
	}
}

// CLDLYR OVC 400ft 600ft
static CloudLayer _cloud_layer(const Line& line) {
	if (_word(line, 1) != "OVC") { // no other kind occurs
		throw ParserError(mu::str_tmpf("unknown clouds '{}'", line[1]).c_str());
	}
	CloudLayer layer { .coverage = 1, .bottom = _num(line, 2), .top = _num(line, 3) };
	if (layer.bottom > layer.top) {
		std::swap(layer.bottom, layer.top);
	}
	return layer;
}

// BEGINATC to ENDATC, EVTBLOCK to EDEVTBLK, WEATHERX to ENDWEATHER and CLOUDCFG. Their keywords are nowhere else, so nobody
// has to know in which block a line is.
static bool _read_block_line(Reader& self, const Line& line) {
	auto& out = self.out;
	const auto& key = line[0];
	const auto begin_event = [&] {
		self.event = &out.events.emplace_back(MissionEvent { .time = _num(line, 1), .over_secs = line.size() > 2 ? _num(line, 2) : 0 });
	};

	if (key == "VISCHG") {
		begin_event();
	} else if (key == "VISI" && self.event) {
		self.event->visibility = std::max(_num(line, 1), 1.0f);
	} else if (key == "CLDCHG") {
		begin_event();
		self.event->clouds.emplace();
	} else if (key == "CLDLYR") {
		auto& clouds = self.event && self.event->clouds ? *self.event->clouds : out.clouds;
		clouds.push_back(_cloud_layer(line));
	} else if (key == "ENDEVT") {
		self.event = nullptr;

	} else if (key == "CONSTWIND") {
		out.wind = _position(line, 1);
	} else if (key == "VISIBILIT") {
		out.visibility = std::max(_num(line, 1), 1.0f);
	} else if (key == "CLOUDCFG") {
		self.after_cloud_config = true;

	} else if (key == "APPROACH") {
		self.approach = &out.approaches.emplace_back();
	} else if (key == "TYPE" && self.approach) {
		self.approach->type = _word(line, 1);
	} else if (key == "DEST" && self.approach) {
		self.approach->destination = _word(line, 1);
	} else if (key == "GROUND" && self.approach) {
		self.approach->ils = _word(line, 1);
	} else if (key == "ENDAPPROACH") {
		self.approach = nullptr;

	} else {
		return key == "EVTBLOCK" || key == "EDEVTBLK" || key == "WEATHERX" || key == "ENDWEATHER"
			|| key == "BEGINATC" || key == "DEFATC" || key == "ENDATC";
	}
	return true;
}

static bool _read_mission_line(Reader& self, const Line& line) {
	auto& out = self.out;
	const auto& key = line[0];
	if (key == "YFSVERSI") {
		out.version = _int(line, 1, 0, INT32_MAX);
	} else if (key == "SIMTITLE") {
		out.title = _word(line, 1);
	} else if (key == "FIELDNAM") {
		_read_field(self, line);
	} else if (key == "ENVIRONM") {
		out.night = _word(line, 1) == "NIGHT"; // all shipped ones are DAY
	} else if (key == "CANCONTI") {
		out.can_continue = _bool(line, 1);
	} else if (key == "DSABLGND") {
		out.ground_fire = false;
	} else if (key == "ALLOWGUN") {
		out.allowed.gun = _bool(line, 1);
	} else if (key == "ALLOWAAM") {
		out.allowed.aam = _bool(line, 1);
	} else if (key == "ALLOWAGM") {
		out.allowed.agm = _bool(line, 1);
	} else if (key == "ALLOWBOM") {
		out.allowed.bomb = _bool(line, 1);
	} else if (key == "ALLOWRKT") {
		out.allowed.rocket = _bool(line, 1);
	} else if (key == "MSSNGOAL") {
		return _read_goal(self, line);
	} else {
		return _read_block_line(self, line);
	}
	return true;
}

static bool _read_line(Reader& self, mu::StrView str) {
	const auto line = _line_split(str);
	if (line.empty() || line[0] == "REM") {
		return true;
	}
	const auto& key = line[0];
	if (self.after_cloud_config) {
		self.after_cloud_config = false;
		if (isdigit((unsigned char) key[0])) {
			return true; // shortcut: CLOUDCFG is always followed by a 0 and nothing else, read more when somebody finds a file with it
		}
	}

	if (key == "AIRPLANE" || key == "GROUNDOB") {
		_intention_end(self);
		self.aircraft = nullptr;
		self.ground_obj = nullptr;
		if (key == "AIRPLANE") {
			const MissionAircraft aircraft {.name = _word(line, 1), .is_player = _bool(line, 2)};
			self.aircraft = &self.out.aircrafts.emplace_back(aircraft);
		} else {
			self.ground_obj = &self.out.ground_objs.emplace_back(GroundObjSpawn {.name = _word(line, 1)});
		}
		return true;
	}
	if ((self.intention && _read_intention_line(self, line)) || (self.aircraft && _read_aircraft_line(self, line))) {
		return true;
	}
	self.reads_ground_obj = self.ground_obj != nullptr;
	if (self.reads_ground_obj && _read_ground_obj_line(self, line)) {
		return true;
	}
	self.reads_ground_obj = false;
	return _read_mission_line(self, line);
}

bool mission_from_yfs_file(mu::StrView path, Mission& out) {
	return parser_try(path, [&] {
		const auto parser = parser_from_file(path, mu::memory::tmp()); // for its line endings
		out = Mission { .file_path = mu::Str(path) };
		Reader reader { .out = out, .path = path };

		const mu::StrView str = parser.str;
		for (size_t begin = 0; begin < str.size();) {
			const size_t end = std::min(str.find('\n', begin), str.size());
			const auto line = str.substr(begin, end - begin);
			reader.line++;
			try {
				if (!_read_line(reader, line)) {
					mu::log_warning("{}:{}: skip unknown '{}'", path, reader.line, line.substr(0, 80));
				}
			} catch (const ParserError& e) {
				mu::log_warning("{}:{}: skip '{}', {}", path, reader.line, line.substr(0, 80), e.what());
				if (reader.ground_obj && reader.reads_ground_obj) { // nobody knows where it is or whose, the others are fine
					out.ground_objs.pop_back();
					reader.ground_obj = nullptr;
				}
			}
			begin = end + 1;
		}
		_intention_end(reader);

		std::stable_sort(out.events.begin(), out.events.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
	});
}

mu::Vec<mu::Str> mission_paths() {
	mu::Vec<mu::Str> paths;
	std::error_code err;
	for (const auto& entry : std::filesystem::directory_iterator(assets_path("mission").c_str(), err)) {
		if (entry.path().extension() == ".yfs") {
			paths.push_back(mu::Str(entry.path().string()));
		}
	}
	std::sort(paths.begin(), paths.end());
	return paths;
}

mu::Str mission_path_find(mu::StrView path) {
	std::error_code err;
	const mu::Str as_given(path);
	return std::filesystem::exists(as_given.c_str(), err) ? as_given : assets_path(mu::str_tmpf("mission/{}", path));
}

mu::Vec<mu::Str> mission_briefing(const Mission& self) {
	const auto has = [&self](mu::StrView language) {
		return std::any_of(self.texts.begin(), self.texts.end(), [&](const auto& text) { return text.language == language; });
	};
	const mu::StrView wanted = has("en") || self.texts.empty() ? "en" : mu::StrView(self.texts[0].language);
	mu::Vec<mu::Str> lines;
	for (const auto& text : self.texts) {
		if (text.language.empty() || text.language == wanted) {
			lines.push_back(text.text);
		}
	}
	return lines;
}

///////////////////////////// write /////////////////////////////

template<typename ... Args>
static void _put(mu::Str& out, const char* format, const Args& ... args) {
	out += mu::str_tmpf(format, args...);
	out += '\n';
}

static const char* _bool_str(bool value) {
	return value ? "TRUE" : "FALSE";
}

// Quotes and line ends would break the file, and no format has a way to write them.
static mu::Str _quoted(mu::StrView str) {
	mu::Str out = "\"";
	for (const char c : str) {
		out += c == '"' ? '\'' : c == '\n' || c == '\r' ? ' ' : c;
	}
	return out += '"';
}

static mu::Str _position_str(const glm::vec3& pos) {
	return mu::str_tmpf("{:.2f}m {:.2f}m {:.2f}m", pos.x, -pos.y, pos.z);
}

static mu::Str _angles_str(const glm::vec3& radians) {
	const auto degrees = glm::degrees(radians);
	return mu::str_tmpf("{:.3f}deg {:.3f}deg {:.3f}deg", degrees.x, degrees.y, degrees.z);
}

// without units, as formations are
static mu::Str _place_str(const glm::vec3& pos) {
	return mu::str_tmpf("{:.2f} {:.2f} {:.2f}", pos.x, -pos.y, pos.z);
}

static void _write_loadout(mu::Str& out, const char* key, const MissionLoadout& self) {
	if (self.unloads) {
		_put(out, "{} UNLOADWP", key);
	}
	for (const auto& item : self.items) {
		const auto* init = item.replaces ? std::find_if(std::begin(INIT_WEAPONS), std::end(INIT_WEAPONS),
			[&item](const auto& weapon) { return item.name == weapon[1]; }) : std::end(INIT_WEAPONS);
		if (init != std::end(INIT_WEAPONS)) {
			_put(out, "{} {} {}", key, (*init)[0], item.count);
		} else {
			_put(out, "{} LOADWEPN {} {}", key, item.name, item.count);
		}
	}
	if (self.smoke_oil) {
		_put(out, "{} SMOKEOIL {:.1f}kg", key, *self.smoke_oil);
	}
	if (self.fuel) {
		_put(out, "{} INITFUEL {:g}%", key, *self.fuel * 100);
	}
}

static void _write_intention(mu::Str& out, const MissionIntention& self) {
	_put(out, "INTENTIO");
	_put(out, "MINIALTI {:g}", self.altitude_min);
	switch (self.kind) {
	case MissionIntentionKind::DOGFIGHT: {
		const auto& dogfight = self.dogfight;
		mu::Str line = mu::str_tmpf("DOGFIGHT G{:.2f} B{:.2f}", dogfight.load_max, dogfight.tail_radar);
		if (dogfight.wait_secs > 0) {
			line += mu::str_tmpf(" W{:.1f}", dogfight.wait_secs);
		}
		if (dogfight.hold_until > 0) {
			line += mu::str_tmpf(" S{:.0f}m", dogfight.hold_until);
		}
		if (dogfight.wait_until > 0) {
			line += mu::str_tmpf(" R{:.0f}m", dogfight.wait_until);
		}
		if (dogfight.partner >= 0) {
			line += mu::str_tmpf(" F{}", dogfight.partner);
		}
		_put(out, "{}", line);
		if (!self.target.empty()) {
			_put(out, "AIRTARGT {}", _quoted(self.target));
		}
		if (dogfight.give_up_distance > 0) {
			_put(out, "GIVEUPDS {:.0f}m", dogfight.give_up_distance);
		}
		break;
	}
	case MissionIntentionKind::FORMATION: {
		const auto& formation = self.formation;
		_put(out, "FORMATIO {} {}", formation.leader, _place_str(formation.place));
		for (const auto& place : formation.transitions) {
			_put(out, "FOM_TRNS {}", _place_str(place));
		}
		for (const auto& follower : formation.followers) {
			_put(out, "FOM_AFTR {} {}", follower.aircraft, _place_str(follower.place));
		}
		_put(out, "FOM_SYNC {}", _bool_str(formation.smoke_with_leader));
		break;
	}
	case MissionIntentionKind::GROUND_ATTACK:
		_put(out, "GNDATACK");
		if (!self.target.empty()) {
			_put(out, "GNDTARGT {}", _quoted(self.target));
		}
		if (self.never_evades) {
			_put(out, "NOEVASIV");
		}
		if (self.bomb_altitude > 0) {
			_put(out, "BOMBRALT {:.0f}m", self.bomb_altitude);
		}
		break;
	case MissionIntentionKind::GO_TO:
		for (const auto& point : self.points) {
			_put(out, "GOTOPOSI {}", _position_str(point));
		}
		if (self.speed > 0) {
			_put(out, "AIRSPEED {:.2f}m/s", self.speed);
		}
		break;
	case MissionIntentionKind::LAND:
		_put(out, "LANDING_ {} {}", self.landing[0], self.landing[1]);
		if (!self.target.empty()) {
			_put(out, "GNDTARGT {}", _quoted(self.target));
		}
		break;
	case MissionIntentionKind::DEFEND: {
		const auto& defender = self.defender;
		_put(out, "DEFENDER");
		mu::Str team;
		for (const auto& tag : defender.team) {
			team += mu::str_tmpf(" {}", tag);
		}
		_put(out, "TEAMLABEL{}", team);
		_put(out, "READINESS {}", defender.readiness.empty() ? "READINESS_24HOUR" : defender.readiness.c_str());
		_put(out, "NMUSTBEINTHEAIR {}", defender.in_the_air);
		_put(out, "NENGAGE {}", defender.engage);
		_put(out, "RTBFUELTHR {:g}", defender.fuel_min);
		_put(out, "RTBRUNOUTSAAM {}", _bool_str(defender.returns_without_sam));
		_put(out, "RTBRUNOUTAAM {}", _bool_str(defender.returns_without_aam));
		_put(out, "RTBRUNOUTAGM {}", _bool_str(defender.returns_without_agm));
		_put(out, "RTBRUNOUTGUN {}", _bool_str(defender.returns_without_gun));
		_put(out, "DFTIMELIMIT {:g}sec", defender.fight_secs);
		_put(out, "DEFENDBASE {}", _bool_str(defender.defends_base));
		_put(out, "HOLDINGALT {:.2f}m", defender.altitude);
		_put(out, "ENGRADIUS {:.0f}m", defender.engage_radius);
		_put(out, "ADIZRADIUS {:.0f}m", defender.alarm_radius);
		break;
	}
	}
	_put(out, "ENDINTEN");
}

static void _write_aircraft(mu::Str& out, const MissionAircraft& self) {
	_put(out, "\nAIRPLANE {} {}", _quoted(self.name), _bool_str(self.is_player));
	if (!self.start.empty()) {
		_put(out, "STARTPOS {} {}", self.start_iff == -1 ? "NA" : mu::str_tmpf("{}", self.start_iff).c_str(), self.start);
	}
	_put(out, "IDENTIFY {}", self.iff);
	if (!self.tag.empty() || self.tag_id != 0) {
		_put(out, "IDANDTAG {} {}", self.tag_id, _quoted(self.tag));
	}
	if (self.ignores_radio) {
		_put(out, "AIRFLAGS 1");
	}
	_put(out, "LANDLWFL {:.2f}", self.landed);
	if (!self.home.empty()) {
		_put(out, "HOMEBASE CARRIER {}", _quoted(self.home));
	}
	if (self.position) {
		_put(out, "AIRPCMND POSITION {}", _position_str(*self.position));
	}
	if (self.attitude) {
		_put(out, "AIRPCMND ATTITUDE {}", _angles_str(*self.attitude));
	}
	if (self.speed) {
		_put(out, "AIRPCMND INITSPED {:.2f}m/s", *self.speed);
	}
	if (self.landing_gear_is_out) {
		_put(out, "AIRPCMND CTLLDGEA {}", _bool_str(*self.landing_gear_is_out));
	}
	_write_loadout(out, "AIRPCMND", self.loadout);
	_write_loadout(out, "RELDCMND", self.supply);
	for (const auto& intention : self.intentions) {
		_write_intention(out, intention);
	}
}

static void _write_ground_obj(mu::Str& out, const GroundObjSpawn& self) {
	_put(out, "\nGROUNDOB {}", _quoted(self.name));
	_put(out, "IDENTIFY {}", self.iff);
	_put(out, "GNDPOSIT {}", _position_str(self.pos));
	_put(out, "GNDATTIT {}", _angles_str(self.rotation));
	if (!self.tag.empty() || self.tag_id != 0) {
		_put(out, "IDANDTAG {} {}", self.tag_id, _quoted(self.tag));
	}
	if (self.is_primary_target) {
		_put(out, "PRTARGET");
	}
	_put(out, "GNDFLAGS {}", self.flags);
	if (!self.path_tag.empty()) {
		_put(out, "MOTNPATH {} {}", _quoted(self.path_tag), _bool_str(self.mps));
	}
	if (!self.path_points.empty()) {
		for (const auto& point : self.path_points) {
			_put(out, "MPATHPNT {}", _position_str(point));
		}
		_put(out, "MPATHOFS {}", _bool_str(self.mps));
		if (self.path_is_loop) {
			_put(out, "MPATHLOP TRUE");
		}
	}
	if (self.speed_max) {
		_put(out, "GRNDCMND MAXSPEED {:.2f}m/s", *self.speed_max);
	}
	if (self.turn_rate_max) {
		_put(out, "GRNDCMND MAXROTAT {:.2f}deg", glm::degrees(*self.turn_rate_max));
	}
}

static void _write_goal(mu::Str& out, const MissionGoal& self) {
	const auto tag = _quoted(self.tag);
	switch (self.kind) {
	case MissionGoalKind::DESTROY_GROUND:  _put(out, "MSSNGOAL DESTROYGND {}", tag); break;
	case MissionGoalKind::DESTROY_PRIMARY: _put(out, "MSSNGOAL DESTROYPRMGND {}", self.count); break;
	case MissionGoalKind::DESTROY_ALL_AIR: _put(out, "MSSNGOAL DESTROYALLAIR"); break;
	case MissionGoalKind::DEFEND_GROUND:   _put(out, "MSSNGOAL DEFGND {}", tag); break;
	case MissionGoalKind::DEFEND_PRIMARY:  _put(out, "MSSNGOAL DEFPRMGND {}", self.count); break;
	case MissionGoalKind::DEFEND_AIR:      _put(out, "MSSNGOAL DEFAIR {}", tag); break;
	case MissionGoalKind::OTHER_LANDS:     _put(out, "MSSNGOAL MUSTLAND {}", tag); break;
	case MissionGoalKind::LAND:            _put(out, "MSSNGOAL LAND"); break;
	case MissionGoalKind::LAND_REGION:     _put(out, "MSSNGOAL LAND RGN {}", tag); break;
	case MissionGoalKind::LAND_CARRIER:    _put(out, "MSSNGOAL LAND CARRIER {}", tag); break;
	}
}

static void _write_clouds(mu::Str& out, const mu::Vec<CloudLayer>& layers) {
	for (const auto& layer : layers) {
		// shortcut: only overcast layers have a known form, others are lost, write them when somebody finds a file with some
		if (layer.coverage >= CLOUDS_OVERCAST) {
			_put(out, "CLDLYR OVC {:.1f}m {:.1f}m", layer.bottom, layer.top);
		}
	}
}

static mu::Str _mission_to_str(const Mission& self) {
	mu::Str out;
	_put(out, "YFSVERSI {}", self.version);
	_put(out, "SIMTITLE {}", _quoted(self.title));
	_put(out, "CANCONTI {}", _bool_str(self.can_continue));
	const auto angles = glm::degrees(self.scenery_attitude);
	_put(out, "FIELDNAM {} {} {:.3f} {:.3f} {:.3f} {}{}{} LOADAIR:{}", _quoted(self.scenery), _place_str(self.scenery_position),
		angles.x, angles.y, angles.z, _bool_str(self.has_scenery_ground_objs),
		self.scenery_iff ? mu::str_tmpf(" IFF:{}", *self.scenery_iff) : mu::Str(),
		self.ground_fire ? "" : " GNDFIRE:FALSE", _bool_str(self.has_scenery_traffic));
	_put(out, "ENVIRONM {}", self.night ? "NIGHT" : "DAY");
	_put(out, "ALLOWGUN {}", _bool_str(self.allowed.gun));
	_put(out, "ALLOWAAM {}", _bool_str(self.allowed.aam));
	_put(out, "ALLOWAGM {}", _bool_str(self.allowed.agm));
	_put(out, "ALLOWBOM {}", _bool_str(self.allowed.bomb));
	_put(out, "ALLOWRKT {}", _bool_str(self.allowed.rocket));

	for (const auto& text : self.texts) {
		if (text.language.empty()) {
			_put(out, "MSSNGOAL TEXT {}", _quoted(text.text));
		} else {
			_put(out, "MSSNGOAL ITEXT {} {}", text.language, _quoted(text.text));
		}
	}
	for (size_t i = 0; i < self.pictures.size(); i++) {
		constexpr size_t LENGTH = 64;
		for (size_t begin = 0; begin < self.pictures[i].size(); begin += LENGTH) {
			_put(out, "MSSNGOAL BASE64PNG {} {}", i, self.pictures[i].substr(begin, LENGTH));
		}
	}
	for (const auto& goal : self.goals) {
		_write_goal(out, goal);
	}

	if (!self.events.empty()) {
		_put(out, "\nEVTBLOCK");
		for (const auto& event : self.events) {
			if (event.visibility) {
				_put(out, "VISCHG {:.1f} {:g}\nVISI {:.0f}m\nENDEVT", event.time, event.over_secs, *event.visibility);
			}
			if (event.clouds) {
				_put(out, "CLDCHG {:.1f} {:g}", event.time, event.over_secs);
				_write_clouds(out, *event.clouds);
				_put(out, "ENDEVT");
			}
		}
		_put(out, "EDEVTBLK");
	}
	if (!self.approaches.empty()) {
		_put(out, "\nBEGINATC\nDEFATC");
		for (const auto& approach : self.approaches) {
			_put(out, "APPROACH\nTYPE {}\nDEST {}\nGROUND {}\nENDAPPROACH",
				_quoted(approach.type), _quoted(approach.destination), _quoted(approach.ils));
		}
		_put(out, "ENDATC");
	}

	for (const auto& aircraft : self.aircrafts) {
		_write_aircraft(out, aircraft);
	}
	for (const auto& ground_obj : self.ground_objs) {
		_write_ground_obj(out, ground_obj);
	}

	if (self.wind || self.visibility) {
		_put(out, "\nWEATHERX");
		if (self.wind) {
			_put(out, "CONSTWIND {:.6f}m/s {:.6f}m/s {:.6f}m/s", self.wind->x, -self.wind->y, self.wind->z);
		}
		if (self.visibility) {
			_put(out, "VISIBILIT {:.1f}m", *self.visibility);
		}
		_put(out, "ENDWEATHER");
	}
	_write_clouds(out, self.clouds);
	return out;
}

bool mission_save(const Mission& self, mu::StrView path) {
	const mu::Str path_str(path), new_path = path_str + ".new"; // the old one stays until all is written
	const auto str = _mission_to_str(self);
	auto* file = fopen(new_path.c_str(), "wb");
	const bool written = file && fwrite(str.data(), 1, str.size(), file) == str.size();
	const bool closed = file && fclose(file) == 0;
	std::error_code err;
	if (written && closed) {
		std::filesystem::rename(new_path.c_str(), path_str.c_str(), err);
	}
	if (!written || !closed || err) {
		mu::log_error("failed to write '{}'", path);
		return false;
	}
	return true;
}
