#pragma once

#include <glm/vec3.hpp>
#include <mu/utils.h>

#include "math.h"
#include "parser.h"

struct DATMap {
	mu::Map<mu::Str, mu::Str> map;
};

// only what comes before the first mistake if the file is malformed
DATMap datmap_from_dat_file(mu::StrView dat_file_path);

mu::Str datmap_get_str(const DATMap& self, const mu::Str& key,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());

// false, and nothing changes, if there is no such key or its value is malformed
bool datmap_get_floats(const DATMap& self, const mu::Str& key, mu::Vec<float*>&& ptrs);

struct ExternalCameraLocation {
	mu::Str name;
	glm::vec3 pos, angles; // in the aircraft, see transformation_matrix()
	bool inside;
};

mu::Vec<ExternalCameraLocation> datmap_get_excameras(const DATMap& self,
	mu::memory::Allocator* allocator = mu::memory::default_allocator());
