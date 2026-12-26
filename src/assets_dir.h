#pragma once

#include <mu/utils.h>

// The user's own YSFLIGHT files live in one directory, chosen by the first of:
// assets_dir_set() (--assets), env OPENYSF_ASSETS_DIR, cmake option OPENYSF_ASSETS_DIR
void assets_dir_set(mu::StrView dir);

// "misc/groundtile.png" -> "<assets dir>/misc/groundtile.png"
mu::Str assets_path(mu::StrView relative_path);

// maps/ of this repository, our own sceneries. Laid out like the directory of the user. Env OPENYSF_MAPS_DIR is another one, for tests
mu::Str maps_dir();

// empty if the assets dir looks like a YSFLIGHT installation, otherwise what the user should do about it
mu::Str assets_missing_message();
