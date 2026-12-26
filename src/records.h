#pragma once

#include <map>

#include <mu/utils.h>

struct World;
enum class ModeKind;

// What the user did best so far, in records.cfg beside his settings, one `value name` in each line. Only in memory for who hasn't called
// config_load(), as most tests, or has no such directory, see config_dir().
struct Records {
	mu::Str path; // of the file, empty if there is none
	std::map<mu::Str, float> best; // "score <mode> <field>", "lap <field>" (seconds), "landing <aircraft>" (m/s down), "medal <mode> <field>" (Medal)
};

void records_load(World& world); // by config_load()

// what a mode keeps, empty if it has nothing to compare
mu::Str record_of_mode(ModeKind kind, mu::StrView scenery);

// same for a mission by its file, empty if it has none
mu::Str record_of_mission(mu::StrView path);

// what the best medal of these flights is kept as, `record` is the one of their score or lap
mu::Str record_of_medal(mu::StrView record);

// Keep it if it's better than all before. True if it beats one, so not for the first.
bool record_offer(World& world, const mu::Str& name, float value);

// "700", "1:23.4", "120 ft/min" or "gold medal", empty if there is none
mu::Str record_text(const World& world, const mu::Str& name);

// m/s down as everybody says it
mu::Str sink_text(float sink);
