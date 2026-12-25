#pragma once

#include <mu/utils.h>

#include "dat.h"
#include "templates.h"

// Corrected numbers of aircraft, our own files in realism/aircraft that are laid over the original ones. See
// docs/realism.md, and realism/aircraft/README.md for what is in such a file.

// What the .dat file of an aircraft says, with our numbers in it if the flight is realistic and we have some for this aircraft.
DATMap aircraft_dat(const AircraftTemplate& self, bool is_realistic);

// The directory with aircraft/ in it, realism/ of the repository if nobody sets another one. The files are read once, when they
// are needed for the first time after that.
void realism_dir_set(mu::StrView dir);
mu::Str realism_dir();
