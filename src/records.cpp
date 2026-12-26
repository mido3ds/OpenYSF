#include "world.h"

#include <cmath>
#include <filesystem>

#include "config.h"

static bool _is_medal(mu::StrView name) { return name.starts_with("medal "); }
static bool _is_score(mu::StrView name) { return name.starts_with("score "); }

static bool _keep(Records& self, const mu::Str& name, float value) {
	const auto [it, is_first] = self.best.try_emplace(name, value);
	const bool is_better = _is_score(name) || _is_medal(name) ? value > it->second : value < it->second; // times and sink rates
	it->second = is_better ? value : it->second;
	return is_first || is_better;
}

// adds what is in the file, because two windows or pages may be open at once
static void _read(Records& self) {
	const auto content = self.path.empty() ? mu::Str() : config_read_file(self.path);
	for (size_t begin = 0; begin < content.size();) {
		const size_t end = std::min(content.find('\n', begin), content.size());
		const auto line = content.substr(begin, end - begin);
		begin = end + 1;
		float value = NAN;
		int name = 0;
		sscanf(line.c_str(), "%f %n", &value, &name);
		if (name > 0 && name < (int) line.size() && std::isfinite(value) && value >= 0) {
			_keep(self, line.substr(name), value);
		} else if (!line.empty()) {
			mu::log_warning("{}: '{}' isn't a record, ignore it", self.path, line.substr(0, 80));
		}
	}
}

void records_load(World& world) {
	world.records.path = config_path(world, "records.cfg");
	_read(world.records);
}

mu::Str record_of_mode(ModeKind kind, mu::StrView scenery) {
	switch (kind) {
	case ModeKind::FREE_FLIGHT: case ModeKind::LESSON: return {};
	case ModeKind::RACE: return mu::str_format("lap {}", scenery); // its score is mostly that of the place
	default: return mu::str_format("score {} {}", mode_name(kind), scenery);
	}
}

mu::Str record_of_mission(mu::StrView path) {
	const auto name = std::filesystem::path(path).stem().string();
	return name.empty() ? mu::Str() : mu::str_format("score mission {}", name);
}

mu::Str record_of_medal(mu::StrView record) {
	return record.starts_with("lap ") ? mu::str_format("medal {} {}", mode_name(ModeKind::RACE), record.substr(4))
		: _is_score(record) ? mu::str_format("medal {}", record.substr(6)) : mu::Str();
}

bool record_offer(World& world, const mu::Str& name, float value) {
	auto& self = world.records;
	auto& best = self.best;
	_read(self);
	const bool is_first = best.find(name) == best.end();
	if (name.empty() || !std::isfinite(value) || !_keep(self, name, value)) {
		return false;
	}
	if (!self.path.empty()) {
		mu::Str content;
		for (const auto& [other, its_value] : best) {
			content += mu::str_format("{} {}\n", its_value, other);
		}
		if (const auto error = config_write_file(self.path, content); !error.empty()) {
			mu::log_error("{}", error);
		}
	}
	return !is_first;
}

mu::Str record_text(const World& world, const mu::Str& name) {
	const auto it = world.records.best.find(name);
	if (it == world.records.best.end()) {
		return {};
	}
	if (_is_medal(name)) {
		return mu::str_format("{} medal", medal_name((Medal) clamp((int) it->second, 1, 3)));
	}
	return _is_score(name) ? mu::str_format("{:.0f}", it->second) : name.starts_with("lap ") ? race_time_text(it->second) : sink_text(it->second);
}

mu::Str sink_text(float sink) {
	constexpr float FEET = 0.3048f; // in metres
	return mu::str_format("{:.0f} ft/min", sink / FEET * 60);
}
