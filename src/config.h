#pragma once

#include <mu/utils.h>

struct World;

// Settings, keys and flights of the user are files in a directory of our own, never in the one of the YSFLIGHT files.

// Where they are: env OPENYSF_CONFIG_DIR, or "openysf" in the directory that the system has for configuration.
// Empty if this game neither reads nor writes any: headless and controlled games without that env, so that what
// the user likes doesn't change the result of a test or a script.
mu::Str config_dir(const World& world);

// "settings.cfg" -> "<config dir>/settings.cfg", empty if there is no config dir
mu::Str config_path(const World& world, mu::StrView file_name);

// Replace a file, or leave it as it was if that fails. Makes its directory. Returns what went wrong, or an empty string.
mu::Str config_write_file(mu::StrView path, mu::StrView content);

// empty if it isn't there
mu::Str config_read_file(mu::StrView path);

// World::settings from config/flight.cfg and config/option.cfg of the user's YSFLIGHT files, then from our settings.cfg.
void config_load(World& world);

// World::settings to settings.cfg, if they are other ones than in there. Returns what went wrong, or an empty string.
mu::Str config_save(World& world);

// Settings of settings.cfg, one `name value` in each line. What isn't understood is skipped with a warning.
struct Settings;
mu::Str settings_to_str(const Settings& self);
void settings_from_str(Settings& self, mu::StrView str, mu::StrView file_path);

// flight.cfg and option.cfg of YSFLIGHT, `KEYWORD value` in each line. Keywords for what this game doesn't have are ignored.
void settings_from_ysflight_cfg(Settings& self, mu::StrView str, mu::StrView file_path);
