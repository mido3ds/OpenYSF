#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "math.h"
#include "parser.h"

struct DATMap {
	mu::Map<mu::Str, mu::Str> map; // the last one of a key that comes more than once

	// all of them in the order of the file, for keys like TURRETPO and FLAPPOSI
	struct Line {
		mu::Str key, value;
	};
	mu::Vec<Line> lines;
};

// Without the lines that are malformed, and without what comes after AUTOCALC. is_whole: if that is nothing
DATMap datmap_from_dat_file(mu::StrView dat_file_path, bool* is_whole = nullptr);

mu::Str datmap_get_str(const DATMap& self, const mu::Str& key,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());

// "TRUE" or "FALSE", fallback if there is no such key
bool datmap_get_bool(const DATMap& self, const mu::Str& key, bool fallback);

// values of a key that comes more than once, in the order of the file
mu::Vec<mu::Str> datmap_get_all(const DATMap& self, mu::StrView key,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());

// false, and nothing changes, if there is no such key or its value is malformed
bool datmap_get_floats(const DATMap& self, const mu::Str& key, mu::Vec<float*>&& ptrs);

// same, of one value. context: what to call it in the log
bool dat_parse_floats(mu::StrView value, mu::StrView context, mu::Vec<float*>&& ptrs);

struct ExternalCameraLocation {
	mu::Str name;
	glm::vec3 pos, angles; // in the aircraft, see transformation_matrix()
	bool inside;  // INSIDE: in the cockpit. The others see the aircraft, CABIN from the inside and OUTSIDE from the outside
	bool has_hud; // no NOHUD and no CABIN
};

mu::Vec<ExternalCameraLocation> datmap_get_excameras(const DATMap& self,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());
